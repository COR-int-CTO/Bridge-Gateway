#include "system_info.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace
{

void require(bool condition, const std::string& message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

} // namespace

int main()
{
    try
    {
        const auto snapshot = chzdr::collectSystemSnapshot();

        require(!snapshot.hostname.empty(), "Имя узла не должно быть пустым");
        require(!snapshot.kernel.empty(), "Информация о ядре не должна быть пустой");
        require(!snapshot.architecture.empty(), "Архитектура не должна быть пустой");

        std::cout << "Сбор системной информации выполнен" << std::endl;
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Ошибка теста system_info: " << error.what() << std::endl;
        return 1;
    }
}
