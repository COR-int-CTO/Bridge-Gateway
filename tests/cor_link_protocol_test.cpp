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

    require(initial.find("\"email\":\"operator@example.com\"") != std::string::npos,
            "первичная авторизация должна содержать email");
    require(initial.find("\"password\":\"pa\\\"ss\\\\word\"") != std::string::npos,
            "спецсимволы пароля должны экранироваться в JSON");
    require(initial.find("\"token\":\"\"") != std::string::npos,
            "первичная авторизация должна передавать пустой token");

    require(initial.find("\"device_id\"") == std::string::npos,
            "device_id не должен передаваться в JSON");
    require(chzdr::buildLegacyWssPath("4771d81d18d954bd") ==
                "/dev-modbus/devices?session_id=4771d81d18d954bd",
            "device_id должен передаваться в URL как session_id");

    const std::string reconnect = chzdr::buildTokenAuthJson(
        "operator@example.com", "opaque-device-token", "", "Шлюз CP2B");
    require(reconnect.find("\"token\":\"opaque-device-token\"") != std::string::npos,
            "legacy повторная авторизация должна содержать device token");
    require(reconnect.find("\"email\":\"operator@example.com\"") != std::string::npos,
            "legacy JSON должен содержать email");
    require(reconnect.find("\"password\":\"\"") != std::string::npos,
            "повторная авторизация должна передавать пустой пароль");
    require(reconnect.find("\"node_name\":\"Шлюз CP2B\"") != std::string::npos,
            "legacy JSON должен содержать node_name");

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

    require(chzdr::buildDeviceOnlineJson("2027-01-01T12:34:56Z") ==
                "{\"command_type\":\"device_online\",\"time\":\"2027-01-01T12:34:56Z\"}",
            "device_online должен использовать legacy command_type и UTC time");

    const auto command = chzdr::parseCorLinkIncomingMessage(
        R"({"command_type":"get_settings","command":"network","subcommand":"interfaces"})");
    require(command.validJson, "входящее JSON-сообщение должно распознаваться");
    require(command.commandType == "get_settings",
            "тип входящей команды должен извлекаться");
    require(command.commands.size() == 2,
            "команда и субкоманда должны извлекаться для журнала");
    require(command.commands[0].second == "network" &&
            command.commands[1].second == "interfaces",
            "значения команды и субкоманды должны сохраняться");

    const auto accountRequest = chzdr::parseCorLinkIncomingMessage(
        R"({"command_type":"get_settings","settings_requested":["account"]})");
    require(accountRequest.validJson && accountRequest.requestsAccountSettings,
            "get_settings(account) должен распознаваться отдельно");
    const auto otherSettingsRequest = chzdr::parseCorLinkIncomingMessage(
        R"({"command_type":"get_settings","settings_requested":["network"]})");
    require(otherSettingsRequest.validJson && !otherSettingsRequest.requestsAccountSettings,
            "запрос других категорий не должен считаться запросом учётной записи");

    const std::string accountResponse = chzdr::buildAccountSettingsResponseJson(
        "user@example.com", "Шлюз \"CP2B\"\\ основной");
    require(accountResponse.find("\"account_login\":\"user@example.com\"") != std::string::npos,
            "ответ должен использовать legacy поле account_login");
    require(accountResponse.find("\"node_name\":\"Шлюз \\\"CP2B\\\"\\\\ основной\"") != std::string::npos,
            "имя узла должно корректно экранироваться");
    require(accountResponse.find("password") == std::string::npos,
            "ответ настроек не должен содержать пароль");

    const std::string testResponse = chzdr::buildTestSettingsResponseJson(
        "Шлюз \"CP2B\"", "0.2.1.15", "2027-01-02T12:34:56Z");
    require(testResponse ==
                R"({"command_type":"settings_response","category":"test","data":{"node_name":"Шлюз \"CP2B\"","model_id":10,"version":"0.2.1.15","build_date":"2027-01-02T12:34:56Z"}})",
            "ответ категории test должен содержать версию сборки и дату компиляции");
    require(chzdr::buildSetSettingsAckJson("account") ==
                "{\"command_type\":\"set_settings_ack\",\"status\":\"ok\",\"category\":\"account\"}",
            "успешное изменение node_name должно подтверждаться legacy ACK");
    require(chzdr::buildSettingsErrorJson("ошибка") ==
                "{\"status\":\"error\",\"message\":\"ошибка\"}",
            "ошибка сохранения должна формироваться в JSON");

    const auto malformedCommand = chzdr::parseCorLinkIncomingMessage("ping");
    require(!malformedCommand.validJson,
            "текстовый ping не должен считаться JSON-командой");

    const auto malformed = chzdr::parseCorLinkAuthResponse("not-json");
    require(!malformed.valid, "некорректный JSON должен отклоняться");

    std::cout << "Тесты протокола авторизации COR-Link пройдены." << std::endl;
    return EXIT_SUCCESS;
}
