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

// Перезаписывает содержимое строки перед освобождением её логической длины.
void wipeSecret(std::string& value)
{
    volatile unsigned char* data =
        reinterpret_cast<volatile unsigned char*>(value.data());
    const std::size_t length = value.size();
    for (std::size_t i = 0; i < length; ++i)
    {
        data[i] = 0;
    }
    value.clear();
}

void drawAccount(const ControlIpcAccountSnapshot& account, int selected,
                 const std::string& password, const std::string& notice = {})
{
    drawFrame("УЧЁТНАЯ ЗАПИСЬ COR-LINK");
    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    addText(4, 3, "СОСТОЯНИЕ СОЕДИНЕНИЯ");
    attroff(A_BOLD);

    int statusColor = kColorWarning;
    if (account.status == "Подключено к COR-Link") statusColor = kColorGood;
    else if (account.status.find("Ошибка") != std::string::npos ||
             account.status.find("Нет связи") != std::string::npos) statusColor = kColorError;
    else if (account.status.find("Не настроено") != std::string::npos ||
             account.status.find("Требуется пароль") != std::string::npos) statusColor = kColorWarning;

    attron(COLOR_PAIR(statusColor) | A_BOLD);
    addText(6, 5, "[●] %s", account.status.empty() ? "Состояние неизвестно" : account.status.c_str());
    attroff(A_BOLD);

    attron(A_BOLD | COLOR_PAIR(kColorHeader));
    addText(9, 3, "ПАРАМЕТРЫ УЧЁТНОЙ ЗАПИСИ");
    attroff(A_BOLD);

    const int emailColor = selected == 0 ? kColorSelected : kColorBase;
    attron(COLOR_PAIR(emailColor) | (selected == 0 ? A_BOLD : 0));
    addText(11, 5, "%s Email       : %-48s", selected == 0 ? ">" : " ",
            account.email.empty() ? "<не задан>" : account.email.c_str());
    attroff(A_BOLD);

    const int nodeColor = selected == 1 ? kColorSelected : kColorBase;
    attron(COLOR_PAIR(nodeColor) | (selected == 1 ? A_BOLD : 0));
    addText(13, 5, "%s Имя узла    : %-48s", selected == 1 ? ">" : " ",
            account.nodeName.empty() ? "<не задано>" : account.nodeName.c_str());
    attroff(A_BOLD);

    const int passwordColor = selected == 2 ? kColorSelected : kColorBase;
    attron(COLOR_PAIR(passwordColor) | (selected == 2 ? A_BOLD : 0));
    addText(15, 5, "%s Новый пароль: %-48s", selected == 2 ? ">" : " ",
            password.empty()
                ? (account.status.find("Требуется пароль") != std::string::npos ||
                   account.status.find("Не настроено") != std::string::npos
                       ? "<пусто — требуется пароль для входа>"
                       : "<пусто — использовать сохранённый token>")
                : "********");
    attroff(A_BOLD);

    attron(COLOR_PAIR(kColorHeader));
    addText(18, 4, "↑/↓ — выбрать поле   ENTER — изменить поле");
    addText(19, 4, "S — сохранить и подключить   F5 — обновить из демона");
    addText(21, 4, "Пароль не загружается из демона и никогда не сохраняется на диск.");
    attroff(COLOR_PAIR(kColorHeader));
    if (!notice.empty())
    {
        attron(COLOR_PAIR(notice.find("ошиб") != std::string::npos ||
                          notice.find("Не удалось") != std::string::npos
                          ? kColorError : kColorGood));
        addText(20, 4, "%s", notice.c_str());
        attroff(COLOR_PAIR(kColorGood) | COLOR_PAIR(kColorError));
    }
    refresh();
}

bool editAccountField(const char* label, int row, std::string& value, bool masked)
{
    addText(row, 4, "%s", label);
    mvhline(row + 1, 4, ' ', std::max(1, COLS - 8));
    move(row + 1, 4);
    if (masked) { for (std::size_t i = 0; i < value.size(); ++i) addch('*'); }
    else addText(row + 1, 4, "%s", value.c_str());
    move(row + 1, std::min(COLS - 2, 4 + static_cast<int>(value.size())));
    curs_set(1);
    refresh();
    while (true)
    {
        wint_t input = 0;
        const int keyType = get_wch(&input);
        if (keyType == ERR) continue;
        if (keyType == OK && input == 27) { curs_set(0); return false; }
        if ((keyType == OK && (input == L'\n' || input == L'\r')) ||
            (keyType == KEY_CODE_YES && input == KEY_ENTER)) { curs_set(0); return true; }
        if ((keyType == KEY_CODE_YES && input == KEY_BACKSPACE) ||
            (keyType == OK && (input == 127 || input == 8)))
        {
            if (!value.empty())
            {
                std::size_t begin = value.size() - 1;
                while (begin > 0 && (static_cast<unsigned char>(value[begin]) & 0xc0U) == 0x80U) --begin;
                value.resize(begin);
                int y = 0, x = 0; getyx(stdscr, y, x);
                const int width = masked ? 1 : 1;
                mvhline(y, std::max(4, x - width), ' ', width);
                move(y, std::max(4, x - width));
            }
            continue;
        }
        if (keyType != OK || !std::iswprint(input) || value.size() >= 1024) continue;
        char encoded[MB_LEN_MAX]{};
        std::mbstate_t state{};
        const std::size_t length = std::wcrtomb(encoded, static_cast<wchar_t>(input), &state);
        if (length == static_cast<std::size_t>(-1) || value.size() + length > 1024) continue;
        value.append(encoded, length);
        if (masked) addch('*');
        else { const wchar_t ch = static_cast<wchar_t>(input); addnwstr(&ch, 1); }
    }
}

void runAccountForm(ControlIpcAccountSnapshot& account, std::string& password,
                    std::string& notice, int selected)
{
    if (selected == 0)
    {
        std::string edited = account.email;
        if (!editAccountField("Введите Email (ESC — отмена):", 5, edited, false)) return;
        account.email = std::move(edited);
    }
    else if (selected == 1)
    {
        std::string edited = account.nodeName;
        if (!editAccountField("Введите имя узла (ESC — отмена):", 5, edited, false)) return;
        account.nodeName = std::move(edited);
    }
    else
    {
        wipeSecret(password);
        if (!editAccountField("Введите новый пароль (пустой — без смены пароля, ESC — отмена):",
                              5, password, true)) wipeSecret(password);
    }
    notice = "Поле изменено; нажмите S для сохранения.";
}

void saveAccountForm(ControlIpcAccountSnapshot& account, std::string& password,
                     std::string& notice)
{
    ControlIpcAuthRequest request{account.email, password, account.nodeName};
    const auto result = submitControlAuth(request);
    wipeSecret(request.password);
    wipeSecret(password);
    if (!result.success)
    {
        notice = result.error;
        return;
    }
    notice = result.status;
    ControlIpcAccountSnapshot refreshed;
    const auto query = queryControlAccount(refreshed);
    if (query.success) account = refreshed;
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
    int accountSelected = 0;
    ControlIpcAccountSnapshot account;
    std::string accountPassword;
    std::string accountNotice;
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
            drawAccount(account, accountSelected, accountPassword, accountNotice);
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
        if (screen == 0)
        {
            if (key == KEY_UP || key == KEY_DOWN)
            {
                accountSelected = (accountSelected + (key == KEY_UP ? 2 : 1)) % 3;
                continue;
            }
            if (key == '\n' || key == '\r' || key == KEY_ENTER)
            {
                runAccountForm(account, accountPassword, accountNotice, accountSelected);
                continue;
            }
            if (key == 's' || key == 'S')
            {
                saveAccountForm(account, accountPassword, accountNotice);
                continue;
            }
            if (key == KEY_F(5))
            {
                ControlIpcAccountSnapshot refreshed;
                const auto result = queryControlAccount(refreshed);
                if (result.success) { account = refreshed; accountNotice = "Данные обновлены из демона."; }
                else { account.status = "Нет связи с демоном"; accountNotice = result.error; }
                wipeSecret(accountPassword);
                continue;
            }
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
                    if (screen == 0)
                    {
                        ControlIpcAccountSnapshot loaded;
                        const auto result = queryControlAccount(loaded);
                        if (result.success) { account = loaded; accountNotice.clear(); }
                        else { account = {}; account.status = "Нет связи с демоном"; accountNotice = result.error; }
                        wipeSecret(accountPassword);
                        accountSelected = 0;
                    }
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
