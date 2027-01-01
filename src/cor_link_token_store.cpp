#include "cor_link_token_store.hpp"
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <utility>

namespace chzdr
{
namespace
{
constexpr const char* kTokenFile = "device-token";
constexpr std::size_t kMaxTokenSize = 8192;
std::atomic<unsigned long> g_tempSequence{0};

void setError(std::string* error, const std::string& message)
{
    if (error) *error = message;
}

std::string systemError(const char* operation)
{
    return std::string(operation) + ": " + std::strerror(errno);
}

bool openSecureDirectory(const std::string& path, int& fd, std::string* error)
{
    if (path.empty()) {
        setError(error, "Не задан каталог хранения токена");
        return false;
    }
    if (mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) {
        setError(error, systemError("Не удалось создать каталог токена"));
        return false;
    }
    fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        setError(error, systemError("Не удалось открыть каталог токена"));
        return false;
    }
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid()) {
        close(fd);
        setError(error, "Каталог токена имеет небезопасный тип или владельца");
        return false;
    }
    if (fchmod(fd, 0700) != 0) {
        const auto message = systemError("Не удалось установить права 0700 для каталога токена");
        close(fd);
        setError(error, message);
        return false;
    }
    return true;
}

bool writeAll(int fd, const std::string& data)
{
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t n = write(fd, data.data() + offset, data.size() - offset);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) { errno = EIO; return false; }
        offset += static_cast<std::size_t>(n);
    }
    return true;
}
} // namespace

CorLinkTokenStore::CorLinkTokenStore(std::string directory)
    : directory_(std::move(directory))
{
}

bool CorLinkTokenStore::save(const std::string& token, std::string* error) const
{
    if (token.empty() || token.size() > kMaxTokenSize || token.find('\0') != std::string::npos) {
        setError(error, "Device token пустой или имеет недопустимый размер");
        return false;
    }
    int dirfd = -1;
    if (!openSecureDirectory(directory_, dirfd, error)) return false;

    const std::string temp = ".device-token.tmp." + std::to_string(getpid()) + "." +
                             std::to_string(g_tempSequence.fetch_add(1));
    const int fd = openat(dirfd, temp.c_str(),
                          O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        const auto message = systemError("Не удалось создать временный файл токена");
        close(dirfd);
        setError(error, message);
        return false;
    }

    bool ok = fchmod(fd, 0600) == 0 && writeAll(fd, token) && fsync(fd) == 0;
    int savedErrno = errno;
    if (close(fd) != 0 && ok) { ok = false; savedErrno = errno; }
    if (ok && renameat(dirfd, temp.c_str(), dirfd, kTokenFile) != 0) {
        ok = false; savedErrno = errno;
    }
    if (ok && fsync(dirfd) != 0) { ok = false; savedErrno = errno; }
    if (!ok) unlinkat(dirfd, temp.c_str(), 0);
    close(dirfd);
    if (!ok) {
        errno = savedErrno;
        setError(error, systemError("Не удалось атомарно сохранить device token"));
        return false;
    }
    setError(error, {});
    return true;
}

bool CorLinkTokenStore::load(std::string& token, std::string* error) const
{
    token.clear();
    int dirfd = -1;
    if (!openSecureDirectory(directory_, dirfd, error)) return false;
    const int fd = openat(dirfd, kTokenFile, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        const auto message = systemError("Не удалось открыть device token");
        close(dirfd);
        setError(error, message);
        return false;
    }
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 0077) != 0 || st.st_size <= 0 ||
        static_cast<std::uintmax_t>(st.st_size) > kMaxTokenSize) {
        close(fd); close(dirfd);
        setError(error, "Файл device token имеет небезопасные права или недопустимый размер");
        return false;
    }
    std::string value(static_cast<std::size_t>(st.st_size), '\0');
    std::size_t offset = 0;
    while (offset < value.size()) {
        const ssize_t n = read(fd, value.data() + offset, value.size() - offset);
        if (n < 0) {
            if (errno == EINTR) continue;
            const auto message = systemError("Не удалось прочитать device token");
            close(fd); close(dirfd); setError(error, message);
            return false;
        }
        if (n == 0) break;
        offset += static_cast<std::size_t>(n);
    }
    close(fd); close(dirfd);
    if (offset != value.size() || value.find('\0') != std::string::npos) {
        setError(error, "Файл device token повреждён");
        return false;
    }
    token = std::move(value);
    setError(error, {});
    return true;
}

bool CorLinkTokenStore::remove(std::string* error) const
{
    int dirfd = -1;
    if (!openSecureDirectory(directory_, dirfd, error)) return false;
    if (unlinkat(dirfd, kTokenFile, 0) != 0 && errno != ENOENT) {
        const auto message = systemError("Не удалось удалить device token");
        close(dirfd); setError(error, message);
        return false;
    }
    const bool ok = fsync(dirfd) == 0;
    const int savedErrno = errno;
    close(dirfd);
    if (!ok) {
        errno = savedErrno;
        setError(error, systemError("Не удалось зафиксировать удаление device token"));
        return false;
    }
    setError(error, {});
    return true;
}
} // namespace chzdr
