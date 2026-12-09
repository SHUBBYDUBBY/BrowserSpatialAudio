const ZONE_CN = {
  left: "左屏",
  center: "主屏",
  right: "右屏"
};

let currentSettings = null;

function render(data) {
  currentSettings = data.settings;
  const s = data.settings;

  document.getElementById("monitorInfo").textContent =
    `单标签页独立声道 · 已识别 ${data.monitorCount || 1} 块屏幕`;

  document.getElementById("toggleEnabled").checked = !!s.enabled;
  document.getElementById("toggleEqualPower").checked = !!s.equalPower;
  document.getElementById("toggleSwapLR").checked = !!s.swapLeftRight;

  document.getElementById("gainLabel").textContent = `${Math.round(s.farChannelGain * 100)}%`;
  document.querySelectorAll(".preset-btn").forEach((btn) => {
    const val = parseFloat(btn.dataset.gain);
    btn.classList.toggle("active", Math.abs(val - s.farChannelGain) < 0.025);
  });

  document.getElementById("modeMonitor").classList.toggle("active", s.panMode === "monitor");
  document.getElementById("modeContinuous").classList.toggle("active", s.panMode === "continuous");

  const tabs = data.audibleTabs || [];
  document.getElementById("tabCount").textContent = `${tabs.length} 个`;
  const listEl = document.getElementById("tabList");

  if (tabs.length === 0) {
    listEl.innerHTML = `<div class="empty-tip">暂无正在播放声音的标签页</div>`;
    return;
  }

  listEl.innerHTML = "";
  for (const t of tabs) {
    const lPct = Math.round(t.logicalLeft * 100);
    const rPct = Math.round(t.logicalRight * 100);
    const item = document.createElement("div");
    item.className = "tab-item";

    const top = document.createElement("div");
    top.className = "tab-top";

    const title = document.createElement("div");
    title.className = "tab-title";
    title.textContent = t.title;
    title.title = t.title;

    const pill = document.createElement("span");
    pill.className = `zone-pill ${t.zone === "center" ? "center" : ""}`;
    pill.textContent = ZONE_CN[t.zone] || "主屏";

    top.appendChild(title);
    top.appendChild(pill);

    const bar = document.createElement("div");
    bar.className = "tab-bar";
    bar.innerHTML = `
      <span>L ${lPct}%</span>
      <div class="bar-track"><div class="bar-l" style="width:${lPct}%"></div></div>
      <div class="bar-track"><div class="bar-r" style="width:${rPct}%"></div></div>
      <span>R ${rPct}%</span>
    `;

    item.appendChild(top);
    item.appendChild(bar);
    listEl.appendChild(item);
  }
}

function refresh() {
  chrome.runtime.sendMessage({ type: "GET_POPUP_DATA" }, (resp) => {
    if (chrome.runtime.lastError || !resp || !resp.ok) return;
    render(resp);
  });
}

function patchSettings(patch) {
  chrome.runtime.sendMessage({ type: "UPDATE_SETTINGS", patch }, () => {
    refresh();
  });
}

document.getElementById("toggleEnabled").addEventListener("change", (e) => {
  patchSettings({ enabled: e.target.checked });
});

document.getElementById("toggleEqualPower").addEventListener("change", (e) => {
  patchSettings({ equalPower: e.target.checked });
});

document.getElementById("toggleSwapLR").addEventListener("change", (e) => {
  patchSettings({ swapLeftRight: e.target.checked });
});

document.querySelectorAll(".preset-btn").forEach((btn) => {
  btn.addEventListener("click", () => {
    patchSettings({ farChannelGain: parseFloat(btn.dataset.gain) });
  });
});

document.getElementById("modeMonitor").addEventListener("click", () => {
  patchSettings({ panMode: "monitor" });
});

document.getElementById("modeContinuous").addEventListener("click", () => {
  patchSettings({ panMode: "continuous" });
});

refresh();
