// BrowserSpatialAudio - ISOLATED world bridge
// Zero timers when silent; only watches window.screenX lightly while audio is actively playing.

(() => {
  if (window.__BSA_BRIDGE_INSTALLED__) return;
  window.__BSA_BRIDGE_INSTALLED__ = true;

  const MSG_TO_MAIN = "__BSA_APPLY_GAIN__";
  const MSG_TO_BRIDGE = "__BSA_MEDIA_SIGNAL__";

  let isActive = false;
  let dragWatchTimer = null;
  let lastScreenKey = "";

  function forwardToMain(state) {
    if (!state) return;
    window.postMessage({ type: MSG_TO_MAIN, state }, "*");
  }

  function requestLatestState() {
    try {
      chrome.runtime.sendMessage({ type: "GET_TAB_AUDIO_STATE" }, (resp) => {
        if (chrome.runtime.lastError) return;
        if (resp && resp.ok && resp.state) {
          forwardToMain(resp.state);
        }
      });
    } catch {}
  }

  function startDragWatch() {
    if (dragWatchTimer !== null) return;
    // Only top frame needs to watch screenX movement; subframes still get background broadcasts!
    lastScreenKey = `${window.screenX},${window.outerWidth}`;
    dragWatchTimer = window.setInterval(() => {
      if (!isActive) {
        stopDragWatch();
        return;
      }
      const key = `${window.screenX},${window.outerWidth}`;
      if (key !== lastScreenKey) {
        lastScreenKey = key;
        requestLatestState();
      }
    }, 300);
  }

  function stopDragWatch() {
    if (dragWatchTimer !== null) {
      clearInterval(dragWatchTimer);
      dragWatchTimer = null;
    }
  }

  window.addEventListener("message", (e) => {
    if (e.source !== window || !e.data || e.data.type !== MSG_TO_BRIDGE) return;
    if (e.data.event === "ACTIVE") {
      isActive = true;
      requestLatestState();
      startDragWatch();
    } else if (e.data.event === "IDLE") {
      isActive = false;
      stopDragWatch();
    }
  });

  chrome.runtime.onMessage.addListener((msg) => {
    if (msg && msg.type === "APPLY_AUDIO_STATE" && msg.state) {
      forwardToMain(msg.state);
    }
  });

  window.addEventListener("resize", () => {
    if (isActive) requestLatestState();
  });
})();
