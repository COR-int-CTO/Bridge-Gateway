#pragma once

#include "control_ipc.hpp"
#include "cor_link_account_store.hpp"
#include "cor_link_token_store.hpp"
#include "cor_link_wss.hpp"
#include "event_log.hpp"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace chzdr
{

class CorLinkSession
{
public:
    CorLinkSession(std::string deviceId, std::string dataDirectory);
    ~CorLinkSession();

    CorLinkSession(const CorLinkSession&) = delete;
    CorLinkSession& operator=(const CorLinkSession&) = delete;

    bool start(std::string* error = nullptr);
    void stop();

    bool submitCredentials(ControlIpcAuthRequest& request, std::string& message);
    std::string status() const;
    ControlIpcAccountSnapshot accountSnapshot() const;

private:
    void workerLoop();
    void setStatus(const std::string& value);
    bool waitBackoff(std::chrono::seconds delay);

    std::string deviceId_;
    std::string dataDirectory_;
    CorLinkAccountStore accountStore_;
    CorLinkTokenStore tokenStore_;
    EventLog eventLog_;
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::thread worker_;
    std::mutex activeMutex_;
    WssClient* activeClient_ = nullptr;
    bool started_ = false;
    bool stopping_ = false;
    bool pendingCredentials_ = false;
    ControlIpcAuthRequest pending_;
    std::string status_ = "Не настроено";
    CorLinkAccount accountSnapshot_;
    bool accountConfigured_ = false;
    bool tokenAvailable_ = false;
};

} // namespace chzdr
