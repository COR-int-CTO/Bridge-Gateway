#include "cor_link_token_store.hpp"
#include <cstdlib>
#include <dirent.h>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
void require(bool ok, const char* message)
{
    if (!ok) { std::cerr << "ОШИБКА: " << message << '\n'; std::exit(EXIT_FAILURE); }
}
void cleanup(const std::string& path)
{
    DIR* dir = opendir(path.c_str());
    if (!dir) return;
    while (dirent* entry = readdir(dir)) {
        const std::string name(entry->d_name);
        if (name != "." && name != "..") unlink((path + "/" + name).c_str());
    }
    closedir(dir);
    rmdir(path.c_str());
}
}
int main()
{
    char pattern[] = "/tmp/chzdr-token-test-XXXXXX";
    char* created = mkdtemp(pattern);
    require(created != nullptr, "временный каталог должен создаваться");
    const std::string root(created), directory = root + "/secrets";
    chzdr::CorLinkTokenStore store(directory);
    std::string error, token;
    require(!store.load(token, &error), "отсутствующий токен не должен загружаться");
    require(store.save("device-token-001", &error), "токен должен сохраняться");
    struct stat ds{}, fs{};
    require(stat(directory.c_str(), &ds) == 0, "каталог должен существовать");
    require((ds.st_mode & 0777) == 0700, "права каталога должны быть 0700");
    require(stat((directory + "/device-token").c_str(), &fs) == 0, "файл токена должен существовать");
    require((fs.st_mode & 0777) == 0600, "права файла должны быть 0600");
    require(store.load(token, &error) && token == "device-token-001", "токен должен читаться");
    require(store.save("replacement-token", &error), "токен должен обновляться атомарно");
    require(store.load(token, &error) && token == "replacement-token", "должен читаться новый токен");
    require(!store.save("", &error), "пустой токен должен отклоняться");
    require(store.load(token, &error) && token == "replacement-token",
            "ошибка записи не должна повреждать прежний токен");
    require(store.remove(&error), "токен должен удаляться");
    require(!store.load(token, &error), "удалённый токен не должен читаться");
    require(store.remove(&error), "повторное удаление должно быть безопасным");
    cleanup(directory);
    rmdir(root.c_str());
    std::cout << "Тесты защищённого хранения COR-Link token пройдены.\n";
    return EXIT_SUCCESS;
}
