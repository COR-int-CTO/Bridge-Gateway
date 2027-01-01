#include "terminal_ui.hpp"

#include "device_identity.hpp"

#include <arpa/inet.h>
#include <ncursesw/curses.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <clocale>
#include <cstdio>
#include <cstdarg>
#include <cwchar>
#include <cstdlib>
#include <string>
#include <vector>

namespace chzdr
{
namespace
{

constexpr int kColorBase = 1;
constexpr int kColorHeader = 2;
constexpr int kColorSelected = 3;
constexpr int kColorGood = 4;
constexpr int kColorWarning = 5;
constexpr int kColorError = 6;

struct InterfaceInfo
{
    std::string name;
    std::string address;
};

struct SystemInfo
{
    DeviceIdentityResult identity;
    std::string platform;
    std::string hostname;
    std::vector<InterfaceInfo> interfaces;
};

const std::array<const char*, 8> kMenuItems = {
    "Состояние шлюза",
    "Авторизация COR-Link",
    "Сетевые настройки",
    "Подключения к серверам",
    "Настройка RS485",
    "Диагностика",
    "Журнал событий",
    "Системная информация"
};

SystemInfo collectSystemInfo()
{
    SystemInfo info;
    info.identity = readDeviceIdentity();

    utsname system{};
    if (uname(&system) == 0)
    {
        info.platform = std::string(system.machine) + " / " + system.sysname
                      + " " + system.release;
    }
    else
    {
        info.platform = "Недоступно";
    }

    std::array<char, 256> hostname{};
    if (gethostname(hostname.data(), hostname.size() - 1) == 0)
    {
        info.hostname = hostname.data();
    }
    else
    {
        info.hostname = "не определено";
    }

    ifaddrs* addresses = nullptr;
    if (getifaddrs(&addresses) == 0)
    {
        for (const ifaddrs* current = addresses; current != nullptr;
             current = current->ifa_next)
        {
            if (current->ifa_addr == nullptr ||
                current->ifa_addr->sa_family != AF_INET ||
                (current->ifa_flags & IFF_UP) == 0 ||
                (current->ifa_flags & IFF_LOOPBACK) != 0)
            {
                continue;
            }

            char address[INET_ADDRSTRLEN]{};
            const auto* ipv4 =
                reinterpret_cast<const sockaddr_in*>(current->ifa_addr);
            if (inet_ntop(AF_INET, &ipv4->sin_addr, address, sizeof(address)))
            {
                info.interfaces.push_back({current->ifa_name, address});
            }
        }
        freeifaddrs(addresses);
    }

    return info;
}


void addText(int row, int column, const char* format, ...)
{
    std::array<char, 1024> utf8{};
    va_list args;
    va_start(args, format);
    const int written = std::vsnprintf(utf8.data(), utf8.size(), format, args);
    va_end(args);

    if (written < 0)
    {
        return;
    }

    std::array<wchar_t, 1024> wide{};
    std::mbstate_t state{};
    const char* source = utf8.data();
    const std::size_t converted =
        std::mbsrtowcs(wide.data(), &source, wide.size() - 1, &state);

    if (converted == static_cast<std::size_t>(-1))
    {
        // При ошибке преобразования не передаём повреждённую строку в ncurses.
        mvaddstr(row, column, "[UTF-8 error]");
        return;
    }

    const int available = std::max(0, COLS - column - 1);
    if (available > 0)
    {
        mvaddnwstr(row, column, wide.data(), available);
    }
}

void initializeColors()
{
    start_color();
    use_default_colors();
    init_pair(kColorBase, COLOR_WHITE, COLOR_BLUE);
    init_pair(kColorHeader, COLOR_CYAN, COLOR_BLUE);
    init_pair(kColorSelected, COLOR_YELLOW, COLOR_BLUE);
    init_pair(kColorGood, COLOR_GREEN, COLOR_BLUE);
    init_pair(kColorWarning, COLOR_YELLOW, COLOR_BLUE);
    init_pair(kColorError, COLOR_RED, COLOR_BLUE);
    bkgd(COLOR_PAIR(kColorBase));
}

void drawFrame(const char* title)
{
    const int height = LINES;
    const int width = COLS;

    attron(COLOR_PAIR(kColorBase));
    erase();
    box(stdscr, 0, 0);

    attron(COLOR_PAIR(kColorHeader) | A_BOLD);
    mvhline(2, 1, ACS_HLINE, width - 2);
    addText(1, 2, " CHZDR-BRIDGE  v0.2.1 ");
    mvprintw(1, std::max(30, width - 36), " Connected Hub / %s ", title);
    attroff(A_BOLD);
    mvhline(height - 3, 1, ACS_HLINE, width - 2);

    attron(COLOR_PAIR(kColorSelected) | A_BOLD);
    mvprintw(height - 2, 2, " F1 - Помощь   ENTER - Выбрать   ESC - Назад   F10 - Выход ");
    attroff(A_BOLD);
    refresh();
}

void drawStatus(const SystemInfo& info)
{
    drawFrame("СОСТОЯНИЕ");

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    mvprintw(4, 3, "АППАРАТНАЯ ИДЕНТИФИКАЦИЯ");
    attroff(A_BOLD);
    mvprintw(6, 4, "Device ID :");
    if (info.identity.success)
    {
        attron(COLOR_PAIR(kColorGood) | A_BOLD);
        mvprintw(6, 18, "%s", info.identity.deviceId.c_str());
        attroff(A_BOLD);
    }
    else
    {
        attron(COLOR_PAIR(kColorError) | A_BOLD);
        mvprintw(6, 18, "ОШИБКА: %s", info.identity.error.c_str());
        attroff(A_BOLD);
    }

    mvprintw(7, 4, "Узел      : %s", info.hostname.c_str());
    mvprintw(8, 4, "Платформа : %s", info.platform.c_str());

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    mvprintw(11, 3, "СЕТЕВЫЕ ИНТЕРФЕЙСЫ");
    attroff(A_BOLD);

    if (info.interfaces.empty())
    {
        attron(COLOR_PAIR(kColorWarning));
        mvprintw(13, 4, "Нет активных IPv4-интерфейсов (кроме loopback)");
        attroff(COLOR_PAIR(kColorWarning));
    }
    else
    {
        int row = 13;
        for (const auto& interface : info.interfaces)
        {
            if (row >= LINES - 5)
            {
                break;
            }
            attron(COLOR_PAIR(kColorGood));
            mvprintw(row++, 4, "%-12s %s",
                     interface.name.c_str(), interface.address.c_str());
            attroff(COLOR_PAIR(kColorGood));
        }
    }

    attron(COLOR_PAIR(kColorWarning));
    mvprintw(LINES - 5, 4,
             "COR-Link: состояние подключения будет добавлено после реализации клиента");
    attroff(COLOR_PAIR(kColorWarning));
    refresh();
}

void drawInformation(const SystemInfo& info)
{
    drawFrame("СИСТЕМА");
    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    mvprintw(4, 3, "СИСТЕМНАЯ ИНФОРМАЦИЯ");
    attroff(A_BOLD);
    mvprintw(6, 4, "Имя узла       : %s", info.hostname.c_str());
    mvprintw(7, 4, "Платформа      : %s", info.platform.c_str());
    mvprintw(8, 4, "Версия         : 0.2.1");
    mvprintw(9, 4, "Интерфейс      : DOS-подобная текстовая консоль");
    mvprintw(10, 4, "Терминал       : %s", getenv("TERM") ? getenv("TERM") : "не определён");
    mvprintw(12, 4, "Аппаратный ID  : %s",
             info.identity.success ? info.identity.deviceId.c_str() : "недоступен");
    refresh();
}

void drawPlaceholder(const char* title)
{
    drawFrame(title);
    attron(COLOR_PAIR(kColorWarning) | A_BOLD);
    mvprintw(7, 4, "РАЗДЕЛ ЕЩЁ НЕ РЕАЛИЗОВАН");
    attroff(A_BOLD);
    mvprintw(9, 4, "Этот экран будет подключён на следующем этапе разработки.");
    refresh();
}

void drawHelp()
{
    drawFrame("ПОМОЩЬ");
    mvprintw(5, 4, "СТРЕЛКИ ВВЕРХ/ВНИЗ  Перемещение по меню");
    mvprintw(7, 4, "ENTER               Открыть выбранный раздел");
    mvprintw(9, 4, "ESC                 Вернуться в главное меню");
    mvprintw(11, 4, "F1                  Эта справка");
    mvprintw(13, 4, "F10                 Завершить работу интерфейса");
    refresh();
}

void drawMenu(int selected, const SystemInfo& info)
{
    drawFrame("ГЛАВНОЕ МЕНЮ");

    attron(COLOR_PAIR(kColorHeader) | A_BOLD);
    mvprintw(4, 4, "УПРАВЛЕНИЕ ШЛЮЗОМ");
    attroff(A_BOLD);

    mvprintw(6, 4, "Узел: %s", info.hostname.c_str());
    mvprintw(7, 4, "Device ID: %s",
             info.identity.success ? info.identity.deviceId.c_str() : "ошибка идентификации");

    for (std::size_t i = 0; i < kMenuItems.size(); ++i)
    {
        const int row = 10 + static_cast<int>(i);
        if (static_cast<int>(i) == selected)
        {
            attron(COLOR_PAIR(kColorSelected) | A_BOLD);
            mvprintw(row, 6, "> %-34s", kMenuItems[i]);
            attroff(A_BOLD);
        }
        else
        {
            mvprintw(row, 6, "  %-34s", kMenuItems[i]);
        }
    }

    attron(COLOR_PAIR(kColorHeader));
    mvprintw(LINES - 5, 4, "Состояние интерфейса: ГОТОВ");
    attroff(COLOR_PAIR(kColorHeader));
    refresh();
}

bool terminalIsLargeEnough()
{
    return LINES >= 24 && COLS >= 80;
}

} // namespace

int runTerminalUi()
{
    std::setlocale(LC_ALL, "");
    initscr();
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);
    initializeColors();

    bool running = true;
    int selected = 0;
    int screen = -1;
    SystemInfo info = collectSystemInfo();

    while (running)
    {
        if (!terminalIsLargeEnough())
        {
            erase();
            mvprintw(0, 0, "Требуется размер терминала не менее 80x24. Текущий: %dx%d",
                     COLS, LINES);
            mvprintw(2, 0, "Увеличьте окно терминала и нажмите любую клавишу.");
            refresh();
            const int key = getch();
            if (key == KEY_F(10))
            {
                running = false;
            }
            continue;
        }

        if (screen == -1)
        {
            drawMenu(selected, info);
        }
        else if (screen == 0)
        {
            drawStatus(info);
        }
        else if (screen == 7)
        {
            drawInformation(info);
        }
        else
        {
            drawPlaceholder(kMenuItems[static_cast<std::size_t>(screen)]);
        }

        const int key = getch();
        switch (key)
        {
        case KEY_UP:
            if (screen == -1)
            {
                selected = (selected + static_cast<int>(kMenuItems.size()) - 1) %
                           static_cast<int>(kMenuItems.size());
            }
            break;
        case KEY_DOWN:
            if (screen == -1)
            {
                selected = (selected + 1) % static_cast<int>(kMenuItems.size());
            }
            break;
        case '\n':
        case '\r':
        case KEY_ENTER:
            if (screen == -1)
            {
                screen = selected;
                info = collectSystemInfo();
            }
            break;
        case KEY_F(1):
            screen = 100;
            drawHelp();
            (void)getch();
            screen = -1;
            break;
        case 27:
            if (screen != -1)
            {
                screen = -1;
            }
            else
            {
                running = false;
            }
            break;
        case KEY_F(10):
            running = false;
            break;
        case KEY_RESIZE:
            clear();
            break;
        default:
            break;
        }

        if (screen == 100)
        {
            screen = -1;
        }
    }

    endwin();
    return 0;
}

} // namespace chzdr
