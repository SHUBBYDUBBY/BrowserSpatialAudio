#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "config.h"
#include "smtc_helper.h"
#include "window_tracker.h"
#include "audio_engine.h"

namespace {

constexpr wchar_t kWindowClassName[] = L"BrowserSpatialAudio_HiddenWnd";
constexpr wchar_t kMutexName[] = L"Local\\BrowserSpatialAudio_SingleInstance";

constexpr UINT WM_APP_TRAY = WM_APP + 1;
constexpr UINT WM_APP_AUDIO_DEVICES_CHANGED = WM_APP + 2;
constexpr UINT WM_APP_AUDIO_SESSION_CREATED = WM_APP + 3;
constexpr UINT WM_APP_SECOND_INSTANCE = WM_APP + 4;

constexpr UINT_PTR TIMER_WATCHDOG = 1;
constexpr UINT_PTR TIMER_RAMP = 2;
constexpr UINT_PTR TIMER_DEBOUNCE = 3;
constexpr UINT_PTR TIMER_TRIM_WS = 4;

constexpr UINT WATCHDOG_INTERVAL_MS = 600;
constexpr UINT RAMP_INTERVAL_MS = 16;
constexpr UINT DEBOUNCE_INTERVAL_MS = 35;

enum MenuCmd : UINT {
    ID_CMD_STATUS = 1000,
    ID_CMD_TOGGLE_ENABLED = 1001,
    ID_CMD_GAIN_GENTLE = 1010,     // 0.55
    ID_CMD_GAIN_BALANCED = 1011,   // 0.30 (Recommended)
    ID_CMD_GAIN_STRONG = 1012,     // 0.15
    ID_CMD_GAIN_EXTREME = 1013,    // 0.05
    ID_CMD_GAIN_HARD = 1014,       // 0.00
    ID_CMD_MODE_MONITOR = 1020,
    ID_CMD_MODE_CONTINUOUS = 1021,
    ID_CMD_TOGGLE_SWAP_LR = 1025,
    ID_CMD_TOGGLE_EQUAL_POWER = 1026,
    ID_CMD_TOGGLE_AUTOSTART = 1030,
    ID_CMD_OPEN_CONFIG = 1031,
    ID_CMD_RELOAD_CONFIG = 1032,
    ID_CMD_RESET_NOW = 1033,
    ID_CMD_EXIT = 1099
};

enum class TrayIconState {
    Paused = 0,
    Idle = 1,
    Left = 2,
    Center = 3,
    Right = 4
};

struct AppState {
    HWND hwnd = nullptr;
    UINT msgTaskbarCreated = 0;
    bool useTray = true;
    bool trayAdded = false;
    bool rampTimerActive = false;
    bool debounceActive = false;

    AppConfig cfg;
    WindowTracker tracker;
    SmtcHelper smtc;
    AudioEngine audio;
    AudioEngineStatus lastStatus;

    HICON icons[5] = {};
    TrayIconState currentIconState = TrayIconState::Idle;
    std::wstring lastTooltip;

    std::vector<HWINEVENTHOOK> hooks;
};

AppState* g_app = nullptr;

void EnablePerMonitorV2Dpi() {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using PFN_SetDpiCtx = BOOL(WINAPI*)(HANDLE);
        auto fn = (PFN_SetDpiCtx)GetProcAddress(hUser32, "SetProcessDpiAwarenessContext");
        if (fn) {
            // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4
            if (fn((HANDLE)-4)) return;
        }
    }
    SetProcessDPIAware();
}

// Create a crisp 32x32 RGBA tray icon programmatically (zero external .ico dependency)
HICON CreateSpatialIcon(TrayIconState state) {
    constexpr int W = 32;
    constexpr int H = 32;

    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = W;
    bi.bV5Height = -H; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP hColor = CreateDIBSection(hdc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, hdc);
    if (!hColor || !bits) return nullptr;

    auto* px = static_cast<DWORD*>(bits);
    auto makeARGB = [](BYTE a, BYTE r, BYTE g, BYTE b) -> DWORD {
        // Premultiplied alpha looks crisper in Windows shell tray
        BYTE pr = (BYTE)((r * a) / 255);
        BYTE pg = (BYTE)((g * a) / 255);
        BYTE pb = (BYTE)((b * a) / 255);
        return ((DWORD)a << 24) | ((DWORD)pr << 16) | ((DWORD)pg << 8) | (DWORD)pb;
    };

    DWORD bgCol = (state == TrayIconState::Paused)
        ? makeARGB(235, 62, 66, 74)
        : makeARGB(245, 22, 34, 52);
    DWORD borderCol = (state == TrayIconState::Paused)
        ? makeARGB(255, 110, 116, 126)
        : makeARGB(255, 56, 142, 210);

    DWORD brightCyan = makeARGB(255, 72, 224, 255);
    DWORD midBlue = makeARGB(255, 165, 215, 245);
    DWORD dimBar = makeARGB(160, 95, 120, 148);
    DWORD pausedBar = makeARGB(220, 175, 180, 190);

    DWORD leftBarCol = dimBar;
    DWORD midDotCol = dimBar;
    DWORD rightBarCol = dimBar;
    int leftH = 8, rightH = 8;

    switch (state) {
        case TrayIconState::Paused:
            leftBarCol = pausedBar;
            rightBarCol = pausedBar;
            leftH = 4;
            rightH = 4;
            break;
        case TrayIconState::Idle:
            leftBarCol = midBlue;
            rightBarCol = midBlue;
            leftH = 11;
            rightH = 11;
            break;
        case TrayIconState::Left:
            leftBarCol = brightCyan;
            rightBarCol = dimBar;
            leftH = 18;
            rightH = 6;
            break;
        case TrayIconState::Center:
            leftBarCol = brightCyan;
            rightBarCol = brightCyan;
            leftH = 15;
            rightH = 15;
            break;
        case TrayIconState::Right:
            leftBarCol = dimBar;
            rightBarCol = brightCyan;
            leftH = 6;
            rightH = 18;
            break;
    }
    (void)midDotCol;

    // Rounded square badge with L/R stereo indicator bars
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            float dx = std::fabs((float)x - 15.5f);
            float dy = std::fabs((float)y - 15.5f);
            // Signed distance to rounded box (half-size 14.5, corner radius 6.0)
            float qx = dx - 8.5f;
            float qy = dy - 8.5f;
            float outDist = std::sqrt(std::max(qx, 0.0f) * std::max(qx, 0.0f) +
                                      std::max(qy, 0.0f) * std::max(qy, 0.0f)) - 6.0f;
            if (outDist > 0.6f) {
                px[y * W + x] = 0;
            } else if (outDist > -1.3f) {
                px[y * W + x] = borderCol;
            } else {
                px[y * W + x] = bgCol;
            }
        }
    }

    auto drawBar = [&](int x0, int x1, int halfH, DWORD col) {
        int y0 = 16 - halfH / 2;
        int y1 = y0 + halfH;
        for (int y = y0; y < y1; ++y) {
            if (y < 3 || y >= H - 3) continue;
            for (int x = x0; x <= x1; ++x) {
                if (x < 3 || x >= W - 3) continue;
                px[y * W + x] = col;
            }
        }
    };

    // Left channel bar (x = 7..12) and Right channel bar (x = 19..24)
    drawBar(7, 12, leftH, leftBarCol);
    drawBar(19, 24, rightH, rightBarCol);

    // Subtle center divider dot
    if (state != TrayIconState::Paused) {
        drawBar(15, 16, 4, makeARGB(160, 120, 170, 210));
    }

    HBITMAP hMask = CreateBitmap(W, H, 1, 1, nullptr);
    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmColor = hColor;
    ii.hbmMask = hMask;
    HICON hIcon = CreateIconIndirect(&ii);

    DeleteObject(hMask);
    DeleteObject(hColor);
    return hIcon;
}

TrayIconState ComputeDesiredIconState(const AppConfig& cfg, const AudioEngineStatus& st) {
    if (!cfg.enabled) return TrayIconState::Paused;
    if (!st.hasBrowserSession) return TrayIconState::Idle;
    // Reflect the screen direction (left screen = left bar, right screen = right bar)
    if (st.primaryZone == ScreenZone::Left && std::fabs(st.leftGain - st.rightGain) > 0.04f) return TrayIconState::Left;
    if (st.primaryZone == ScreenZone::Right && std::fabs(st.leftGain - st.rightGain) > 0.04f) return TrayIconState::Right;
    float visualL = cfg.swapLeftRight ? st.rightGain : st.leftGain;
    float visualR = cfg.swapLeftRight ? st.leftGain : st.rightGain;
    if (visualL - visualR > 0.04f) return TrayIconState::Left;
    if (visualR - visualL > 0.04f) return TrayIconState::Right;
    return TrayIconState::Center;
}

std::wstring BuildStatusText(const AppConfig& cfg, const AudioEngineStatus& st) {
    if (!cfg.enabled) {
        return L"浏览器空间声道 · 已暂停 (100% / 100%)";
    }
    if (!st.hasBrowserSession) {
        return L"浏览器空间声道 · 待机 (等待浏览器音频)";
    }
    int lPct = (int)std::lround((cfg.swapLeftRight ? st.rightGain : st.leftGain) * 100.0f);
    int rPct = (int)std::lround((cfg.swapLeftRight ? st.leftGain : st.rightGain) * 100.0f);
    wchar_t buf[128] = {};
    swprintf(buf, 128, L"%ls · %ls (左 %d%% / 右 %d%%%ls)",
             st.primaryBrowserLabel.c_str(),
             WindowTracker::ZoneToChinese(st.primaryZone),
             lPct, rPct,
             cfg.swapLeftRight ? L" · 已反转" : L"");
    return buf;
}

void UpdateTrayIcon(AppState& app, bool forceAdd = false) {
    if (!app.useTray || !app.hwnd) return;

    TrayIconState desiredState = ComputeDesiredIconState(app.cfg, app.lastStatus);
    std::wstring tip = BuildStatusText(app.cfg, app.lastStatus);

    if (!forceAdd && app.trayAdded && desiredState == app.currentIconState && tip == app.lastTooltip) {
        return;
    }

    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = app.hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = app.icons[(int)desiredState];
    wcsncpy(nid.szTip, tip.c_str(), (sizeof(nid.szTip) / sizeof(nid.szTip[0])) - 1);

    if (!app.trayAdded || forceAdd) {
        if (Shell_NotifyIconW(NIM_ADD, &nid)) {
            app.trayAdded = true;
            nid.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &nid);
        }
    } else {
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    app.currentIconState = desiredState;
    app.lastTooltip = tip;
}

void ShowTrayBalloon(AppState& app, const wchar_t* title, const wchar_t* text) {
    if (!app.useTray || !app.trayAdded || !app.hwnd) return;
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = app.hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    wcsncpy(nid.szInfoTitle, title, 63);
    wcsncpy(nid.szInfo, text, 255);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void RemoveTrayIcon(AppState& app) {
    if (!app.trayAdded || !app.hwnd) return;
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = app.hwnd;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    app.trayAdded = false;
}

void SetRampTimer(AppState& app, bool enable) {
    if (enable && !app.rampTimerActive) {
        SetTimer(app.hwnd, TIMER_RAMP, RAMP_INTERVAL_MS, nullptr);
        app.rampTimerActive = true;
    } else if (!enable && app.rampTimerActive) {
        KillTimer(app.hwnd, TIMER_RAMP);
        app.rampTimerActive = false;
    }
}

void RunUpdateTick(AppState& app) {
    app.lastStatus = app.audio.Tick(app.cfg, app.tracker, app.smtc, false, false, false);
    SetRampTimer(app, app.lastStatus.anyRamping);
    UpdateTrayIcon(app, false);
}

void ScheduleDebouncedUpdate(AppState& app, UINT delayMs = DEBOUNCE_INTERVAL_MS) {
    if (!app.hwnd) return;
    if (!app.debounceActive) {
        app.debounceActive = true;
        SetTimer(app.hwnd, TIMER_DEBOUNCE, delayMs, nullptr);
    }
}

void CALLBACK WinEventCallback(
    HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (!g_app || !hwnd) return;

    if (event == EVENT_SYSTEM_FOREGROUND) {
        g_app->tracker.NotifyForegroundWindow(hwnd);
        ScheduleDebouncedUpdate(*g_app, 25);
        return;
    }

    if (event == EVENT_SYSTEM_MOVESIZEEND ||
        event == EVENT_SYSTEM_MINIMIZESTART ||
        event == EVENT_SYSTEM_MINIMIZEEND) {
        ScheduleDebouncedUpdate(*g_app, 20);
        return;
    }

    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) {
        return;
    }

    if (event == EVENT_OBJECT_DESTROY) {
        g_app->tracker.NotifyWindowDestroyed(hwnd);
        return;
    }

    if (event == EVENT_OBJECT_LOCATIONCHANGE) {
        ScheduleDebouncedUpdate(*g_app, DEBOUNCE_INTERVAL_MS);
    } else if (event == EVENT_OBJECT_NAMECHANGE) {
        ScheduleDebouncedUpdate(*g_app, 100);
    }
}

void InstallWinEventHooks(AppState& app) {
    constexpr DWORD flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    auto addHook = [&](DWORD evMin, DWORD evMax) {
        HWINEVENTHOOK h = SetWinEventHook(evMin, evMax, nullptr, WinEventCallback, 0, 0, flags);
        if (h) app.hooks.push_back(h);
    };
    addHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND);
    addHook(EVENT_SYSTEM_MOVESIZEEND, EVENT_SYSTEM_MOVESIZEEND);
    addHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND);
    addHook(EVENT_OBJECT_DESTROY, EVENT_OBJECT_DESTROY);
    addHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_NAMECHANGE);
}

void UninstallWinEventHooks(AppState& app) {
    for (HWINEVENTHOOK h : app.hooks) {
        UnhookWinEvent(h);
    }
    app.hooks.clear();
}

void ShowContextMenu(AppState& app) {
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    std::wstring statusText = L"当前: " + BuildStatusText(app.cfg, app.lastStatus);
    AppendMenuW(hMenu, MF_STRING | MF_DISABLED | MF_GRAYED, ID_CMD_STATUS, statusText.c_str());
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(hMenu, MF_STRING | (app.cfg.enabled ? MF_CHECKED : 0),
                ID_CMD_TOGGLE_ENABLED, L"启用浏览器空间声道");

    // Pan strength submenu
    HMENU hGainMenu = CreatePopupMenu();
    auto isNear = [&](float v) { return std::fabs(app.cfg.farChannelGain - v) < 0.025f; };
    AppendMenuW(hGainMenu, MF_STRING | (isNear(0.55f) ? MF_CHECKED : 0),
                ID_CMD_GAIN_GENTLE, L"轻微 (对侧 55% · -5dB)");
    AppendMenuW(hGainMenu, MF_STRING | (isNear(0.30f) ? MF_CHECKED : 0),
                ID_CMD_GAIN_BALANCED, L"适中 · 推荐 (对侧 30% · -10.5dB)");
    AppendMenuW(hGainMenu, MF_STRING | (isNear(0.15f) ? MF_CHECKED : 0),
                ID_CMD_GAIN_STRONG, L"明显 (对侧 15% · -16.5dB)");
    AppendMenuW(hGainMenu, MF_STRING | (isNear(0.05f) ? MF_CHECKED : 0),
                ID_CMD_GAIN_EXTREME, L"极强 (对侧 5% · -26dB)");
    AppendMenuW(hGainMenu, MF_STRING | (isNear(0.00f) ? MF_CHECKED : 0),
                ID_CMD_GAIN_HARD, L"纯单边 (对侧 0% · 静音)");
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hGainMenu, L"声道偏移强度");

    // Pan mode submenu
    HMENU hModeMenu = CreatePopupMenu();
    AppendMenuW(hModeMenu, MF_STRING | (app.cfg.panMode == PanMode::ByMonitor ? MF_CHECKED : 0),
                ID_CMD_MODE_MONITOR, L"按屏幕分档（左屏 / 主屏 / 右屏）");
    AppendMenuW(hModeMenu, MF_STRING | (app.cfg.panMode == PanMode::Continuous ? MF_CHECKED : 0),
                ID_CMD_MODE_CONTINUOUS, L"随窗口水平位置平滑渐变");
    AppendMenuW(hMenu, MF_POPUP, (UINT_PTR)hModeMenu, L"跟踪模式");
    AppendMenuW(hMenu, MF_STRING | (app.cfg.swapLeftRight ? MF_CHECKED : 0),
                ID_CMD_TOGGLE_SWAP_LR, L"左右声道反转（音箱/耳机反接时勾选）");
    AppendMenuW(hMenu, MF_STRING | (app.cfg.equalPower ? MF_CHECKED : 0),
                ID_CMD_TOGGLE_EQUAL_POWER, L"恒定响度补偿（切回主屏不突增音量）");

    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(hMenu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0),
                ID_CMD_TOGGLE_AUTOSTART, L"开机自启");
    AppendMenuW(hMenu, MF_STRING, ID_CMD_OPEN_CONFIG, L"打开配置文件 (config.ini)");
    AppendMenuW(hMenu, MF_STRING, ID_CMD_RELOAD_CONFIG, L"重载配置");
    AppendMenuW(hMenu, MF_STRING, ID_CMD_RESET_NOW, L"立即恢复居中声道 (100%/100%)");

    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, ID_CMD_EXIT, L"退出 (自动恢复居中声道)");

    POINT pt = {};
    GetCursorPos(&pt);
    SetForegroundWindow(app.hwnd);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                   pt.x, pt.y, 0, app.hwnd, nullptr);
    PostMessageW(app.hwnd, WM_NULL, 0, 0);
    DestroyMenu(hMenu);
    SetTimer(app.hwnd, TIMER_TRIM_WS, 3000, nullptr);
}

void HandleMenuCommand(AppState& app, UINT cmd) {
    switch (cmd) {
        case ID_CMD_TOGGLE_ENABLED:
            app.cfg.enabled = !app.cfg.enabled;
            SaveConfig(app.cfg);
            if (!app.cfg.enabled) {
                app.audio.RestoreAllBrowserSessions(app.cfg);
                SetRampTimer(app, false);
            }
            RunUpdateTick(app);
            break;

        case ID_CMD_GAIN_GENTLE:
            app.cfg.farChannelGain = 0.55f;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;
        case ID_CMD_GAIN_BALANCED:
            app.cfg.farChannelGain = 0.30f;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;
        case ID_CMD_GAIN_STRONG:
            app.cfg.farChannelGain = 0.15f;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;
        case ID_CMD_GAIN_EXTREME:
            app.cfg.farChannelGain = 0.05f;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;
        case ID_CMD_GAIN_HARD:
            app.cfg.farChannelGain = 0.00f;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;

        case ID_CMD_MODE_MONITOR:
            app.cfg.panMode = PanMode::ByMonitor;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;
        case ID_CMD_MODE_CONTINUOUS:
            app.cfg.panMode = PanMode::Continuous;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;

        case ID_CMD_TOGGLE_SWAP_LR:
            app.cfg.swapLeftRight = !app.cfg.swapLeftRight;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;

        case ID_CMD_TOGGLE_EQUAL_POWER:
            app.cfg.equalPower = !app.cfg.equalPower;
            SaveConfig(app.cfg);
            RunUpdateTick(app);
            break;

        case ID_CMD_TOGGLE_AUTOSTART: {
            bool want = !IsAutoStartEnabled();
            SetAutoStartEnabled(want);
            break;
        }
        case ID_CMD_OPEN_CONFIG: {
            std::wstring path = GetConfigPath();
            if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
                SaveConfig(app.cfg);
            }
            ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case ID_CMD_RELOAD_CONFIG:
            app.cfg = LoadConfig();
            RunUpdateTick(app);
            break;

        case ID_CMD_RESET_NOW:
            app.audio.RestoreAllBrowserSessions(app.cfg);
            if (app.cfg.enabled) {
                app.cfg.enabled = false;
                SaveConfig(app.cfg);
            }
            RunUpdateTick(app);
            break;

        case ID_CMD_EXIT:
            DestroyWindow(app.hwnd);
            break;
    }
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (!g_app) return DefWindowProcW(hwnd, msg, wParam, lParam);
    AppState& app = *g_app;

    if (app.msgTaskbarCreated != 0 && msg == app.msgTaskbarCreated) {
        app.trayAdded = false;
        UpdateTrayIcon(app, true);
        return 0;
    }

    switch (msg) {
        case WM_APP_TRAY: {
            UINT evt = LOWORD(lParam);
            if (evt == WM_CONTEXTMENU || evt == NIN_SELECT || evt == NIN_KEYSELECT) {
                ShowContextMenu(app);
            }
            return 0;
        }
        case WM_APP_SECOND_INSTANCE:
            ShowTrayBalloon(app, L"浏览器空间声道", L"程序已在后台托盘运行，点击托盘图标可调整设置。");
            return 0;

        case WM_APP_AUDIO_DEVICES_CHANGED:
            app.audio.RefreshEndpoints();
            ScheduleDebouncedUpdate(app, 60);
            return 0;

        case WM_APP_AUDIO_SESSION_CREATED:
            ScheduleDebouncedUpdate(app, 30);
            return 0;

        case WM_DISPLAYCHANGE:
            app.tracker.RefreshMonitors();
            ScheduleDebouncedUpdate(app, 60);
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_DEBOUNCE) {
                KillTimer(hwnd, TIMER_DEBOUNCE);
                app.debounceActive = false;
                RunUpdateTick(app);
            } else if (wParam == TIMER_RAMP) {
                RunUpdateTick(app);
            } else if (wParam == TIMER_WATCHDOG) {
                RunUpdateTick(app);
            } else if (wParam == TIMER_TRIM_WS) {
                KillTimer(hwnd, TIMER_TRIM_WS);
                SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
            }
            return 0;

        case WM_COMMAND:
            HandleMenuCommand(app, LOWORD(wParam));
            return 0;

        case WM_QUERYENDSESSION:
            app.audio.RestoreAllBrowserSessions(app.cfg);
            return TRUE;

        case WM_ENDSESSION:
            if (wParam) {
                app.audio.RestoreAllBrowserSessions(app.cfg);
            }
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_WATCHDOG);
            KillTimer(hwnd, TIMER_RAMP);
            KillTimer(hwnd, TIMER_DEBOUNCE);
            KillTimer(hwnd, TIMER_TRIM_WS);
            UninstallWinEventHooks(app);
            app.audio.RestoreAllBrowserSessions(app.cfg);
            RemoveTrayIcon(app);
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// Helper for UTF-8 CLI output (used by --diag / --reset)
void WriteUtf8(const std::wstring& ws) {
    if (ws.empty()) return;
    int need = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return;
    std::string u8((size_t)need, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), &u8[0], need, nullptr, nullptr);
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut && hOut != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hOut, u8.data(), (DWORD)u8.size(), &written, nullptr);
    }
}

int RunDiagnosticsCli() {
    AttachConsole(ATTACH_PARENT_PROCESS);
    SetConsoleOutputCP(CP_UTF8);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    AppConfig cfg = LoadConfig();
    WindowTracker tracker;
    SmtcHelper smtc;
    AudioEngine audio;
    audio.Initialize(nullptr, 0, 0);

    std::wstring out;
    wchar_t line[512];

    out += L"=== BrowserSpatialAudio Diagnostics ===\n";
    swprintf(line, 512, L"Config: enabled=%d, swapLR=%d, equalPower=%d, panMode=%ls, farChannelGain=%.2f, smoothMs=%d, autoStart=%d\n",
             cfg.enabled ? 1 : 0, cfg.swapLeftRight ? 1 : 0, cfg.equalPower ? 1 : 0,
             cfg.panMode == PanMode::ByMonitor ? L"ByMonitor" : L"Continuous",
             cfg.farChannelGain, cfg.smoothMs, IsAutoStartEnabled() ? 1 : 0);
    out += line;

    out += L"\n[Monitors]\n";
    for (const auto& m : tracker.GetMonitors()) {
        swprintf(line, 512, L"  %ls | Primary=%d | Zone=%ls | Rect=[%ld,%ld - %ld,%ld] (%ldx%ld)\n",
                 m.deviceName.c_str(), m.isPrimary ? 1 : 0, WindowTracker::ZoneToChinese(m.zone),
                 m.rect.left, m.rect.top, m.rect.right, m.rect.bottom,
                 m.rect.right - m.rect.left, m.rect.bottom - m.rect.top);
        out += line;
    }

    auto windows = tracker.EnumerateBrowserWindows(cfg);
    out += L"\n[Browser Windows: " + std::to_wstring(windows.size()) + L"]\n";
    for (const auto& w : windows) {
        swprintf(line, 512, L"  %ls (PID=%lu, HWND=0x%llX) | %ls | Min=%d PiP=%d Media=%d | [%ld,%ld-%ld,%ld] | %ls\n",
                 w.exeNameLower.c_str(), (unsigned long)w.pid, (unsigned long long)(uintptr_t)w.hwnd,
                 WindowTracker::ZoneToChinese(w.zone),
                 w.isMinimized ? 1 : 0, w.isPip ? 1 : 0, w.isMediaSite ? 1 : 0,
                 w.rect.left, w.rect.top, w.rect.right, w.rect.bottom,
                 w.title.c_str());
        out += line;
    }

    auto smtcList = smtc.QuerySessionsSync(1500);
    out += L"\n[SMTC Sessions: " + std::to_wstring(smtcList.size()) + L"]\n";
    for (const auto& s : smtcList) {
        swprintf(line, 512, L"  App=%ls | Playing=%d | Current=%d | Title=%ls\n",
                 s.appIdLower.c_str(), s.isPlaying ? 1 : 0, s.isCurrent ? 1 : 0, s.title.c_str());
        out += line;
    }

    auto st = audio.Tick(cfg, tracker, smtc, true, true, true);
    out += L"\n[Browser WASAPI Sessions: " + std::to_wstring(st.sessions.size()) + L"]\n";
    for (const auto& d : st.sessions) {
        swprintf(line, 512, L"  %ls (AudioPID=%lu -> OwnerPID=%lu) | Device=%ls | Active=%d Peak=%.4f Ch=%u | Cur L=%.2f R=%.2f -> Target L=%.2f R=%.2f | Zone=%ls (%ls)\n",
                 d.exeNameLower.c_str(), (unsigned long)d.sessionPid, (unsigned long)d.ownerBrowserPid,
                 d.endpointName.c_str(), d.isActive ? 1 : 0, d.peak, d.channels,
                 d.currentLeft, d.currentRight, d.targetLeft, d.targetRight,
                 WindowTracker::ZoneToChinese(d.zone), d.matchReason.c_str());
        out += line;
    }

    WriteUtf8(out);

    audio.Shutdown();
    smtc.Shutdown();
    CoUninitialize();
    return 0;
}

int RunResetCli() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    AppConfig cfg = LoadConfig();
    AudioEngine audio;
    if (audio.Initialize(nullptr, 0, 0)) {
        audio.RestoreAllBrowserSessions(cfg);
        audio.Shutdown();
    }
    CoUninitialize();
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    EnablePerMonitorV2Dpi();

    // Parse lightweight CLI flags
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool noTray = false;
    bool cliDiag = false;
    bool cliReset = false;
    bool cliInstallAuto = false;
    bool cliUninstallAuto = false;
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            std::wstring arg = ToLowerCopy(argv[i]);
            if (arg == L"--diag") cliDiag = true;
            else if (arg == L"--reset") cliReset = true;
            else if (arg == L"--no-tray") noTray = true;
            else if (arg == L"--install-autostart") cliInstallAuto = true;
            else if (arg == L"--uninstall-autostart") cliUninstallAuto = true;
        }
        LocalFree(argv);
    }

    if (cliDiag) return RunDiagnosticsCli();
    if (cliReset) return RunResetCli();
    if (cliInstallAuto) return SetAutoStartEnabled(true) ? 0 : 1;
    if (cliUninstallAuto) return SetAutoStartEnabled(false) ? 0 : 1;

    // Single-instance guard
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(kWindowClassName, nullptr);
        if (existing) {
            PostMessageW(existing, WM_APP_SECOND_INSTANCE, 0, 0);
        }
        CloseHandle(hMutex);
        return 0;
    }

    HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    AppState app;
    g_app = &app;
    app.useTray = !noTray;
    app.cfg = LoadConfig();
    app.msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kWindowClassName;
    RegisterClassExW(&wc);

    // Note: top-level hidden window (NOT HWND_MESSAGE) so it receives WM_DISPLAYCHANGE,
    // WM_QUERYENDSESSION, WM_ENDSESSION, and broadcast TaskbarCreated messages!
    app.hwnd = CreateWindowExW(
        WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        kWindowClassName,
        L"BrowserSpatialAudio",
        WS_POPUP,
        0, 0, 0, 0,
        nullptr, nullptr, hInstance, nullptr);

    if (!app.hwnd) {
        if (SUCCEEDED(hrCom)) CoUninitialize();
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    for (int i = 0; i < 5; ++i) {
        app.icons[i] = CreateSpatialIcon((TrayIconState)i);
    }

    app.tracker.RefreshMonitors();
    app.tracker.NotifyForegroundWindow(GetForegroundWindow());
    app.audio.Initialize(app.hwnd, WM_APP_AUDIO_DEVICES_CHANGED, WM_APP_AUDIO_SESSION_CREATED);

    InstallWinEventHooks(app);
    UpdateTrayIcon(app, true);
    RunUpdateTick(app);
    SetTimer(app.hwnd, TIMER_WATCHDOG, WATCHDOG_INTERVAL_MS, nullptr);

    // Trim initial working set softly after startup
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    app.audio.Shutdown();
    app.smtc.Shutdown();
    for (int i = 0; i < 5; ++i) {
        if (app.icons[i]) DestroyIcon(app.icons[i]);
    }

    g_app = nullptr;
    if (SUCCEEDED(hrCom)) CoUninitialize();
    if (hMutex) CloseHandle(hMutex);
    return 0;
}
