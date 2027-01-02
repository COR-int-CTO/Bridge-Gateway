#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace chzdr
{

struct NetworkInterfaceStatus
{
    std::string name;
    std::string state;
    std::string ipv4;
    std::string ipv6;
    std::uint64_t rxBytes = 0;
    std::uint64_t txBytes = 0;
};

struct SystemSnapshot
{
    std::string hostname;
    std::string boardModel;
    std::string boardCompatible;
    std::string operatingSystem;
    std::string kernel;
    std::string architecture;
    std::string uptime;
    std::string loadAverage;
    std::string cpuCores;
    std::string memory;
    std::string rootStorage;
    std::string defaultGateway;
    std::vector<std::string> dnsServers;
    std::vector<NetworkInterfaceStatus> interfaces;
};

// Собирает только диагностические сведения. Функция не меняет состояние системы.
SystemSnapshot collectSystemSnapshot();

} // namespace chzdr
