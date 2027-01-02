#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "cor_link_message_dispatcher.hpp"

namespace chzdr
{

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

// Совместимый интерфейс общего диспетчера входящих сообщений.
CorLinkIncomingMessage parseCorLinkIncomingMessage(const std::string& json);

// Разбирает auth response. Успехом считается только cloud_status=authenticated.
CorLinkAuthResponse parseCorLinkAuthResponse(const std::string& json);

// Формирует ответ legacy get_settings(account) без передачи пароля.
std::string buildAccountSettingsResponseJson(
    const std::string& login,
    const std::string& nodeName);

// Формирует ответ категории test с версией сборки и датой компиляции.
std::string buildTestSettingsResponseJson(
    const std::string& nodeName,
    const std::string& version,
    const std::string& buildDate);

// Подтверждает успешное сохранение настроек или сообщает об ошибке.
std::string buildSetSettingsAckJson(const std::string& category);
std::string buildSettingsErrorJson(const std::string& message);

// Формирует событие присутствия после подтверждённой авторизации.
std::string buildDeviceOnlineJson(const std::string& utcTimestamp);

} // namespace chzdr
