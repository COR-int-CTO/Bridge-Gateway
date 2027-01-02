#include "control_ipc.hpp"

#include <atomic>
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
    std::atomic<bool> authReceived{false};
    std::atomic<bool> emptyPasswordReceived{false};
    chzdr::ControlIpcServer server(
        socketPath,
        [] { return "готов"; },
        [&](chzdr::ControlIpcAuthRequest& request, std::string& message) {
            authReceived.store(request.email == "user@example.com" &&
                               request.nodeName == "TM-CP2B test node" &&
                               request.password == "secret-pass");
            emptyPasswordReceived.store(request.password.empty());
            message = "данные приняты";
            return true;
        },
        [] {
            return chzdr::ControlIpcAccountSnapshot{
                "Подключено к COR-Link", "user@example.com", "TM-CP2B test node", true};
        });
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

    chzdr::ControlIpcAccountSnapshot account;
    const auto accountResult = chzdr::queryControlAccount(account, socketPath);
    require(accountResult.success, "IPC должен передавать снимок учётной записи");
    require(account.status == "Подключено к COR-Link", "IPC должен передавать статус COR-Link");
    require(account.email == "user@example.com", "IPC должен передавать email");
    require(account.nodeName == "TM-CP2B test node", "IPC должен передавать имя узла");
    require(account.configured, "IPC должен передавать признак настроенной учётной записи");

    chzdr::ControlIpcAuthRequest initialAuth{
        "user@example.com", "secret-pass", "TM-CP2B test node"};
    const auto authResult = chzdr::submitControlAuth(initialAuth, socketPath);
    require(authResult.success, "IPC должен принимать первичную авторизацию");
    require(authReceived.load(), "IPC должен передавать email, пароль и node_name без искажений");
    require(initialAuth.password.empty(), "клиентский буфер пароля должен очищаться после отправки");

    chzdr::ControlIpcAuthRequest tokenAuth{
        "user@example.com", "", "TM-CP2B test node"};
    const auto tokenResult = chzdr::submitControlAuth(tokenAuth, socketPath);
    require(tokenResult.success, "IPC должен принимать повторную авторизацию с пустым паролем");
    require(emptyPasswordReceived.load(), "пустой пароль должен передаваться без подмены");

    chzdr::ControlIpcAuthRequest malformedAuth{
        "user@example.com\nforged", "temporary-secret", "TM-CP2B test node"};
    const auto malformedResult = chzdr::submitControlAuth(malformedAuth, socketPath);
    require(!malformedResult.success, "IPC должен отклонять поля с переводами строк");
    require(malformedAuth.password.empty(), "пароль должен очищаться и при отклонённом запросе");

    chzdr::ControlIpcAuthRequest oversizedAuth{
        "user@example.com", std::string(1025, 'x'), "TM-CP2B test node"};
    const auto oversizedResult = chzdr::submitControlAuth(oversizedAuth, socketPath);
    require(!oversizedResult.success, "IPC должен отклонять поля больше 1024 байт");
    require(oversizedAuth.password.empty(), "слишком длинный пароль должен очищаться");

    server.stop();
    require(lstat(socketPath.c_str(), &socketInfo) != 0,
            "при остановке сервер должен удалить принадлежащий ему сокет");
    require(rmdir(root) == 0, "временный каталог должен удаляться");

    std::cout << "Тесты локального IPC пройдены.\n";
    return EXIT_SUCCESS;
}
