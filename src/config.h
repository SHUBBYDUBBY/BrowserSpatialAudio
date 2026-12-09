#pragma once

#include <string>
#include <vector>

enum class PanMode {
    ByMonitor = 0,
    Continuous = 1
};

struct AppConfig {
    bool enabled = true;
    bool swapLeftRight = false;     // Swap output L/R channels (for reversed speakers/headphones)
    bool equalPower = true;         // Constant perceived loudness across Left / Center / Right
    PanMode panMode = PanMode::ByMonitor;
    float farChannelGain = 0.30f;   // Opposite channel gain when on Left/Right monitor (0.0 .. 0.95)
    int smoothMs = 160;             // Smooth transition duration in milliseconds (0 .. 1000)
    float centerDeadzone = 0.18f;   // Deadzone ratio on primary monitor in Continuous mode
    std::vector<std::wstring> browsers;
    std::vector<std::wstring> mediaKeywords;
};

std::wstring GetExeDirectory();
std::wstring GetExeFullPath();
std::wstring GetConfigPath();

AppConfig MakeDefaultConfig();
AppConfig LoadConfig();
bool SaveConfig(const AppConfig& cfg);

std::wstring ToLowerCopy(const std::wstring& s);
std::wstring ExtractBaseNameLower(const std::wstring& pathOrName);
bool IsTrackedBrowserExe(const AppConfig& cfg, const std::wstring& exeNameLower);

// Auto-start registry (HKCU\Software\Microsoft\Windows\CurrentVersion\Run)
bool IsAutoStartEnabled();
bool SetAutoStartEnabled(bool enable);
