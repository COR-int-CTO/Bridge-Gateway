#pragma once

#include <libwebsockets.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

struct lws_context;

namespace chzdr
{

enum class WssState
{
    Disconnected,
    Connecting,
    Connected,
    Error
};

struct WssConfig
{
    std::string host;
    std::string path = "/";
    std::uint16_t port = 443;
    std::string caFile; // Пустое значение: системное хранилище доверенных CA.
};

struct WssCallbacks
{
    std::function<void(WssState, const std::string&)> onState;
    std::function<void(const std::string&)> onMessage;
};

class WssClient
{
public:
    explicit WssClient(WssConfig config, WssCallbacks callbacks = {});
    ~WssClient();

    WssClient(const WssClient&) = delete;
    WssClient& operator=(const WssClient&) = delete;

    // Блокирующий цикл обслуживания. Возвращает false при ошибке запуска/соединения.
    bool run();
    void stop();

    // Потокобезопасная постановка текстового сообщения в очередь отправки.
    bool sendText(const std::string& message);

    WssState state() const noexcept;
    // Истина только после успешного TLS handshake и проверки peer-сертификата.
    bool tlsVerified() const noexcept;
    std::string lastError() const;

    static bool validateConfig(const WssConfig& config, std::string* error = nullptr);
    static int protocolCallback(struct lws* wsi, enum lws_callback_reasons reason, void* user,
                                void* in, std::size_t len);

private:
    int handleCallback(struct lws* wsi, enum lws_callback_reasons reason, void* in, std::size_t len);
    void setState(WssState state, const std::string& detail = {});
    void setError(const std::string& error);

    WssConfig config_;
    WssCallbacks callbacks_;
    std::atomic<lws_context*> context_{nullptr};
    std::atomic<bool> stopping_{false};
    std::atomic<bool> connected_{false};
    std::atomic<bool> tlsVerified_{false};
    std::atomic<bool> connectionClosed_{false};
    std::atomic<WssState> state_{WssState::Disconnected};
    mutable std::mutex mutex_;
    std::vector<std::string> outgoing_;
    std::string lastError_;
    bool pongPending_ = false;
};

} // namespace chzdr
