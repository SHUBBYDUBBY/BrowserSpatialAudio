#include "window_tracker.h"

#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cwctype>

#ifndef DWMWA_CLOAKED
#define DWMWA_CLOAKED 14
#endif
#ifndef DWM_CLOAKED_APP
#define DWM_CLOAKED_APP 0x00000001
#endif
#ifndef DWM_CLOAKED_SHELL
#define DWM_CLOAKED_SHELL 0x00000002
#endif

namespace {

std::wstring NormalizeForMatch(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        if (iswspace(c)) continue;
        // Skip common zero-width / punctuation separators that vary between SMTC and tab title
        if (c == L'-' || c == L'_' || c == L'|' || c == L'—' || c == L'·' ||
            c == L'[' || c == L']' || c == L'【' || c == L'】' ||
            c == 0x200B || c == 0x200E || c == 0x200F || c == 0xFEFF) {
            continue;
        }
        out.push_back((wchar_t)towlower(c));
    }
    return out;
}

bool SmtcAppMatchesBrowser(const std::wstring& smtcAppIdLower, const std::wstring& exeNameLower) {
    if (smtcAppIdLower.empty() || exeNameLower.empty()) return false;
    // Strip ".exe" stem
    std::wstring stem = exeNameLower;
    if (stem.size() > 4 && stem.substr(stem.size() - 4) == L".exe") {
        stem = stem.substr(0, stem.size() - 4);
    }
    if (smtcAppIdLower == exeNameLower || smtcAppIdLower == stem) return true;
    if (smtcAppIdLower.find(exeNameLower) != std::wstring::npos) return true;
    if (stem.size() >= 3 && smtcAppIdLower.find(stem) != std::wstring::npos) return true;
    // Edge UWP / AUMID variants
    if (stem == L"msedge" && smtcAppIdLower.find(L"edge") != std::wstring::npos) return true;
    return false;
}

std::wstring StripSiteAndBrowserSuffix(const std::wstring& s) {
    std::wstring low = ToLowerCopy(s);
    // Cut at common site/browser suffix markers so Bilibili SMTC titles like
    // "【实况】时之笛P5_哔哩哔哩bilibili_游戏实况" match Chrome window titles like
    // "【实况】时之笛P5_哔哩哔哩_bilibili - Google Chrome" with 100% accuracy.
    static const wchar_t* kCutMarkers[] = {
        L"_哔哩哔哩", L"- 哔哩哔哩", L"哔哩哔哩", L"_bilibili", L"bilibili",
        L" - google chrome", L" - microsoft edge", L" — mozilla firefox",
        L" - firefox", L" - brave", L" - opera", L" - vivaldi", L" - arc",
        L" - youtube", L" - twitch"
    };
    size_t cutPos = low.size();
    for (const wchar_t* marker : kCutMarkers) {
        size_t pos = low.find(marker);
        if (pos != std::wstring::npos && pos >= 2 && pos < cutPos) {
            cutPos = pos;
        }
    }
    return s.substr(0, cutPos);
}

bool TitleMatchesSmtc(const std::wstring& winTitle, const std::wstring& smtcTitle) {
    std::wstring normSmtcFull = NormalizeForMatch(smtcTitle);
    if (normSmtcFull.size() < 2) return false;
    std::wstring normWinFull = NormalizeForMatch(winTitle);
    if (normWinFull.empty()) return false;

    if (normWinFull.find(normSmtcFull) != std::wstring::npos) return true;

    std::wstring normSmtcCore = NormalizeForMatch(StripSiteAndBrowserSuffix(smtcTitle));
    std::wstring normWinCore = NormalizeForMatch(StripSiteAndBrowserSuffix(winTitle));

    if (normSmtcCore.size() >= 2 && !normWinCore.empty()) {
        if (normWinCore == normSmtcCore) return true;
        if (normWinCore.find(normSmtcCore) != std::wstring::npos) return true;
        if (normWinCore.size() >= 4 && normSmtcCore.find(normWinCore) != std::wstring::npos) return true;
    }

    // Prefix fallback if browser truncated a long title
    size_t checkLen = std::min<size_t>(normSmtcCore.size(), 12);
    if (checkLen >= 5 && normWinCore.find(normSmtcCore.substr(0, checkLen)) != std::wstring::npos) {
        return true;
    }
    return false;
}

bool CheckIsPipWindow(const std::wstring& titleLower) {
    // Only match explicit Picture-in-Picture titles; do NOT guess from WS_EX_TOPMOST
    // because Chrome temporarily marks dragged tab windows as topmost mid-drag!
    return titleLower.find(L"画中画") != std::wstring::npos ||
           titleLower.find(L"picture in picture") != std::wstring::npos ||
           titleLower.find(L"picture-in-picture") != std::wstring::npos;
}

bool CheckIsMediaSite(const std::wstring& titleLower, const AppConfig& cfg) {
    for (const auto& kw : cfg.mediaKeywords) {
        if (!kw.empty() && titleLower.find(kw) != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

} // namespace

WindowTracker::WindowTracker() {
    RefreshMonitors();
}

void WindowTracker::RefreshMonitors() {
    monitors_.clear();
    primaryRect_ = {0, 0, 1920, 1080};
    hasLeftMonitor_ = false;
    hasRightMonitor_ = false;

    auto enumProc = [](HMONITOR hMon, HDC, LPRECT, LPARAM lParam) -> BOOL {
        auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(lParam);
        MONITORINFOEXW mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hMon, &mi)) {
            MonitorEntry e;
            e.hMonitor = hMon;
            e.rect = mi.rcMonitor;
            e.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
            e.deviceName = mi.szDevice;
            list->push_back(std::move(e));
        }
        return TRUE;
    };

    EnumDisplayMonitors(nullptr, nullptr, enumProc, (LPARAM)&monitors_);

    for (const auto& m : monitors_) {
        if (m.isPrimary) {
            primaryRect_ = m.rect;
            break;
        }
    }

    int primaryW = primaryRect_.right - primaryRect_.left;
    if (primaryW <= 0) primaryW = 1920;
    leftScreenCenterX_ = (float)primaryRect_.left - primaryW * 0.5f;
    rightScreenCenterX_ = (float)primaryRect_.right + primaryW * 0.5f;

    float minLeftCenter = 1e30f;
    float maxRightCenter = -1e30f;

    for (auto& m : monitors_) {
        float monCx = 0.5f * (float)(m.rect.left + m.rect.right);
        if (m.isPrimary) {
            m.zone = ScreenZone::Center;
        } else if (m.rect.right <= primaryRect_.left + 16 || monCx < (float)primaryRect_.left) {
            m.zone = ScreenZone::Left;
            if (!hasLeftMonitor_ || monCx < minLeftCenter) {
                minLeftCenter = monCx;
                hasLeftMonitor_ = true;
            }
        } else if (m.rect.left >= primaryRect_.right - 16 || monCx > (float)primaryRect_.right) {
            m.zone = ScreenZone::Right;
            if (!hasRightMonitor_ || monCx > maxRightCenter) {
                maxRightCenter = monCx;
                hasRightMonitor_ = true;
            }
        } else {
            m.zone = ScreenZone::Center;
        }
    }

    if (hasLeftMonitor_) leftScreenCenterX_ = minLeftCenter;
    if (hasRightMonitor_) rightScreenCenterX_ = maxRightCenter;
}

ScreenZone WindowTracker::ClassifyMonitor(HMONITOR hMon, const RECT& fallbackRect) const {
    for (const auto& m : monitors_) {
        if (m.hMonitor == hMon) return m.zone;
    }
    float cx = 0.5f * (float)(fallbackRect.left + fallbackRect.right);
    if (cx < (float)primaryRect_.left) return ScreenZone::Left;
    if (cx > (float)primaryRect_.right) return ScreenZone::Right;
    return ScreenZone::Center;
}

std::wstring WindowTracker::GetExeNameCached(DWORD pid) {
    if (pid == 0) return {};
    auto it = pidExeCache_.find(pid);
    if (it != pidExeCache_.end()) return it->second;

    std::wstring exeLower;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (hProc) {
        wchar_t path[MAX_PATH * 2] = {};
        DWORD sz = (DWORD)(sizeof(path) / sizeof(path[0]));
        if (QueryFullProcessImageNameW(hProc, 0, path, &sz)) {
            exeLower = ExtractBaseNameLower(std::wstring(path, sz));
        }
        CloseHandle(hProc);
    }
    pidExeCache_[pid] = exeLower;
    return exeLower;
}

void WindowTracker::PruneCaches() {
    ULONGLONG now = GetTickCount64();
    if (now - lastCachePruneTick_ < 15000) return;
    lastCachePruneTick_ = now;

    if (pidExeCache_.size() > 256) {
        pidExeCache_.clear();
    }
    for (auto it = lastNonMinMonitor_.begin(); it != lastNonMinMonitor_.end(); ) {
        if (!IsWindow(it->first)) it = lastNonMinMonitor_.erase(it);
        else ++it;
    }
    for (auto it = lastFocusTick_.begin(); it != lastFocusTick_.end(); ) {
        if (!IsWindow(it->first)) it = lastFocusTick_.erase(it);
        else ++it;
    }
}

void WindowTracker::NotifyForegroundWindow(HWND hwnd) {
    if (!hwnd) return;
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (root) hwnd = root;
    currentForegroundHwnd_ = hwnd;
    lastFocusTick_[hwnd] = GetTickCount64();
}

void WindowTracker::NotifyWindowDestroyed(HWND hwnd) {
    if (!hwnd) return;
    lastNonMinMonitor_.erase(hwnd);
    lastFocusTick_.erase(hwnd);
    if (currentForegroundHwnd_ == hwnd) currentForegroundHwnd_ = nullptr;
    for (auto& kv : pinStates_) {
        if (kv.second.pinnedHwnd == hwnd) {
            kv.second.pinnedHwnd = nullptr;
        }
    }
}

std::vector<BrowserWindowInfo> WindowTracker::EnumerateBrowserWindows(const AppConfig& cfg) {
    PruneCaches();

    struct EnumCtx {
        WindowTracker* self;
        const AppConfig* cfg;
        std::vector<BrowserWindowInfo> out;
    } ctx{this, &cfg, {}};

    auto proc = [](HWND hwnd, LPARAM lParam) -> BOOL {
        auto* c = reinterpret_cast<EnumCtx*>(lParam);
        if (!IsWindowVisible(hwnd)) return TRUE;

        LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (exStyle & WS_EX_TOOLWINDOW) return TRUE;
        if (GetWindow(hwnd, GW_OWNER) != nullptr && !(exStyle & WS_EX_TOPMOST)) return TRUE;

        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked)))) {
            if (cloaked & DWM_CLOAKED_APP) return TRUE;
        }

        int titleLen = GetWindowTextLengthW(hwnd);
        if (titleLen <= 0) return TRUE;

        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0) return TRUE;

        std::wstring exeLower = c->self->GetExeNameCached(pid);
        if (!IsTrackedBrowserExe(*c->cfg, exeLower)) return TRUE;

        std::wstring title((size_t)titleLen + 1, L'\0');
        int copied = GetWindowTextW(hwnd, &title[0], titleLen + 1);
        if (copied <= 0) return TRUE;
        title.resize((size_t)copied);

        bool iconic = IsIconic(hwnd) != FALSE;
        RECT rc = {};
        HMONITOR hMon = nullptr;

        if (iconic) {
            WINDOWPLACEMENT wp = {};
            wp.length = sizeof(wp);
            if (GetWindowPlacement(hwnd, &wp)) {
                rc = wp.rcNormalPosition;
            }
            auto prevIt = c->self->lastNonMinMonitor_.find(hwnd);
            if (prevIt != c->self->lastNonMinMonitor_.end()) {
                hMon = prevIt->second;
            } else {
                hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
            }
        } else {
            if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
                GetWindowRect(hwnd, &rc);
            }
            hMon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            if (hMon) {
                c->self->lastNonMinMonitor_[hwnd] = hMon;
            }
        }

        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        if (w < 200 || h < 110) return TRUE;

        std::wstring titleLower = ToLowerCopy(title);

        BrowserWindowInfo info;
        info.hwnd = hwnd;
        info.pid = pid;
        info.exeNameLower = exeLower;
        info.title = std::move(title);
        info.rect = rc;
        info.hMonitor = hMon;
        info.zone = c->self->ClassifyMonitor(hMon, rc);
        info.isMinimized = iconic;
        info.isCloakedShell = (cloaked & DWM_CLOAKED_SHELL) != 0;
        info.isPip = CheckIsPipWindow(titleLower);
        info.isMediaSite = CheckIsMediaSite(titleLower, *c->cfg);

        c->out.push_back(std::move(info));
        return TRUE;
    };

    EnumWindows(proc, (LPARAM)&ctx);
    return ctx.out;
}

float WindowTracker::ComputePanForWindow(const BrowserWindowInfo& win, const AppConfig& cfg) const {
    if (cfg.panMode == PanMode::ByMonitor) {
        if (win.zone == ScreenZone::Left) return -1.0f;
        if (win.zone == ScreenZone::Right) return 1.0f;
        return 0.0f;
    }

    // Continuous mode: smooth horizontal pan relative to primary monitor center
    float winCx = 0.5f * (float)(win.rect.left + win.rect.right);
    float pLeft = (float)primaryRect_.left;
    float pRight = (float)primaryRect_.right;
    float pW = std::max(1.0f, pRight - pLeft);
    float pCx = 0.5f * (pLeft + pRight);
    float dz = cfg.centerDeadzone * pW * 0.5f;

    if (std::fabs(winCx - pCx) <= dz) {
        return 0.0f;
    }
    if (winCx < pCx) {
        float startX = pCx - dz;
        float endX = std::min(leftScreenCenterX_, startX - 100.0f);
        float t = (startX - winCx) / (startX - endX);
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        return -t;
    } else {
        float startX = pCx + dz;
        float endX = std::max(rightScreenCenterX_, startX + 100.0f);
        float t = (winCx - startX) / (endX - startX);
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        return t;
    }
}

void WindowTracker::PanToGains(float pan, float farChannelGain, bool equalPower, float& outLeft, float& outRight) {
    if (pan < -1.0f) pan = -1.0f;
    if (pan > 1.0f) pan = 1.0f;
    if (farChannelGain < 0.0f) farChannelGain = 0.0f;
    if (farChannelGain > 0.95f) farChannelGain = 0.95f;

    float l0 = 1.0f;
    float r0 = 1.0f;
    if (pan <= 0.0f) {
        l0 = 1.0f;
        r0 = 1.0f - (-pan) * (1.0f - farChannelGain);
    } else {
        l0 = 1.0f - pan * (1.0f - farChannelGain);
        r0 = 1.0f;
    }

    if (equalPower) {
        // Perceptual equal-loudness pan law (L_1.6 norm, ~-3.8 dB center law):
        // Keeps perceived loudness constant between side monitors and center monitor
        // for both stereo music and centered voice/commentary, so gliding back to center
        // feels like the sound moves to the middle instead of suddenly getting louder.
        constexpr float kNorm = 1.6f;
        float edgeEnergy = std::pow(1.0f + std::pow(farChannelGain, kNorm), 1.0f / kNorm);
        float curEnergy = std::pow(std::pow(l0, kNorm) + std::pow(r0, kNorm), 1.0f / kNorm);
        if (curEnergy > 1e-5f && edgeEnergy < curEnergy) {
            float scale = edgeEnergy / curEnergy;
            l0 *= scale;
            r0 *= scale;
        }
    }

    outLeft = l0;
    outRight = r0;
}

const wchar_t* WindowTracker::ZoneToChinese(ScreenZone z) {
    switch (z) {
        case ScreenZone::Left: return L"左屏";
        case ScreenZone::Right: return L"右屏";
        default: return L"主屏";
    }
}

ResolvedAudioTarget WindowTracker::ResolveTargetForBrowser(
    const AppConfig& cfg,
    const std::vector<BrowserWindowInfo>& allWindows,
    DWORD ownerPid,
    const std::wstring& exeNameLower,
    bool isPlayingNow,
    SmtcHelper& smtc,
    bool syncSmtc) {

    ResolvedAudioTarget res;
    res.ownerPid = ownerPid;
    res.exeNameLower = exeNameLower;

    // 1. Collect candidate windows for this browser instance (prefer exact ownerPid match)
    std::vector<const BrowserWindowInfo*> candidates;
    if (ownerPid != 0) {
        for (const auto& w : allWindows) {
            if (w.pid == ownerPid) candidates.push_back(&w);
        }
    }
    if (candidates.empty()) {
        for (const auto& w : allWindows) {
            if (w.exeNameLower == exeNameLower) candidates.push_back(&w);
        }
    }
    if (candidates.empty()) {
        return res;
    }

    std::wstring groupKey = (ownerPid != 0)
        ? (exeNameLower + L"#" + std::to_wstring(ownerPid))
        : exeNameLower;
    GroupPinState& pin = pinStates_[groupKey];
    ULONGLONG now = GetTickCount64();

    bool playbackJustStarted = isPlayingNow && !pin.wasPlaying && (now - pin.lastPlayingTick > 3500);
    if (isPlayingNow) {
        pin.lastPlayingTick = now;
    }
    bool recentlyPlaying = isPlayingNow || (pin.lastPlayingTick > 0 && (now - pin.lastPlayingTick <= 4000));

    auto findCandidateByHwnd = [&](HWND h) -> const BrowserWindowInfo* {
        if (!h) return nullptr;
        for (const auto* c : candidates) {
            if (c->hwnd == h) return c;
        }
        return nullptr;
    };

    auto pickMostRecentlyFocused = [&]() -> const BrowserWindowInfo* {
        const BrowserWindowInfo* best = nullptr;
        ULONGLONG bestTick = 0;
        for (const auto* c : candidates) {
            if (c->hwnd == currentForegroundHwnd_) return c;
            auto it = lastFocusTick_.find(c->hwnd);
            if (it != lastFocusTick_.end() && it->second > bestTick) {
                bestTick = it->second;
                best = c;
            }
        }
        // Prefer non-minimized, non-cloaked top Z-order window as fallback
        if (!best) {
            for (const auto* c : candidates) {
                if (!c->isMinimized && !c->isCloakedShell) return c;
            }
            best = candidates[0];
        }
        return best;
    };

    const BrowserWindowInfo* chosen = nullptr;
    std::wstring reason;

    // Layer 1: Single-window fast path
    if (candidates.size() == 1) {
        chosen = candidates[0];
        reason = L"single-window";
        if (isPlayingNow) {
            pin.pinnedHwnd = chosen->hwnd;
            // Pre-warm SMTC cache while playing so dragging out a 2nd silent window never sees an empty cache
            if (!syncSmtc) smtc.GetSessionsNonBlocking(1200);
        }
    } else {
        // Check if all candidates are on the same monitor (skip SMTC in ByMonitor mode)
        bool allSameZone = true;
        ScreenZone firstZone = candidates[0]->zone;
        for (size_t i = 1; i < candidates.size(); ++i) {
            if (candidates[i]->zone != firstZone) {
                allSameZone = false;
                break;
            }
        }

        if (cfg.panMode == PanMode::ByMonitor && allSameZone) {
            // Preserve existing pinned playing window so opening a new silent window on the same screen
            // does NOT hijack the pin before the user drags that new window to another monitor!
            const BrowserWindowInfo* pinned = recentlyPlaying ? findCandidateByHwnd(pin.pinnedHwnd) : nullptr;
            if (pinned) {
                chosen = pinned;
                reason = L"same-monitor-pinned";
            } else {
                chosen = pickMostRecentlyFocused();
                reason = L"same-monitor";
                if (isPlayingNow && chosen) pin.pinnedHwnd = chosen->hwnd;
            }
            if (isPlayingNow && !syncSmtc) smtc.GetSessionsNonBlocking(1200);
        } else {
            // Multi-window across different monitors!
            const BrowserWindowInfo* existingPinned = recentlyPlaying ? findCandidateByHwnd(pin.pinnedHwnd) : nullptr;

            // Layer 2: Active Picture-in-Picture window
            if (recentlyPlaying) {
                for (const auto* c : candidates) {
                    if (c->isPip && !c->isMinimized) {
                        chosen = c;
                        reason = L"pip-window";
                        pin.pinnedHwnd = c->hwnd;
                        break;
                    }
                }
            }

            // Layer 3: Windows SMTC exact playing title match (works even when unfocused!)
            if (!chosen && recentlyPlaying) {
                auto smtcSessions = syncSmtc
                    ? smtc.QuerySessionsSync(1200)
                    : smtc.GetSessionsNonBlocking(700);

                // If we already have a valid pinned window, only allow actively Playing sessions (pass 0)
                // to re-pin, so a newly opened paused tab cannot hijack the playing window.
                int maxPass = existingPinned ? 1 : 2;
                for (int pass = 0; pass < maxPass && !chosen; ++pass) {
                    for (const auto& s : smtcSessions) {
                        if (pass == 0 && !s.isPlaying) continue;
                        if (pass == 1 && !s.isCurrent) continue;
                        if (!SmtcAppMatchesBrowser(s.appIdLower, exeNameLower)) continue;
                        if (s.title.empty()) continue;

                        for (const auto* c : candidates) {
                            if (TitleMatchesSmtc(c->title, s.title)) {
                                chosen = c;
                                reason = L"smtc-title-match";
                                pin.pinnedHwnd = c->hwnd;
                                pin.lastMatchedSmtcTitle = s.title;
                                break;
                            }
                        }
                        if (chosen) break;
                    }
                }
            }

            // Layer 4: On fresh playback start, capture the focused browser window
            if (!chosen && playbackJustStarted) {
                const BrowserWindowInfo* focused = findCandidateByHwnd(currentForegroundHwnd_);
                if (focused) {
                    chosen = focused;
                    reason = L"playback-start-focus";
                    pin.pinnedHwnd = focused->hwnd;
                }
            }

            // Layer 5: Sticky pinned window while audio keeps playing (covers silent new windows & background tabs!)
            if (!chosen && existingPinned) {
                chosen = existingPinned;
                reason = L"sticky-playing-window";
            }

            // Layer 6: Media-site title heuristic (e.g. Bilibili / YouTube / Twitch)
            if (!chosen) {
                const BrowserWindowInfo* sideMedia = nullptr;
                const BrowserWindowInfo* anyMedia = nullptr;
                for (const auto* c : candidates) {
                    if (!c->isMediaSite) continue;
                    if (!anyMedia) anyMedia = c;
                    if (c->zone != ScreenZone::Center && !sideMedia) {
                        sideMedia = c;
                    }
                }
                if (sideMedia) {
                    chosen = sideMedia;
                    reason = L"media-site-side";
                    if (isPlayingNow) pin.pinnedHwnd = chosen->hwnd;
                } else if (anyMedia) {
                    chosen = anyMedia;
                    reason = L"media-site-title";
                    if (isPlayingNow) pin.pinnedHwnd = chosen->hwnd;
                }
            }

            // Layer 7: Most recently focused browser window
            if (!chosen) {
                chosen = pickMostRecentlyFocused();
                reason = L"recent-focus";
                if (isPlayingNow && chosen) pin.pinnedHwnd = chosen->hwnd;
            }
        }
    }

    pin.wasPlaying = isPlayingNow;

    if (chosen) {
        res.valid = true;
        res.hwnd = chosen->hwnd;
        res.title = chosen->title;
        res.zone = chosen->zone;
        res.targetPan = ComputePanForWindow(*chosen, cfg);
        PanToGains(res.targetPan, cfg.farChannelGain, cfg.equalPower, res.leftGain, res.rightGain);
        res.matchReason = reason;
    }
    return res;
}
