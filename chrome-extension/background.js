// BrowserSpatialAudio MV3 Service Worker
// Event-driven: sleeps when idle (0% CPU), wakes only on media start, window move, display change, or popup action.

const DEFAULT_SETTINGS = {
  enabled: true,
  panMode: "monitor",       // "monitor" | "continuous"
  farChannelGain: 0.30,     // 0.00 .. 0.95
  equalPower: true,         // L_1.6 equal-loudness compensation (~-3.8 dB center)
  swapLeftRight: false,     // Swap output L/R channels (for reversed speakers/headsets)
  smoothMs: 160,
  centerDeadzone: 0.18
};

let cachedSettings = null;
let cachedDisplays = null;

async function getSettings() {
  if (cachedSettings) return cachedSettings;
  const stored = await chrome.storage.local.get(DEFAULT_SETTINGS);
  cachedSettings = { ...DEFAULT_SETTINGS, ...stored };
  return cachedSettings;
}

async function saveSettings(partial) {
  const cur = await getSettings();
  cachedSettings = { ...cur, ...partial };
  await chrome.storage.local.set(cachedSettings);
  return cachedSettings;
}

async function getDisplays(forceRefresh = false) {
  if (cachedDisplays && !forceRefresh) return cachedDisplays;
  try {
    const raw = await chrome.system.display.getInfo();
    const primary = raw.find((d) => d.isPrimary) || raw[0];
    const pBounds = primary ? primary.bounds : { left: 0, top: 0, width: 1920, height: 1080 };
    const pLeft = pBounds.left;
    const pRight = pBounds.left + pBounds.width;

    let leftCenter = pLeft - pBounds.width * 0.5;
    let rightCenter = pRight + pBounds.width * 0.5;
    let hasLeft = false;
    let hasRight = false;

    const list = raw.map((d) => {
      const b = d.bounds;
      const cx = b.left + b.width * 0.5;
      const rightEdge = b.left + b.width;
      let zone = "center";
      if (!d.isPrimary) {
        if (rightEdge <= pLeft + 16 || cx < pLeft) {
          zone = "left";
          if (!hasLeft || cx < leftCenter) {
            leftCenter = cx;
            hasLeft = true;
          }
        } else if (b.left >= pRight - 16 || cx > pRight) {
          zone = "right";
          if (!hasRight || cx > rightCenter) {
            rightCenter = cx;
            hasRight = true;
          }
        }
      }
      return {
        id: d.id,
        isPrimary: !!d.isPrimary,
        bounds: b,
        zone
      };
    });

    cachedDisplays = {
      list,
      primaryBounds: pBounds,
      leftCenter,
      rightCenter
    };
  } catch {
    cachedDisplays = {
      list: [],
      primaryBounds: { left: 0, top: 0, width: 1920, height: 1080 },
      leftCenter: -960,
      rightCenter: 2880
    };
  }
  return cachedDisplays;
}

function findWindowMonitor(win, displayInfo) {
  const wLeft = typeof win.left === "number" ? win.left : 0;
  const wTop = typeof win.top === "number" ? win.top : 0;
  const wWidth = typeof win.width === "number" && win.width > 0 ? win.width : 1280;
  const wHeight = typeof win.height === "number" && win.height > 0 ? win.height : 720;
  const cx = wLeft + wWidth * 0.5;
  const cy = wTop + wHeight * 0.5;

  let best = null;
  let bestArea = -1;

  for (const d of displayInfo.list) {
    const b = d.bounds;
    // Direct center hit
    if (cx >= b.left && cx < b.left + b.width && cy >= b.top && cy < b.top + b.height) {
      return { monitor: d, cx };
    }
    // Overlap area fallback
    const ox = Math.max(0, Math.min(wLeft + wWidth, b.left + b.width) - Math.max(wLeft, b.left));
    const oy = Math.max(0, Math.min(wTop + wHeight, b.top + b.height) - Math.max(wTop, b.top));
    const area = ox * oy;
    if (area > bestArea) {
      bestArea = area;
      best = d;
    }
  }

  return { monitor: best, cx };
}

function panToGains(pan, settings) {
  if (!settings.enabled) {
    return { logicalLeft: 1.0, logicalRight: 1.0, outLeft: 1.0, outRight: 1.0 };
  }

  const p = Math.max(-1.0, Math.min(1.0, pan));
  const farGain = Math.max(0.0, Math.min(0.95, settings.farChannelGain));

  let l0 = 1.0;
  let r0 = 1.0;
  if (p <= 0) {
    l0 = 1.0;
    r0 = 1.0 - (-p) * (1.0 - farGain);
  } else {
    l0 = 1.0 - p * (1.0 - farGain);
    r0 = 1.0;
  }

  if (settings.equalPower) {
    // Perceptual equal-loudness pan law (L_1.6 norm, ~-3.8 dB center compensation)
    const kNorm = 1.6;
    const edgeEnergy = Math.pow(1.0 + Math.pow(farGain, kNorm), 1.0 / kNorm);
    const curEnergy = Math.pow(Math.pow(l0, kNorm) + Math.pow(r0, kNorm), 1.0 / kNorm);
    if (curEnergy > 1e-5 && edgeEnergy < curEnergy) {
      const scale = edgeEnergy / curEnergy;
      l0 *= scale;
      r0 *= scale;
    }
  }

  const outLeft = settings.swapLeftRight ? r0 : l0;
  const outRight = settings.swapLeftRight ? l0 : r0;
  return {
    logicalLeft: l0,
    logicalRight: r0,
    outLeft,
    outRight
  };
}

function computeAudioStateForWindow(win, displayInfo, settings) {
  const { monitor, cx } = findWindowMonitor(win, displayInfo);
  let zone = monitor ? monitor.zone : "center";

  // Fallback classification by primary bounds if display list unavailable
  const pb = displayInfo.primaryBounds;
  const pLeft = pb.left;
  const pRight = pb.left + pb.width;
  if (!monitor) {
    if (cx < pLeft) zone = "left";
    else if (cx > pRight) zone = "right";
    else zone = "center";
  }

  let pan = 0.0;
  if (settings.enabled) {
    if (settings.panMode === "continuous") {
      const pCx = pLeft + pb.width * 0.5;
      const dz = settings.centerDeadzone * pb.width * 0.5;
      if (Math.abs(cx - pCx) <= dz) {
        pan = 0.0;
      } else if (cx < pCx) {
        const startX = pCx - dz;
        const endX = Math.min(displayInfo.leftCenter, startX - 100);
        pan = -Math.max(0.0, Math.min(1.0, (startX - cx) / (startX - endX)));
      } else {
        const startX = pCx + dz;
        const endX = Math.max(displayInfo.rightCenter, startX + 100);
        pan = Math.max(0.0, Math.min(1.0, (cx - startX) / (endX - startX)));
      }
    } else {
      pan = zone === "left" ? -1.0 : zone === "right" ? 1.0 : 0.0;
    }
  }

  const gains = panToGains(pan, settings);
  return {
    enabled: settings.enabled,
    zone,
    pan,
    leftGain: gains.outLeft,
    rightGain: gains.outRight,
    logicalLeft: gains.logicalLeft,
    logicalRight: gains.logicalRight,
    swapLeftRight: settings.swapLeftRight,
    smoothMs: settings.smoothMs
  };
}

async function sendStateToTab(tabId, state) {
  try {
    await chrome.tabs.sendMessage(tabId, { type: "APPLY_AUDIO_STATE", state });
  } catch {
    // Tab may be chrome:// or have no content script loaded; ignore cleanly.
  }
}

async function updateWindowTabs(windowId, onlyAudible = true) {
  try {
    const [win, displays, settings] = await Promise.all([
      chrome.windows.get(windowId),
      getDisplays(),
      getSettings()
    ]);
    if (!win) return;
    const state = computeAudioStateForWindow(win, displays, settings);
    const query = onlyAudible ? { windowId, audible: true } : { windowId };
    const tabs = await chrome.tabs.query(query);
    await Promise.all(tabs.map((t) => (t.id != null ? sendStateToTab(t.id, state) : null)));
  } catch {
    // Window may have just closed
  }
}

async function updateAllWindows(onlyAudible = false) {
  const [windows, displays, settings] = await Promise.all([
    chrome.windows.getAll({ populate: true }),
    getDisplays(),
    getSettings()
  ]);

  const tasks = [];
  for (const win of windows) {
    const state = computeAudioStateForWindow(win, displays, settings);
    for (const tab of win.tabs || []) {
      if (tab.id == null) continue;
      if (onlyAudible && !tab.audible) continue;
      tasks.push(sendStateToTab(tab.id, state));
    }
  }
  await Promise.all(tasks);
}

// Event-driven listeners (zero idle timers!)
chrome.windows.onBoundsChanged.addListener((win) => {
  if (win && win.id != null) {
    updateWindowTabs(win.id, true);
  }
});

chrome.tabs.onAttached.addListener((tabId, attachInfo) => {
  if (attachInfo && attachInfo.newWindowId != null) {
    (async () => {
      try {
        const [win, displays, settings] = await Promise.all([
          chrome.windows.get(attachInfo.newWindowId),
          getDisplays(),
          getSettings()
        ]);
        const state = computeAudioStateForWindow(win, displays, settings);
        await sendStateToTab(tabId, state);
      } catch {}
    })();
  }
});

chrome.tabs.onUpdated.addListener((tabId, changeInfo, tab) => {
  if (changeInfo.audible === true && tab && tab.windowId != null) {
    (async () => {
      try {
        const [win, displays, settings] = await Promise.all([
          chrome.windows.get(tab.windowId),
          getDisplays(),
          getSettings()
        ]);
        const state = computeAudioStateForWindow(win, displays, settings);
        await sendStateToTab(tabId, state);
      } catch {}
    })();
  }
});

if (chrome.system && chrome.system.display && chrome.system.display.onDisplayChanged) {
  chrome.system.display.onDisplayChanged.addListener(() => {
    cachedDisplays = null;
    updateAllWindows(true);
  });
}

chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
  if (!msg || !msg.type) return false;

  if (msg.type === "GET_TAB_AUDIO_STATE") {
    const winId = sender && sender.tab ? sender.tab.windowId : null;
    if (winId == null) {
      sendResponse({ ok: false });
      return false;
    }
    (async () => {
      try {
        const [win, displays, settings] = await Promise.all([
          chrome.windows.get(winId),
          getDisplays(),
          getSettings()
        ]);
        const state = computeAudioStateForWindow(win, displays, settings);
        sendResponse({ ok: true, state });
      } catch {
        sendResponse({ ok: false });
      }
    })();
    return true;
  }

  if (msg.type === "GET_POPUP_DATA") {
    (async () => {
      const [windows, displays, settings] = await Promise.all([
        chrome.windows.getAll({ populate: true }),
        getDisplays(true),
        getSettings()
      ]);

      const audibleTabs = [];
      for (const win of windows) {
        const state = computeAudioStateForWindow(win, displays, settings);
        for (const tab of win.tabs || []) {
          if (tab.audible) {
            audibleTabs.push({
              tabId: tab.id,
              windowId: win.id,
              title: tab.title || tab.url || "标签页",
              zone: state.zone,
              logicalLeft: state.logicalLeft,
              logicalRight: state.logicalRight,
              pan: state.pan
            });
          }
        }
      }

      sendResponse({
        ok: true,
        settings,
        monitorCount: displays.list.length,
        audibleTabs
      });
    })();
    return true;
  }

  if (msg.type === "UPDATE_SETTINGS") {
    (async () => {
      const next = await saveSettings(msg.patch || {});
      await updateAllWindows(false);
      sendResponse({ ok: true, settings: next });
    })();
    return true;
  }

  return false;
});
