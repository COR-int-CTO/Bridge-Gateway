#include "cor_link_session.hpp"

#include "cor_link_protocol.hpp"
#include "event_log.hpp"

#include <algorithm>
#include <ctime>
#include <iostream>
#include <utility>

namespace chzdr
{
namespace
{

void secureWipe(std::string& value)
{
    volatile char* data = value.empty() ? nullptr : &value[0];
    for (std::size_t i = 0; i < value.size(); ++i) data[i] = 0;
    value.clear();
}

struct AuthResponseWiper
{
    CorLinkAuthResponse& response;
    ~AuthResponseWiper()
    {
        secureWipe(response.deviceToken);
        secureWipe(response.sessionId);
    }
};

std::string utcNow()
{
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    if (gmtime_r(&now, &utc) == nullptr) return {};
    char buffer[32]{};
    if (std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc) == 0)
        return {};
    return buffer;
}

} // namespace

CorLinkSession::CorLinkSession(std::string deviceId, std::string dataDirectory)
    : deviceId_(std::move(deviceId)),
      dataDirectory_(std::move(dataDirectory)),
      accountStore_(dataDirectory_),
      tokenStore_(dataDirectory_),
      eventLog_(dataDirectory_)
{
}

CorLinkSession::~CorLinkSession()
{
    stop();
}

bool CorLinkSession::start(std::string* error)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_)
    {
        if (error) *error = "Менеджер COR-Link уже запущен";
        return false;
    }
    if (deviceId_.empty() || dataDirectory_.empty())
    {
        if (error) *error = "Не задан device_id или каталог данных COR-Link";
        return false;
    }
    if (!eventLog_.initialize(error)) return false;
    stopping_ = false;
    started_ = true;
    worker_ = std::thread(&CorLinkSession::workerLoop, this);
    if (error) error->clear();
    return true;
}

void CorLinkSession::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_) return;
        stopping_ = true;
        secureWipe(pending_.password);
        pendingCredentials_ = false;
    }
    condition_.notify_all();
    {
        std::lock_guard<std::mutex> activeLock(activeMutex_);
        if (activeClient_ != nullptr) activeClient_->stop();
    }
    if (worker_.joinable()) worker_.join();
    std::lock_guard<std::mutex> lock(mutex_);
    started_ = false;
}

bool CorLinkSession::submitCredentials(ControlIpcAuthRequest& request, std::string& message)
{
    if (request.email.empty() || request.nodeName.empty() ||
        request.email.size() > 1024 || request.password.size() > 1024 ||
        request.nodeName.size() > 1024)
    {
        secureWipe(request.password);
        message = "Email и имя узла обязательны; пароль нужен только при первичной авторизации";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_ || stopping_)
        {
            secureWipe(request.password);
            message = "Менеджер COR-Link не запущен";
            return false;
        }
        const bool accountChanged =
            request.email != accountSnapshot_.email ||
            request.nodeName != accountSnapshot_.nodeName;
        if (request.password.empty() && (!tokenAvailable_ || accountChanged))
        {
            message = accountChanged
                ? "Для смены учётной записи необходимо ввести пароль"
                : "Для первичной авторизации необходимо ввести пароль";
            return false;
        }
        if (pendingCredentials_)
        {
            secureWipe(request.password);
            message = "Предыдущий запрос авторизации ещё обрабатывается";
            return false;
        }

        pending_.email = std::move(request.email);
        pending_.password = std::move(request.password);
        pending_.nodeName = std::move(request.nodeName);
        pendingCredentials_ = true;
        message = "Данные приняты; выполняется авторизация COR-Link";
    }

    condition_.notify_all();
    {
        std::lock_guard<std::mutex> activeLock(activeMutex_);
        if (activeClient_ != nullptr) activeClient_->stop();
    }
    return true;
}

std::string CorLinkSession::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

ControlIpcAccountSnapshot CorLinkSession::accountSnapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    ControlIpcAccountSnapshot snapshot;
    snapshot.status = status_;
    snapshot.email = accountSnapshot_.email;
    snapshot.nodeName = accountSnapshot_.nodeName;
    snapshot.configured = accountConfigured_;
    return snapshot;
}

void CorLinkSession::setStatus(const std::string& value)
{
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = value;
}

bool CorLinkSession::waitBackoff(std::chrono::seconds delay)
{
    std::unique_lock<std::mutex> lock(mutex_);
    condition_.wait_for(lock, delay, [this] {
        return stopping_ || pendingCredentials_;
    });
    return !stopping_;
}

void CorLinkSession::workerLoop()
{
    CorLinkAccount account;
    std::string token;
    const bool accountLoaded = accountStore_.load(account);
    const bool tokenLoaded = tokenStore_.load(token);
    CorLinkAccount savedAccount = account;
    bool haveSavedAccount = accountLoaded && tokenLoaded;
    if (!tokenLoaded) token.clear();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        accountSnapshot_ = account;
        accountConfigured_ = accountLoaded;
        tokenAvailable_ = tokenLoaded && accountLoaded;
    }

    if (tokenLoaded && !accountLoaded)
    {
        secureWipe(token);
        setStatus("Ошибка хранилища: токен есть, конфигурация учётной записи недоступна");
    }
    else if (tokenLoaded)
    {
        setStatus("Подключение COR-Link");
    }
    else
    {
        setStatus(accountLoaded ? "Требуется пароль для первичной авторизации" : "Не настроено");
    }

    std::string password;
    bool initialAuth = token.empty();
    unsigned int retrySeconds = 1;
    bool pendingRemoteAccountSettings = false;

    while (true)
    {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            if (token.empty() && password.empty())
            {
                condition_.wait(lock, [this] {
                    return stopping_ || pendingCredentials_;
                });
            }
            if (stopping_) break;

            if (pendingCredentials_)
            {
                if (!token.empty() && !initialAuth)
                {
                    savedAccount = account;
                    haveSavedAccount = true;
                }
                account.email = std::move(pending_.email);
                account.nodeName = std::move(pending_.nodeName);
                secureWipe(password);
                password = std::move(pending_.password);
                pending_ = {};
                pendingCredentials_ = false;
                initialAuth = password.empty() ? token.empty() : true;
            }
        }

        if (account.email.empty() || account.nodeName.empty())
        {
            setStatus("Не настроено: введите данные учётной записи в UI");
            continue;
        }

        setStatus("Подключение к COR-Link");
        WssConfig config;
        config.host = "dev.monitoring.cor-int.com";
        config.port = 443;
        config.path = buildLegacyWssPath(deviceId_);

        bool authenticated = false;
        bool authRejected = false;
        bool tokenSaveFailed = false;
        std::string authError;
        WssClient* activeClient = nullptr;

        WssCallbacks callbacks;
        callbacks.onState = [&](WssState state, const std::string& detail) {
            if (state == WssState::Connecting)
                setStatus("Подключение к COR-Link");
            else if (state == WssState::Connected)
            {
                eventLog_.record(EventType::WsConnected);
                setStatus("Авторизация COR-Link");
                if (initialAuth && (activeClient == nullptr || !activeClient->tlsVerified()))
                {
                    authError = "Передача пароля запрещена: проверка TLS-соединения не подтверждена";
                    authRejected = true;
                    if (activeClient) activeClient->stop();
                    return;
                }

                std::string authJson = initialAuth
                    ? buildInitialAuthJson(deviceId_, account.email, password, account.nodeName)
                    : buildTokenAuthJson(account.email, token, "", account.nodeName);
                if (activeClient == nullptr || !activeClient->sendText(authJson))
                {
                    authError = "Не удалось поставить сообщение авторизации в очередь WSS";
                    authRejected = true;
                    if (activeClient) activeClient->stop();
                }
                secureWipe(authJson);
            }
            else if (state == WssState::Error) {
                eventLog_.record(EventType::WsError, 0, 0);
                setStatus("Нет связи с COR-Link: " + detail);
            }
            else if (state == WssState::Disconnected) {
                eventLog_.record(EventType::WsDisconnected, 0, 0);
                if (!detail.empty()) setStatus("Переподключение: " + detail);
            }
        };

        callbacks.onMessage = [&](const std::string& message) {
            eventLog_.markWsReceive();
            const CorLinkIncomingMessage incoming = dispatchCorLinkIncomingMessage(message);
            if (incoming.validJson)
            {
                const std::string type = incoming.commandType.empty()
                    ? "не указан" : incoming.commandType;
                if (incoming.commandType == "set_settings")
                    std::clog << "[COR-Link][ВХОД][JSON] " << incoming.sanitizedJson << std::endl;
                if (incoming.knownCommand)
                    std::clog << "[COR-Link][ВХОД] тип сообщения: " << type << std::endl;
                else
                    std::clog << "[COR-Link][НЕИЗВЕСТНАЯ КОМАНДА] тип сообщения: "
                              << type << std::endl;
                for (const auto& item : incoming.commands)
                    std::clog << "[COR-Link][КОМАНДА] " << item.first
                              << "=" << item.second << std::endl;
                if (incoming.commands.empty())
                    std::clog << "[COR-Link][КОМАНДА] дополнительные команды не обнаружены"
                              << std::endl;
            }
            else
            {
                std::clog << "[COR-Link][ВХОД] JSON-сообщение отклонено: "
                          << incoming.parseError << std::endl;
            }

            if (authenticated && incoming.validJson && incoming.commandType == "get_events" &&
                activeClient != nullptr)
            {
                const std::size_t count = incoming.eventCount == 0 ? 16U : incoming.eventCount;
                const std::string events = eventLog_.toJson(count);
                if (!activeClient->sendText(events))
                    std::clog << "[COR-Link][ОШИБКА] не удалось отправить журнал событий" << std::endl;
            }

            if (authenticated && incoming.validJson && incoming.commandType == "get_settings" &&
                activeClient != nullptr &&
                (incoming.requestsAccountSettings || incoming.requestsTestSettings))
            {
                CorLinkAccount committedAccount;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    committedAccount = accountSnapshot_;
                }
                if (incoming.requestsAccountSettings)
                {
                    const std::string settings = buildAccountSettingsResponseJson(
                        committedAccount.email, committedAccount.nodeName);
                    if (!activeClient->sendText(settings))
                        std::clog << "[COR-Link][ОШИБКА] не удалось отправить настройки учётной записи" << std::endl;
                }
                if (incoming.requestsTestSettings)
                {
                    const std::string settings = buildTestSettingsResponseJson(
                        committedAccount.nodeName, CHZDR_BUILD_VERSION, CHZDR_BUILD_DATE);
                    if (!activeClient->sendText(settings))
                        std::clog << "[COR-Link][ОШИБКА] не удалось отправить ответ категории test" << std::endl;
                }
            }

            if (authenticated && incoming.validJson && incoming.commandType == "set_settings" &&
                !incoming.accountSettings.nodeNameOnly && !incoming.accountSettings.valid)
            {
                std::clog << "[COR-Link][НАСТРОЙКИ][ОТКАЗ] set_settings не содержит поддерживаемого набора полей"
                          << " (settings=" << (incoming.accountSettings.present ? "есть" : "нет")
                          << ", login=" << (incoming.accountSettings.login.empty() ? "нет" : "есть")
                          << ", node_name=" << (incoming.accountSettings.nodeName.empty() ? "нет" : "есть")
                          << ", password=" << (incoming.accountSettings.password.empty() ? "нет" : "есть")
                          << ")" << std::endl;
                if (activeClient != nullptr)
                    (void)activeClient->sendText(buildSettingsErrorJson(
                        "Команда set_settings содержит неподдерживаемые или неполные поля"));
            }

            // Удалённая смена node_name не меняет учётную запись или device token.
            // Сначала атомарно сохраняем новую конфигурацию, затем отправляем ACK.
            if (authenticated && incoming.validJson && incoming.commandType == "set_settings" &&
                incoming.accountSettings.nodeNameOnly && activeClient != nullptr)
            {
                if (!incoming.accountSettings.login.empty() &&
                    incoming.accountSettings.login != account.email)
                {
                    (void)activeClient->sendText(buildSettingsErrorJson(
                        "Для смены учётной записи требуется пароль; текущая привязка сохранена"));
                    std::clog << "[COR-Link][НАСТРОЙКИ][ОТКАЗ] node_name не изменён: login не совпадает с текущей учётной записью" << std::endl;
                    return;
                }
                CorLinkAccount updatedAccount = account;
                updatedAccount.nodeName = incoming.accountSettings.nodeName;
                std::string storeError;
                if (accountStore_.save(updatedAccount, &storeError))
                {
                    account = updatedAccount;
                    savedAccount = updatedAccount;
                    haveSavedAccount = true;
                    {
                        std::lock_guard<std::mutex> lock(mutex_);
                        accountSnapshot_ = updatedAccount;
                        accountConfigured_ = true;
                    }
                    const std::string ack = buildSetSettingsAckJson("account");
                    if (!activeClient->sendText(ack))
                        std::clog << "[COR-Link][ОШИБКА] node_name сохранён, но ACK не поставлен в очередь WSS" << std::endl;
                    else
                        std::clog << "[COR-Link][НАСТРОЙКИ] node_name успешно обновлён" << std::endl;
                }
                else
                {
                    const std::string error = buildSettingsErrorJson(
                        "Не удалось сохранить node_name: " + storeError);
                    (void)activeClient->sendText(error);
                    std::clog << "[COR-Link][ОШИБКА] не удалось сохранить node_name: "
                              << storeError << std::endl;
                }
            }

            // Удалённая смена учётной записи выполняется через тот же рабочий поток,
            // что и обычная авторизация. ACK отправляется только после успешной проверки
            // новых реквизитов и сохранения account/token.
            if (authenticated && incoming.validJson && incoming.commandType == "set_settings" &&
                incoming.accountSettings.valid && activeClient != nullptr)
            {
                bool queued = false;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (!pendingCredentials_ && !stopping_)
                    {
                        pending_.email = incoming.accountSettings.login;
                        pending_.nodeName = incoming.accountSettings.nodeName.empty()
                            ? account.nodeName : incoming.accountSettings.nodeName;
                        pending_.password = incoming.accountSettings.password;
                        pendingCredentials_ = true;
                        pendingRemoteAccountSettings = true;
                        queued = true;
                    }
                }
                if (queued)
                {
                    std::clog << "[COR-Link][НАСТРОЙКИ] получена команда смены учётной записи; выполняется проверка новых реквизитов" << std::endl;
                    condition_.notify_all();
                    activeClient->stop();
                }
                else
                {
                    const std::string error = buildSettingsErrorJson(
                        "Предыдущий запрос изменения учётной записи ещё обрабатывается");
                    (void)activeClient->sendText(error);
                }
            }

            CorLinkAuthResponse response = parseCorLinkAuthResponse(message);
            AuthResponseWiper responseWiper{response};
            if (!response.valid) return;

            if (!response.authenticated)
            {
                eventLog_.record(EventType::WsAuthFail);
                if (pendingRemoteAccountSettings && activeClient != nullptr)
                {
                    (void)activeClient->sendText(buildSettingsErrorJson(
                        response.errorCode.empty()
                            ? "COR-Link отклонил новые реквизиты учётной записи"
                            : "COR-Link отклонил новые реквизиты: " + response.errorCode));
                    pendingRemoteAccountSettings = false;
                }
                authRejected = true;
                authError = response.errorCode.empty()
                    ? "COR-Link отклонил авторизацию"
                    : "COR-Link отклонил авторизацию: " + response.errorCode;
                if (!initialAuth)
                {
                    std::string ignored;
                    (void)tokenStore_.remove(&ignored);
                    secureWipe(token);
                    std::lock_guard<std::mutex> lock(mutex_);
                    tokenAvailable_ = false;
                }
                secureWipe(password);
                setStatus("Ошибка авторизации: требуется проверка учётных данных");
                if (activeClient) activeClient->stop();
                return;
            }

            if (initialAuth)
            {
                if (response.deviceToken.empty())
                {
                    tokenSaveFailed = true;
                    authRejected = true;
                    authError = "COR-Link подтвердил вход, но не выдал device token";
                    setStatus(authError);
                    if (activeClient) activeClient->stop();
                    return;
                }

                std::string storeError;
                const bool accountSaved = accountStore_.save(account, &storeError);
                const bool tokenSaved = accountSaved &&
                    tokenStore_.save(response.deviceToken, &storeError);
                if (!accountSaved || !tokenSaved)
                {
                    if (accountSaved && haveSavedAccount)
                    {
                        std::string restoreError;
                        if (!accountStore_.save(savedAccount, &restoreError))
                        {
                            std::string ignored;
                            (void)tokenStore_.remove(&ignored);
                            secureWipe(token);
                            haveSavedAccount = false;
                            storeError += "; не удалось восстановить прежнюю учётную запись: " +
                                          restoreError;
                        }
                    }
                    tokenSaveFailed = true;
                    authRejected = true;
                    authError = "Не удалось надёжно сохранить данные COR-Link: " + storeError;
                    setStatus(authError);
                    if (activeClient) activeClient->stop();
                    return;
                }

                token = response.deviceToken;
                savedAccount = account;
                haveSavedAccount = true;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    accountSnapshot_ = account;
                    accountConfigured_ = true;
                    tokenAvailable_ = true;
                }
                secureWipe(password);
                initialAuth = false;
            }
            else if (!response.deviceToken.empty() && response.deviceToken != token)
            {
                std::string storeError;
                if (!tokenStore_.save(response.deviceToken, &storeError))
                {
                    tokenSaveFailed = true;
                    authRejected = true;
                    authError = "Не удалось сохранить обновлённый device token: " + storeError;
                    setStatus(authError);
                    if (activeClient) activeClient->stop();
                    return;
                }
                token = response.deviceToken;
            }

            if (!initialAuth)
            {
                std::string accountError;
                if (!accountStore_.save(account, &accountError))
                {
                    tokenSaveFailed = true;
                    authRejected = true;
                    authError = "Не удалось сохранить учётную запись COR-Link: " + accountError;
                    setStatus(authError);
                    if (activeClient) activeClient->stop();
                    return;
                }
                savedAccount = account;
                haveSavedAccount = true;
                std::lock_guard<std::mutex> lock(mutex_);
                accountSnapshot_ = account;
                accountConfigured_ = true;
                tokenAvailable_ = true;
            }

            authenticated = true;
            eventLog_.record(EventType::WsAuthOk);
            if (pendingRemoteAccountSettings && activeClient != nullptr)
            {
                const std::string ack = buildSetSettingsAckJson("account");
                if (!activeClient->sendText(ack))
                    std::clog << "[COR-Link][ОШИБКА] новые реквизиты сохранены, но ACK не поставлен в очередь WSS" << std::endl;
                else
                    std::clog << "[COR-Link][НАСТРОЙКИ] новая учётная запись успешно сохранена" << std::endl;
                pendingRemoteAccountSettings = false;
            }
            setStatus("Подключено к COR-Link");
            const std::string timestamp = utcNow();
            if (!timestamp.empty() && activeClient != nullptr)
            {
                const std::string online = buildDeviceOnlineJson(timestamp);
                (void)activeClient->sendText(online);
            }
        };

        WssClient client(std::move(config), std::move(callbacks));
        bool runClient = false;
        {
            std::lock_guard<std::mutex> activeLock(activeMutex_);
            {
                std::lock_guard<std::mutex> stateLock(mutex_);
                runClient = !stopping_;
            }
            if (runClient)
            {
                activeClient_ = &client;
                activeClient = &client;
            }
        }
        if (runClient) (void)client.run();
        {
            std::lock_guard<std::mutex> activeLock(activeMutex_);
            activeClient_ = nullptr;
        }
        activeClient = nullptr;
        if (!runClient) break;

        if (authRejected)
        {
            if (tokenSaveFailed && initialAuth && !password.empty())
            {
                setStatus(authError + "; повторная попытка");
            }
            else
            {
                secureWipe(password);
                if (haveSavedAccount)
                {
                    account = savedAccount;
                    std::lock_guard<std::mutex> lock(mutex_);
                    accountSnapshot_ = savedAccount;
                    accountConfigured_ = true;
                    tokenAvailable_ = !token.empty();
                }
                if (initialAuth && !token.empty()) initialAuth = false;
                if (token.empty())
                    setStatus(authError.empty() ? "Ошибка авторизации: требуется пароль" : authError);
            }
        }
        else if (authenticated)
        {
            retrySeconds = 1;
            secureWipe(password);
            setStatus("Подключено к COR-Link; ожидание переподключения");
        }
        else
        {
            setStatus("Нет связи с COR-Link; повторное подключение");
        }

        if (!waitBackoff(std::chrono::seconds(retrySeconds))) break;
        retrySeconds = std::min(retrySeconds * 2U, 60U);
    }

    secureWipe(password);
    secureWipe(token);
    setStatus("Менеджер COR-Link остановлен");
}

} // namespace chzdr
