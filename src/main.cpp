#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>

namespace
{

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
    installSignalHandlers();

    std::cout << "[COR-BRIDGE] Gateway starting" << std::endl;
    std::cout << "[COR-BRIDGE] Version: 0.1.0" << std::endl;
    std::cout << "[COR-BRIDGE] Waiting for termination signal" << std::endl;

    auto lastDiagnostic = std::chrono::steady_clock::now();

    while (g_running != 0)
    {
        std::this_thread::sleep_for(std::chrono::seconds(1));

        const auto now = std::chrono::steady_clock::now();

        if (now - lastDiagnostic >= std::chrono::seconds(10))
        {
            std::cout << "[COR-BRIDGE] Gateway is running" << std::endl;
            lastDiagnostic = now;
        }
    }

    std::cout << "[COR-BRIDGE] Shutdown requested" << std::endl;
    std::cout << "[COR-BRIDGE] Gateway stopped" << std::endl;

    return 0;
}
