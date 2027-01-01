#include "terminal_ui.hpp"

#include "device_identity.hpp"
#include "control_ipc.hpp"
#include "system_info.hpp"

#include <ncursesw/curses.h>

#include <algorithm>
#include <array>
#include <clocale>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <climits>
#include <vector>
#include <string>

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

struct UiSnapshot
{
    DeviceIdentityResult identity;
    SystemSnapshot system;
};

// Порядок и названия разделов повторяют меню исходного COR-Bridge.
const std::array<const char*, 8> kMenuItems = {
    "Учётная запись",
    "Сетевые настройки",
    "Wi-Fi",
    "Modbus",
    "Пользователь",
    "Система",
    "Диагностика",
    "Выйти"
};

UiSnapshot collectUiSnapshot()
{
    UiSnapshot snapshot;
    snapshot.identity = readDeviceIdentity();
    snapshot.system = collectSystemSnapshot();
    return snapshot;
}

void addText(int row, int column, const char* format, ...)
{
    if (row < 0 || row >= LINES || column < 0 || column >= COLS)
    {
        return;
    }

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
        mvaddstr(row, column, "[UTF-8 error]");
        return;
    }

    const int available = std::max(0, COLS - column - 1);
    if (available > 0)
    {
        mvaddnwstr(row, column, wide.data(), available);
    }
}

std::string formatTraffic(std::uint64_t bytes)
{
    constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;
    constexpr std::uint64_t kGiB = 1024ULL * kMiB;
    char value[32]{};
    if (bytes >= kGiB)
    {
        std::snprintf(value, sizeof(value), "%.1f ГиБ",
                      static_cast<double>(bytes) / static_cast<double>(kGiB));
    }
    else if (bytes >= kMiB)
    {
        std::snprintf(value, sizeof(value), "%.1f МиБ",
                      static_cast<double>(bytes) / static_cast<double>(kMiB));
    }
    else
    {
        std::snprintf(value, sizeof(value), "%llu КБ",
                      static_cast<unsigned long long>(bytes / 1024ULL));
    }
    return value;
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
    addText(1, std::max(30, width - 36), " Connected Hub / %s ", title);
    attroff(A_BOLD);
    mvhline(height - 3, 1, ACS_HLINE, width - 2);

    attron(COLOR_PAIR(kColorSelected) | A_BOLD);
    addText(height - 2, 2, " F1 - Помощь   F5 - Обновить   ENTER - Выбрать   ESC - Назад   F10 - Выход ");
    attroff(A_BOLD);
    refresh();
}

void drawMenu(int selected, const UiSnapshot& info)
{
    drawFrame("ГЛАВНОЕ МЕНЮ");

    attron(COLOR_PAIR(kColorHeader) | A_BOLD);
    addText(4, 4, "УПРАВЛЕНИЕ ШЛЮЗОМ");
    attroff(A_BOLD);

    addText(6, 4, "Узел: %s", info.system.hostname.c_str());
    addText(7, 4, "Device ID: %s",
            info.identity.success ? info.identity.deviceId.c_str() : "ошибка идентификации");

    for (std::size_t i = 0; i < kMenuItems.size(); ++i)
    {
        if (i == 7)
        {
            attron(COLOR_PAIR(kColorHeader));
            mvhline(17, 3, ACS_HLINE, std::max(1, COLS - 6));
            attroff(COLOR_PAIR(kColorHeader));
        }

        const int row = (i == 7) ? 18 : 10 + static_cast<int>(i);
        if (static_cast<int>(i) == selected)
        {
            attron(COLOR_PAIR(kColorSelected) | A_BOLD);
            addText(row, 6, "> %-34s", kMenuItems[i]);
            attroff(A_BOLD);
        }
        else
        {
            addText(row, 6, "  %-34s", kMenuItems[i]);
        }
    }

    attron(COLOR_PAIR(kColorHeader));
    addText(LINES - 5, 4, "Состояние интерфейса: ГОТОВ");
    attroff(COLOR_PAIR(kColorHeader));
    refresh();
}

void drawSystem(const UiSnapshot& info)
{
    const auto& system = info.system;
    drawFrame("СИСТЕМА");

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    addText(4, 3, "АППАРАТНАЯ ПЛАТФОРМА");
    attroff(A_BOLD);
    addText(5, 4, "Модель платы   : %s", system.boardModel.c_str());
    addText(6, 4, "Совместимость  : %s", system.boardCompatible.c_str());
    addText(7, 4, "Device ID      : %s",
            info.identity.success ? info.identity.deviceId.c_str() : "ОШИБКА ИДЕНТИФИКАЦИИ");

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    addText(9, 3, "ОПЕРАЦИОННАЯ СИСТЕМА");
    attroff(A_BOLD);
    addText(10, 4, "Имя узла       : %s", system.hostname.c_str());
    addText(11, 4, "Дистрибутив    : %s", system.operatingSystem.c_str());
    addText(12, 4, "Ядро           : %s", system.kernel.c_str());
    addText(13, 4, "Архитектура    : %s", system.architecture.c_str());

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    addText(15, 3, "РЕСУРСЫ И ВРЕМЯ РАБОТЫ");
    attroff(A_BOLD);
    addText(16, 4, "Процессоры     : %s", system.cpuCores.c_str());
    addText(17, 4, "ОЗУ            : %s", system.memory.c_str());
    addText(18, 4, "Корневая ФС    : %s", system.rootStorage.c_str());
    addText(19, 4, "Время работы   : %s", system.uptime.c_str());
    addText(20, 4, "Load average   : %s", system.loadAverage.c_str());
    refresh();
}

void drawDiagnostics(const UiSnapshot& info)
{
    const auto& system = info.system;
    drawFrame("ДИАГНОСТИКА");

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    addText(4, 3, "СЕТЕВАЯ КОНФИГУРАЦИЯ (ТОЛЬКО ЧТЕНИЕ)");
    attroff(A_BOLD);
    addText(5, 4, "Шлюз по умолчанию : %s", system.defaultGateway.c_str());

    std::string dns = system.dnsServers.empty() ? "Не обнаружены" : "";
    for (const auto& server : system.dnsServers)
    {
        if (!dns.empty())
        {
            dns += ", ";
        }
        dns += server;
    }
    addText(6, 4, "DNS               : %s", dns.c_str());

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    addText(8, 3, "СЕТЕВЫЕ ИНТЕРФЕЙСЫ");
    attroff(A_BOLD);
    addText(9, 4, "%-12s %-6s %-22s %s", "ИНТЕРФЕЙС", "LINK", "IPv4", "RX / TX");

    if (system.interfaces.empty())
    {
        attron(COLOR_PAIR(kColorWarning));
        addText(11, 4, "Сведения об интерфейсах недоступны.");
        attroff(COLOR_PAIR(kColorWarning));
    }
    else
    {
        int row = 10;
        for (const auto& interface : system.interfaces)
        {
            if (row >= LINES - 5)
            {
                break;
            }
            const int color = interface.state == "UP" ? kColorGood : kColorWarning;
            attron(COLOR_PAIR(color));
            addText(row++, 4, "%-12s %-6s %-22s %s/%s",
                    interface.name.c_str(),
                    interface.state.c_str(),
                    interface.ipv4.empty() ? "-" : interface.ipv4.c_str(),
                    formatTraffic(interface.rxBytes).c_str(),
                    formatTraffic(interface.txBytes).c_str());
            attroff(COLOR_PAIR(color));
        }
    }

    attron(COLOR_PAIR(kColorWarning));
    addText(LINES - 5, 4, "Проверки DNS/маршрутов/связи с COR-Link будут добавлены отдельно.");
    attroff(COLOR_PAIR(kColorWarning));
    refresh();
}

void drawAccount()
{
    drawFrame("УЧЁТНАЯ ЗАПИСЬ COR-LINK");

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    addText(4, 3, "СВЯЗЬ С ФОНОВЫМ ДЕМОНОМ");
    attroff(A_BOLD);

    const auto ipc = queryControlStatus();
    if (ipc.success)
    {
        attron(COLOR_PAIR(kColorGood) | A_BOLD);
        addText(6, 4, "IPC: ДОСТУПЕН");
        attroff(A_BOLD);
        addText(8, 4, "Состояние демона: %s", ipc.status.c_str());
    }
    else
    {
        attron(COLOR_PAIR(kColorError) | A_BOLD);
        addText(6, 4, "IPC: НЕТ СОЕДИНЕНИЯ");
        attroff(A_BOLD);
        addText(8, 4, "%s", ipc.error.c_str());
        attron(COLOR_PAIR(kColorWarning));
        addText(10, 4, "Запустите chzdr-bridge от того же пользователя, что и UI.");
        attroff(COLOR_PAIR(kColorWarning));
    }

    attron(COLOR_PAIR(kColorHeader));
    addText(13, 4, "Локальный канал: /tmp/chzdr-bridge.sock");
    addText(14, 4, "Права доступа: UID клиента должен совпадать с UID демона.");
    attroff(COLOR_PAIR(kColorHeader));
    attron(A_BOLD);
    addText(17, 4, "A — настроить COR-Link / выполнить авторизацию");
    attroff(A_BOLD);
    addText(19, 4, "Пароль вводится скрыто и не записывается на диск.");
    refresh();
}

void wipeSecret(std::string& value)
{
    volatile char* data = value.empty() ? nullptr : &value[0];
    for (std::size_t i = 0; i < value.size(); ++i) data[i] = 0;
    value.clear();
}

bool promptInput(const char* label, std::string& value, bool masked)
{
    value.clear();
    value.reserve(1024);
    std::vector<int> displayWidths;
    drawFrame("НАСТРОЙКА COR-LINK");
    addText(6, 4, "%s", label);
    addText(9, 4, "ENTER — подтвердить, ESC — отменить");
    move(7, 4);
    curs_set(1);
    refresh();

    while (true)
    {
        wint_t input = 0;
        const int keyType = get_wch(&input);
        if (keyType == ERR) continue;

        if (keyType == OK && input == 27)
        {
            wipeSecret(value);
            curs_set(0);
            return false;
        }
        if (keyType == OK && (input == L'\n' || input == L'\r'))
        {
            curs_set(0);
            return true;
        }
        if ((keyType == KEY_CODE_YES && input == KEY_BACKSPACE) ||
            (keyType == OK && (input == 127 || input == 8)))
        {
            if (!value.empty() && !displayWidths.empty())
            {
                std::size_t start = value.size() - 1;
                while (start > 0 &&
                       (static_cast<unsigned char>(value[start]) & 0xc0U) == 0x80U)
                    --start;
                for (std::size_t i = start; i < value.size(); ++i) value[i] = 0;
                value.resize(start);

                int y = 7, x = 4;
                getyx(stdscr, y, x);
                const int width = displayWidths.back();
                displayWidths.pop_back();
                const int newX = std::max(4, x - width);
                mvhline(y, newX, ' ', width);
                move(y, newX);
            }
            continue;
        }
        if (keyType != OK || !std::iswprint(input)) continue;

        char encoded[MB_LEN_MAX]{};
        std::mbstate_t state{};
        const std::size_t length = std::wcrtomb(encoded, static_cast<wchar_t>(input), &state);
        if (length == static_cast<std::size_t>(-1) || value.size() + length > 1024)
            continue;

        value.append(encoded, length);
        const int width = masked ? 1 :
            std::max(1, ::wcwidth(static_cast<wchar_t>(input)));
        displayWidths.push_back(width);
        if (masked) addch('*');
        else
        {
            const wchar_t displayChar = static_cast<wchar_t>(input);
            addnwstr(&displayChar, 1);
        }
    }
}

void runAccountForm()
{
    chzdr::ControlIpcAuthRequest request;
    if (!promptInput("Email COR-Link:", request.email, false)) return;
    if (!promptInput("Пароль COR-Link:", request.password, true))
    {
        wipeSecret(request.password);
        return;
    }
    if (!promptInput("Имя узла:", request.nodeName, false))
    {
        wipeSecret(request.password);
        return;
    }

    const auto result = chzdr::submitControlAuth(request);
    wipeSecret(request.password);
    wipeSecret(request.email);
    wipeSecret(request.nodeName);

    drawFrame("РЕЗУЛЬТАТ АВТОРИЗАЦИИ");
    if (result.success)
    {
        attron(COLOR_PAIR(kColorGood) | A_BOLD);
        addText(7, 4, "Запрос передан демону.");
        attroff(A_BOLD);
        addText(9, 4, "%s", result.status.c_str());
    }
    else
    {
        attron(COLOR_PAIR(kColorError) | A_BOLD);
        addText(7, 4, "Не удалось передать данные авторизации.");
        attroff(A_BOLD);
        addText(9, 4, "%s", result.error.c_str());
    }
    addText(13, 4, "Нажмите любую клавишу для возврата.");
    refresh();
    (void)getch();
}

void drawPlaceholder(const char* title)
{
    drawFrame(title);
    attron(COLOR_PAIR(kColorWarning) | A_BOLD);
    addText(7, 4, "РАЗДЕЛ ЕЩЁ НЕ РЕАЛИЗОВАН");
    attroff(A_BOLD);
    addText(9, 4, "Этот экран будет подключён на следующем этапе разработки.");
    refresh();
}

void drawHelp()
{
    drawFrame("ПОМОЩЬ");
    addText(5, 4, "СТРЕЛКИ ВВЕРХ/ВНИЗ  Перемещение по меню");
    addText(7, 4, "ENTER               Открыть выбранный раздел");
    addText(9, 4, "ESC                 Вернуться в главное меню");
    addText(11, 4, "F1                  Эта справка");
    addText(13, 4, "F5                  Обновить системные сведения");
    addText(15, 4, "F10                 Завершить работу интерфейса");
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
    UiSnapshot info = collectUiSnapshot();

    while (running)
    {
        if (!terminalIsLargeEnough())
        {
            erase();
            addText(0, 0, "Требуется размер терминала не менее 80x24. Текущий: %dx%d",
                    COLS, LINES);
            addText(2, 0, "Увеличьте окно терминала и нажмите любую клавишу.");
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
            drawAccount();
        }
        else if (screen == 5)
        {
            drawSystem(info);
        }
        else if (screen == 6)
        {
            drawDiagnostics(info);
        }
        else
        {
            drawPlaceholder(kMenuItems[static_cast<std::size_t>(screen)]);
        }

        const int key = getch();
        if (screen == 0 && (key == 'a' || key == 'A'))
        {
            runAccountForm();
            continue;
        }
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
                if (selected == 7)
                {
                    running = false;
                }
                else
                {
                    screen = selected;
                    info = collectUiSnapshot();
                }
            }
            break;
        case KEY_F(1):
            drawHelp();
            (void)getch();
            break;
        case KEY_F(5):
            info = collectUiSnapshot();
            break;
        case 27:
            if (screen != -1)
            {
                screen = -1;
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
    }

    endwin();
    return 0;
}

} // namespace chzdr
