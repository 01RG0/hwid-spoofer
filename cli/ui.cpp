#include "ui.h"
#include <stdio.h>
#include <time.h>
#include <string>

// RtlGetVersion (avoids VerifyVersionInfo lies)
typedef LONG(WINAPI* PFN_RtlGetVersion)(PRTL_OSVERSIONINFOW);

static HANDLE g_hCon = INVALID_HANDLE_VALUE;

static HANDLE Con()
{
    if (g_hCon == INVALID_HANDLE_VALUE)
        g_hCon = GetStdHandle(STD_OUTPUT_HANDLE);
    return g_hCon;
}

static WORD ToAttr(Color fg, Color bg)
{
    auto toIdx = [](Color c, bool isBg) -> WORD {
        switch (c) {
        case Color::Red:     return isBg ? BACKGROUND_RED : FOREGROUND_RED;
        case Color::Green:   return isBg ? BACKGROUND_GREEN : FOREGROUND_GREEN;
        case Color::Yellow:  return isBg ? (BACKGROUND_RED | BACKGROUND_GREEN)
                                         : (FOREGROUND_RED | FOREGROUND_GREEN);
        case Color::Cyan:    return isBg ? (BACKGROUND_GREEN | BACKGROUND_BLUE)
                                         : (FOREGROUND_GREEN | FOREGROUND_BLUE);
        case Color::Magenta: return isBg ? (BACKGROUND_RED | BACKGROUND_BLUE)
                                         : (FOREGROUND_RED | FOREGROUND_BLUE);
        case Color::White:   return isBg ? (BACKGROUND_RED | BACKGROUND_GREEN | BACKGROUND_BLUE)
                                         : (FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
        case Color::Gray:    return isBg ? 0 : FOREGROUND_INTENSITY;
        default:             return 0;
        }
    };
    WORD attr = toIdx(fg, false) | toIdx(bg, true);
    if (fg == Color::White || fg == Color::Cyan || fg == Color::Yellow ||
        fg == Color::Green  || fg == Color::Red)
        attr |= FOREGROUND_INTENSITY;
    return attr;
}

void SetColor(Color fg, Color bg)
{
    SetConsoleTextAttribute(Con(), ToAttr(fg, bg));
}

void ResetColor()
{
    SetConsoleTextAttribute(Con(), FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
}

static int ConsoleWidth()
{
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if (GetConsoleScreenBufferInfo(Con(), &csbi))
        return csbi.srWindow.Right - csbi.srWindow.Left + 1;
    return 80;
}

void PrintSeparator()
{
    int w = ConsoleWidth();
    SetColor(Color::Gray);
    for (int i = 0; i < w - 1; i++) wprintf(L"─");
    wprintf(L"\n");
    ResetColor();
}

void PrintBanner()
{
    // Set UTF-8 output so box-drawing chars render correctly
    SetConsoleOutputCP(CP_UTF8);

    SetColor(Color::Cyan);
    wprintf(L"\n");
    wprintf(L"  ██╗  ██╗██╗    ██╗██╗██╗  ██╗     ██████╗██████╗   █████╗   █████╗ ███████╗███████╗██████╗ \n");
    wprintf(L"  ██║  ██║██║    ██║██║██║  ██║     ██╔════╝██╔══██╗ ██╔══██╗ ██╔══██╗██╔════╝██╔════╝██╔══██╗\n");
    wprintf(L"  ███████║██║ █╗ ██║██║██║  ██║     ███████╗██████╔╝ ██║   ██║ ██║   ██║█████╗  █████╗  ██████╔╝\n");
    wprintf(L"  ██╔══██║██║███╗██║██║██║  ██║     ╚════██║██╔═══╝  ██║   ██║ ██║   ██║██╔══╝  ██╔══╝  ██╔══██╗\n");
    wprintf(L"  ██║  ██║╚███╔███╔╝██║██████╔╝     ███████║██║     ╚█████╔╝  ╚█████╔╝███████╗███████╗██║  ██║\n");
    wprintf(L"  ╚═╝  ╚═╝ ╚══╝╚══╝ ╚═╝╚═════╝      ╚══════╝╚═╝      ╚════╝    ╚════╝ ╚══════╝╚══════╝╚═╝  ╚═╝\n");
    wprintf(L"\n");
    ResetColor();

    // Version + timestamp
    SetColor(Color::Gray);
    time_t now = time(nullptr);
    struct tm tm_info;
    localtime_s(&tm_info, &now);
    wchar_t timebuf[64];
    wcsftime(timebuf, 64, L"%Y-%m-%d %H:%M:%S", &tm_info);
    wprintf(L"  v1.0.0  |  %s\n\n", timebuf);
    ResetColor();
}

void PrintHeader()
{
    // Get Windows version
    wchar_t winver[32] = L"Windows";
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    if (hNtdll) {
        auto RtlGetVersion = (PFN_RtlGetVersion)GetProcAddress(hNtdll, "RtlGetVersion");
        if (RtlGetVersion) {
            RTL_OSVERSIONINFOW osvi{};
            osvi.dwOSVersionInfoSize = sizeof(osvi);
            if (RtlGetVersion(&osvi) == 0)
                swprintf_s(winver, L"Windows %lu.%lu.%lu",
                    osvi.dwMajorVersion, osvi.dwMinorVersion, osvi.dwBuildNumber);
        }
    }

    // Admin check
    BOOL isAdmin = FALSE;
    HANDLE hToken = NULL;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        TOKEN_ELEVATION elev{};
        DWORD sz = sizeof(elev);
        if (GetTokenInformation(hToken, TokenElevation, &elev, sz, &sz))
            isAdmin = elev.TokenIsElevated;
        CloseHandle(hToken);
    }

    int w = min(ConsoleWidth() - 1, 70);
    SetColor(Color::Cyan);
    wprintf(L"╔");
    for (int i = 0; i < w - 2; i++) wprintf(L"═");
    wprintf(L"╗\n");

    wchar_t line[128];
    swprintf_s(line, L"  HWID SPOOFER  │  %s  │  Admin: %s",
        winver, isAdmin ? L"YES" : L"NO");
    wprintf(L"║%-*s║\n", w - 2, line);

    wprintf(L"╚");
    for (int i = 0; i < w - 2; i++) wprintf(L"═");
    wprintf(L"╝\n\n");
    ResetColor();
}

void PrintStatus(const wchar_t* label, const wchar_t* value, bool ok)
{
    SetColor(Color::Gray);
    wprintf(L"  %-28s", label);
    SetColor(ok ? Color::Green : Color::Red);
    wprintf(L"%s\n", value);
    ResetColor();
}

void PrintOk(const wchar_t* msg)
{
    SetColor(Color::Green);
    wprintf(L"  [  OK  ] ");
    ResetColor();
    wprintf(L"%s\n", msg);
}

void PrintFail(const wchar_t* msg)
{
    SetColor(Color::Red);
    wprintf(L"  [ FAIL ] ");
    ResetColor();
    wprintf(L"%s\n", msg);
}

void PrintWarn(const wchar_t* msg)
{
    SetColor(Color::Yellow);
    wprintf(L"  [ WARN ] ");
    ResetColor();
    wprintf(L"%s\n", msg);
}

void PrintInfo(const wchar_t* msg)
{
    SetColor(Color::Cyan);
    wprintf(L"  [ INFO ] ");
    ResetColor();
    wprintf(L"%s\n", msg);
}

static int g_LastProgressLen = 0;

void PrintProgress(const wchar_t* label, int current, int total)
{
    const int barWidth = 20;
    int filled = (total > 0) ? (current * barWidth / total) : 0;
    int pct    = (total > 0) ? (current * 100 / total) : 0;

    wchar_t bar[64] = {};
    for (int i = 0; i < barWidth; i++)
        bar[i] = (i < filled) ? L'█' : L'░';

    wchar_t line[256];
    int len = swprintf_s(line, L"  %-30s [%s] %3d%%", label, bar, pct);
    wprintf(L"\r");
    SetColor(Color::Cyan);
    wprintf(L"%s", line);
    ResetColor();
    g_LastProgressLen = len;
    fflush(stdout);
}

void ClearProgress()
{
    wprintf(L"\r");
    for (int i = 0; i < g_LastProgressLen + 4; i++) wprintf(L" ");
    wprintf(L"\r");
    g_LastProgressLen = 0;
    fflush(stdout);
}
