#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include <vector>

#include "config.h"
#include "smtc_helper.h"
#include "window_tracker.h"

struct BrowserSessionDiag {
    std::wstring endpointName;
    DWORD sessionPid = 0;
    DWORD ownerBrowserPid = 0;
    std::wstring exeNameLower;
    bool isActive = false;
    float peak = 0.0f;
    UINT32 channels = 0;
    float currentLeft = 1.0f;
    float currentRight = 1.0f;
    float targetLeft = 1.0f;
    float targetRight = 1.0f;
    ScreenZone zone = ScreenZone::Center;
    std::wstring matchedTitle;
    std::wstring matchReason;
};

struct AudioEngineStatus {
    bool hasBrowserSession = false;
    bool isPlaying = false;
    std::wstring primaryBrowserLabel;  // e.g. L"Chrome"
    ScreenZone primaryZone = ScreenZone::Center;
    float leftGain = 1.0f;
    float rightGain = 1.0f;
    bool anyRamping = false;
    std::vector<BrowserSessionDiag> sessions;
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    bool Initialize(HWND notifyHwnd, UINT msgDevicesChanged, UINT msgSessionCreated);
    void Shutdown();

    // Rebuild endpoint list when Windows audio devices change or default device switches
    void RefreshEndpoints();

    // Update targets from browser windows & apply smooth channel panning to browser sessions only
    AudioEngineStatus Tick(
        const AppConfig& cfg,
        WindowTracker& tracker,
        SmtcHelper& smtc,
        bool collectDiagnostics = false,
        bool syncSmtc = false,
        bool readOnly = false);

    // Immediately restore all browser audio sessions' IChannelAudioVolume back to 1.0 / 1.0
    void RestoreAllBrowserSessions(const AppConfig& cfg);

    static std::wstring FriendlyBrowserName(const std::wstring& exeNameLower);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};
