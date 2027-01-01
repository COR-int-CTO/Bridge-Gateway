#include "device_identity.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>

namespace chzdr
{
namespace
{

constexpr std::size_t kSocUuidSize = 8;
constexpr std::size_t kDeviceTreeSerialSize = 16;
constexpr char kRk3506bCp2bCompatible[] = "rockchip,rk3506b-cp2b";
constexpr char kMt7986Compatible[] = "mediatek,mt7986";
constexpr char kBpiR3Compatible[] = "bananapi,bpi-r3";

DeviceIdentityResult failure(const std::string& message)
{
    DeviceIdentityResult result;
    result.error = message;
    return result;
}

} // namespace

DeviceIdentityResult readSocUuid(const std::string& nvmemPath, long long offset)
{
    if (nvmemPath.empty())
    {
        return failure("Не задан путь к NVMEM");
    }

    if (offset < 0)
    {
        return failure("Некорректное смещение UUID в NVMEM");
    }

    std::ifstream input(nvmemPath, std::ios::binary);
    if (!input.is_open())
    {
        return failure("Не удалось открыть NVMEM: " + nvmemPath);
    }

    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input.good())
    {
        return failure("Не удалось перейти к UUID в NVMEM");
    }

    std::array<unsigned char, kSocUuidSize> bytes{};
    input.read(reinterpret_cast<char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));

    if (input.gcount() != static_cast<std::streamsize>(bytes.size()))
    {
        return failure("NVMEM содержит меньше 8 байт по смещению UUID");
    }

    bool allZero = true;
    bool allOnes = true;
    for (const unsigned char value : bytes)
    {
        allZero = allZero && (value == 0x00);
        allOnes = allOnes && (value == 0xFF);
    }

    if (allZero)
    {
        return failure("UUID SoC содержит только нулевые байты");
    }

    if (allOnes)
    {
        return failure("UUID SoC содержит только байты 0xFF");
    }

    std::ostringstream formatted;
    formatted << std::hex << std::nouppercase << std::setfill('0');
    for (const unsigned char value : bytes)
    {
        formatted << std::setw(2) << static_cast<unsigned int>(value);
    }

    DeviceIdentityResult result;
    result.success = true;
    result.deviceId = formatted.str();
    return result;
}

DeviceIdentityResult readDeviceTreeSerial(const std::string& serialPath)
{
    if (serialPath.empty())
    {
        return failure("Не задан путь к серийному номеру Device Tree");
    }

    std::ifstream input(serialPath, std::ios::binary);
    if (!input.is_open())
    {
        return failure("Не удалось открыть serial-number Device Tree: " + serialPath);
    }

    std::string serial((std::istreambuf_iterator<char>(input)),
                       std::istreambuf_iterator<char>());

    // Строковые свойства Device Tree обычно завершаются одним NUL.
    if (!serial.empty() && serial.back() == '\0')
    {
        serial.pop_back();
    }

    if (serial.size() != kDeviceTreeSerialSize)
    {
        return failure("Серийный номер Device Tree должен содержать 16 hex-символов");
    }

    const bool validHex = std::all_of(
        serial.begin(), serial.end(),
        [](unsigned char value) { return std::isxdigit(value) != 0; });

    if (!validHex)
    {
        return failure("Серийный номер Device Tree содержит недопустимые символы");
    }

    std::transform(serial.begin(), serial.end(), serial.begin(),
                   [](unsigned char value) {
                       return static_cast<char>(std::tolower(value));
                   });

    DeviceIdentityResult result;
    result.success = true;
    result.deviceId = serial;
    return result;
}

DeviceIdentityResult readDeviceIdentity(const std::string& compatiblePath,
                                        const std::string& serialPath,
                                        const std::string& nvmemPath,
                                        long long nvmemOffset)
{
    if (compatiblePath.empty())
    {
        return failure("Не задан путь к compatible Device Tree");
    }

    std::ifstream input(compatiblePath, std::ios::binary);
    if (!input.is_open())
    {
        return failure("Не удалось открыть compatible Device Tree: " + compatiblePath);
    }

    const std::string compatible((std::istreambuf_iterator<char>(input)),
                                 std::istreambuf_iterator<char>());

    if (compatible.find(kRk3506bCp2bCompatible) != std::string::npos)
    {
        return readDeviceTreeSerial(serialPath);
    }

    if (compatible.find(kMt7986Compatible) != std::string::npos ||
        compatible.find(kBpiR3Compatible) != std::string::npos)
    {
        return readSocUuid(nvmemPath, nvmemOffset);
    }

    return failure("Для данной платформы не настроен источник аппаратной идентичности");
}

} // namespace chzdr
