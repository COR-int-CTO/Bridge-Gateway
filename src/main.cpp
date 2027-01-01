#include "device_identity.hpp"
#include "control_ipc.hpp"

#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>

namespace
{

// Флаг завершения, безопасно устанавливаемый обработчиком сигнала.
volatile std::sig_atomic_t g_running = 1;

void signalHandler(int signal)
{
    if (signal == SIGINT || signal == SIGTERM)
    {
        g_running = 0;
    }
}

void installSignalHandlers()
{
    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);
}

} // namespace

int main()
{
    constexpr char kVersion[] = "0.2.1";

    installSignalHandlers();

    std::cout << "[CHZDR-BRIDGE] Запуск сетевого шлюза" << std::endl;
    std::cout << "[CHZDR-BRIDGE] Версия: " << kVersion << std::endl;

    const auto identity = chzdr::readDeviceIdentity();
    if (!identity.success)
    {
        std::cerr << "[CHZDR-BRIDGE] Ошибка аппаратной идентификации: "
                  << identity.error << std::endl;
        return 1;
    }

    std::cout << "[CHZDR-BRIDGE] Аппаратный device_id: "
              << identity.deviceId << std::endl;
    chzdr::ControlIpcServer controlIpc(
        "/tmp/chzdr-bridge.sock",
        [] { return std::string("демон работает"); });
    std::string ipcError;
    if (!controlIpc.start(&ipcError))
    {
        std::cerr << "[CHZDR-BRIDGE] Ошибка запуска локального IPC: "
                  << ipcError << std::endl;
        return 1;
    }

    std::cout << "[CHZDR-BRIDGE] Локальный IPC запущен (/tmp/chzdr-bridge.sock, права 0600)" << std::endl;
    std::cout << "[CHZDR-BRIDGE] Ожидание сигнала завершения" << std::endl;

    auto lastDiagnostic = std::chrono::steady_clock::now();

    while (g_running != 0)
    {
        std::this_thread::sleep_for(std::chrono::seconds(1));

        const auto now = std::chrono::steady_clock::now();

        if (now - lastDiagnostic >= std::chrono::seconds(10))
        {
            std::cout << "[CHZDR-BRIDGE] Шлюз работает" << std::endl;
            lastDiagnostic = now;
        }
    }

    std::cout << "[CHZDR-BRIDGE] Получен запрос на остановку" << std::endl;
    std::cout << "[CHZDR-BRIDGE] Работа шлюза завершена" << std::endl;

    return 0;
}
