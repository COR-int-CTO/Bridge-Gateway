#include "cor_link_wss.hpp"

#include <libwebsockets.h>

#include <algorithm>
#include <cstring>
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

constexpr char kProtocolName[] = "chzdr-wss";

const lws_protocols kProtocols[] = {
    {kProtocolName, &WssClient::protocolCallback, 0, 64 * 1024, 0, nullptr, 0},
    {nullptr, nullptr, 0, 0, 0, nullptr, 0}
};
} // namespace

WssClient::WssClient(WssConfig config, WssCallbacks callbacks)
    : config_(std::move(config)), callbacks_(std::move(callbacks))
{
}

WssClient::~WssClient()
{
    stop();
    lws_context* context = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        context = context_.exchange(nullptr);
    }
    if (context != nullptr) lws_context_destroy(context);
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& message : outgoing_) secureWipe(message);
    outgoing_.clear();
}

bool WssClient::validateConfig(const WssConfig& config, std::string* error)
{
    const auto fail = [error](const char* message) {
        if (error != nullptr)
        {
            *error = message;
        }
        return false;
    };

    if (config.host.empty() || config.host.find_first_of("/?# \t\r\n") != std::string::npos)
    {
        return fail("Некорректное имя WSS-сервера");
    }
    if (config.port == 0)
    {
        return fail("Порт WSS должен быть в диапазоне 1–65535");
    }
    if (config.path.empty() || config.path.front() != '/' ||
        config.path.find_first_of("\r\n ") != std::string::npos)
    {
        return fail("Путь WSS должен начинаться с '/' и не содержать пробелы или переводы строк");
    }
    if (config.path.find('#') != std::string::npos)
    {
        return fail("Фрагмент URL недопустим в пути WSS");
    }
    if (error != nullptr)
    {
        error->clear();
    }
    return true;
}

void WssClient::setState(WssState newState, const std::string& detail)
{
    state_.store(newState);
    if (callbacks_.onState)
    {
        callbacks_.onState(newState, detail);
    }
}

void WssClient::setError(const std::string& error)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        lastError_ = error;
    }
    setState(WssState::Error, error);
}

std::string WssClient::lastError() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return lastError_;
}

WssState WssClient::state() const noexcept
{
    return state_.load();
}

bool WssClient::tlsVerified() const noexcept
{
    return tlsVerified_.load();
}

bool WssClient::sendText(const std::string& message)
{
    if (!connected_.load() || stopping_.load())
        return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!connected_.load() || stopping_.load())
            return false;
        outgoing_.push_back(message);
        if (lws_context* context = context_.load())
            lws_cancel_service(context);
    }
    return true;
}

void WssClient::stop()
{
    stopping_.store(true);
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& message : outgoing_) secureWipe(message);
    outgoing_.clear();
    if (lws_context* context = context_.load())
        lws_cancel_service(context);
}

bool WssClient::run()
{
    std::string validationError;
    if (!validateConfig(config_, &validationError))
    {
        setError(validationError);
        return false;
    }

    connected_.store(false);
    tlsVerified_.store(false);
    connectionClosed_.store(false);
    setState(WssState::Connecting);

    lws_context_creation_info contextInfo{};
    contextInfo.port = CONTEXT_PORT_NO_LISTEN;
    contextInfo.protocols = kProtocols;
    contextInfo.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
    contextInfo.user = this;
    if (!config_.caFile.empty())
    {
        contextInfo.client_ssl_ca_filepath = config_.caFile.c_str();
    }

    lws_context* context = lws_create_context(&contextInfo);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        context_.store(context);
    }
    if (context == nullptr)
    {
        setError("Не удалось создать WSS-контекст libwebsockets");
        return false;
    }

    lws_client_connect_info connectInfo{};
    connectInfo.context = context;
    connectInfo.address = config_.host.c_str();
    connectInfo.port = config_.port;
    connectInfo.path = config_.path.c_str();
    connectInfo.host = config_.host.c_str();
    connectInfo.origin = config_.host.c_str();
    connectInfo.protocol = kProtocolName;
    // Не добавлять LCCSCF_ALLOW_SELFSIGNED, LCCSCF_SKIP_SERVER_CERT_HOSTNAME_CHECK
    // или LCCSCF_ALLOW_INSECURE: проверка цепочки и имени сервера обязательна.
    connectInfo.ssl_connection = LCCSCF_USE_SSL;

    if (lws_client_connect_via_info(&connectInfo) == nullptr)
    {
        setError("Не удалось инициировать WSS-соединение");
        {
            std::lock_guard<std::mutex> lock(mutex_);
            context_.store(nullptr);
        }
        lws_context_destroy(context);
        return false;
    }

    while (!stopping_.load())
    {
        const int result = lws_service(context, 1000);
        if (result < 0)
        {
            setError("Ошибка цикла обслуживания libwebsockets");
            break;
        }
        if (state_.load() == WssState::Error || connectionClosed_.load())
        {
            break;
        }
    }

    connected_.store(false);
    tlsVerified_.store(false);
    if (state_.load() != WssState::Error)
    {
        setState(WssState::Disconnected);
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        context_.store(nullptr);
    }
    lws_context_destroy(context);
    return state_.load() != WssState::Error;
}

int WssClient::protocolCallback(struct lws* wsi, enum lws_callback_reasons reason, void* user,
                                void* in, std::size_t len)
{
    (void)user;
    auto* context = lws_get_context(wsi);
    auto* self = static_cast<WssClient*>(lws_context_user(context));
    return self == nullptr ? 0 : self->handleCallback(wsi, reason, in, len);
}

int WssClient::handleCallback(struct lws* wsi, enum lws_callback_reasons reason, void* in, std::size_t len)
{
    switch (reason)
    {
    case LWS_CALLBACK_CLIENT_ESTABLISHED:
        // libwebsockets вызывает ESTABLISHED только после успешного TLS handshake.
        // При ошибке проверки сертификата соединение завершается до этого события.
        tlsVerified_.store(true);
        connected_.store(true);
        setState(WssState::Connected);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!outgoing_.empty() || pongPending_)
                lws_callback_on_writable(wsi);
        }
        break;

    case LWS_CALLBACK_CLIENT_RECEIVE:
    {
        std::string message(static_cast<const char*>(in), len);
        if (message == "ping")
        {
            std::clog << "[COR-Link][PING] получен ping от сервера" << std::endl;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                pongPending_ = true;
            }
            lws_callback_on_writable(wsi);
        }
        else if (message == "pong")
        {
            std::clog << "[COR-Link][PING] получен pong от сервера" << std::endl;
        }
        else if (callbacks_.onMessage)
        {
            callbacks_.onMessage(message);
        }
        secureWipe(message);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!outgoing_.empty() || pongPending_)
                lws_callback_on_writable(wsi);
        }
        break;
    }

    case LWS_CALLBACK_CLIENT_WRITEABLE:
    {
        std::string message;
        bool sendPong = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (pongPending_)
            {
                pongPending_ = false;
                sendPong = true;
            }
            else if (!outgoing_.empty())
            {
                message = std::move(outgoing_.front());
                outgoing_.erase(outgoing_.begin());
            }
        }

        if (sendPong)
        {
            message = "pong";
            std::clog << "[COR-Link][PING] отправлен pong серверу" << std::endl;
        }
        if (!message.empty())
        {
            std::vector<unsigned char> buffer(LWS_PRE + message.size());
            std::memcpy(buffer.data() + LWS_PRE, message.data(), message.size());
            const int written = lws_write(wsi, buffer.data() + LWS_PRE,
                                          message.size(), LWS_WRITE_TEXT);
            const bool writeFailed =
                written < 0 || static_cast<std::size_t>(written) != message.size();
            volatile unsigned char* bufferData = buffer.data();
            for (std::size_t i = 0; i < buffer.size(); ++i) bufferData[i] = 0;
            secureWipe(message);
            if (writeFailed)
            {
                setError("Ошибка отправки текстового WSS-сообщения");
                return -1;
            }
        }

        bool more = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            more = pongPending_ || !outgoing_.empty();
        }
        if (more)
        {
            lws_callback_on_writable(wsi);
        }
        break;
    }

    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
    {
        tlsVerified_.store(false);
        const char* detail = in == nullptr ? nullptr : static_cast<const char*>(in);
        connected_.store(false);
        setError(detail == nullptr ? "Ошибка WSS-соединения (DNS/TCP/TLS)" : detail);
        break;
    }

    case LWS_CALLBACK_CLIENT_CLOSED:
        tlsVerified_.store(false);
        connected_.store(false);
        if (!stopping_.load() && state_.load() != WssState::Error)
        {
            connectionClosed_.store(true);
            setState(WssState::Disconnected, "WSS-соединение закрыто сервером");
        }
        break;

    default:
        break;
    }
    return 0;
}

} // namespace chzdr
