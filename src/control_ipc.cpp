#include "control_ipc.hpp"

#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <utility>

namespace chzdr
{
namespace
{
constexpr std::size_t kMaxField = 1024;
constexpr std::size_t kMaxRequest = 5 + 3 + kMaxField * 2 * 3 + 1;
constexpr std::size_t kMaxStatus = 1024;

void setError(std::string* error, const std::string& value)
{
    if (error != nullptr) *error = value;
}

void secureWipe(std::string& value)
{
    volatile char* data = value.empty() ? nullptr : &value[0];
    for (std::size_t i = 0; i < value.size(); ++i) data[i] = 0;
    value.clear();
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

std::string encodeHex(const std::string& value)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(value.size() * 2);
    for (unsigned char ch : value)
    {
        encoded.push_back(digits[ch >> 4]);
        encoded.push_back(digits[ch & 0x0f]);
    }
    return encoded;
}

int hexValue(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

bool decodeHex(const std::string& encoded, std::string& value, bool allowEmpty)
{
    if ((encoded.size() & 1U) != 0 || encoded.size() > kMaxField * 2) return false;
    if (encoded.empty() && !allowEmpty) return false;
    value.clear();
    value.reserve(encoded.size() / 2);
    for (std::size_t i = 0; i < encoded.size(); i += 2)
    {
        const int hi = hexValue(encoded[i]);
        const int lo = hexValue(encoded[i + 1]);
        if (hi < 0 || lo < 0) return false;
        value.push_back(static_cast<char>((hi << 4) | lo));
    }
    return value.find('\0') == std::string::npos &&
           value.find('\n') == std::string::npos &&
           value.find('\r') == std::string::npos;
}

bool parseAuthRequest(const std::string& line, ControlIpcAuthRequest& request)
{
    if (line.rfind("AUTH|", 0) != 0) return false;
    const std::size_t first = line.find('|', 5);
    if (first == std::string::npos) return false;
    const std::size_t second = line.find('|', first + 1);
    if (second == std::string::npos || line.find('|', second + 1) != std::string::npos) return false;

    const std::string emailHex = line.substr(5, first - 5);
    std::string passwordHex = line.substr(first + 1, second - first - 1);
    const std::string nodeHex = line.substr(second + 1);
    const bool valid = decodeHex(emailHex, request.email, false) &&
                       decodeHex(passwordHex, request.password, true) &&
                       decodeHex(nodeHex, request.nodeName, false);
    secureWipe(passwordHex);
    if (!valid) secureWipe(request.password);
    return valid;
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

ControlIpcResult queryControlAccount(ControlIpcAccountSnapshot& snapshot, const std::string& socketPath)
{
    ControlIpcResult result;
    if (!validSocketPath(socketPath)) { result.error = "Некорректный путь IPC-сокета"; return result; }
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) { result.error = std::string("Не удалось создать IPC-клиент: ") + std::strerror(errno); return result; }
    timeval timeout{}; timeout.tv_sec = 2;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    sockaddr_un address{}; address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, socketPath.c_str(), socketPath.size() + 1);
    if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        result.error = std::string("Демон CHZDR-BRIDGE недоступен: ") + std::strerror(errno); close(fd); return result;
    }
    constexpr char request[] = "ACCOUNT\n";
    std::string response;
    const bool ok = writeAll(fd, request, sizeof(request) - 1) && readLine(fd, response, kMaxStatus * 2 + kMaxField * 4 + 64);
    close(fd);
    if (!ok || response.rfind("OK ACCOUNT|", 0) != 0) { result.error = "Демон вернул некорректный ответ IPC"; return result; }
    std::array<std::string, 4> fields{};
    std::size_t begin = 11;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const std::size_t end = response.find('|', begin);
        if (i + 1 < fields.size() && end == std::string::npos) { result.error = "Повреждён ответ IPC"; return result; }
        fields[i] = response.substr(begin, end == std::string::npos ? end : end - begin);
        begin = end == std::string::npos ? response.size() : end + 1;
    }
    if (!decodeHex(fields[0], snapshot.status, false) ||
        !decodeHex(fields[1], snapshot.email, true) ||
        !decodeHex(fields[2], snapshot.nodeName, true) ||
        (fields[3] != "0" && fields[3] != "1")) {
        result.error = "Повреждены данные учётной записи в IPC"; return result;
    }
    snapshot.configured = fields[3] == "1";
    result.success = true;
    result.status = snapshot.status;
    return result;
}

ControlIpcResult submitControlAuth(ControlIpcAuthRequest& request, const std::string& socketPath)
{
    ControlIpcResult result;
    if (!validSocketPath(socketPath) || request.email.empty() || request.nodeName.empty() ||
        request.email.size() > kMaxField || request.password.size() > kMaxField ||
        request.nodeName.size() > kMaxField)
    {
        result.error = "Поля учётной записи пусты или превышают допустимый размер";
        secureWipe(request.password);
        return result;
    }

    std::string passwordHex = encodeHex(request.password);
    std::string wire;
    wire.reserve(8 + request.email.size() * 2 + passwordHex.size() +
                 request.nodeName.size() * 2);
    wire += "AUTH|";
    wire += encodeHex(request.email);
    wire += '|';
    wire += passwordHex;
    wire += '|';
    wire += encodeHex(request.nodeName);
    wire += '\n';
    secureWipe(passwordHex);
    secureWipe(request.password);

    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
    {
        secureWipe(wire);
        result.error = std::string("Не удалось создать IPC-клиент: ") + std::strerror(errno);
        return result;
    }

    timeval timeout{};
    timeout.tv_sec = 3;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, socketPath.c_str(), socketPath.size() + 1);
    if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
    {
        result.error = std::string("Демон CHZDR-BRIDGE недоступен: ") + std::strerror(errno);
        close(fd);
        secureWipe(wire);
        return result;
    }

    std::string response;
    const bool ok = writeAll(fd, wire.data(), wire.size()) &&
                    readLine(fd, response, kMaxStatus + 16);
    close(fd);
    secureWipe(wire);

    if (!ok)
    {
        result.error = "Нет ответа от демона на запрос авторизации";
        return result;
    }
    if (response.rfind("OK ", 0) == 0)
    {
        result.success = true;
        result.status = response.substr(3);
    }
    else
    {
        result.error = response.rfind("ERR ", 0) == 0
            ? response.substr(4) : "Демон вернул некорректный ответ IPC";
    }
    return result;
}

ControlIpcServer::ControlIpcServer(
    std::string socketPath, std::function<std::string()> statusProvider,
    ControlIpcAuthHandler authHandler,
    std::function<ControlIpcAccountSnapshot()> accountProvider)
    : socketPath_(std::move(socketPath)),
      statusProvider_(std::move(statusProvider)),
      accountProvider_(std::move(accountProvider)),
      authHandler_(std::move(authHandler)),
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
    if (listenFd_ >= 0) (void)shutdown(listenFd_, SHUT_RDWR);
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
        timeout.tv_sec = 2;
        (void)setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        (void)setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

        std::string request;
        std::string response = "ERR access-denied\n";
        if (trusted && readLine(client, request, kMaxRequest))
        {
            if (request == "ACCOUNT" && accountProvider_)
            {
                const ControlIpcAccountSnapshot snapshot = accountProvider_();
                response = "OK ACCOUNT|" + encodeHex(snapshot.status) + "|" +
                           encodeHex(snapshot.email) + "|" + encodeHex(snapshot.nodeName) + "|" +
                           (snapshot.configured ? "1\n" : "0\n");
            }
            else if (request == "STATUS")
            {
                std::string status = statusProvider_ ? statusProvider_() : "работает";
                if (status.size() > kMaxStatus) status.resize(kMaxStatus);
                for (char& ch : status)
                    if (ch == '\n' || ch == '\r' || ch == '\0') ch = ' ';
                response = "OK " + status + "\n";
            }
            else if (request.rfind("AUTH|", 0) == 0 && authHandler_)
            {
                ControlIpcAuthRequest auth;
                if (parseAuthRequest(request, auth))
                {
                    std::string message;
                    bool accepted = false;
                    try { accepted = authHandler_(auth, message); }
                    catch (...) { message = "Внутренняя ошибка обработки авторизации"; }
                    secureWipe(auth.password);
                    if (message.size() > kMaxStatus) message.resize(kMaxStatus);
                    for (char& ch : message)
                        if (ch == '\n' || ch == '\r' || ch == '\0') ch = ' ';
                    response = accepted ? "OK " + (message.empty() ? "запрос принят" : message) + "\n"
                                        : "ERR " + (message.empty() ? "запрос отклонён" : message) + "\n";
                }
                else response = "ERR invalid-auth-request\n";
            }
            else response = "ERR unsupported-command\n";
        }
        (void)writeAll(client, response.data(), response.size());
        secureWipe(request);
        close(client);
    }
}

} // namespace chzdr
