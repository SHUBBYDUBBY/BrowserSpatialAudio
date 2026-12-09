#pragma once

#include <string>
#include <vector>

struct SmtcSessionInfo {
    std::wstring appIdLower;   // e.g. L"chrome.exe", L"msedge"
    std::wstring title;        // Playing media title (e.g. Bilibili video title)
    std::wstring artist;       // Artist / uploader name if present
    bool isPlaying = false;
    bool isCurrent = false;
};

class SmtcHelper {
public:
    SmtcHelper();
    ~SmtcHelper();

    void Shutdown();

    // Non-blocking: returns latest cached snapshot and triggers background refresh if stale.
    std::vector<SmtcSessionInfo> GetSessionsNonBlocking(unsigned int maxAgeMs = 700);

    // Blocking (used by --diag CLI mode): refreshes and returns current sessions.
    std::vector<SmtcSessionInfo> QuerySessionsSync(unsigned int timeoutMs = 1500);

private:
    void EnsureWorkerStarted();
    static unsigned long __stdcall WorkerThreadProc(void* param);
    void WorkerLoop();

    struct Impl;
    Impl* impl_ = nullptr;
};
