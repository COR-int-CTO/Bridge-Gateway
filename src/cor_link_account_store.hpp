#pragma once
#include <string>
namespace chzdr {
struct CorLinkAccount { std::string email; std::string nodeName; };
// Хранит только несекретные данные учётной записи. Пароль не принимается API.
class CorLinkAccountStore {
public:
    explicit CorLinkAccountStore(std::string directory);
    bool save(const CorLinkAccount& account, std::string* error = nullptr) const;
    bool load(CorLinkAccount& account, std::string* error = nullptr) const;
private:
    std::string directory_;
};
} // namespace chzdr
