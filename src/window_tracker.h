#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include <unordered_map>
#include <vector>

#include "config.h"
#include "smtc_helper.h"

enum class ScreenZone {
    Left = -1,
    Center = 0,
    Right = 1
};

struct MonitorEntry {
    HMONITOR hMonitor = nullptr;
    RECT rect = {};
    bool isPrimary = false;
    ScreenZone zone = ScreenZone::Center;
    std::wstring deviceName;
};

struct BrowserWindowInfo {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::wstring exeNameLower;
    std::wstring title;
    RECT rect = {};
    HMONITOR hMonitor = nullptr;
    ScreenZone zone = ScreenZone::Center;
    bool isMinimized = false;
    bool isCloakedShell = false;
    bool isPip = false;
    bool isMediaSite = false;
};

struct ResolvedAudioTarget {
    bool valid = false;
    HWND hwnd = nullptr;
    DWORD ownerPid = 0;
    std::wstring exeNameLower;
    std::wstring title;
    ScreenZone zone = ScreenZone::Center;
    float targetPan = 0.0f;   // -1.0 (Left) .. 0.0 (Center) .. +1.0 (Right)
    float leftGain = 1.0f;
    float rightGain = 1.0f;
    std::wstring matchReason;
};

class WindowTracker {
public:
    WindowTracker();

    void RefreshMonitors();
    const std::vector<MonitorEntry>& GetMonitors() const { return monitors_; }

    // Called by WinEventHook whenever foreground window changes
    void NotifyForegroundWindow(HWND hwnd);
    // Called when a window is destroyed
    void NotifyWindowDestroyed(HWND hwnd);

    std::vector<BrowserWindowInfo> EnumerateBrowserWindows(const AppConfig& cfg);

    ResolvedAudioTarget ResolveTargetForBrowser(
        const AppConfig& cfg,
        const std::vector<BrowserWindowInfo>& allWindows,
        DWORD ownerPid,
        const std::wstring& exeNameLower,
        bool isPlayingNow,
        SmtcHelper& smtc,
        bool syncSmtc = false);

    float ComputePanForWindow(const BrowserWindowInfo& win, const AppConfig& cfg) const;
    static void PanToGains(float pan, float farChannelGain, bool equalPower, float& outLeft, float& outRight);
    static const wchar_t* ZoneToChinese(ScreenZone z);

private:
    struct GroupPinState {
        HWND pinnedHwnd = nullptr;
        bool wasPlaying = false;
        ULONGLONG lastPlayingTick = 0;
        std::wstring lastMatchedSmtcTitle;
    };

    ScreenZone ClassifyMonitor(HMONITOR hMon, const RECT& fallbackRect) const;
    std::wstring GetExeNameCached(DWORD pid);
    void PruneCaches();

    std::vector<MonitorEntry> monitors_;
    RECT primaryRect_ = {0, 0, 1920, 1080};
    float leftScreenCenterX_ = -960.0f;
    float rightScreenCenterX_ = 2880.0f;
    bool hasLeftMonitor_ = false;
    bool hasRightMonitor_ = false;

    std::unordered_map<DWORD, std::wstring> pidExeCache_;
    ULONGLONG lastCachePruneTick_ = 0;

    // Last non-minimized monitor per HWND so minimizing remembers its monitor accurately
    std::unordered_map<HWND, HMONITOR> lastNonMinMonitor_;
    // Last focus timestamp per HWND
    std::unordered_map<HWND, ULONGLONG> lastFocusTick_;
    HWND currentForegroundHwnd_ = nullptr;

    // Per-browser-instance sticky audio-window pin state (keyed by ownerPid if != 0, else hash)
    std::unordered_map<std::wstring, GroupPinState> pinStates_;
};
