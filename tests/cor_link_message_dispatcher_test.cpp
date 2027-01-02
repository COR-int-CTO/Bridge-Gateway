#include "cor_link_message_dispatcher.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
namespace {
void require(bool ok,const char* message) {
    if (!ok) { std::cerr<<"ОШИБКА: "<<message<<std::endl; std::exit(EXIT_FAILURE); }
}
}
int main()
{
    const auto settings=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"get_settings","settings_requested":["network","system"],"params":{"command":"network","subcommand":"interfaces"}})");
    require(settings.validJson && settings.knownCommand,"вложенный запрос настроек должен разбираться");
    require(settings.commandType=="get_settings","тип команды должен извлекаться из корня");
    require(settings.commands.size()==4U,"массив категорий и вложенные команды должны извлекаться");
    require(settings.commands[0].second=="network" && settings.commands[1].second=="system",
            "категории settings_requested должны извлекаться из массива");
    const auto accountSettings=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"get_settings","settings_requested":["account"]})");
    require(accountSettings.validJson && accountSettings.requestsAccountSettings,
            "запрос категории account должен распознаваться");
    const auto networkSettings=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"get_settings","settings_requested":["network"]})");
    require(networkSettings.validJson && !networkSettings.requestsAccountSettings &&
            !networkSettings.requestsTestSettings,
            "запрос категории network не должен запускать ответы account или test");
    const auto testSettings=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"get_settings","settings_requested":["test"]})");
    require(testSettings.validJson && testSettings.requestsTestSettings,
            "запрос категории test должен распознаваться");
    const auto nodeNameUpdate=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"account":{"node_name":"Новое имя шлюза"}}})");
    require(nodeNameUpdate.validJson && nodeNameUpdate.accountSettings.nodeNameOnly &&
            !nodeNameUpdate.accountSettings.valid &&
            nodeNameUpdate.accountSettings.nodeName=="Новое имя шлюза",
            "команда изменения только node_name должна приниматься отдельно от смены учётной записи");

    const auto setAccount=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"account":{"node_name":"Шлюз CP2B","login":"operator@example.com","password":"secret-value"}}})");
    require(setAccount.validJson && setAccount.knownCommand && setAccount.accountSettings.valid,
            "полная команда смены учётной записи должна разбираться");
    require(setAccount.accountSettings.login=="operator@example.com" &&
            setAccount.accountSettings.nodeName=="Шлюз CP2B" &&
            setAccount.accountSettings.password=="secret-value",
            "поля учётной записи должны извлекаться из settings.account");
    require(setAccount.commands.empty(),
            "поля учётной записи и пароль не должны попадать в журнал команд");
    require(setAccount.sanitizedJson.find("\"password\":\"****\"") != std::string::npos &&
            setAccount.sanitizedJson.find("secret-value") == std::string::npos &&
            setAccount.sanitizedJson.find("operator@example.com") != std::string::npos,
            "диагностический JSON должен сохранять структуру и логин, маскируя пароль");
    const auto nestedSecrets=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"account":{"password":"p1","device_token":"t1","node_name":"Шлюз"}}})");
    require(nestedSecrets.validJson &&
            nestedSecrets.sanitizedJson.find("\"password\":\"****\"") != std::string::npos &&
            nestedSecrets.sanitizedJson.find("\"device_token\":\"****\"") != std::string::npos &&
            nestedSecrets.sanitizedJson.find("p1") == std::string::npos &&
            nestedSecrets.sanitizedJson.find("t1") == std::string::npos,
            "вложенные пароль и токен должны маскироваться в диагностическом JSON");
    const auto encodedAccount=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type": "set_settings", "settings": {"account": "{\\"node_name\\":\\"Bridge-Gateway (test)\\",\\"login\\":\\"chipizdry@gmail.com\\",\\"password\\":\\"\\"}"}})");
    require(encodedAccount.validJson && encodedAccount.accountSettings.nodeNameOnly &&
            encodedAccount.accountSettings.login=="chipizdry@gmail.com" &&
            encodedAccount.accountSettings.password.empty() &&
            encodedAccount.accountSettings.nodeName=="Bridge-Gateway (test)",
            "JSON-строка settings.account с пустым паролем должна распознаваться как обновление имени");
    require(encodedAccount.sanitizedJson.find("\\"password\\":\\"****\\"") != std::string::npos &&
            encodedAccount.sanitizedJson.find("\\"login\\":\\"chipizdry@gmail.com\\"") != std::string::npos,
            "вложенный JSON в settings.account должен журналироваться с маскировкой пароля");
    const auto incompleteAccount=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"account":{"node_name":"Шлюз","login":"operator@example.com"}}})");
    require(incompleteAccount.validJson && !incompleteAccount.accountSettings.valid,
            "неполная команда смены учётной записи должна отклоняться");
    const auto credentialsOnly=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"account":{"login":"new@example.com","password":"new-secret"}}})");
    require(credentialsOnly.validJson && credentialsOnly.accountSettings.valid &&
            credentialsOnly.accountSettings.nodeName.empty(),
            "смена логина и пароля без node_name должна сохранять текущее имя узла");
    const auto rootNodeName=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"node_name":"Новое имя"}})");
    require(rootNodeName.validJson && rootNodeName.accountSettings.nodeNameOnly &&
            rootNodeName.accountSettings.nodeName=="Новое имя",
            "node_name на уровне settings должен распознаваться");
    const auto flatAccount=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"account_login":"new@example.com","password":"secret","node_name":"Шлюз"}})");
    require(flatAccount.validJson && flatAccount.accountSettings.valid &&
            flatAccount.accountSettings.login=="new@example.com" &&
            flatAccount.accountSettings.password=="secret" &&
            flatAccount.accountSettings.nodeName=="Шлюз",
            "поля account_login, password и node_name на уровне settings должны распознаваться");
    const auto flatLogin=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"login":"new@example.com","password":"secret"}})");
    require(flatLogin.validJson && flatLogin.accountSettings.valid &&
            flatLogin.accountSettings.login=="new@example.com",
            "поля login и password на уровне settings должны распознаваться");
    const auto duplicatePassword=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"set_settings","settings":{"account":{"node_name":"Шлюз","login":"operator@example.com","password":"one","password":"two"}}})");
    require(!duplicatePassword.validJson,
            "повторяющееся поле пароля должно отклоняться");
    const auto events=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"get_events","params":{"filter":{"operation":"recent"}}})");
    require(events.validJson && events.knownCommand,"get_events должен распознаваться");
    require(events.commands.size()==1U && events.commands[0].second=="recent",
            "команда во вложенном объекте должна обнаруживаться");
    const auto escaped=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"get_settings","settings_requested":["\u006eetwork"]})");
    require(escaped.validJson && escaped.commands.size()==1U && escaped.commands[0].second=="network",
            "Unicode escape-последовательности должны декодироваться");
    const auto unknown=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"future_command","params":{"action":"refresh"}})");
    require(unknown.validJson && !unknown.knownCommand,
            "неизвестная команда должна распознаваться, но не исполняться");
    const auto secret=chzdr::dispatchCorLinkIncomingMessage(
        R"({"command_type":"get_settings","password":"dont-log-this","nested":{"device_token":"secret-token","command":"network"}})");
    require(secret.validJson && secret.commands.size()==1U && secret.commands[0].second=="network",
            "секретные поля не должны попадать в журнал");
    require(!chzdr::dispatchCorLinkIncomingMessage(R"({"command_type":"get_settings",})").validJson,
            "лишняя запятая должна отклоняться");
    require(!chzdr::dispatchCorLinkIncomingMessage(R"({"command_type":"get_events"} мусор)").validJson,
            "данные после JSON должны отклоняться");
    require(!chzdr::dispatchCorLinkIncomingMessage(R"({"command":"\q"})").validJson,
            "неизвестная escape-последовательность должна отклоняться");
    std::string deep=R"({"command_type":"get_settings","nested":)";
    for(int i=0;i<40;++i) deep+=R"({"x":)";
    deep+="0"; for(int i=0;i<40;++i) deep+="}"; deep+="}";
    require(!chzdr::dispatchCorLinkIncomingMessage(deep).validJson,"глубина JSON должна ограничиваться");
    std::string large=R"({"command_type":"get_settings","data":")";
    large.append(1024U*1024U,'x'); large+=R"("})";
    require(!chzdr::dispatchCorLinkIncomingMessage(large).validJson,"размер JSON должен ограничиваться");
    require(!chzdr::dispatchCorLinkIncomingMessage("[1,2,3]").validJson,
            "корневым элементом должен быть JSON-объект");
    std::cout<<"Тесты JSON-диспетчера COR-Link пройдены."<<std::endl;
    return EXIT_SUCCESS;
}
