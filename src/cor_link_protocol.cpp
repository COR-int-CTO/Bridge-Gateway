#include "cor_link_protocol.hpp"
#include "cor_link_message_dispatcher.hpp"

#include <charconv>
#include <cctype>
#include <iomanip>
#include <sstream>
#include <string_view>

namespace chzdr
{
namespace
{

std::string escapeJson(const std::string& value)
{
    std::ostringstream output;
    for (const unsigned char ch : value)
    {
        switch (ch)
        {
        case '"': output << "\\\""; break;
        case '\\': output << "\\\\"; break;
        case '\b': output << "\\b"; break;
        case '\f': output << "\\f"; break;
        case '\n': output << "\\n"; break;
        case '\r': output << "\\r"; break;
        case '\t': output << "\\t"; break;
        default:
            if (ch < 0x20)
            {
                output << "\\u"
                       << std::hex << std::setw(4) << std::setfill('0')
                       << static_cast<unsigned int>(ch)
                       << std::dec;
            }
            else
            {
                output << static_cast<char>(ch);
            }
            break;
        }
    }
    return output.str();
}

void skipWhitespace(std::string_view input, std::size_t& position)
{
    while (position < input.size() &&
           std::isspace(static_cast<unsigned char>(input[position])) != 0)
    {
        ++position;
    }
}

bool appendUtf8(std::string& output, unsigned int codePoint)
{
    if (codePoint <= 0x7FU)
    {
        output.push_back(static_cast<char>(codePoint));
    }
    else if (codePoint <= 0x7FFU)
    {
        output.push_back(static_cast<char>(0xC0U | (codePoint >> 6U)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
    else if (codePoint <= 0xFFFFU &&
             !(codePoint >= 0xD800U && codePoint <= 0xDFFFU))
    {
        output.push_back(static_cast<char>(0xE0U | (codePoint >> 12U)));
        output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
    }
    else
    {
        return false;
    }
    return true;
}

int hexValue(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

bool readJsonString(std::string_view input, std::size_t& position, std::string& value)
{
    if (position >= input.size() || input[position] != '"')
    {
        return false;
    }
    ++position;
    value.clear();

    while (position < input.size())
    {
        const unsigned char ch = static_cast<unsigned char>(input[position++]);
        if (ch == '"')
        {
            return true;
        }
        if (ch < 0x20U)
        {
            return false;
        }
        if (ch != '\\')
        {
            value.push_back(static_cast<char>(ch));
            continue;
        }
        if (position >= input.size())
        {
            return false;
        }

        const char escaped = input[position++];
        switch (escaped)
        {
        case '"': value.push_back('"'); break;
        case '\\': value.push_back('\\'); break;
        case '/': value.push_back('/'); break;
        case 'b': value.push_back('\b'); break;
        case 'f': value.push_back('\f'); break;
        case 'n': value.push_back('\n'); break;
        case 'r': value.push_back('\r'); break;
        case 't': value.push_back('\t'); break;
        case 'u':
        {
            if (position + 4 > input.size())
            {
                return false;
            }
            unsigned int codePoint = 0;
            for (int i = 0; i < 4; ++i)
            {
                const int digit = hexValue(input[position++]);
                if (digit < 0)
                {
                    return false;
                }
                codePoint = (codePoint << 4U) | static_cast<unsigned int>(digit);
            }
            if (!appendUtf8(value, codePoint))
            {
                return false;
            }
            break;
        }
        default:
            return false;
        }
    }
    return false;
}

bool findJsonString(
    std::string_view input,
    const std::string& key,
    std::string& value)
{
    std::size_t position = 0;
    while (position < input.size())
    {
        const std::size_t keyPosition = input.find('"', position);
        if (keyPosition == std::string_view::npos)
        {
            return false;
        }
        position = keyPosition;
        std::string candidate;
        if (!readJsonString(input, position, candidate))
        {
            return false;
        }
        skipWhitespace(input, position);
        if (position >= input.size() || input[position] != ':')
        {
            continue;
        }
        ++position;
        skipWhitespace(input, position);
        if (candidate == key)
        {
            return readJsonString(input, position, value);
        }
        if (position < input.size() && input[position] == '"')
        {
            std::string ignored;
            if (!readJsonString(input, position, ignored))
            {
                return false;
            }
        }
        else
        {
            const std::size_t next = input.find_first_of(",}", position);
            if (next == std::string_view::npos)
            {
                return false;
            }
            position = next;
        }
    }
    return false;
}

bool findJsonInteger(
    std::string_view input,
    const std::string& key,
    std::int64_t& value)
{
    std::size_t position = 0;
    while (position < input.size())
    {
        const std::size_t keyPosition = input.find('"', position);
        if (keyPosition == std::string_view::npos)
        {
            return false;
        }
        position = keyPosition;
        std::string candidate;
        if (!readJsonString(input, position, candidate))
        {
            return false;
        }
        skipWhitespace(input, position);
        if (position >= input.size() || input[position] != ':')
        {
            continue;
        }
        ++position;
        skipWhitespace(input, position);
        if (candidate != key)
        {
            const std::size_t next = input.find_first_of(",}", position);
            if (next == std::string_view::npos)
            {
                return false;
            }
            position = next;
            continue;
        }

        const char* begin = input.data() + position;
        const char* end = input.data() + input.size();
        const auto parsed = std::from_chars(begin, end, value);
        return parsed.ec == std::errc{};
    }
    return false;
}

} // namespace

std::string buildLegacyAuthJson(
    const std::string& email,
    const std::string& token,
    const std::string& password,
    const std::string& nodeName)
{
    std::string json;
    json.reserve(email.size() + token.size() + password.size() + nodeName.size() + 64);
    const auto appendEscaped = [&json](const std::string& value) {
        static constexpr char hex[] = "0123456789abcdef";
        for (const unsigned char ch : value)
        {
            switch (ch)
            {
            case '"': json += "\\\""; break;
            case '\\': json += "\\\\"; break;
            case '\b': json += "\\b"; break;
            case '\f': json += "\\f"; break;
            case '\n': json += "\\n"; break;
            case '\r': json += "\\r"; break;
            case '\t': json += "\\t"; break;
            default:
                if (ch < 0x20)
                {
                    json += "\\u00";
                    json.push_back(hex[ch >> 4]);
                    json.push_back(hex[ch & 0x0f]);
                }
                else json.push_back(static_cast<char>(ch));
                break;
            }
        }
    };

    json += "{\"email\":\"";
    appendEscaped(email);
    json += "\",\"token\":\"";
    appendEscaped(token);
    json += "\",\"password\":\"";
    appendEscaped(password);
    json += "\",\"node_name\":\"";
    appendEscaped(nodeName);
    json += "\"}";
    return json;
}

std::string buildInitialAuthJson(
    const std::string& deviceId,
    const std::string& email,
    const std::string& password,
    const std::string& nodeName)
{
    (void)deviceId; // Идентификатор уже находится в session_id URL.
    return buildLegacyAuthJson(email, "", password, nodeName);
}

std::string buildLegacyWssPath(const std::string& deviceId)
{
    // Аппаратный идентификатор CHZDR — hex, поэтому URL-кодирование не требуется.
    return "/dev-modbus/devices?session_id=" + deviceId;
}

std::string buildTokenAuthJson(
    const std::string& email,
    const std::string& deviceToken,
    const std::string& password,
    const std::string& nodeName)
{
    return buildLegacyAuthJson(email, deviceToken, password, nodeName);
}

std::string buildAccountSettingsResponseJson(const std::string& login, const std::string& nodeName)
{
    std::string json = "{\"command_type\":\"settings_response\",\"category\":\"account\",\"data\":{\"account_login\":\"";
    json += escapeJson(login);
    json += "\",\"node_name\":\"";
    json += escapeJson(nodeName);
    json += "\"}}";
    return json;
}

std::string buildTestSettingsResponseJson(
    const std::string& nodeName,
    const std::string& version,
    const std::string& buildDate)
{
    return "{\"command_type\":\"settings_response\",\"category\":\"test\",\"data\":{\"node_name\":\"" +
           escapeJson(nodeName) + "\",\"model_id\":10,\"version\":\"" +
           escapeJson(version) + "\",\"build_date\":\"" +
           escapeJson(buildDate) + "\"}}";
}

std::string buildSetSettingsAckJson(const std::string& category)
{
    return "{\"command_type\":\"set_settings_ack\",\"status\":\"ok\",\"category\":\"" +
           escapeJson(category) + "\"}";
}

std::string buildSettingsErrorJson(const std::string& message)
{
    return "{\"status\":\"error\",\"message\":\"" + escapeJson(message) + "\"}";
}

std::string buildDeviceOnlineJson(const std::string& utcTimestamp)
{
    return "{\"command_type\":\"device_online\",\"time\":\"" +
           escapeJson(utcTimestamp) + "\"}";
}

CorLinkIncomingMessage parseCorLinkIncomingMessage(const std::string& json)
{
    return dispatchCorLinkIncomingMessage(json);
}

CorLinkAuthResponse parseCorLinkAuthResponse(const std::string& json)
{
    CorLinkAuthResponse response;
    const std::string_view input(json);
    std::size_t first = 0;
    skipWhitespace(input, first);
    if (first >= input.size() || input[first] != '{')
    {
        return response;
    }

    if (!findJsonString(input, "cloud_status", response.cloudStatus))
    {
        return response;
    }

    response.valid = true;
    response.authenticated = response.cloudStatus == "authenticated";
    (void)findJsonString(input, "token", response.deviceToken);
    (void)findJsonString(input, "session_token", response.sessionId);
    (void)findJsonString(input, "code", response.errorCode);
    (void)findJsonInteger(input, "expires", response.tokenExpires);
    return response;
}

} // namespace chzdr
