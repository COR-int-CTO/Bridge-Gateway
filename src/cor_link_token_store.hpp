#pragma once
#include <string>
namespace chzdr
{
class CorLinkTokenStore
{
public:
    explicit CorLinkTokenStore(std::string directory);
    bool save(const std::string& token, std::string* error = nullptr) const;
    bool load(std::string& token, std::string* error = nullptr) const;
    bool remove(std::string* error = nullptr) const;
private:
    std::string directory_;
};
} // namespace chzdr
