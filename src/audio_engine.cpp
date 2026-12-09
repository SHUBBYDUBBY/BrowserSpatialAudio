#include "audio_engine.h"

#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <tlhelp32.h>

#ifndef __IAudioMeterInformation_INTERFACE_DEFINED__
#define __IAudioMeterInformation_INTERFACE_DEFINED__
struct IAudioMeterInformation : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* pfPeak) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT* pnChannelCount) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT32 u32ChannelCount, float* afPeakValues) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD* pdwHardwareSupportMask) = 0;
};
#endif

#include <atomic>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {

// Context GUID passed to SetAllVolumes so Windows audio mixer knows it's our app
static const GUID kAudioEventContext =
    {0x6c42b21f, 0x9347, 0x4b0d, {0x8e, 0x3b, 0x2a, 0x51, 0x89, 0x0c, 0x71, 0x44}};

static const IID kIID_IMMDeviceEnumerator = __uuidof(IMMDeviceEnumerator);
static const CLSID kCLSID_MMDeviceEnumerator = __uuidof(MMDeviceEnumerator);
static const IID kIID_IAudioSessionManager2 = __uuidof(IAudioSessionManager2);
static const IID kIID_IAudioSessionControl2 = __uuidof(IAudioSessionControl2);
static const IID kIID_IChannelAudioVolume = __uuidof(IChannelAudioVolume);
static const IID kIID_IAudioMeterInformation =
    {0xC02216F6, 0x8C67, 0x4B5B, {0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64}};

class DeviceNotifyClient final : public IMMNotificationClient {
public:
    DeviceNotifyClient(HWND hwnd, UINT msg)
        : ref_(1), hwnd_(hwnd), msg_(msg) {}

    void Detach() { hwnd_ = nullptr; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(IMMNotificationClient))) {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)ref_.fetch_add(1) + 1; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = (ULONG)ref_.fetch_sub(1) - 1;
        if (c == 0) delete this;
        return c;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { Notify(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { Notify(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { Notify(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole, LPCWSTR) override {
        if (flow == eRender) Notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    void Notify() {
        HWND h = hwnd_.load();
        if (h) PostMessageW(h, msg_, 0, 0);
    }

    std::atomic<LONG> ref_;
    std::atomic<HWND> hwnd_;
    UINT msg_;
};

class SessionNotifyClient final : public IAudioSessionNotification {
public:
    SessionNotifyClient(HWND hwnd, UINT msg)
        : ref_(1), hwnd_(hwnd), msg_(msg) {}

    void Detach() { hwnd_ = nullptr; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(IAudioSessionNotification))) {
            *ppv = static_cast<IAudioSessionNotification*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)ref_.fetch_add(1) + 1; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = (ULONG)ref_.fetch_sub(1) - 1;
        if (c == 0) delete this;
        return c;
    }

    HRESULT STDMETHODCALLTYPE OnSessionCreated(IAudioSessionControl*) override {
        HWND h = hwnd_.load();
        if (h) PostMessageW(h, msg_, 0, 0);
        return S_OK;
    }

private:
    std::atomic<LONG> ref_;
    std::atomic<HWND> hwnd_;
    UINT msg_;
};

std::wstring GetEndpointFriendlyName(IMMDevice* dev) {
    if (!dev) return {};
    IPropertyStore* props = nullptr;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &props)) || !props) return {};
    PROPVARIANT pv;
    PropVariantInit(&pv);
    std::wstring name;
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &pv))) {
        if (pv.vt == VT_LPWSTR && pv.pwszVal) {
            name = pv.pwszVal;
        }
    }
    PropVariantClear(&pv);
    props->Release();
    return name;
}

std::wstring QueryProcessExeLower(DWORD pid) {
    if (pid == 0) return {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t path[MAX_PATH * 2] = {};
    DWORD sz = (DWORD)(sizeof(path) / sizeof(path[0]));
    std::wstring out;
    if (QueryFullProcessImageNameW(hProc, 0, path, &sz)) {
        out = ExtractBaseNameLower(std::wstring(path, sz));
    }
    CloseHandle(hProc);
    return out;
}

DWORD WalkSameExeParentPid(DWORD startPid, const std::wstring& exeLower) {
    if (startPid == 0 || exeLower.empty()) return startPid;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return startPid;

    std::unordered_map<DWORD, std::pair<DWORD, std::wstring>> table;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            table[pe.th32ProcessID] = {pe.th32ParentProcessID, ToLowerCopy(pe.szExeFile)};
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    DWORD cur = startPid;
    for (int hop = 0; hop < 4; ++hop) {
        auto it = table.find(cur);
        if (it == table.end()) break;
        DWORD parent = it->second.first;
        if (parent == 0 || parent == cur) break;
        auto pit = table.find(parent);
        if (pit == table.end()) break;
        if (pit->second.second != exeLower) break;
        cur = parent;
    }
    return cur;
}

void BuildChannelVolumes(UINT32 chCount, float leftGain, float rightGain, std::vector<float>& out) {
    out.assign(chCount, 1.0f);
    if (chCount <= 1) {
        return;
    }
    if (chCount == 2) {
        out[0] = leftGain;
        out[1] = rightGain;
        return;
    }
    float avg = 0.5f * (leftGain + rightGain);
    float lfe = 0.35f + 0.65f * avg; // Keep low-frequency energy slightly fuller
    if (chCount == 4) {
        // Quad: FL, FR, BL, BR
        out[0] = leftGain;  out[1] = rightGain;
        out[2] = leftGain;  out[3] = rightGain;
    } else if (chCount == 6) {
        // 5.1: FL, FR, FC, LFE, BL, BR
        out[0] = leftGain;  out[1] = rightGain;
        out[2] = avg;       out[3] = lfe;
        out[4] = leftGain;  out[5] = rightGain;
    } else if (chCount == 8) {
        // 7.1: FL, FR, FC, LFE, BL, BR, SL, SR
        out[0] = leftGain;  out[1] = rightGain;
        out[2] = avg;       out[3] = lfe;
        out[4] = leftGain;  out[5] = rightGain;
        out[6] = leftGain;  out[7] = rightGain;
    } else {
        for (UINT32 i = 0; i < chCount; ++i) {
            out[i] = (i % 2 == 0) ? leftGain : rightGain;
        }
    }
}

void ApplyChannelGainIfNeeded(IChannelAudioVolume* chanVol, float leftGain, float rightGain,
                              UINT32* outChannels = nullptr, float* outActualL = nullptr, float* outActualR = nullptr) {
    if (!chanVol) return;
    UINT32 chCount = 0;
    if (FAILED(chanVol->GetChannelCount(&chCount)) || chCount == 0 || chCount > 16) return;
    if (outChannels) *outChannels = chCount;

    std::vector<float> cur(chCount, 1.0f);
    if (FAILED(chanVol->GetAllVolumes(chCount, cur.data()))) return;

    std::vector<float> target;
    BuildChannelVolumes(chCount, leftGain, rightGain, target);

    bool diff = false;
    for (UINT32 i = 0; i < chCount; ++i) {
        if (std::fabs(cur[i] - target[i]) > 0.004f) {
            diff = true;
            break;
        }
    }
    if (diff) {
        chanVol->SetAllVolumes(chCount, target.data(), &kAudioEventContext);
        if (outActualL) *outActualL = target[0];
        if (outActualR) *outActualR = (chCount >= 2 ? target[1] : target[0]);
    } else {
        if (outActualL) *outActualL = cur[0];
        if (outActualR) *outActualR = (chCount >= 2 ? cur[1] : cur[0]);
    }
}

} // namespace

struct EndpointEntry {
    std::wstring friendlyName;
    IMMDevice* device = nullptr;
    IAudioSessionManager2* mgr = nullptr;
    SessionNotifyClient* sessionNotify = nullptr;
};

struct PidOwnerInfo {
    bool isBrowser = false;
    std::wstring exeNameLower;
    DWORD ownerBrowserPid = 0;
    ULONGLONG cachedTick = 0;
};

struct RampState {
    float curLeft = 1.0f;
    float curRight = 1.0f;
    float targetLeft = 1.0f;
    float targetRight = 1.0f;
    ULONGLONG lastStepTick = 0;
    ULONGLONG lastSeenTick = 0;
};

struct AudioEngine::Impl {
    HWND notifyHwnd = nullptr;
    UINT msgDevicesChanged = 0;
    UINT msgSessionCreated = 0;

    IMMDeviceEnumerator* enumerator = nullptr;
    DeviceNotifyClient* deviceNotify = nullptr;
    std::vector<EndpointEntry> endpoints;

    std::unordered_map<DWORD, PidOwnerInfo> pidOwnerCache;
    std::unordered_map<std::wstring, RampState> ramps;
    ULONGLONG lastCachePruneTick = 0;

    void ClearEndpoints() {
        for (auto& e : endpoints) {
            if (e.sessionNotify) {
                e.sessionNotify->Detach();
                if (e.mgr) e.mgr->UnregisterSessionNotification(e.sessionNotify);
                e.sessionNotify->Release();
            }
            if (e.mgr) e.mgr->Release();
            if (e.device) e.device->Release();
        }
        endpoints.clear();
    }

    PidOwnerInfo ResolvePidOwner(DWORD sessionPid, const AppConfig& cfg) {
        ULONGLONG now = GetTickCount64();
        auto it = pidOwnerCache.find(sessionPid);
        if (it != pidOwnerCache.end() && (now - it->second.cachedTick) < 15000) {
            return it->second;
        }

        PidOwnerInfo info;
        info.cachedTick = now;
        info.exeNameLower = QueryProcessExeLower(sessionPid);
        if (IsTrackedBrowserExe(cfg, info.exeNameLower)) {
            info.isBrowser = true;
            info.ownerBrowserPid = WalkSameExeParentPid(sessionPid, info.exeNameLower);
        }
        pidOwnerCache[sessionPid] = info;
        return info;
    }

    void PruneCaches() {
        ULONGLONG now = GetTickCount64();
        if (now - lastCachePruneTick < 20000) return;
        lastCachePruneTick = now;

        for (auto it = pidOwnerCache.begin(); it != pidOwnerCache.end(); ) {
            if (now - it->second.cachedTick > 30000) it = pidOwnerCache.erase(it);
            else ++it;
        }
        for (auto it = ramps.begin(); it != ramps.end(); ) {
            if (now - it->second.lastSeenTick > 60000) it = ramps.erase(it);
            else ++it;
        }
    }
};

AudioEngine::AudioEngine() : impl_(new Impl()) {}

AudioEngine::~AudioEngine() {
    Shutdown();
    delete impl_;
    impl_ = nullptr;
}

bool AudioEngine::Initialize(HWND notifyHwnd, UINT msgDevicesChanged, UINT msgSessionCreated) {
    impl_->notifyHwnd = notifyHwnd;
    impl_->msgDevicesChanged = msgDevicesChanged;
    impl_->msgSessionCreated = msgSessionCreated;

    HRESULT hr = CoCreateInstance(
        kCLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
        kIID_IMMDeviceEnumerator, (void**)&impl_->enumerator);
    if (FAILED(hr) || !impl_->enumerator) {
        return false;
    }

    if (notifyHwnd && msgDevicesChanged) {
        impl_->deviceNotify = new DeviceNotifyClient(notifyHwnd, msgDevicesChanged);
        impl_->enumerator->RegisterEndpointNotificationCallback(impl_->deviceNotify);
    }

    RefreshEndpoints();
    return true;
}

void AudioEngine::Shutdown() {
    if (!impl_) return;
    impl_->ClearEndpoints();
    if (impl_->deviceNotify) {
        impl_->deviceNotify->Detach();
        if (impl_->enumerator) {
            impl_->enumerator->UnregisterEndpointNotificationCallback(impl_->deviceNotify);
        }
        impl_->deviceNotify->Release();
        impl_->deviceNotify = nullptr;
    }
    if (impl_->enumerator) {
        impl_->enumerator->Release();
        impl_->enumerator = nullptr;
    }
}

void AudioEngine::RefreshEndpoints() {
    if (!impl_ || !impl_->enumerator) return;
    impl_->ClearEndpoints();

    IMMDeviceCollection* col = nullptr;
    if (FAILED(impl_->enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) || !col) {
        return;
    }

    UINT count = 0;
    if (SUCCEEDED(col->GetCount(&count))) {
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (FAILED(col->Item(i, &dev)) || !dev) continue;

            IAudioSessionManager2* mgr = nullptr;
            if (FAILED(dev->Activate(kIID_IAudioSessionManager2, CLSCTX_ALL, nullptr, (void**)&mgr)) || !mgr) {
                dev->Release();
                continue;
            }

            EndpointEntry entry;
            entry.friendlyName = GetEndpointFriendlyName(dev);
            entry.device = dev;
            entry.mgr = mgr;

            if (impl_->notifyHwnd && impl_->msgSessionCreated) {
                // Note: calling GetSessionEnumerator once is required by WASAPI before OnSessionCreated fires reliably!
                IAudioSessionEnumerator* primeEnum = nullptr;
                if (SUCCEEDED(mgr->GetSessionEnumerator(&primeEnum)) && primeEnum) {
                    primeEnum->Release();
                }
                entry.sessionNotify = new SessionNotifyClient(impl_->notifyHwnd, impl_->msgSessionCreated);
                if (FAILED(mgr->RegisterSessionNotification(entry.sessionNotify))) {
                    entry.sessionNotify->Release();
                    entry.sessionNotify = nullptr;
                }
            }

            impl_->endpoints.push_back(std::move(entry));
        }
    }
    col->Release();
}

std::wstring AudioEngine::FriendlyBrowserName(const std::wstring& exeNameLower) {
    if (exeNameLower == L"chrome.exe") return L"Chrome";
    if (exeNameLower == L"msedge.exe") return L"Edge";
    if (exeNameLower == L"firefox.exe") return L"Firefox";
    if (exeNameLower == L"brave.exe") return L"Brave";
    if (exeNameLower == L"opera.exe") return L"Opera";
    if (exeNameLower == L"vivaldi.exe") return L"Vivaldi";
    if (exeNameLower == L"arc.exe") return L"Arc";
    if (exeNameLower == L"zen.exe") return L"Zen";
    if (exeNameLower == L"quark.exe") return L"夸克";
    if (exeNameLower == L"doubao.exe") return L"豆包";
    if (exeNameLower == L"qqbrowser.exe") return L"QQ浏览器";
    if (exeNameLower == L"360chrome.exe" || exeNameLower == L"360chromex.exe" || exeNameLower == L"360se.exe") return L"360浏览器";
    if (exeNameLower.size() > 4 && exeNameLower.substr(exeNameLower.size() - 4) == L".exe") {
        std::wstring s = exeNameLower.substr(0, exeNameLower.size() - 4);
        if (!s.empty()) s[0] = (wchar_t)towupper(s[0]);
        return s;
    }
    return exeNameLower;
}

AudioEngineStatus AudioEngine::Tick(
    const AppConfig& cfg,
    WindowTracker& tracker,
    SmtcHelper& smtc,
    bool collectDiagnostics,
    bool syncSmtc,
    bool readOnly) {

    AudioEngineStatus status;
    if (!impl_ || !impl_->enumerator) return status;
    impl_->PruneCaches();

    struct RawSession {
        std::wstring endpointName;
        DWORD sessionPid = 0;
        DWORD ownerBrowserPid = 0;
        std::wstring exeNameLower;
        std::wstring groupKey;
        bool isActive = false;
        float peak = 0.0f;
        IChannelAudioVolume* chanVol = nullptr;
    };

    std::vector<RawSession> found;
    std::unordered_map<std::wstring, bool> groupIsActive;
    std::unordered_map<std::wstring, bool> groupHasPeak;

    for (const auto& ep : impl_->endpoints) {
        if (!ep.mgr) continue;
        IAudioSessionEnumerator* sessEnum = nullptr;
        if (FAILED(ep.mgr->GetSessionEnumerator(&sessEnum)) || !sessEnum) continue;

        int sessCount = 0;
        if (SUCCEEDED(sessEnum->GetCount(&sessCount))) {
            for (int i = 0; i < sessCount; ++i) {
                IAudioSessionControl* ctrl = nullptr;
                if (FAILED(sessEnum->GetSession(i, &ctrl)) || !ctrl) continue;

                IAudioSessionControl2* ctrl2 = nullptr;
                if (FAILED(ctrl->QueryInterface(kIID_IAudioSessionControl2, (void**)&ctrl2)) || !ctrl2) {
                    ctrl->Release();
                    continue;
                }

                // Skip system sounds session
                if (ctrl2->IsSystemSoundsSession() == S_OK) {
                    ctrl2->Release();
                    ctrl->Release();
                    continue;
                }

                DWORD pid = 0;
                ctrl2->GetProcessId(&pid);
                ctrl2->Release();

                if (pid == 0) {
                    ctrl->Release();
                    continue;
                }

                PidOwnerInfo owner = impl_->ResolvePidOwner(pid, cfg);
                if (!owner.isBrowser) {
                    ctrl->Release();
                    continue;
                }

                AudioSessionState state = AudioSessionStateInactive;
                ctrl->GetState(&state);
                if (state == AudioSessionStateExpired) {
                    ctrl->Release();
                    continue;
                }

                float peak = 0.0f;
                IAudioMeterInformation* meter = nullptr;
                if (SUCCEEDED(ctrl->QueryInterface(kIID_IAudioMeterInformation, (void**)&meter)) && meter) {
                    meter->GetPeakValue(&peak);
                    meter->Release();
                }

                IChannelAudioVolume* chanVol = nullptr;
                if (FAILED(ctrl->QueryInterface(kIID_IChannelAudioVolume, (void**)&chanVol)) || !chanVol) {
                    ctrl->Release();
                    continue;
                }
                ctrl->Release();

                bool isActive = (state == AudioSessionStateActive);
                bool hasPeak = isActive && (peak > 0.0004f);

                std::wstring groupKey = owner.exeNameLower + L"#" + std::to_wstring(owner.ownerBrowserPid);
                if (isActive) groupIsActive[groupKey] = true;
                if (hasPeak) groupHasPeak[groupKey] = true;

                RawSession rs;
                rs.endpointName = ep.friendlyName;
                rs.sessionPid = pid;
                rs.ownerBrowserPid = owner.ownerBrowserPid;
                rs.exeNameLower = owner.exeNameLower;
                rs.groupKey = groupKey;
                rs.isActive = isActive;
                rs.peak = peak;
                rs.chanVol = chanVol;
                found.push_back(std::move(rs));
            }
        }
        sessEnum->Release();
    }

    if (found.empty()) {
        return status;
    }

    // Enumerate browser windows once for all discovered browser audio groups
    std::vector<BrowserWindowInfo> allWindows;
    if (cfg.enabled) {
        allWindows = tracker.EnumerateBrowserWindows(cfg);
    }

    ULONGLONG now = GetTickCount64();
    std::unordered_map<std::wstring, ResolvedAudioTarget> resolvedByGroup;
    for (const auto& rs : found) {
        if (resolvedByGroup.find(rs.groupKey) != resolvedByGroup.end()) continue;
        ResolvedAudioTarget target;
        if (!cfg.enabled) {
            target.valid = true;
            target.ownerPid = rs.ownerBrowserPid;
            target.exeNameLower = rs.exeNameLower;
            target.zone = ScreenZone::Center;
            target.targetPan = 0.0f;
            target.leftGain = 1.0f;
            target.rightGain = 1.0f;
            target.matchReason = L"paused";
        } else {
            bool isPlaying = groupHasPeak[rs.groupKey] || groupIsActive[rs.groupKey];
            target = tracker.ResolveTargetForBrowser(
                cfg, allWindows, rs.ownerBrowserPid, rs.exeNameLower, isPlaying, smtc, syncSmtc);
        }

        float wantL = target.valid ? target.leftGain : 1.0f;
        float wantR = target.valid ? target.rightGain : 1.0f;
        if (cfg.enabled && cfg.swapLeftRight) {
            std::swap(wantL, wantR);
        }

        RampState& ramp = impl_->ramps[rs.groupKey];
        if (ramp.lastStepTick == 0) {
            ramp.curLeft = wantL;
            ramp.curRight = wantR;
            ramp.lastStepTick = now;
        }
        ramp.targetLeft = wantL;
        ramp.targetRight = wantR;
        ramp.lastSeenTick = now;

        float dtMs = (float)(now - ramp.lastStepTick);
        if (dtMs > 120.0f) dtMs = 120.0f;

        if (!cfg.enabled || cfg.smoothMs <= 0 || collectDiagnostics) {
            ramp.curLeft = wantL;
            ramp.curRight = wantR;
            ramp.lastStepTick = now;
        } else {
            float maxDelta = dtMs / (float)cfg.smoothMs;
            if (maxDelta < 0.0f) maxDelta = 0.0f;

            auto stepToward = [&](float& cur, float tgt) {
                float d = tgt - cur;
                if (std::fabs(d) <= 0.004f || std::fabs(d) <= maxDelta) {
                    cur = tgt;
                } else {
                    cur += (d > 0.0f ? maxDelta : -maxDelta);
                }
            };
            stepToward(ramp.curLeft, wantL);
            stepToward(ramp.curRight, wantR);
            ramp.lastStepTick = now;

            if (std::fabs(ramp.curLeft - wantL) > 0.004f || std::fabs(ramp.curRight - wantR) > 0.004f) {
                status.anyRamping = true;
            }
        }

        resolvedByGroup[rs.groupKey] = std::move(target);
    }

    int bestPriority = -1;

    // Apply per-group smoothed gains to every WASAPI session belonging to that group
    for (auto& rs : found) {
        const auto& target = resolvedByGroup[rs.groupKey];
        const auto& ramp = impl_->ramps[rs.groupKey];

        UINT32 ch = 0;
        float actL = ramp.curLeft;
        float actR = ramp.curRight;
        if (readOnly) {
            if (SUCCEEDED(rs.chanVol->GetChannelCount(&ch)) && ch > 0 && ch <= 16) {
                std::vector<float> cur(ch, 1.0f);
                if (SUCCEEDED(rs.chanVol->GetAllVolumes(ch, cur.data()))) {
                    actL = cur[0];
                    actR = (ch >= 2 ? cur[1] : cur[0]);
                }
            }
        } else {
            ApplyChannelGainIfNeeded(rs.chanVol, ramp.curLeft, ramp.curRight, &ch, &actL, &actR);
        }
        rs.chanVol->Release();
        rs.chanVol = nullptr;

        int prio = (rs.isActive && rs.peak > 0.0004f) ? 3 : (rs.isActive ? 2 : 1);
        if (prio > bestPriority) {
            bestPriority = prio;
            status.hasBrowserSession = true;
            status.isPlaying = rs.isActive;
            status.primaryBrowserLabel = FriendlyBrowserName(rs.exeNameLower);
            status.primaryZone = target.valid ? target.zone : ScreenZone::Center;
            status.leftGain = ramp.curLeft;
            status.rightGain = ramp.curRight;
        }

        if (collectDiagnostics) {
            BrowserSessionDiag d;
            d.endpointName = rs.endpointName;
            d.sessionPid = rs.sessionPid;
            d.ownerBrowserPid = rs.ownerBrowserPid;
            d.exeNameLower = rs.exeNameLower;
            d.isActive = rs.isActive;
            d.peak = rs.peak;
            d.channels = ch;
            d.currentLeft = actL;
            d.currentRight = actR;
            d.targetLeft = ramp.targetLeft;
            d.targetRight = ramp.targetRight;
            d.zone = target.valid ? target.zone : ScreenZone::Center;
            d.matchedTitle = target.title;
            d.matchReason = target.matchReason;
            status.sessions.push_back(std::move(d));
        }
    }

    return status;
}

void AudioEngine::RestoreAllBrowserSessions(const AppConfig& cfg) {
    if (!impl_ || !impl_->enumerator) return;

    for (const auto& ep : impl_->endpoints) {
        if (!ep.mgr) continue;
        IAudioSessionEnumerator* sessEnum = nullptr;
        if (FAILED(ep.mgr->GetSessionEnumerator(&sessEnum)) || !sessEnum) continue;

        int sessCount = 0;
        if (SUCCEEDED(sessEnum->GetCount(&sessCount))) {
            for (int i = 0; i < sessCount; ++i) {
                IAudioSessionControl* ctrl = nullptr;
                if (FAILED(sessEnum->GetSession(i, &ctrl)) || !ctrl) continue;

                IAudioSessionControl2* ctrl2 = nullptr;
                DWORD pid = 0;
                if (SUCCEEDED(ctrl->QueryInterface(kIID_IAudioSessionControl2, (void**)&ctrl2)) && ctrl2) {
                    if (ctrl2->IsSystemSoundsSession() != S_OK) {
                        ctrl2->GetProcessId(&pid);
                    }
                    ctrl2->Release();
                }

                if (pid != 0) {
                    PidOwnerInfo owner = impl_->ResolvePidOwner(pid, cfg);
                    if (owner.isBrowser) {
                        IChannelAudioVolume* chanVol = nullptr;
                        if (SUCCEEDED(ctrl->QueryInterface(kIID_IChannelAudioVolume, (void**)&chanVol)) && chanVol) {
                            ApplyChannelGainIfNeeded(chanVol, 1.0f, 1.0f);
                            chanVol->Release();
                        }
                    }
                }
                ctrl->Release();
            }
        }
        sessEnum->Release();
    }

    for (auto& kv : impl_->ramps) {
        kv.second.curLeft = 1.0f;
        kv.second.curRight = 1.0f;
        kv.second.targetLeft = 1.0f;
        kv.second.targetRight = 1.0f;
    }
}
