#include "cor_link_account_store.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
namespace {
void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "ОШИБКА: " << message << '\n'; std::exit(EXIT_FAILURE); }
}
}
int main() {
    char pattern[] = "/tmp/chzdr-account-test-XXXXXX";
    char* root = mkdtemp(pattern); require(root != nullptr, "временный каталог должен создаваться");
    const std::string directory = std::string(root) + "/secure";
    chzdr::CorLinkAccountStore store(directory);
    const chzdr::CorLinkAccount original{"user@example.com", "TM-CP2B test node"};
    std::string error;
    require(store.save(original, &error), "учётная запись должна сохраняться");
    struct stat dirInfo{}, fileInfo{};
    require(stat(directory.c_str(), &dirInfo) == 0 && (dirInfo.st_mode & 0777) == 0700, "каталог должен иметь права 0700");
    const std::string file = directory + "/account.conf";
    require(stat(file.c_str(), &fileInfo) == 0 && (fileInfo.st_mode & 0777) == 0600, "конфигурация должна иметь права 0600");
    chzdr::CorLinkAccount loaded;
    require(store.load(loaded, &error), "учётная запись должна загружаться");
    require(loaded.email == original.email && loaded.nodeName == original.nodeName, "email и node_name должны сохраняться без изменений");
    require(unlink(file.c_str()) == 0, "файл конфигурации должен удаляться");
    require(rmdir(directory.c_str()) == 0, "защищённый каталог должен удаляться");
    require(rmdir(root) == 0, "временный каталог должен удаляться");
    std::cout << "Тесты хранилища учётной записи пройдены.\n";
    return EXIT_SUCCESS;
}
