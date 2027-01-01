#pragma once

#include <string>

namespace chzdr
{

struct DeviceIdentityResult
{
    bool success = false;
    std::string deviceId;
    std::string error;
};

// Читает 8-байтовый UUID MT7986 из NVMEM по указанному смещению.
// Путь и смещение задаются параметрами для изолированного тестирования.
DeviceIdentityResult readSocUuid(
    const std::string& nvmemPath = "/sys/bus/nvmem/devices/nvmem0/nvmem",
    long long offset = 0x140);

// Читает 16-символьный серийный номер из Device Tree.
DeviceIdentityResult readDeviceTreeSerial(
    const std::string& serialPath =
        "/sys/firmware/devicetree/base/serial-number");

// Выбирает источник идентичности по совместимости Device Tree.
// Для RK3506B CP2B используется serial-number; для существующей
// платформы MT7986 сохраняется чтение UUID из NVMEM.
DeviceIdentityResult readDeviceIdentity(
    const std::string& compatiblePath =
        "/sys/firmware/devicetree/base/compatible",
    const std::string& serialPath =
        "/sys/firmware/devicetree/base/serial-number",
    const std::string& nvmemPath =
        "/sys/bus/nvmem/devices/nvmem0/nvmem",
    long long nvmemOffset = 0x140);

} // namespace chzdr
