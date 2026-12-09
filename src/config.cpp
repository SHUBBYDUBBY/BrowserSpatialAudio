#include "config.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <cstdio>

static const wchar_t* kRunRegPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunRegValue = L"BrowserSpatialAudio";

std::wstring GetExeFullPath() {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    return std::wstring(buf, n);
}

std::wstring GetExeDirectory() {
    std::wstring full = GetExeFullPath();
    size_t pos = full.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L".";
    return full.substr(0, pos);
}

std::wstring GetConfigPath() {
    return GetExeDirectory() + L"\\config.ini";
}

std::wstring ToLowerCopy(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& c : out) {
        c = (wchar_t)towlower(c);
    }
    return out;
}

std::wstring ExtractBaseNameLower(const std::wstring& pathOrName) {
    size_t pos = pathOrName.find_last_of(L"\\/");
    std::wstring base = (pos == std::wstring::npos) ? pathOrName : pathOrName.substr(pos + 1);
    return ToLowerCopy(base);
}

static std::wstring Trim(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && iswspace(s[a])) ++a;
    size_t b = s.size();
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

static std::vector<std::wstring> SplitCommaLower(const std::wstring& s) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t comma = s.find(L',', start);
        std::wstring part = (comma == std::wstring::npos) ? s.substr(start) : s.substr(start, comma - start);
        part = ToLowerCopy(Trim(part));
        if (!part.empty()) out.push_back(part);
        if (comma == std::wstring::npos) break;
        start = comma + 1;
    }
    return out;
}

static std::wstring JoinComma(const std::vector<std::wstring>& items) {
    std::wstring out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out += L",";
        out += items[i];
    }
    return out;
}

AppConfig MakeDefaultConfig() {
    AppConfig cfg;
    cfg.enabled = true;
    cfg.panMode = PanMode::ByMonitor;
    cfg.farChannelGain = 0.30f;
    cfg.smoothMs = 160;
    cfg.centerDeadzone = 0.18f;
    cfg.browsers = {
        L"chrome.exe",
        L"msedge.exe",
        L"firefox.exe",
        L"brave.exe",
        L"opera.exe",
        L"vivaldi.exe",
        L"arc.exe",
        L"zen.exe",
        L"quark.exe",
        L"doubao.exe",
        L"360chrome.exe",
        L"360chromex.exe",
        L"360se.exe",
        L"qqbrowser.exe",
        L"centbrowser.exe",
        L"floorp.exe",
        L"waterfox.exe",
        L"librewolf.exe"
    };
    cfg.mediaKeywords = {
        L"哔哩哔哩", L"bilibili", L"youtube", L"twitch",
        L"斗鱼", L"虎牙", L"抖音", L"douyin",
        L"网易云音乐", L"qq音乐", L"spotify", L"apple music",
        L"小红书", L"acfun", L"爱奇艺", L"腾讯视频",
        L"优酷", L"芒果tv", L"netflix", L"soundcloud",
        L"喜马拉雅", L"小宇宙", L"画中画", L"picture in picture",
        L"picture-in-picture"
    };
    return cfg;
}

static float ClampFloat(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

AppConfig LoadConfig() {
    AppConfig cfg = MakeDefaultConfig();
    std::wstring path = GetConfigPath();

    DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        SaveConfig(cfg);
        return cfg;
    }

    cfg.enabled = GetPrivateProfileIntW(L"General", L"Enabled", 1, path.c_str()) != 0;
    cfg.swapLeftRight = GetPrivateProfileIntW(L"General", L"SwapLeftRight", 0, path.c_str()) != 0;
    cfg.equalPower = GetPrivateProfileIntW(L"General", L"EqualPower", 1, path.c_str()) != 0;
    int mode = (int)GetPrivateProfileIntW(L"General", L"PanMode", 0, path.c_str());
    cfg.panMode = (mode == 1) ? PanMode::Continuous : PanMode::ByMonitor;

    wchar_t buf[2048] = {};
    if (GetPrivateProfileStringW(L"General", L"FarChannelGain", L"0.30", buf, 64, path.c_str()) > 0) {
        float val = (float)_wtof(buf);
        cfg.farChannelGain = ClampFloat(val, 0.0f, 0.95f);
    }

    int smooth = (int)GetPrivateProfileIntW(L"General", L"SmoothMs", 160, path.c_str());
    if (smooth < 0) smooth = 0;
    if (smooth > 1000) smooth = 1000;
    cfg.smoothMs = smooth;

    if (GetPrivateProfileStringW(L"General", L"CenterDeadzone", L"0.18", buf, 64, path.c_str()) > 0) {
        float dz = (float)_wtof(buf);
        cfg.centerDeadzone = ClampFloat(dz, 0.0f, 0.45f);
    }

    if (GetPrivateProfileStringW(L"Targets", L"Browsers", L"", buf, 2048, path.c_str()) > 0) {
        auto parsed = SplitCommaLower(buf);
        if (!parsed.empty()) cfg.browsers = parsed;
    }

    if (GetPrivateProfileStringW(L"Targets", L"MediaKeywords", L"", buf, 2048, path.c_str()) > 0) {
        auto parsed = SplitCommaLower(buf);
        if (!parsed.empty()) cfg.mediaKeywords = parsed;
    }

    return cfg;
}

bool SaveConfig(const AppConfig& cfg) {
    std::wstring path = GetConfigPath();

    // Write UTF-16LE BOM INI file so Chinese comments & keywords are preserved cleanly by Win32 Profile APIs.
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;

    const wchar_t bom = 0xFEFF;
    fwrite(&bom, sizeof(wchar_t), 1, f);

    wchar_t gainStr[32];
    swprintf(gainStr, 32, L"%.2f", cfg.farChannelGain);
    wchar_t dzStr[32];
    swprintf(dzStr, 32, L"%.2f", cfg.centerDeadzone);

    std::wstring content;
    content += L"; BrowserSpatialAudio 配置文件 (修改后可在托盘菜单点击“重载配置”立即生效)\r\n";
    content += L"; FarChannelGain: 浏览器位于左屏或右屏时，对侧声道的音量比例 (0.00~0.95，默认 0.30 即 100%/30%)\r\n";
    content += L"; SwapLeftRight: 1 = 反转左右声道输出（音箱/耳机左右反接时使用），0 = 标准左右声道\r\n";
    content += L"; EqualPower: 1 = 恒定响度补偿（切回主屏居中时自动平衡总响度，避免音量突然变大，推荐），0 = 主屏 100%/100%\r\n";
    content += L"; PanMode: 0 = 按屏幕分档(左/中/右屏，推荐)，1 = 随窗口水平位置平滑渐变\r\n";
    content += L"; SmoothMs: 切屏时声道平滑过渡时长(毫秒，默认 160)\r\n\r\n";
    content += L"[General]\r\n";
    content += L"Enabled=" + std::wstring(cfg.enabled ? L"1" : L"0") + L"\r\n";
    content += L"SwapLeftRight=" + std::wstring(cfg.swapLeftRight ? L"1" : L"0") + L"\r\n";
    content += L"EqualPower=" + std::wstring(cfg.equalPower ? L"1" : L"0") + L"\r\n";
    content += L"PanMode=" + std::wstring(cfg.panMode == PanMode::Continuous ? L"1" : L"0") + L"\r\n";
    content += L"FarChannelGain=" + std::wstring(gainStr) + L"\r\n";
    content += L"SmoothMs=" + std::to_wstring(cfg.smoothMs) + L"\r\n";
    content += L"CenterDeadzone=" + std::wstring(dzStr) + L"\r\n\r\n";
    content += L"[Targets]\r\n";
    content += L"Browsers=" + JoinComma(cfg.browsers) + L"\r\n";
    content += L"MediaKeywords=" + JoinComma(cfg.mediaKeywords) + L"\r\n";

    fwrite(content.c_str(), sizeof(wchar_t), content.size(), f);
    fclose(f);
    return true;
}

bool IsTrackedBrowserExe(const AppConfig& cfg, const std::wstring& exeNameLower) {
    for (const auto& b : cfg.browsers) {
        if (b == exeNameLower) return true;
    }
    return false;
}

bool IsAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    wchar_t val[MAX_PATH * 2] = {};
    DWORD type = 0;
    DWORD cb = sizeof(val);
    LONG rc = RegQueryValueExW(hKey, kRunRegValue, nullptr, &type, (LPBYTE)val, &cb);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        return false;
    }
    std::wstring current = L"\"" + GetExeFullPath() + L"\"";
    return ToLowerCopy(val) == ToLowerCopy(current);
}

bool SetAutoStartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    LONG rc = ERROR_SUCCESS;
    if (enable) {
        std::wstring cmd = L"\"" + GetExeFullPath() + L"\"";
        rc = RegSetValueExW(hKey, kRunRegValue, 0, REG_SZ,
                            (const BYTE*)cmd.c_str(),
                            (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(hKey, kRunRegValue);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}
