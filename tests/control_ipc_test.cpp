#include "control_ipc.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace
{
void require(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "ОШИБКА: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
}

int main()
{
    char pattern[] = "/tmp/chzdr-ipc-test-XXXXXX";
    char* root = mkdtemp(pattern);
    require(root != nullptr, "временный каталог должен создаваться");

    const std::string socketPath = std::string(root) + "/control.sock";
    chzdr::ControlIpcServer server(socketPath, [] { return "готов"; });
    std::string error;
    require(server.start(&error), "IPC-сервер должен запускаться");

    struct stat socketInfo{};
    require(lstat(socketPath.c_str(), &socketInfo) == 0, "Unix-сокет должен создаваться");
    require(S_ISSOCK(socketInfo.st_mode), "IPC-путь должен быть Unix-сокетом");
    require(socketInfo.st_uid == geteuid(), "владельцем сокета должен быть UID демона");
    require((socketInfo.st_mode & 0777) == 0600, "права сокета должны быть 0600");

    chzdr::ControlIpcServer duplicate(socketPath, [] { return "не должен запуститься"; });
    require(!duplicate.start(&error), "второй демон не должен перехватывать активный сокет");

    const auto result = chzdr::queryControlStatus(socketPath);
    require(result.success, "IPC-клиент должен получать ответ");
    require(result.status == "готов", "IPC должен передавать состояние демона");

    server.stop();
    require(lstat(socketPath.c_str(), &socketInfo) != 0,
            "при остановке сервер должен удалить принадлежащий ему сокет");
    require(rmdir(root) == 0, "временный каталог должен удаляться");

    std::cout << "Тесты локального IPC пройдены.\n";
    return EXIT_SUCCESS;
}
