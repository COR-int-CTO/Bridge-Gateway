#include "cor_link_account_store.hpp"
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
namespace chzdr {
namespace {
constexpr const char* kFileName = "account.conf";
constexpr std::size_t kMaxField = 1024;
std::atomic<unsigned long long> g_tempSequence{0};
void setError(std::string* error, const std::string& value) { if (error) *error = value; }
bool validField(const std::string& value) {
    return !value.empty() && value.size() <= kMaxField &&
           value.find('\0') == std::string::npos &&
           value.find('\n') == std::string::npos && value.find('\r') == std::string::npos;
}
bool openDirectory(const std::string& path, int& fd, std::string* error) {
    if (path.empty()) { setError(error, "Не задан каталог COR-Link"); return false; }
    if (mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) {
        setError(error, std::string("Не удалось создать каталог COR-Link: ") + std::strerror(errno)); return false;
    }
    fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) { setError(error, std::string("Не удалось открыть каталог COR-Link: ") + std::strerror(errno)); return false; }
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid()) {
        close(fd); setError(error, "Каталог COR-Link имеет небезопасный тип или владельца"); return false;
    }
    if (fchmod(fd, 0700) != 0) {
        const std::string message = std::string("Не удалось защитить каталог COR-Link: ") + std::strerror(errno);
        close(fd); setError(error, message); return false;
    }
    return true;
}
std::string encodeHex(const std::string& value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string encoded; encoded.reserve(value.size() * 2);
    for (unsigned char ch : value) { encoded.push_back(digits[ch >> 4]); encoded.push_back(digits[ch & 15]); }
    return encoded;
}
int hexValue(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}
bool decodeHex(const std::string& encoded, std::string& value) {
    if ((encoded.size() & 1U) != 0 || encoded.size() > kMaxField * 2) return false;
    value.clear(); value.reserve(encoded.size() / 2);
    for (std::size_t i = 0; i < encoded.size(); i += 2) {
        const int hi = hexValue(encoded[i]), lo = hexValue(encoded[i + 1]);
        if (hi < 0 || lo < 0) return false;
        value.push_back(static_cast<char>((hi << 4) | lo));
    }
    return validField(value);
}
bool writeAll(int fd, const std::string& data) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t n = write(fd, data.data() + offset, data.size() - offset);
        if (n < 0) { if (errno == EINTR) continue; return false; }
        if (n == 0) { errno = EIO; return false; }
        offset += static_cast<std::size_t>(n);
    }
    return true;
}
} // namespace
CorLinkAccountStore::CorLinkAccountStore(std::string directory) : directory_(std::move(directory)) {}
bool CorLinkAccountStore::save(const CorLinkAccount& account, std::string* error) const {
    if (!validField(account.email) || !validField(account.nodeName)) {
        setError(error, "Email или имя узла пустое либо имеет недопустимый формат"); return false;
    }
    int dirfd = -1;
    if (!openDirectory(directory_, dirfd, error)) return false;
    const std::string temp = ".account.conf.tmp." + std::to_string(getpid()) + "." +
                             std::to_string(g_tempSequence.fetch_add(1));
    const int fd = openat(dirfd, temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        const std::string message = std::string("Не удалось создать конфигурацию COR-Link: ") + std::strerror(errno);
        close(dirfd); setError(error, message); return false;
    }
    const std::string data = "email=" + encodeHex(account.email) + "\nnode_name=" + encodeHex(account.nodeName) + "\n";
    bool ok = fchmod(fd, 0600) == 0 && writeAll(fd, data) && fsync(fd) == 0;
    int savedErrno = errno;
    if (close(fd) != 0 && ok) { ok = false; savedErrno = errno; }
    if (ok && renameat(dirfd, temp.c_str(), dirfd, kFileName) != 0) { ok = false; savedErrno = errno; }
    if (ok && fsync(dirfd) != 0) { ok = false; savedErrno = errno; }
    if (!ok) unlinkat(dirfd, temp.c_str(), 0);
    close(dirfd);
    if (!ok) { errno = savedErrno; setError(error, std::string("Не удалось сохранить конфигурацию COR-Link: ") + std::strerror(errno)); return false; }
    setError(error, {}); return true;
}
bool CorLinkAccountStore::load(CorLinkAccount& account, std::string* error) const {
    account = {};
    int dirfd = -1;
    if (!openDirectory(directory_, dirfd, error)) return false;
    const int fd = openat(dirfd, kFileName, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        const std::string message = std::string("Не удалось открыть конфигурацию COR-Link: ") + std::strerror(errno);
        close(dirfd); setError(error, message); return false;
    }
    struct stat st{};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 0077) != 0 || st.st_size <= 0 ||
        static_cast<std::size_t>(st.st_size) > 2 * (kMaxField * 2 + 32)) {
        close(fd); close(dirfd); setError(error, "Конфигурация COR-Link имеет небезопасные права или размер"); return false;
    }
    std::string data(static_cast<std::size_t>(st.st_size), '\0');
    std::size_t offset = 0;
    while (offset < data.size()) {
        const ssize_t n = read(fd, data.data() + offset, data.size() - offset);
        if (n < 0) {
            if (errno == EINTR) continue;
            const std::string message = std::string("Не удалось прочитать конфигурацию COR-Link: ") + std::strerror(errno);
            close(fd); close(dirfd); setError(error, message); return false;
        }
        if (n == 0) break;
        offset += static_cast<std::size_t>(n);
    }
    close(fd); close(dirfd);
    if (offset != data.size() || data.find('\0') != std::string::npos) {
        setError(error, "Конфигурация COR-Link повреждена"); return false;
    }
    const std::string emailPrefix = "email=", nodePrefix = "\nnode_name=";
    if (data.rfind(emailPrefix, 0) != 0) { setError(error, "В конфигурации отсутствует email"); return false; }
    const std::size_t split = data.find(nodePrefix);
    if (split == std::string::npos || data.back() != '\n') { setError(error, "Формат конфигурации COR-Link некорректен"); return false; }
    const std::string emailHex = data.substr(emailPrefix.size(), split - emailPrefix.size());
    const std::string nodeHex = data.substr(split + nodePrefix.size(), data.size() - (split + nodePrefix.size()) - 1);
    if (!decodeHex(emailHex, account.email) || !decodeHex(nodeHex, account.nodeName)) {
        account = {}; setError(error, "Поля конфигурации COR-Link повреждены"); return false;
    }
    setError(error, {}); return true;
}
} // namespace chzdr
