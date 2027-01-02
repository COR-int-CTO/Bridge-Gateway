#include "cor_link_message_dispatcher.hpp"
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>
namespace chzdr
{
namespace
{
constexpr std::size_t ЛимитРазмер = 1024U * 1024U;
constexpr std::size_t ЛимитГлубина = 32U;
constexpr std::size_t ЛимитУзлы = 10000U;
constexpr std::size_t ЛимитСтрока = 65536U;
bool безопасноеЗначение(const std::string& s)
{
    if (s.empty() || s.size() > 64U) return false;
    for (const unsigned char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ':')) return false;
    return true;
}
bool секретноеПоле(std::string key)
{
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return key.find("password") != std::string::npos || key.find("passwd") != std::string::npos ||
           key.find("passphrase") != std::string::npos || key.find("token") != std::string::npos ||
           key.find("secret") != std::string::npos || key.find("authorization") != std::string::npos ||
           key.find("credential") != std::string::npos || key.find("private_key") != std::string::npos ||
           key.find("api_key") != std::string::npos || key.find("access_key") != std::string::npos ||
           key.find("refresh") != std::string::npos;
}
bool полеКоманды(const std::string& key)
{
    return key == "command" || key == "subcommand" || key == "sub_command" ||
           key == "action" || key == "operation" || key == "settings_requested";
}
bool известнаяКоманда(const std::string& type)
{
    static const char* const names[] = {
        "auth_response", "get_settings", "set_settings", "get_events", "modbus_tcp",
        "update_firmware", "traceroute", "hex_data", "pi30", "cloud_status",
        "ota_ws_finish", "ota_ws_abort", "ota_ws_start_attempt", "ota_ws_probe"
    };
    for (const char* name : names) if (type == name) return true;
    return false;
}
class Parser
{
public:
    Parser(std::string_view input, CorLinkIncomingMessage& result) : input_(input), result_(result) {}
    bool parse()
    {
        if (input_.size() > ЛимитРазмер) return fail("превышен допустимый размер сообщения");
        whitespace();
        if (position_ >= input_.size() || input_[position_] != '{')
            return fail("корневой элемент JSON должен быть объектом");
        if (!value("", 0U, false, false, true, "")) return false;
        whitespace();
        if (position_ != input_.size()) return fail("после JSON обнаружены лишние данные");
        return true;
    }
    std::string sanitizedJson() const
    {
        std::string result(input_);
        auto ranges = secretRanges_;
        std::sort(ranges.begin(), ranges.end());
        std::vector<std::pair<std::size_t, std::size_t>> merged;
        for (const auto& range : ranges)
        {
            if (!merged.empty() && range.first <= merged.back().second)
                merged.back().second = std::max(merged.back().second, range.second);
            else
                merged.push_back(range);
        }
        for (auto it = merged.rbegin(); it != merged.rend(); ++it)
            result.replace(it->first, it->second - it->first, "\"****\"");
        for (auto it = secretStringOverrides_.rbegin(); it != secretStringOverrides_.rend(); ++it)
            result.replace(it->first, it->second.first - it->first, it->second.second);
        return result;
    }
    bool accountSettingsValid() const
    {
        return loginCount_ == 1U && nodeNameCount_ <= 1U && passwordCount_ == 1U &&
            !result_.accountSettings.login.empty() && !result_.accountSettings.password.empty() &&
            result_.accountSettings.login.size() <= 1024U &&
            result_.accountSettings.nodeName.size() <= 1024U && result_.accountSettings.password.size() <= 1024U;
    }
    bool nodeNameUpdateValid() const
    {
        const bool withoutCredentials = loginCount_ == 0U && passwordCount_ == 0U;
        const bool sameAccountWithoutPassword = loginCount_ == 1U && passwordCount_ == 1U &&
            !result_.accountSettings.login.empty() && result_.accountSettings.password.empty();
        return (withoutCredentials || sameAccountWithoutPassword) && nodeNameCount_ == 1U &&
            !result_.accountSettings.nodeName.empty() && result_.accountSettings.nodeName.size() <= 1024U;
    }
    bool embeddedAccountNodeNameUpdate() const { return embeddedAccountNodeNameUpdate_; }
private:
    bool fail(const char* text)
    {
        if (result_.parseError.empty()) result_.parseError = text;
        return false;
    }
    void whitespace()
    {
        while (position_ < input_.size())
        {
            const char c = input_[position_];
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n') break;
            ++position_;
        }
    }
    bool consume(char c)
    {
        if (position_ >= input_.size() || input_[position_] != c) return fail("нарушена структура JSON");
        ++position_;
        return true;
    }
    static int hex(char c)
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }
    bool quad(std::uint32_t& cp)
    {
        if (position_ + 4U > input_.size()) return fail("неполная Unicode-последовательность");
        cp = 0;
        for (unsigned i=0; i<4U; ++i)
        {
            int d=hex(input_[position_++]);
            if (d<0) return fail("неверная Unicode-последовательность");
            cp=(cp<<4U)|static_cast<std::uint32_t>(d);
        }
        return true;
    }
    static void utf8(std::string& out, std::uint32_t cp)
    {
        if (cp<=0x7FU) out.push_back(static_cast<char>(cp));
        else if (cp<=0x7FFU) {
            out.push_back(static_cast<char>(0xC0U|(cp>>6U)));
            out.push_back(static_cast<char>(0x80U|(cp&0x3FU)));
        } else if (cp<=0xFFFFU) {
            out.push_back(static_cast<char>(0xE0U|(cp>>12U)));
            out.push_back(static_cast<char>(0x80U|((cp>>6U)&0x3FU)));
            out.push_back(static_cast<char>(0x80U|(cp&0x3FU)));
        } else {
            out.push_back(static_cast<char>(0xF0U|(cp>>18U)));
            out.push_back(static_cast<char>(0x80U|((cp>>12U)&0x3FU)));
            out.push_back(static_cast<char>(0x80U|((cp>>6U)&0x3FU)));
            out.push_back(static_cast<char>(0x80U|(cp&0x3FU)));
        }
    }
    bool string(std::string& out)
    {
        if (!consume('"')) return false;
        out.clear();
        while (position_<input_.size())
        {
            unsigned char c=static_cast<unsigned char>(input_[position_++]);
            if (c=='"') return true;
            if (c<0x20U) return fail("управляющий символ внутри JSON-строки");
            if (c!='\\') out.push_back(static_cast<char>(c));
            else {
                if (position_>=input_.size()) return fail("неполная escape-последовательность");
                char e=input_[position_++];
                switch(e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp=0;
                    if (!quad(cp)) return false;
                    if (cp>=0xD800U && cp<=0xDBFFU) {
                        if (position_+2U>input_.size() || input_[position_]!='\\' || input_[position_+1U]!='u')
                            return fail("неполная пара Unicode-суррогатов");
                        position_+=2U;
                        std::uint32_t low=0;
                        if (!quad(low)) return false;
                        if (low<0xDC00U || low>0xDFFFU) return fail("неверная пара Unicode-суррогатов");
                        cp=0x10000U+((cp-0xD800U)<<10U)+(low-0xDC00U);
                    } else if (cp>=0xDC00U && cp<=0xDFFFU)
                        return fail("одиночный младший Unicode-суррогат");
                    utf8(out,cp);
                    break;
                }
                default: return fail("неизвестная escape-последовательность");
                }
            }
            if (out.size()>ЛимитСтрока) return fail("превышена допустимая длина JSON-строки");
        }
        return fail("незакрытая JSON-строка");
    }
    bool number()
    {
        if (position_<input_.size() && input_[position_]=='-') ++position_;
        if (position_>=input_.size()) return fail("неверное JSON-число");
        if (input_[position_]=='0') {
            ++position_;
            if (position_<input_.size() && input_[position_]>='0' && input_[position_]<='9')
                return fail("ведущий ноль в JSON-числе");
        } else {
            if (input_[position_]<'1' || input_[position_]>'9') return fail("неверное JSON-число");
            while (position_<input_.size() && input_[position_]>='0' && input_[position_]<='9') ++position_;
        }
        if (position_<input_.size() && input_[position_]=='.') {
            ++position_; std::size_t start=position_;
            while (position_<input_.size() && input_[position_]>='0' && input_[position_]<='9') ++position_;
            if (start==position_) return fail("неверная дробная часть JSON-числа");
        }
        if (position_<input_.size() && (input_[position_]=='e' || input_[position_]=='E')) {
            ++position_;
            if (position_<input_.size() && (input_[position_]=='+' || input_[position_]=='-')) ++position_;
            std::size_t start=position_;
            while (position_<input_.size() && input_[position_]>='0' && input_[position_]<='9') ++position_;
            if (start==position_) return fail("неверная экспонента JSON-числа");
        }
        return true;
    }
    bool literal(const char* word)
    {
        std::string_view w(word);
        if (input_.substr(position_,w.size())!=w) return fail("неверное значение JSON");
        position_+=w.size(); return true;
    }
    bool value(const std::string& key, std::size_t depth, bool rootCommandType, bool settingsItem, bool allowLog, const std::string& path)
    {
        whitespace();
        const std::size_t valueStart = position_;
        if (!valueImpl(key, depth, rootCommandType, settingsItem, allowLog, path)) return false;
        if (секретноеПоле(key)) secretRanges_.emplace_back(valueStart, position_);
        return true;
    }
    bool valueImpl(const std::string& key, std::size_t depth, bool rootCommandType, bool settingsItem, bool allowLog, const std::string& path)
    {
        if (depth>ЛимитГлубина) return fail("превышена допустимая глубина JSON");
        if (++nodes_>ЛимитУзлы) return fail("превышено допустимое число элементов JSON");
        whitespace();
        if (position_>=input_.size()) return fail("неожиданный конец JSON");
        char c=input_[position_];
        if (c=='"') {
            std::string s;
            const std::size_t rawStringStart = position_;
            if (!string(s)) return false;
            if (path == "settings.account") {
                CorLinkIncomingMessage embedded;
                const std::string wrapped = "{\"settings\":" + s + "}";
                Parser embeddedParser(wrapped, embedded);
                if (embeddedParser.parse() && embedded.accountSettings.present) {
                    loginCount_ += embeddedParser.loginCount_;
                    nodeNameCount_ += embeddedParser.nodeNameCount_;
                    passwordCount_ += embeddedParser.passwordCount_;
                    result_.accountSettings.login = embedded.accountSettings.login;
                    result_.accountSettings.nodeName = embedded.accountSettings.nodeName;
                    result_.accountSettings.password = embedded.accountSettings.password;
                    result_.accountSettings.present = true;
                    embeddedAccountNodeNameUpdate_ = embeddedParser.nodeNameUpdateValid();
                    const std::string sanitizedWrapped = embeddedParser.sanitizedJson();
                    const std::string sanitizedInner = sanitizedWrapped.substr(12U, sanitizedWrapped.size() - 13U);
                    std::string encoded;
                    encoded.reserve(sanitizedInner.size() + 8U);
                    for (const char ch : sanitizedInner) {
                        if (ch == '\\' || ch == '"') { encoded.push_back('\\'); encoded.push_back(ch); }
                        else if (ch == '\b') encoded += "\\b";
                        else if (ch == '\f') encoded += "\\f";
                        else if (ch == '\n') encoded += "\\n";
                        else if (ch == '\r') encoded += "\\r";
                        else if (ch == '\t') encoded += "\\t";
                        else encoded.push_back(ch);
                    }
                    std::string replacement = "\"";
                    replacement += encoded;
                    replacement += "\"";
                    secretStringOverrides_.push_back({rawStringStart, {position_, replacement}});
                }
                else
                {
                    secretStringOverrides_.push_back({rawStringStart, {position_, "\"****\""}});
                }
            }
            if (path == "settings.account.login" || path == "settings.login" ||
                path == "settings.account.account_login" || path == "settings.account_login") {
                if (++loginCount_ != 1U) return fail("повторяется поле login учётной записи");
                result_.accountSettings.login = s;
            }
            else if (path == "settings.account.node_name" || path == "settings.node_name") {
                if (++nodeNameCount_ != 1U) return fail("повторяется поле node_name учётной записи");
                result_.accountSettings.nodeName = s;
            }
            else if (path == "settings.account.password" || path == "settings.password") {
                if (++passwordCount_ != 1U) return fail("повторяется поле password учётной записи");
                result_.accountSettings.password = s;
            }
            if (allowLog && !секретноеПоле(key) && безопасноеЗначение(s)) {
                if (rootCommandType) result_.commandType=s;
                else if (полеКоманды(key) || settingsItem)
                    result_.commands.emplace_back(settingsItem ? "settings_requested" : key,s);
            }
            return true;
        }
        if (c=='{') {
            if (path == "settings" || path == "settings.account") result_.accountSettings.present = true;
            ++position_; whitespace();
            if (position_<input_.size() && input_[position_]=='}') { ++position_; return true; }
            while (position_<input_.size()) {
                std::string child;
                if (!string(child)) return false;
                whitespace(); if (!consume(':')) return false;
                const std::string childPath = path.empty() ? child : path + "." + child;
                if (!value(child,depth+1U,child=="command_type" && depth==0U,false,allowLog && !секретноеПоле(child),childPath)) return false;
                whitespace();
                if (position_<input_.size() && input_[position_]=='}') { ++position_; return true; }
                if (!consume(',')) return false;
                whitespace();
            }
            return fail("незакрытый JSON-объект");
        }
        if (c=='[') {
            ++position_; whitespace();
            if (position_<input_.size() && input_[position_]==']') { ++position_; return true; }
            while (position_<input_.size()) {
                bool category=(key=="settings_requested" && !секретноеПоле(key));
                if (!value(category ? key : "",depth+1U,false,category,allowLog && !секретноеПоле(key),path)) return false;
                whitespace();
                if (position_<input_.size() && input_[position_]==']') { ++position_; return true; }
                if (!consume(',')) return false;
                whitespace();
            }
            return fail("незакрытый JSON-массив");
        }
        if (c=='t') return literal("true");
        if (c=='f') return literal("false");
        if (c=='n') return literal("null");
        if (c=='-' || (c>='0' && c<='9')) return number();
        return fail("недопустимый символ в JSON");
    }
    std::string_view input_;
    CorLinkIncomingMessage& result_;
    std::size_t position_=0;
    std::size_t nodes_=0;
    unsigned loginCount_=0;
    unsigned nodeNameCount_=0;
    unsigned passwordCount_=0;
    std::vector<std::pair<std::size_t, std::size_t>> secretRanges_;
    std::vector<std::pair<std::size_t, std::pair<std::size_t, std::string>>> secretStringOverrides_;
    bool embeddedAccountNodeNameUpdate_ = false;
};
} // namespace
CorLinkIncomingMessage dispatchCorLinkIncomingMessage(const std::string& json)
{
    CorLinkIncomingMessage result;
    Parser parser(json,result);
    if (!parser.parse()) return result;
    result.validJson=true;
    result.sanitizedJson = parser.sanitizedJson();
    result.knownCommand=известнаяКоманда(result.commandType);
    if (result.commandType == "set_settings")
    {
        result.accountSettings.valid = result.accountSettings.present && parser.accountSettingsValid();
        result.accountSettings.nodeNameOnly = result.accountSettings.present && parser.nodeNameUpdateValid();
    }
    if (result.commandType == "get_events")
    {
        const std::string::size_type key = json.find("\"count\"");
        if (key != std::string::npos)
        {
            const auto colon = json.find(':', key);
            if (colon != std::string::npos)
            {
                std::size_t pos = colon + 1U;
                while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
                std::size_t value = 0;
                bool found = false;
                while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
                {
                    found = true;
                    value = std::min<std::size_t>(200U, value * 10U + static_cast<unsigned>(json[pos] - '0'));
                    ++pos;
                }
                if (found) result.eventCount = value;
            }
        }
    }
    if (result.commandType == "get_settings")
    {
        for (const auto& item : result.commands)
        {
            if (item.first == "settings_requested" && item.second == "account")
                result.requestsAccountSettings = true;
            if (item.first == "settings_requested" && item.second == "test")
                result.requestsTestSettings = true;
        }
    }
    return result;
}
} // namespace chzdr
