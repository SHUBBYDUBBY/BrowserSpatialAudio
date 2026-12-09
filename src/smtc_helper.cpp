#include "smtc_helper.h"
#include "config.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>
#include <inspectable.h>
#include <hstring.h>
#include <atomic>
#include <mutex>

namespace {

// Dynamic WinRT exports from combase.dll so we have zero link-time WinRT dependency.
using PFN_RoInitialize = HRESULT(WINAPI*)(int);
using PFN_RoUninitialize = void(WINAPI*)();
using PFN_RoGetActivationFactory = HRESULT(WINAPI*)(HSTRING, REFIID, void**);
using PFN_WindowsCreateStringReference = HRESULT(WINAPI*)(PCWSTR, UINT32, HSTRING_HEADER*, HSTRING*);
using PFN_WindowsGetStringRawBuffer = PCWSTR(WINAPI*)(HSTRING, UINT32*);
using PFN_WindowsDeleteString = HRESULT(WINAPI*)(HSTRING);

struct WinRtApi {
    HMODULE hCombase = nullptr;
    PFN_RoInitialize RoInitialize = nullptr;
    PFN_RoUninitialize RoUninitialize = nullptr;
    PFN_RoGetActivationFactory RoGetActivationFactory = nullptr;
    PFN_WindowsCreateStringReference WindowsCreateStringReference = nullptr;
    PFN_WindowsGetStringRawBuffer WindowsGetStringRawBuffer = nullptr;
    PFN_WindowsDeleteString WindowsDeleteString = nullptr;

    bool Load() {
        if (hCombase) return true;
        hCombase = LoadLibraryW(L"combase.dll");
        if (!hCombase) return false;
        RoInitialize = (PFN_RoInitialize)GetProcAddress(hCombase, "RoInitialize");
        RoUninitialize = (PFN_RoUninitialize)GetProcAddress(hCombase, "RoUninitialize");
        RoGetActivationFactory = (PFN_RoGetActivationFactory)GetProcAddress(hCombase, "RoGetActivationFactory");
        WindowsCreateStringReference = (PFN_WindowsCreateStringReference)GetProcAddress(hCombase, "WindowsCreateStringReference");
        WindowsGetStringRawBuffer = (PFN_WindowsGetStringRawBuffer)GetProcAddress(hCombase, "WindowsGetStringRawBuffer");
        WindowsDeleteString = (PFN_WindowsDeleteString)GetProcAddress(hCombase, "WindowsDeleteString");
        return RoInitialize && RoUninitialize && RoGetActivationFactory &&
               WindowsCreateStringReference && WindowsGetStringRawBuffer && WindowsDeleteString;
    }

    std::wstring ConsumeHString(HSTRING hs) const {
        if (!hs) return {};
        UINT32 len = 0;
        PCWSTR raw = WindowsGetStringRawBuffer(hs, &len);
        std::wstring out = (raw && len > 0) ? std::wstring(raw, len) : std::wstring();
        WindowsDeleteString(hs);
        return out;
    }
};

// Exact WinRT IIDs verified against Windows SDK 10.0.26100.0 winrt/windows.media.control.h
static const GUID kIID_IAgileObject =
    {0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}};

static const GUID kIID_ISmtcManagerStatics =
    {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};

static const GUID kIID_IAsyncOp_Manager_Completed =
    {0x10f0074e, 0x923d, 0x5510, {0x8f, 0x4a, 0xdd, 0xe3, 0x77, 0x54, 0xca, 0x0e}};

static const GUID kIID_IAsyncOp_MediaProps_Completed =
    {0x84593a3d, 0x951a, 0x55b6, {0x83, 0x53, 0x52, 0x05, 0xe5, 0x77, 0x79, 0x7b}};

// Minimal WinRT ABI interfaces (exact vtable order from Windows SDK)
struct ISmtcMediaProperties : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Title(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Subtitle(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumArtist(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Artist(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTitle(HSTRING* value) = 0;
};

struct ISmtcPlaybackInfo : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Controls(void** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackStatus(int* value) = 0;
};

template <typename TResult>
struct IWinRtAsyncOperation;

template <typename TResult>
struct IWinRtAsyncCompletedHandler : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Invoke(IWinRtAsyncOperation<TResult>* asyncInfo, int asyncStatus) = 0;
};

template <typename TResult>
struct IWinRtAsyncOperation : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IWinRtAsyncCompletedHandler<TResult>* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IWinRtAsyncCompletedHandler<TResult>** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(TResult* result) = 0;
};

struct ISmtcSession : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_SourceAppUserModelId(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetMediaPropertiesAsync(IWinRtAsyncOperation<ISmtcMediaProperties*>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTimelineProperties(void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPlaybackInfo(ISmtcPlaybackInfo** result) = 0;
};

struct IVectorView_SmtcSession : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 index, ISmtcSession** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* result) = 0;
};

struct ISmtcManager : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSession(ISmtcSession** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetSessions(IVectorView_SmtcSession** result) = 0;
};

struct ISmtcManagerStatics : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestAsync(IWinRtAsyncOperation<ISmtcManager*>** op) = 0;
};

template <typename TResult>
class SimpleAsyncHandler final : public IWinRtAsyncCompletedHandler<TResult> {
public:
    SimpleAsyncHandler(const GUID& handlerIid)
        : refCount_(1), handlerIid_(handlerIid), status_(-1) {
        event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }

    ~SimpleAsyncHandler() {
        if (event_) CloseHandle(event_);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualGUID(riid, IID_IUnknown) ||
            IsEqualGUID(riid, handlerIid_) ||
            IsEqualGUID(riid, kIID_IAgileObject)) {
            *ppv = static_cast<IWinRtAsyncCompletedHandler<TResult>*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return (ULONG)refCount_.fetch_add(1) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG c = (ULONG)refCount_.fetch_sub(1) - 1;
        if (c == 0) delete this;
        return c;
    }

    HRESULT STDMETHODCALLTYPE Invoke(IWinRtAsyncOperation<TResult>*, int asyncStatus) override {
        status_.store(asyncStatus);
        if (event_) SetEvent(event_);
        return S_OK;
    }

    bool Wait(DWORD timeoutMs, int& outStatus) const {
        if (!event_) return false;
        DWORD r = WaitForSingleObject(event_, timeoutMs);
        if (r == WAIT_OBJECT_0) {
            outStatus = status_.load();
            return true;
        }
        return false;
    }

private:
    std::atomic<LONG> refCount_;
    GUID handlerIid_;
    HANDLE event_ = nullptr;
    std::atomic<int> status_;
};

template <typename TResult>
bool AwaitWinRtAsync(IWinRtAsyncOperation<TResult>* op, const GUID& handlerIid, DWORD timeoutMs, TResult& outResult) {
    outResult = nullptr;
    if (!op) return false;
    auto* handler = new SimpleAsyncHandler<TResult>(handlerIid);
    HRESULT hr = op->put_Completed(handler);
    bool ok = false;
    if (SUCCEEDED(hr)) {
        int status = -1;
        if (handler->Wait(timeoutMs, status) && status == 1 /* Completed */) {
            if (SUCCEEDED(op->GetResults(&outResult)) && outResult != nullptr) {
                ok = true;
            }
        }
    }
    handler->Release();
    return ok;
}

} // namespace

struct SmtcHelper::Impl {
    std::mutex mu;
    std::vector<SmtcSessionInfo> cached;
    ULONGLONG lastUpdateTick = 0;

    HANDLE hThread = nullptr;
    HANDLE hWakeEvent = nullptr;
    HANDLE hDoneEvent = nullptr;
    std::atomic<bool> stopFlag{false};
    bool started = false;
};

SmtcHelper::SmtcHelper() : impl_(new Impl()) {
    impl_->hWakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    impl_->hDoneEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

SmtcHelper::~SmtcHelper() {
    Shutdown();
    if (impl_) {
        if (impl_->hWakeEvent) CloseHandle(impl_->hWakeEvent);
        if (impl_->hDoneEvent) CloseHandle(impl_->hDoneEvent);
        delete impl_;
        impl_ = nullptr;
    }
}

void SmtcHelper::EnsureWorkerStarted() {
    if (impl_->started) return;
    impl_->started = true;
    impl_->stopFlag.store(false);
    impl_->hThread = CreateThread(nullptr, 0, WorkerThreadProc, this, 0, nullptr);
}

void SmtcHelper::Shutdown() {
    if (!impl_ || !impl_->started) return;
    impl_->stopFlag.store(true);
    if (impl_->hWakeEvent) SetEvent(impl_->hWakeEvent);
    if (impl_->hThread) {
        WaitForSingleObject(impl_->hThread, 1500);
        CloseHandle(impl_->hThread);
        impl_->hThread = nullptr;
    }
    impl_->started = false;
}

std::vector<SmtcSessionInfo> SmtcHelper::GetSessionsNonBlocking(unsigned int maxAgeMs) {
    ULONGLONG now = GetTickCount64();
    std::vector<SmtcSessionInfo> copy;
    bool needRefresh = false;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        copy = impl_->cached;
        if (impl_->lastUpdateTick == 0 || (now - impl_->lastUpdateTick) >= maxAgeMs) {
            needRefresh = true;
        }
    }
    if (needRefresh) {
        EnsureWorkerStarted();
        SetEvent(impl_->hWakeEvent);
    }
    return copy;
}

std::vector<SmtcSessionInfo> SmtcHelper::QuerySessionsSync(unsigned int timeoutMs) {
    EnsureWorkerStarted();
    ResetEvent(impl_->hDoneEvent);
    SetEvent(impl_->hWakeEvent);
    WaitForSingleObject(impl_->hDoneEvent, timeoutMs);
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->cached;
}

unsigned long __stdcall SmtcHelper::WorkerThreadProc(void* param) {
    static_cast<SmtcHelper*>(param)->WorkerLoop();
    return 0;
}

void SmtcHelper::WorkerLoop() {
    WinRtApi api;
    if (!api.Load()) {
        SetEvent(impl_->hDoneEvent);
        return;
    }

    HRESULT hrInit = api.RoInitialize(1 /* RO_INIT_MULTITHREADED */);
    bool didInit = SUCCEEDED(hrInit);

    ISmtcManager* manager = nullptr;

    auto ensureManager = [&]() -> bool {
        if (manager) return true;
        static const wchar_t kClassName[] =
            L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
        HSTRING_HEADER hHeader = {};
        HSTRING hClass = nullptr;
        if (FAILED(api.WindowsCreateStringReference(kClassName, (UINT32)(wcslen(kClassName)), &hHeader, &hClass))) {
            return false;
        }
        ISmtcManagerStatics* statics = nullptr;
        HRESULT hr = api.RoGetActivationFactory(hClass, kIID_ISmtcManagerStatics, (void**)&statics);
        if (FAILED(hr) || !statics) return false;

        IWinRtAsyncOperation<ISmtcManager*>* op = nullptr;
        hr = statics->RequestAsync(&op);
        statics->Release();
        if (FAILED(hr) || !op) return false;

        bool ok = AwaitWinRtAsync(op, kIID_IAsyncOp_Manager_Completed, 1200, manager);
        op->Release();
        return ok && manager != nullptr;
    };

    while (!impl_->stopFlag.load()) {
        DWORD w = WaitForSingleObject(impl_->hWakeEvent, INFINITE);
        if (w != WAIT_OBJECT_0 || impl_->stopFlag.load()) break;

        std::vector<SmtcSessionInfo> results;
        if (ensureManager()) {
            std::wstring currentAppId;
            ISmtcSession* curSess = nullptr;
            if (SUCCEEDED(manager->GetCurrentSession(&curSess)) && curSess) {
                HSTRING hs = nullptr;
                if (SUCCEEDED(curSess->get_SourceAppUserModelId(&hs))) {
                    currentAppId = ToLowerCopy(api.ConsumeHString(hs));
                }
                curSess->Release();
            }

            IVectorView_SmtcSession* vec = nullptr;
            if (SUCCEEDED(manager->GetSessions(&vec)) && vec) {
                UINT32 count = 0;
                if (SUCCEEDED(vec->get_Size(&count))) {
                    if (count > 32) count = 32;
                    for (UINT32 i = 0; i < count; ++i) {
                        ISmtcSession* sess = nullptr;
                        if (FAILED(vec->GetAt(i, &sess)) || !sess) continue;

                        SmtcSessionInfo info;
                        HSTRING hsApp = nullptr;
                        if (SUCCEEDED(sess->get_SourceAppUserModelId(&hsApp))) {
                            info.appIdLower = ToLowerCopy(api.ConsumeHString(hsApp));
                        }
                        info.isCurrent = (!currentAppId.empty() && info.appIdLower == currentAppId);

                        ISmtcPlaybackInfo* pb = nullptr;
                        if (SUCCEEDED(sess->GetPlaybackInfo(&pb)) && pb) {
                            int status = 0;
                            if (SUCCEEDED(pb->get_PlaybackStatus(&status))) {
                                info.isPlaying = (status == 4 /* Playing */);
                            }
                            pb->Release();
                        }

                        // Only fetch media properties for playing or current sessions to stay ultra-lightweight.
                        if (info.isPlaying || info.isCurrent) {
                            IWinRtAsyncOperation<ISmtcMediaProperties*>* propOp = nullptr;
                            if (SUCCEEDED(sess->TryGetMediaPropertiesAsync(&propOp)) && propOp) {
                                ISmtcMediaProperties* props = nullptr;
                                if (AwaitWinRtAsync(propOp, kIID_IAsyncOp_MediaProps_Completed, 400, props) && props) {
                                    HSTRING hsTitle = nullptr;
                                    if (SUCCEEDED(props->get_Title(&hsTitle))) {
                                        info.title = api.ConsumeHString(hsTitle);
                                    }
                                    HSTRING hsArtist = nullptr;
                                    if (SUCCEEDED(props->get_Artist(&hsArtist))) {
                                        info.artist = api.ConsumeHString(hsArtist);
                                    }
                                    props->Release();
                                }
                                propOp->Release();
                            }
                        }

                        sess->Release();
                        if (!info.appIdLower.empty()) {
                            results.push_back(std::move(info));
                        }
                    }
                }
                vec->Release();
            } else {
                // Manager became stale (e.g. session service restarted)
                manager->Release();
                manager = nullptr;
            }
        }

        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            impl_->cached = std::move(results);
            impl_->lastUpdateTick = GetTickCount64();
        }
        SetEvent(impl_->hDoneEvent);
    }

    if (manager) manager->Release();
    if (didInit) api.RoUninitialize();
}
