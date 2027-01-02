#pragma once
#include <string>
#include <utility>
#include <vector>
namespace chzdr
{
struct CorLinkAccountSettings
{
    CorLinkAccountSettings() = default;
    CorLinkAccountSettings(const CorLinkAccountSettings&) = delete;
    CorLinkAccountSettings& operator=(const CorLinkAccountSettings&) = delete;
    CorLinkAccountSettings(CorLinkAccountSettings&&) noexcept = default;
    CorLinkAccountSettings& operator=(CorLinkAccountSettings&&) noexcept = default;

    ~CorLinkAccountSettings()
    {
        volatile char* data = password.empty() ? nullptr : &password[0];
        for (std::size_t i = 0; i < password.size(); ++i) data[i] = 0;
        password.clear();
    }

    bool present = false;
    bool valid = false;
    bool nodeNameOnly = false;
    std::string login;
    std::string nodeName;
    std::string password;
};
struct CorLinkIncomingMessage
{
    bool validJson = false;
    bool knownCommand = false;
    bool requestsAccountSettings = false;
    bool requestsTestSettings = false;
    std::size_t eventCount = 0;
    CorLinkAccountSettings accountSettings;
    std::string commandType;
    std::string sanitizedJson;
    std::string parseError;
    std::vector<std::pair<std::string, std::string>> commands;
};
// Проверяет JSON целиком, определяет тип команды и собирает безопасные поля журнала.
CorLinkIncomingMessage dispatchCorLinkIncomingMessage(const std::string& json);
} // namespace chzdr
