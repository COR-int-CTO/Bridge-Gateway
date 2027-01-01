#define _GNU_SOURCE
#include "control_ipc.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/time.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <utility>

namespace chzdr
{
namespace
{
constexpr std::size_t kMaxRequest = 64;
constexpr std::size_t kMaxStatus = 1024;

void setError(std::string* error, const std::string& value)
{
    if (error != nullptr) *error = value;
}

bool validSocketPath(const std::string& path)
{
    sockaddr_un address{};
    return !path.empty() && path.size() < sizeof(address.sun_path);
}

bool writeAll(int fd, const char* data, std::size_t size)
{
    std::size_t offset = 0;
    while (offset < size)
    {
        const ssize_t n = send(fd, data + offset, size - offset, MSG_NOSIGNAL);
        if (n < 0)
        {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        offset += static_cast<std::size_t>(n);
    }
    return true;
}

bool readLine(int fd, std::string& line, std::size_t limit)
{
    line.clear();
    while (line.size() < limit)
    {
        char ch = 0;
        const ssize_t n = recv(fd, &ch, 1, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        if (ch == '\n') return true;
        if (ch == '\r' || ch == '\0') return false;
        line.push_back(ch);
    }
    return false;
}
} // namespace

ControlIpcResult queryControlStatus(const std::string& socketPath)
{
    ControlIpcResult result;
    if (!validSocketPath(socketPath))
    {
        result.error = "Некорректный путь IPC-сокета";
        return result;
    }

    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
    {
        result.error = std::string("Не удалось создать IPC-клиент: ") + std::strerror(errno);
        return result;
    }

    timeval timeout{};
    timeout.tv_sec = 2;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, socketPath.c_str(), socketPath.size() + 1);

    if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
    {
        result.error = std::string("Демон CHZDR-BRIDGE недоступен: ") + std::strerror(errno);
        close(fd);
        return result;
    }

    constexpr char request[] = "STATUS\n";
    std::string response;
    const bool ok = writeAll(fd, request, sizeof(request) - 1) &&
                    readLine(fd, response, kMaxStatus + 3);
    close(fd);

    if (!ok || response.rfind("OK ", 0) != 0)
    {
        result.error = "Демон вернул некорректный ответ IPC";
        return result;
    }

    result.success = true;
    result.status = response.substr(3);
    return result;
}

ControlIpcServer::ControlIpcServer(
    std::string socketPath, std::function<std::string()> statusProvider)
    : socketPath_(std::move(socketPath)),
      statusProvider_(std::move(statusProvider)),
      ownerUid_(geteuid())
{
}

ControlIpcServer::~ControlIpcServer()
{
    stop();
}

bool ControlIpcServer::start(std::string* error)
{
    if (listenFd_ >= 0)
    {
        setError(error, "IPC-сервер уже запущен");
        return false;
    }
    if (!validSocketPath(socketPath_))
    {
        setError(error, "Некорректный путь IPC-сокета");
        return false;
    }

    struct stat existing{};
    if (lstat(socketPath_.c_str(), &existing) == 0)
    {
        if (!S_ISSOCK(existing.st_mode) || existing.st_uid != ownerUid_)
        {
            setError(error, "IPC-путь уже занят объектом с другим типом или владельцем");
            return false;
        }

        const int probe = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (probe >= 0)
        {
            sockaddr_un probeAddress{};
            probeAddress.sun_family = AF_UNIX;
            std::memcpy(probeAddress.sun_path, socketPath_.c_str(), socketPath_.size() + 1);
            const int connected = connect(
                probe, reinterpret_cast<sockaddr*>(&probeAddress), sizeof(probeAddress));
            const int connectError = errno;
            close(probe);
            if (connected == 0)
            {
                setError(error, "IPC-сервер уже запущен");
                return false;
            }
            if (connectError != ECONNREFUSED && connectError != ENOENT)
            {
                setError(error, std::string("Не удалось проверить существующий IPC-сокет: ") +
                                std::strerror(connectError));
                return false;
            }
        }
        else
        {
            setError(error, std::string("Не удалось проверить существующий IPC-сокет: ") +
                            std::strerror(errno));
            return false;
        }

        if (unlink(socketPath_.c_str()) != 0)
        {
            setError(error, std::string("Не удалось удалить старый IPC-сокет: ") +
                            std::strerror(errno));
            return false;
        }
    }
    else if (errno != ENOENT)
    {
        setError(error, std::string("Не удалось проверить IPC-путь: ") + std::strerror(errno));
        return false;
    }

    listenFd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listenFd_ < 0)
    {
        setError(error, std::string("Не удалось создать IPC-сокет: ") + std::strerror(errno));
        return false;
    }

    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, socketPath_.c_str(), socketPath_.size() + 1);

    if (bind(listenFd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
        chmod(socketPath_.c_str(), 0600) != 0 || listen(listenFd_, 4) != 0)
    {
        const std::string message = std::string("Не удалось подготовить IPC-сокет: ") +
                                    std::strerror(errno);
        close(listenFd_);
        listenFd_ = -1;
        (void)unlink(socketPath_.c_str());
        setError(error, message);
        return false;
    }

    struct stat bound{};
    if (lstat(socketPath_.c_str(), &bound) != 0 || !S_ISSOCK(bound.st_mode) ||
        bound.st_uid != ownerUid_ || (bound.st_mode & 0777) != 0600)
    {
        close(listenFd_);
        listenFd_ = -1;
        (void)unlink(socketPath_.c_str());
        setError(error, "Не удалось подтвердить владельца и права IPC-сокета");
        return false;
    }

    socketDevice_ = bound.st_dev;
    socketInode_ = bound.st_ino;
    stopping_.store(false);
    worker_ = std::thread(&ControlIpcServer::serve, this);
    setError(error, {});
    return true;
}

void ControlIpcServer::stop()
{
    stopping_.store(true);
    if (listenFd_ >= 0)
    {
        (void)shutdown(listenFd_, SHUT_RDWR);
    }
    if (worker_.joinable()) worker_.join();
    if (listenFd_ >= 0)
    {
        close(listenFd_);
        listenFd_ = -1;
    }
    removeOwnedSocket();
}

void ControlIpcServer::removeOwnedSocket()
{
    struct stat current{};
    if (socketInode_ != 0 && lstat(socketPath_.c_str(), &current) == 0 &&
        S_ISSOCK(current.st_mode) && current.st_uid == ownerUid_ &&
        current.st_dev == socketDevice_ && current.st_ino == socketInode_)
    {
        (void)unlink(socketPath_.c_str());
    }
    socketInode_ = 0;
    socketDevice_ = 0;
}

void ControlIpcServer::serve()
{
    while (!stopping_.load())
    {
        pollfd descriptor{};
        descriptor.fd = listenFd_;
        descriptor.events = POLLIN;
        const int ready = poll(&descriptor, 1, 250);
        if (ready < 0)
        {
            if (errno == EINTR) continue;
            break;
        }
        if (ready == 0 || !(descriptor.revents & POLLIN)) continue;

        const int client = accept(listenFd_, nullptr, nullptr);
        if (client < 0)
        {
            if (errno == EINTR || errno == EAGAIN) continue;
            if (stopping_.load()) break;
            continue;
        }

        ucred credentials{};
        socklen_t credentialsSize = sizeof(credentials);
        const bool trusted =
            getsockopt(client, SOL_SOCKET, SO_PEERCRED, &credentials, &credentialsSize) == 0 &&
            credentials.uid == ownerUid_;

        timeval timeout{};
        timeout.tv_sec = 1;
        (void)setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        (void)setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

        std::string request;
        if (trusted && readLine(client, request, kMaxRequest) && request == "STATUS")
        {
            std::string status = statusProvider_ ? statusProvider_() : "работает";
            if (status.size() > kMaxStatus) status.resize(kMaxStatus);
            for (char& ch : status)
            {
                if (ch == '\n' || ch == '\r' || ch == '\0') ch = ' ';
            }
            const std::string response = "OK " + status + "\n";
            (void)writeAll(client, response.data(), response.size());
        }
        else
        {
            constexpr char denied[] = "ERR access-denied\n";
            (void)writeAll(client, denied, sizeof(denied) - 1);
        }
        close(client);
    }
}

} // namespace chzdr
