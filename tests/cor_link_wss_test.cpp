#include "cor_link_wss.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace
{
void check(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}
} // namespace

int main()
{
    chzdr::WssConfig config;
    config.host = "dev.monitoring.cor-int.com";
    config.path = "/dev-modbus/devices?session_id=device-id";
    std::string error;

    check(chzdr::WssClient::validateConfig(config, &error),
          "валидная конфигурация WSS должна приниматься");
    check(error.empty(), "ошибка должна очищаться для валидной конфигурации");
    chzdr::WssClient client(config);
    check(!client.tlsVerified(), "TLS не должен считаться проверенным до успешного handshake");

    config.host.clear();
    check(!chzdr::WssClient::validateConfig(config, &error),
          "пустой host должен отклоняться");

    config.host = "example.com/path";
    check(!chzdr::WssClient::validateConfig(config, &error),
          "host с путём должен отклоняться");

    config.host = "example.com";
    config.path = "devices";
    check(!chzdr::WssClient::validateConfig(config, &error),
          "путь без начального '/' должен отклоняться");

    config.path = "/devices";
    config.port = 0;
    check(!chzdr::WssClient::validateConfig(config, &error),
          "нулевой порт должен отклоняться");

    std::cout << "WSS transport configuration tests passed\n";
    return 0;
}
