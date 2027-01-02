#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace chzdr
{

struct CorLinkIncomingMessage
{
    bool validJson = false;
    std::string commandType;
    std::vector<std::pair<std::string, std::string>> commands;
};

struct CorLinkAuthResponse
{
    bool valid = false;
    bool authenticated = false;
    std::string cloudStatus;
    std::string deviceToken;
    std::string sessionId;
    std::string errorCode;
    std::int64_t tokenExpires = 0;
};

// Формирует JSON авторизации в точности по контракту legacy ESP32 COR-Bridge.
// deviceId передаётся в URL как session_id и намеренно отсутствует в JSON.
std::string buildLegacyAuthJson(
    const std::string& email,
    const std::string& token,
    const std::string& password,
    const std::string& nodeName);

// Совместимый псевдоним для первичной привязки: token передаётся пустым.
std::string buildInitialAuthJson(
    const std::string& deviceId,
    const std::string& email,
    const std::string& password,
    const std::string& nodeName);

// Формирует URL-путь legacy COR-Link; device_id передаётся только в session_id.
std::string buildLegacyWssPath(const std::string& deviceId);

// Формирует legacy JSON для повторного подключения.
std::string buildTokenAuthJson(
    const std::string& email,
    const std::string& deviceToken,
    const std::string& password,
    const std::string& nodeName);

// Извлекает тип сообщения, команды и субкоманды для безопасного журналирования.
CorLinkIncomingMessage parseCorLinkIncomingMessage(const std::string& json);

// Разбирает auth response. Успехом считается только cloud_status=authenticated.
CorLinkAuthResponse parseCorLinkAuthResponse(const std::string& json);

// Формирует событие присутствия после подтверждённой авторизации.
std::string buildDeviceOnlineJson(const std::string& utcTimestamp);

} // namespace chzdr
