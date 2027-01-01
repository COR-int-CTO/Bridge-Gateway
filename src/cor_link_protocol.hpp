#pragma once

#include <cstdint>
#include <string>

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

// Формирует первое сообщение legacy-авторизации COR-Link.
// Пароль используется только для первичной привязки и не сохраняется этой функцией.
std::string buildInitialAuthJson(
    const std::string& deviceId,
    const std::string& email,
    const std::string& password,
    const std::string& nodeName);

// Формирует сообщение повторной авторизации по device token.
// Пароль и email в этом сообщении отсутствуют.
std::string buildTokenAuthJson(
    const std::string& deviceId,
    const std::string& deviceToken);

// Разбирает auth response. Успехом считается только cloud_status=authenticated.
CorLinkAuthResponse parseCorLinkAuthResponse(const std::string& json);

} // namespace chzdr
