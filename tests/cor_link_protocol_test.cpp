#include "cor_link_protocol.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace
{

void require(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "ОШИБКА: " << message << std::endl;
        std::exit(EXIT_FAILURE);
    }
}

} // namespace

int main()
{
    const std::string initial = chzdr::buildInitialAuthJson(
        "4771d81d18d954bd",
        "operator@example.com",
        "pa\"ss\\word",
        "Шлюз CP2B");

    require(initial.find("\"device_id\":\"4771d81d18d954bd\"") != std::string::npos,
            "первичная авторизация должна содержать device_id");
    require(initial.find("\"email\":\"operator@example.com\"") != std::string::npos,
            "первичная авторизация должна содержать email");
    require(initial.find("\"password\":\"pa\\\"ss\\\\word\"") != std::string::npos,
            "спецсимволы пароля должны экранироваться в JSON");
    require(initial.find("\"token\":\"\"") != std::string::npos,
            "первичная авторизация должна передавать пустой token");

    const std::string reconnect = chzdr::buildTokenAuthJson(
        "4771d81d18d954bd", "opaque-device-token");
    require(reconnect.find("\"token\":\"opaque-device-token\"") != std::string::npos,
            "повторная авторизация должна содержать device token");
    require(reconnect.find("password") == std::string::npos,
            "повторная авторизация не должна содержать пароль");
    require(reconnect.find("email") == std::string::npos,
            "повторная авторизация не должна содержать email");

    const auto success = chzdr::parseCorLinkAuthResponse(
        "{\"command_type\":\"auth_response\","
        "\"cloud_status\":\"authenticated\","
        "\"session_token\":\"4771d81d18d954bd\","
        "\"token\":\"new-device-token\",\"expires\":1800000000}");

    require(success.valid, "корректный auth response должен разбираться");
    require(success.authenticated, "authenticated должен считаться успешной авторизацией");
    require(success.deviceToken == "new-device-token",
            "device token должен извлекаться отдельно от session_token");
    require(success.sessionId == "4771d81d18d954bd",
            "session_token должен разбираться как идентификатор сессии");
    require(success.tokenExpires == 1800000000,
            "expires должен извлекаться как Unix timestamp");

    const auto rejected = chzdr::parseCorLinkAuthResponse(
        "{\"cloud_status\":\"authentication_failed\","
        "\"code\":\"INVALID_ACCESS_TOKEN\"}");
    require(rejected.valid, "ошибка авторизации должна разбираться");
    require(!rejected.authenticated, "authentication_failed не должен считаться успехом");
    require(rejected.errorCode == "INVALID_ACCESS_TOKEN",
            "код ошибки должен сохраняться для диагностики");

    const auto malformed = chzdr::parseCorLinkAuthResponse("not-json");
    require(!malformed.valid, "некорректный JSON должен отклоняться");

    std::cout << "Тесты протокола авторизации COR-Link пройдены." << std::endl;
    return EXIT_SUCCESS;
}
