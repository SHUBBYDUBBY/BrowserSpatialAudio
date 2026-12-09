// BrowserSpatialAudio - MAIN world audio panner hook (ultra-lightweight, zero timers when silent)
// Handles BOTH:
//   1. Standard HTML5 <video> / <audio> elements (Bilibili MSE, YouTube, Twitch, Douyin, etc.)
//   2. Direct Web Audio API playback (e.g. Bilibili WASM bwp-video HEVC/AV1 player, web players)
// Safely skips non-CORS cross-origin direct <audio>/<video> so no site is ever muted.

(() => {
  if (window.__BSA_HOOK_INSTALLED__) return;
  window.__BSA_HOOK_INSTALLED__ = true;

  const MSG_TO_MAIN = "__BSA_APPLY_GAIN__";
  const MSG_TO_BRIDGE = "__BSA_MEDIA_SIGNAL__";

  let curState = {
    leftGain: 1.0,
    rightGain: 1.0,
    smoothMs: 160,
    enabled: true
  };

  const playingElements = new Set();
  let sharedCtx = null;
  let sharedPanner = null;

  // Track all active panner chains (both our shared media ctx & any page-owned AudioContexts)
  const activePanners = new Set();
  const hookedMedia = new WeakSet();
  const skippedMedia = new WeakSet();
  const ctxPanners = new WeakMap();
  const internalCtxs = new WeakSet();

  const AudioCtxCtor = window.AudioContext || window.webkitAudioContext;
  if (!AudioCtxCtor || !window.AudioNode) return;

  const origConnect = AudioNode.prototype.connect;
  const origDisconnect = AudioNode.prototype.disconnect;
  const origMediaPlay = HTMLMediaElement.prototype.play;

  function notifyBridge(event) {
    try {
      window.postMessage({ type: MSG_TO_BRIDGE, event }, "*");
    } catch {}
  }

  function applyGainToPanner(panner, state) {
    const ctx = panner.ctx;
    if (!ctx || ctx.state === "closed") {
      activePanners.delete(panner);
      return;
    }
    const targetL = state.enabled ? state.leftGain : 1.0;
    const targetR = state.enabled ? state.rightGain : 1.0;
    const now = ctx.currentTime;
    const tau = Math.max(0.015, (state.smoothMs || 160) / 3000);

    try {
      panner.gainL.gain.cancelScheduledValues(now);
      panner.gainR.gain.cancelScheduledValues(now);
      panner.gainL.gain.setTargetAtTime(targetL, now, tau);
      panner.gainR.gain.setTargetAtTime(targetR, now, tau);
    } catch {
      panner.gainL.gain.value = targetL;
      panner.gainR.gain.value = targetR;
    }
  }

  function applyStateToAll() {
    for (const p of Array.from(activePanners)) {
      applyGainToPanner(p, curState);
    }
  }

  function buildPannerChain(ctx) {
    // Explicit 2-channel stereo up/down-mix BEFORE splitting so mono podcasts play in both ears cleanly!
    const input = ctx.createGain();
    input.channelCount = 2;
    input.channelCountMode = "explicit";
    input.channelInterpretation = "speakers";

    const splitter = ctx.createChannelSplitter(2);
    const gainL = ctx.createGain();
    const gainR = ctx.createGain();
    const merger = ctx.createChannelMerger(2);

    gainL.gain.value = curState.enabled ? curState.leftGain : 1.0;
    gainR.gain.value = curState.enabled ? curState.rightGain : 1.0;

    origConnect.call(input, splitter);
    origConnect.call(splitter, gainL, 0, 0);
    origConnect.call(splitter, gainR, 1, 0);
    origConnect.call(gainL, merger, 0, 0);
    origConnect.call(gainR, merger, 0, 1);
    origConnect.call(merger, ctx.destination);

    const panner = { ctx, input, gainL, gainR, merger };
    activePanners.add(panner);
    return panner;
  }

  function getOrCreatePageCtxPanner(ctx) {
    let p = ctxPanners.get(ctx);
    if (!p) {
      p = buildPannerChain(ctx);
      ctxPanners.set(ctx, p);
      if (ctx.state === "running") {
        notifyBridge("ACTIVE");
      }
      ctx.addEventListener("statechange", () => {
        if (ctx.state === "running") {
          notifyBridge("ACTIVE");
        } else if (ctx.state === "closed") {
          activePanners.delete(p);
        }
      });
    }
    return p;
  }

  // Part A: Transparent Web Audio API destination hook (catches Bilibili bwp-video WASM & web players!)
  AudioNode.prototype.connect = function (dest, ...rest) {
    try {
      const ctx = this.context;
      if (ctx && !internalCtxs.has(ctx) && dest === ctx.destination) {
        const panner = getOrCreatePageCtxPanner(ctx);
        const outIdx = typeof rest[0] === "number" ? rest[0] : 0;
        origConnect.call(this, panner.input, outIdx, 0);
        return dest;
      }
    } catch {}
    return origConnect.call(this, dest, ...rest);
  };

  AudioNode.prototype.disconnect = function (...args) {
    try {
      const ctx = this.context;
      if (ctx && !internalCtxs.has(ctx) && args.length > 0 && args[0] === ctx.destination) {
        const panner = ctxPanners.get(ctx);
        if (panner) {
          const rest = args.slice(1);
          return origDisconnect.call(this, panner.input, ...rest);
        }
      }
    } catch {}
    return origDisconnect.apply(this, args);
  };

  // Part B: Safe HTML5 <video> / <audio> panner (never mutes cross-origin non-CORS media)
  function isCorsSafeMedia(el) {
    // srcObject (MediaStream / MSE via srcObject) is always local & CORS-safe
    if (el.srcObject) return true;
    const src = el.currentSrc || el.getAttribute("src") || "";
    if (!src) return false;
    if (src.startsWith("blob:") || src.startsWith("data:") || src.startsWith("mediastream:")) {
      return true;
    }
    try {
      const url = new URL(src, window.location.href);
      if (url.origin === window.location.origin) return true;
    } catch {
      return false;
    }
    // Cross-origin direct URL: only safe if the page explicitly enabled CORS on the element
    return !!el.crossOrigin;
  }

  function ensureSharedMediaPanner() {
    if (!sharedCtx || sharedCtx.state === "closed") {
      sharedCtx = new AudioCtxCtor();
      internalCtxs.add(sharedCtx);
      sharedPanner = buildPannerChain(sharedCtx);
    }
    if (sharedCtx.state === "suspended") {
      sharedCtx.resume().catch(() => {});
    }
    return sharedPanner;
  }

  function updateMediaPlayingState(el) {
    if (!el || !(el instanceof HTMLMediaElement)) return;
    if (el.paused || el.ended || el.muted || el.volume === 0) return;

    if (!hookedMedia.has(el) && !skippedMedia.has(el)) {
      if (!isCorsSafeMedia(el)) {
        skippedMedia.add(el);
        return;
      }
      try {
        const panner = ensureSharedMediaPanner();
        const srcNode = sharedCtx.createMediaElementSource(el);
        origConnect.call(srcNode, panner.input);
        hookedMedia.add(el);

        const onStop = () => {
          playingElements.delete(el);
          if (playingElements.size === 0) notifyBridge("IDLE");
        };
        el.addEventListener("pause", onStop);
        el.addEventListener("ended", onStop);
        el.addEventListener("emptied", onStop);
      } catch {
        skippedMedia.add(el);
        return;
      }
    }

    if (hookedMedia.has(el)) {
      if (sharedCtx && sharedCtx.state === "suspended") {
        sharedCtx.resume().catch(() => {});
      }
      playingElements.add(el);
      notifyBridge("ACTIVE");
    }
  }

  // Catch user-initiated & programmatic play() even inside Shadow DOM
  HTMLMediaElement.prototype.play = function (...args) {
    const p = origMediaPlay.apply(this, args);
    const el = this;
    if (p && typeof p.then === "function") {
      p.then(() => updateMediaPlayingState(el)).catch(() => {});
    } else {
      updateMediaPlayingState(el);
    }
    return p;
  };

  document.addEventListener("playing", (e) => {
    if (e.target instanceof HTMLMediaElement) {
      updateMediaPlayingState(e.target);
    }
  }, true);

  document.addEventListener("volumechange", (e) => {
    const el = e.target;
    if (el instanceof HTMLMediaElement && !el.paused && !el.ended && !el.muted && el.volume > 0) {
      updateMediaPlayingState(el);
    }
  }, true);

  // Receive pan updates from isolated-world bridge.js
  window.addEventListener("message", (e) => {
    if (e.source !== window || !e.data || e.data.type !== MSG_TO_MAIN) return;
    const st = e.data.state;
    if (!st) return;
    curState = {
      leftGain: typeof st.leftGain === "number" ? st.leftGain : 1.0,
      rightGain: typeof st.rightGain === "number" ? st.rightGain : 1.0,
      smoothMs: typeof st.smoothMs === "number" ? st.smoothMs : 160,
      enabled: st.enabled !== false
    };
    applyStateToAll();
  });
})();
