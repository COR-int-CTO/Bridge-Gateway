#include "system_info.hpp"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <string>
#include <utility>

namespace chzdr
{
namespace
{

std::string trim(std::string value)
{
    const auto first = value.find_first_not_of(" \t\r\n\"'");
    if (first == std::string::npos)
    {
        return {};
    }
    const auto last = value.find_last_not_of(" \t\r\n\"'");
    return value.substr(first, last - first + 1);
}

std::string readTextFile(const std::string& path)
{
    std::ifstream input(path);
    if (!input)
    {
        return {};
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    return trim(contents.str());
}

std::string readOsName()
{
    std::ifstream input("/etc/os-release");
    std::string line;
    while (std::getline(input, line))
    {
        constexpr const char* key = "PRETTY_NAME=";
        if (line.rfind(key, 0) == 0)
        {
            return trim(line.substr(11));
        }
    }
    return "Не определена";
}

std::string formatBytes(unsigned long long bytes)
{
    constexpr unsigned long long kMiB = 1024ULL * 1024ULL;
    constexpr unsigned long long kGiB = 1024ULL * kMiB;
    std::ostringstream output;
    output << std::fixed << std::setprecision(1);
    if (bytes >= kGiB)
    {
        output << static_cast<double>(bytes) / static_cast<double>(kGiB) << " ГиБ";
    }
    else
    {
        output << static_cast<double>(bytes) / static_cast<double>(kMiB) << " МиБ";
    }
    return output.str();
}

std::string readMemory()
{
    std::ifstream input("/proc/meminfo");
    std::string key;
    unsigned long long value = 0;
    std::string unit;
    unsigned long long total = 0;
    unsigned long long available = 0;
    while (input >> key >> value >> unit)
    {
        if (key == "MemTotal:")
        {
            total = value * 1024ULL;
        }
        else if (key == "MemAvailable:")
        {
            available = value * 1024ULL;
        }
    }
    if (total == 0)
    {
        return "Недоступно";
    }
    return formatBytes(available) + " свободно / " + formatBytes(total) + " всего";
}

std::string readUptime()
{
    std::ifstream input("/proc/uptime");
    double seconds = 0.0;
    if (!(input >> seconds))
    {
        return "Недоступно";
    }
    const auto total = static_cast<unsigned long long>(seconds);
    const auto days = total / 86400ULL;
    const auto hours = (total % 86400ULL) / 3600ULL;
    const auto minutes = (total % 3600ULL) / 60ULL;
    std::ostringstream output;
    if (days > 0)
    {
        output << days << " дн. ";
    }
    output << hours << " ч. " << minutes << " мин.";
    return output.str();
}

std::string readLoadAverage()
{
    std::ifstream input("/proc/loadavg");
    std::string one;
    std::string five;
    std::string fifteen;
    if (!(input >> one >> five >> fifteen))
    {
        return "Недоступно";
    }
    return one + " / " + five + " / " + fifteen;
}

std::string readCpuCores()
{
    const long count = sysconf(_SC_NPROCESSORS_ONLN);
    return count > 0 ? std::to_string(count) : "Недоступно";
}

std::string readRootStorage()
{
    struct statvfs status
    {
    };
    if (statvfs("/", &status) != 0)
    {
        return "Недоступно";
    }
    const auto blockSize = static_cast<unsigned long long>(status.f_frsize);
    const auto total = static_cast<unsigned long long>(status.f_blocks) * blockSize;
    const auto available = static_cast<unsigned long long>(status.f_bavail) * blockSize;
    if (total == 0)
    {
        return "Недоступно";
    }
    return formatBytes(available) + " свободно / " + formatBytes(total) + " всего";
}

std::string readDefaultGateway()
{
    std::ifstream input("/proc/net/route");
    std::string line;
    std::getline(input, line);
    while (std::getline(input, line))
    {
        std::istringstream row(line);
        std::string iface;
        std::string destination;
        std::string gateway;
        unsigned int flags = 0;
        if (!(row >> iface >> destination >> gateway >> std::hex >> flags))
        {
            continue;
        }
        if (destination != "00000000" || (flags & 0x1U) == 0)
        {
            continue;
        }
        unsigned long address = 0;
        try
        {
            address = std::stoul(gateway, nullptr, 16);
        }
        catch (...)
        {
            continue;
        }
        in_addr ipv4{};
        ipv4.s_addr = static_cast<in_addr_t>(address);
        std::array<char, INET_ADDRSTRLEN> text{};
        if (inet_ntop(AF_INET, &ipv4, text.data(), text.size()))
        {
            return std::string(text.data()) + " (" + iface + ")";
        }
    }
    return "Не задан";
}

std::vector<std::string> readDnsServers()
{
    std::vector<std::string> result;
    std::ifstream input("/etc/resolv.conf");
    std::string line;
    while (std::getline(input, line))
    {
        std::istringstream row(line);
        std::string directive;
        std::string address;
        if (row >> directive >> address && directive == "nameserver")
        {
            if (std::find(result.begin(), result.end(), address) == result.end())
            {
                result.push_back(address);
            }
            if (result.size() == 3)
            {
                break;
            }
        }
    }
    return result;
}

void readTrafficCounters(NetworkInterfaceStatus& item)
{
    std::ifstream input("/proc/net/dev");
    std::string line;
    std::getline(input, line);
    std::getline(input, line);
    while (std::getline(input, line))
    {
        const auto colon = line.find(':');
        if (colon == std::string::npos)
        {
            continue;
        }
        if (trim(line.substr(0, colon)) != item.name)
        {
            continue;
        }
        std::istringstream values(line.substr(colon + 1));
        values >> item.rxBytes;
        std::array<unsigned long long, 7> skipped{};
        for (auto& value : skipped)
        {
            values >> value;
        }
        values >> item.txBytes;
        return;
    }
}

std::vector<NetworkInterfaceStatus> readInterfaces()
{
    std::vector<NetworkInterfaceStatus> result;
    ifaddrs* addresses = nullptr;
    if (getifaddrs(&addresses) != 0)
    {
        return result;
    }

    for (const ifaddrs* current = addresses; current != nullptr; current = current->ifa_next)
    {
        if (current->ifa_name == nullptr)
        {
            continue;
        }
        auto found = std::find_if(result.begin(), result.end(),
            [current](const NetworkInterfaceStatus& item) {
                return item.name == current->ifa_name;
            });
        if (found == result.end())
        {
            NetworkInterfaceStatus item;
            item.name = current->ifa_name;
            item.state = (current->ifa_flags & IFF_UP) != 0 ? "UP" : "DOWN";
            result.push_back(std::move(item));
            found = std::prev(result.end());
        }
        if (current->ifa_addr == nullptr)
        {
            continue;
        }

        std::array<char, INET6_ADDRSTRLEN> address{};
        if (current->ifa_addr->sa_family == AF_INET)
        {
            const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(current->ifa_addr);
            if (inet_ntop(AF_INET, &ipv4->sin_addr, address.data(), address.size()))
            {
                found->ipv4 = address.data();
            }
        }
        else if (current->ifa_addr->sa_family == AF_INET6)
        {
            const auto* ipv6 = reinterpret_cast<const sockaddr_in6*>(current->ifa_addr);
            if (inet_ntop(AF_INET6, &ipv6->sin6_addr, address.data(), address.size()))
            {
                found->ipv6 = address.data();
            }
        }
    }
    freeifaddrs(addresses);

    for (auto& item : result)
    {
        readTrafficCounters(item);
    }
    std::sort(result.begin(), result.end(),
        [](const NetworkInterfaceStatus& left, const NetworkInterfaceStatus& right) {
            return left.name < right.name;
        });
    return result;
}

} // namespace

SystemSnapshot collectSystemSnapshot()
{
    SystemSnapshot snapshot;

    std::array<char, 256> hostname{};
    if (gethostname(hostname.data(), hostname.size() - 1) == 0)
    {
        snapshot.hostname = hostname.data();
    }
    else
    {
        snapshot.hostname = "Не определено";
    }

    snapshot.boardModel = readTextFile("/sys/firmware/devicetree/base/model");
    if (snapshot.boardModel.empty())
    {
        snapshot.boardModel = "Не определена";
    }

    snapshot.boardCompatible = readTextFile("/sys/firmware/devicetree/base/compatible");
    std::replace(snapshot.boardCompatible.begin(), snapshot.boardCompatible.end(), '\0', ',');
    if (!snapshot.boardCompatible.empty() && snapshot.boardCompatible.back() == ',')
    {
        snapshot.boardCompatible.pop_back();
    }
    if (snapshot.boardCompatible.empty())
    {
        snapshot.boardCompatible = "Недоступно";
    }

    utsname system{};
    if (uname(&system) == 0)
    {
        snapshot.kernel = std::string(system.sysname) + " " + system.release;
        snapshot.architecture = system.machine;
    }
    else
    {
        snapshot.kernel = "Недоступно";
        snapshot.architecture = "Недоступно";
    }

    snapshot.operatingSystem = readOsName();
    snapshot.uptime = readUptime();
    snapshot.loadAverage = readLoadAverage();
    snapshot.cpuCores = readCpuCores();
    snapshot.memory = readMemory();
    snapshot.rootStorage = readRootStorage();
    snapshot.defaultGateway = readDefaultGateway();
    snapshot.dnsServers = readDnsServers();
    snapshot.interfaces = readInterfaces();

    return snapshot;
}

} // namespace chzdr
