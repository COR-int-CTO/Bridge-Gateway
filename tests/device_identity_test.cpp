#include "device_identity.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{

constexpr long long kTestOffset = 16;

void require(bool condition, const std::string& message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

std::filesystem::path writeFixture(const std::string& name,
                                   const std::vector<unsigned char>& bytes)
{
    const auto path = std::filesystem::temp_directory_path() /
                      ("chzdr-device-identity-" + name + ".bin");
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    require(output.is_open(), "Не удалось создать тестовый файл");

    if (!bytes.empty())
    {
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
    }
    output.close();
    return path;
}

std::vector<unsigned char> asBytes(const std::string& value)
{
    return std::vector<unsigned char>(value.begin(), value.end());
}

void testValidUuid()
{
    std::vector<unsigned char> bytes(kTestOffset, 0xA5);
    const std::vector<unsigned char> uuid{
        0xF5, 0xEE, 0x30, 0xC0, 0x62, 0x78, 0x5A, 0x90};
    bytes.insert(bytes.end(), uuid.begin(), uuid.end());

    const auto path = writeFixture("valid", bytes);
    const auto result = chzdr::readSocUuid(path.string(), kTestOffset);
    std::filesystem::remove(path);

    require(result.success, "Корректный UUID должен быть принят");
    require(result.deviceId == "f5ee30c062785a90",
            "UUID должен форматироваться в 16 строчных hex-символов");
}

void testShortInput()
{
    const auto path = writeFixture("short", std::vector<unsigned char>(kTestOffset + 7, 0x12));
    const auto result = chzdr::readSocUuid(path.string(), kTestOffset);
    std::filesystem::remove(path);

    require(!result.success, "Короткие данные должны быть отклонены");
}

void testInvalidValues()
{
    for (const unsigned char value : {0x00, 0xFF})
    {
        const auto path = writeFixture(
            value == 0x00 ? "zero" : "ones",
            std::vector<unsigned char>(kTestOffset + 8, value));
        const auto result = chzdr::readSocUuid(path.string(), kTestOffset);
        std::filesystem::remove(path);
        require(!result.success, "Недопустимое UUID-значение должно быть отклонено");
    }
}

void testMissingFile()
{
    const auto result = chzdr::readSocUuid(
        (std::filesystem::temp_directory_path() / "chzdr-nonexistent-nvmem").string(),
        kTestOffset);
    require(!result.success, "Отсутствующий NVMEM должен приводить к ошибке");
}

void testValidDeviceTreeSerial()
{
    auto bytes = asBytes("4771D81D18D954BD");
    bytes.push_back(0x00);
    const auto path = writeFixture("dt-serial-valid", bytes);

    const auto result = chzdr::readDeviceTreeSerial(path.string());
    std::filesystem::remove(path);

    require(result.success, "Корректный serial-number должен быть принят");
    require(result.deviceId == "4771d81d18d954bd",
            "Device Tree serial должен нормализоваться в нижний регистр");
}

void testInvalidDeviceTreeSerial()
{
    const std::vector<std::string> invalidValues{
        "", "4771d81d18d954b", "4771d81d18d954bdx",
        "4771d81d18d954g1", "4771d81d18d95\0bd"};

    for (std::size_t index = 0; index < invalidValues.size(); ++index)
    {
        const auto path = writeFixture(
            "dt-serial-invalid-" + std::to_string(index),
            asBytes(invalidValues[index]));
        const auto result = chzdr::readDeviceTreeSerial(path.string());
        std::filesystem::remove(path);
        require(!result.success, "Некорректный Device Tree serial должен быть отклонён");
    }
}

void testMissingDeviceTreeSerial()
{
    const auto result = chzdr::readDeviceTreeSerial(
        (std::filesystem::temp_directory_path() / "chzdr-missing-dt-serial").string());
    require(!result.success, "Отсутствующий Device Tree serial должен приводить к ошибке");
}

void testPlatformSelectionForRk3506b()
{
    const auto compatiblePath = writeFixture(
        "rk3506b-compatible",
        asBytes(std::string("rockchip,rk3506b-cp2b\0rockchip,rk3506\0")));
    auto serialBytes = asBytes("4771d81d18d954bd");
    serialBytes.push_back(0x00);
    const auto serialPath = writeFixture("rk3506b-serial", serialBytes);

    const auto result = chzdr::readDeviceIdentity(
        compatiblePath.string(), serialPath.string(),
        (std::filesystem::temp_directory_path() / "must-not-be-read-nvmem").string(),
        kTestOffset);

    std::filesystem::remove(compatiblePath);
    std::filesystem::remove(serialPath);

    require(result.success, "Для RK3506B должен выбираться Device Tree serial");
    require(result.deviceId == "4771d81d18d954bd",
            "Для RK3506B должен возвращаться серийный номер платы");
}

void testUnknownPlatformIsRejected()
{
    const auto compatiblePath = writeFixture(
        "unknown-compatible", asBytes(std::string("vendor,unknown-board\\0")));
    const auto result = chzdr::readDeviceIdentity(
        compatiblePath.string(),
        (std::filesystem::temp_directory_path() / "unused-unknown-serial").string(),
        (std::filesystem::temp_directory_path() / "must-not-use-unknown-nvmem").string(),
        kTestOffset);
    std::filesystem::remove(compatiblePath);

    require(!result.success, "Неизвестная платформа должна быть отклонена");
}

void testPlatformSelectionKeepsNvmemForOtherPlatforms()
{
    const auto compatiblePath = writeFixture(
        "other-compatible", asBytes(std::string("mediatek,mt7986\0")));
    std::vector<unsigned char> nvmemBytes(kTestOffset, 0xA5);
    const std::vector<unsigned char> uuid{
        0xF5, 0xEE, 0x30, 0xC0, 0x62, 0x78, 0x5A, 0x90};
    nvmemBytes.insert(nvmemBytes.end(), uuid.begin(), uuid.end());
    const auto nvmemPath = writeFixture("platform-nvmem", nvmemBytes);

    const auto result = chzdr::readDeviceIdentity(
        compatiblePath.string(),
        (std::filesystem::temp_directory_path() / "unused-dt-serial").string(),
        nvmemPath.string(), kTestOffset);

    std::filesystem::remove(compatiblePath);
    std::filesystem::remove(nvmemPath);

    require(result.success, "Для прежней платформы должен сохраниться путь NVMEM");
    require(result.deviceId == "f5ee30c062785a90",
            "Выбор NVMEM не должен менять формат UUID");
}

} // namespace

int main()
{
    try
    {
        testValidUuid();
        testShortInput();
        testInvalidValues();
        testMissingFile();
        testValidDeviceTreeSerial();
        testInvalidDeviceTreeSerial();
        testMissingDeviceTreeSerial();
        testPlatformSelectionForRk3506b();
        testUnknownPlatformIsRejected();
        testPlatformSelectionKeepsNvmemForOtherPlatforms();
        std::cout << "Все тесты device_identity пройдены" << std::endl;
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Ошибка теста device_identity: " << error.what() << std::endl;
        return 1;
    }
}
