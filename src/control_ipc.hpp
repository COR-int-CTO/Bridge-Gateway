#pragma once

#include <functional>
#include <string>
#include <thread>
#include <atomic>
#include <sys/types.h>

namespace chzdr
{

struct ControlIpcResult
{
    bool success = false;
    std::string status;
    std::string error;
};

struct ControlIpcAccountSnapshot
{
    std::string status;
    std::string email;
    std::string nodeName;
    bool configured = false;
};

struct ControlIpcAuthRequest
{
    std::string email;
    std::string password;
    std::string nodeName;
};

using ControlIpcAuthHandler = std::function<bool(ControlIpcAuthRequest&, std::string&)>;

// Клиентский запрос состояния демона через локальный Unix-сокет.
ControlIpcResult queryControlStatus(
    const std::string& socketPath = "/tmp/chzdr-bridge.sock");

// Запрашивает статус и несекретные данные учётной записи из памяти демона.
ControlIpcResult queryControlAccount(
    ControlIpcAccountSnapshot& snapshot,
    const std::string& socketPath = "/tmp/chzdr-bridge.sock");

// Передаёт учётные данные демону. Пароль не сохраняется и не возвращается клиенту.
ControlIpcResult submitControlAuth(
    ControlIpcAuthRequest& request,
    const std::string& socketPath = "/tmp/chzdr-bridge.sock");

// Сервер IPC принадлежит демону. Команды от UID, отличного от UID демона,
// отклоняются независимо от прав доступа к сокету.
class ControlIpcServer
{
public:
    explicit ControlIpcServer(
        std::string socketPath = "/tmp/chzdr-bridge.sock",
        std::function<std::string()> statusProvider = {},
        ControlIpcAuthHandler authHandler = {},
        std::function<ControlIpcAccountSnapshot()> accountProvider = {});
    ~ControlIpcServer();

    ControlIpcServer(const ControlIpcServer&) = delete;
    ControlIpcServer& operator=(const ControlIpcServer&) = delete;

    bool start(std::string* error = nullptr);
    void stop();

private:
    void serve();
    void removeOwnedSocket();

    std::string socketPath_;
    std::function<std::string()> statusProvider_;
    std::function<ControlIpcAccountSnapshot()> accountProvider_;
    ControlIpcAuthHandler authHandler_;
    std::atomic<bool> stopping_{false};
    int listenFd_ = -1;
    dev_t socketDevice_ = 0;
    ino_t socketInode_ = 0;
    uid_t ownerUid_ = 0;
    std::thread worker_;
};

} // namespace chzdr
