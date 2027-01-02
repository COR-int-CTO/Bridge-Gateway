#pragma once
#include <string>
#include <utility>
#include <vector>
namespace chzdr
{
struct CorLinkAccountSettings
{
    bool present = false;
    bool valid = false;
    std::string login;
    std::string nodeName;
    std::string password;
};
struct CorLinkIncomingMessage
{
    bool validJson = false;
    bool knownCommand = false;
    bool requestsAccountSettings = false;
    CorLinkAccountSettings accountSettings;
    std::string commandType;
    std::string parseError;
    std::vector<std::pair<std::string, std::string>> commands;
};
// Проверяет JSON целиком, определяет тип команды и собирает безопасные поля журнала.
CorLinkIncomingMessage dispatchCorLinkIncomingMessage(const std::string& json);
} // namespace chzdr
