(() => {
  const $ = (id) => document.getElementById(id);

  const statusDot = $("status-dot");
  const statusText = $("status-text");
  const pcName = $("pc-name");
  const pcHost = $("pc-host");
  const connectBtn = $("connect-btn");
  const monitorView = $("monitor-view");
  const monitorWaiting = $("monitor-waiting");
  const monitorWaitingText = $("monitor-waiting-text");
  const canvas = $("screen-canvas");
  const ctx = canvas.getContext("2d", { alpha: false });
  const hudBar = $("hud-bar");
  const hudServer = $("hud-server");
  const hudFps = $("hud-fps");
  const hudLatency = $("hud-latency");
  const diagLatency = $("diag-latency");
  const diagFps = $("diag-fps");

  const optRes = $("opt-res");
  const optFps = $("opt-fps");
  const optDock = $("opt-dock");
  const optQuality = $("opt-quality");
  const optReconnect = $("opt-reconnect");
  const optAudio = $("opt-audio");
  const hudAudioBtn = $("hud-audio-btn");
  const deskView = $("desk-view");

  if (optAudio) {
    optAudio.checked = localStorage.getItem("mss_audio_beta") === "1";
    optAudio.addEventListener("change", () => {
      localStorage.setItem("mss_audio_beta", optAudio.checked ? "1" : "0");
      if (!optAudio.checked) stopAudioStream();
    });
  }

  const savedDock = localStorage.getItem("mss_dock") || "right";
  if (optDock) optDock.value = savedDock;

  // Restore saved resolution, FPS & quality across reloads
  if (optRes && localStorage.getItem("mss_res")) optRes.value = localStorage.getItem("mss_res");
  if (optFps && localStorage.getItem("mss_fps")) optFps.value = localStorage.getItem("mss_fps");
  if (optQuality && localStorage.getItem("mss_quality")) optQuality.value = localStorage.getItem("mss_quality");
  if (optRes) optRes.addEventListener("change", () => localStorage.setItem("mss_res", optRes.value));
  if (optFps) optFps.addEventListener("change", () => localStorage.setItem("mss_fps", optFps.value));

  // Block iPad Safari double-tap & pinch zoom globally
  document.addEventListener("gesturestart", (e) => e.preventDefault(), { passive: false });
  document.addEventListener("dblclick", (e) => e.preventDefault(), { passive: false });

  // Bilingual UI (English & Deutsch)
  const I18N = {
    en: {
      tabs: ["Home", "Spotify", "Dashboard", "Settings"],
      modes: [
        ["Second Monitor", "Extended desktop for your iPad"],
        ["Spotify HUD", "Cover art, controls, seekbar & volume"],
        ["PC Dashboard", "Live CPU, GPU, RAM & clock"],
        ["Desk Mode", "Fullscreen clock, Spotify mini-player & stats"],
        ["Settings", "Resolution, FPS, quality & docking"],
      ],
      dockTitle: "Monitor Position",
      dockLabels: { left: "Left", above: "Top", below: "Bottom", right: "Right" },
      spOpen: "Launch Spotify",
      spSearchTitle: "Search & Play",
      spSearchPh: "Search song or artist …",
      searchBtn: "Search",
      mixerTitle: "App Mixer",
      hudHide: "Hide",
      hudDisc: "Disconnect",
      deskClose: "Close",
      hudTipLabel: "Monitor HUD",
      hudTip: "Mouse at top / 3× tap",
    },
    de: {
      tabs: ["Start", "Spotify", "Dashboard", "Optionen"],
      modes: [
        ["Zweitmonitor", "Erweiterter Desktop für dein iPad"],
        ["Spotify HUD", "Cover, Steuerung, Zeitleiste & Lautstärke"],
        ["PC-Dashboard", "CPU, GPU, RAM & Uhrzeit"],
        ["Desk-Modus", "Vollbild-Uhr, Spotify Mini-Player & Stats"],
        ["Einstellungen", "Auflösung, FPS, Qualität & Position"],
      ],
      dockTitle: "Monitor-Position",
      dockLabels: { left: "Links", above: "Oben", below: "Unten", right: "Rechts" },
      spOpen: "Spotify starten",
      spSearchTitle: "Suchen & direkt abspielen",
      spSearchPh: "Song oder Künstler suchen …",
      searchBtn: "Suchen",
      mixerTitle: "App-Mixer",
      hudHide: "Ausblenden",
      hudDisc: "Trennen",
      deskClose: "Schließen",
      hudTipLabel: "HUD im Monitor",
      hudTip: "Maus oben / 3× tippen",
    },
  };

  function applyLanguage(lang) {
    const t = I18N[lang] || I18N.en;
    localStorage.setItem("mss_lang", lang);
    document.documentElement.lang = lang;

    document.querySelectorAll(".tab-btn").forEach((b, i) => {
      if (t.tabs[i]) b.textContent = t.tabs[i];
    });
    document.querySelectorAll(".mode-card").forEach((c, i) => {
      if (!t.modes[i]) return;
      const mt = c.querySelector(".mode-title");
      const ms = c.querySelector(".mode-sub");
      if (mt) mt.textContent = t.modes[i][0];
      if (ms) ms.textContent = t.modes[i][1];
    });
    const dockTitle = document.querySelector(".dock-card .row-title");
    if (dockTitle) dockTitle.textContent = t.dockTitle;
    document.querySelectorAll(".dock-pill[data-dock]").forEach((p) => {
      if (t.dockLabels[p.dataset.dock]) p.textContent = t.dockLabels[p.dataset.dock];
    });
    if ($("sp-open-btn")) $("sp-open-btn").textContent = t.spOpen;
    if ($("sp-search-btn")) $("sp-search-btn").textContent = t.searchBtn;
    if ($("dr-search-btn")) $("dr-search-btn").textContent = t.searchBtn;
    if ($("sp-search-input")) $("sp-search-input").placeholder = t.spSearchPh;
    if ($("dr-search-input")) $("dr-search-input").placeholder = t.spSearchPh;
    if ($("hud-hide-btn")) $("hud-hide-btn").textContent = t.hudHide;
    if ($("hud-disconnect-btn")) $("hud-disconnect-btn").textContent = t.hudDisc;
    if ($("desk-close-btn")) $("desk-close-btn").textContent = t.deskClose;
    document.querySelectorAll("[data-i18n='hud_tip_label']").forEach((e) => (e.textContent = t.hudTipLabel));
    document.querySelectorAll("[data-i18n='hud_tip']").forEach((e) => (e.textContent = t.hudTip));
  }

  const optLang = $("opt-lang");
  const initialLang = localStorage.getItem("mss_lang") || ((navigator.language || "").startsWith("de") ? "de" : "en");
  if (optLang) {
    optLang.value = initialLang;
    optLang.addEventListener("change", () => applyLanguage(optLang.value));
  }
  applyLanguage(initialLang);

  // Kiosk / Pure HDMI Monitor Mode (?kiosk=1&res=1024x576&fps=30&quality=45&dock=left)
  // Hides all UI (Spotify, Dashboard, Settings, HUD) and auto-connects forever!
  const urlParams = new URLSearchParams(window.location.search);
  const isKioskMode = urlParams.get("kiosk") === "1";
  const kioskRes = urlParams.get("res");
  const kioskFps = urlParams.get("fps") ? Number(urlParams.get("fps")) : null;
  const kioskQuality = urlParams.get("quality") ? Number(urlParams.get("quality")) : null;
  if (isKioskMode) {
    if (optReconnect) optReconnect.checked = true;
    const shell = $("app-shell");
    if (shell) shell.style.display = "none";
    if (hudBar) hudBar.style.display = "none";
    if (monitorView) monitorView.classList.remove("hidden");
  }

  let savedAnchor = localStorage.getItem("mss_anchor") || "pc";

  function syncDockUI(pos, anchor) {
    if (optDock) optDock.value = pos;
    document.querySelectorAll(".dock-pill[data-dock]").forEach((b) => {
      b.classList.toggle("active", b.dataset.dock === pos);
    });
    document.querySelectorAll(".dock-pill[data-anchor]").forEach((b) => {
      b.classList.toggle("active", b.dataset.anchor === anchor);
    });
  }
  syncDockUI(savedDock, savedAnchor);

  function applyDockPosition(explicitPos, explicitAnchor) {
    const pos = explicitPos || (optDock ? optDock.value : "right") || "right";
    const anchor = explicitAnchor || savedAnchor || "pc";
    savedAnchor = anchor;
    localStorage.setItem("mss_dock", pos);
    localStorage.setItem("mss_anchor", anchor);
    syncDockUI(pos, anchor);
    if (ws && ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify({ type: "dock", pos, anchor }));
    } else {
      fetch(`/api/action?id=dock_${encodeURIComponent(pos)}`, { method: "POST" }).catch(() => {});
    }
  }

  if (optDock) {
    optDock.addEventListener("change", () => applyDockPosition(optDock.value, savedAnchor));
  }
  document.querySelectorAll(".dock-pill[data-dock]").forEach((btn) => {
    btn.addEventListener("click", () => applyDockPosition(btn.dataset.dock, savedAnchor));
  });
  document.querySelectorAll(".dock-pill[data-anchor]").forEach((btn) => {
    btn.addEventListener("click", () => applyDockPosition(optDock ? optDock.value : "right", btn.dataset.anchor));
  });

  if (pcHost) pcHost.textContent = window.location.host;

  let ws = null;
  let userDisconnected = false;
  let reconnectTimer = null;
  let pingTimer = null;
  let statsTimer = null;
  let wakeLock = null;
  let decoding = false;
  let pendingBlob = null;
  let framesThisSec = 0;
  let totalFrames = 0;
  let lastFpsTick = performance.now();
  let activeTab = "home";

  async function requestWakeLock() {
    if (!("wakeLock" in navigator)) return;
    try { wakeLock = await navigator.wakeLock.request("screen"); } catch (_) {}
  }

  function releaseWakeLock() {
    if (wakeLock) { wakeLock.release().catch(() => {}); wakeLock = null; }
  }

  document.addEventListener("visibilitychange", () => {
    if (document.visibilityState === "visible" && (activeTab === "dashboard" || (ws && ws.readyState === WebSocket.OPEN))) {
      requestWakeLock();
    }
  });

  function switchTab(tab) {
    activeTab = tab;
    document.querySelectorAll(".tab-btn").forEach((b) => b.classList.toggle("active", b.dataset.tab === tab));
    document.querySelectorAll(".tab-panel").forEach((p) => p.classList.toggle("active", p.id === "tab-" + tab));

    stopStatsPolling();
    if (tab === "dashboard") {
      fetchStats();
      startStatsPolling();
      requestWakeLock();
    } else if (tab === "deck") {
      fetchMedia();
      startMediaPolling();
      requestWakeLock();
    }
  }

  document.querySelectorAll(".tab-btn").forEach((btn) => {
    btn.addEventListener("click", () => switchTab(btn.dataset.tab));
  });
  document.querySelectorAll("[data-jump]").forEach((btn) => {
    btn.addEventListener("click", () => switchTab(btn.dataset.jump));
  });

  const themeBtn = $("theme-toggle");
  if (themeBtn) {
    themeBtn.addEventListener("click", () => {
      const cur = document.documentElement.getAttribute("data-theme");
      document.documentElement.setAttribute("data-theme", cur === "dark" ? "light" : "dark");
    });
  }

  // Live Clock for Dashboard
  function updateClock() {
    const now = new Date();
    const timeStr = now.toLocaleTimeString("de-DE", { hour: "2-digit", minute: "2-digit" });
    const dateStr = now.toLocaleDateString("de-DE", { weekday: "long", day: "numeric", month: "long" });
    const clk = $("dash-clock");
    const dt = $("dash-date");
    if (clk) clk.textContent = timeStr;
    if (dt) dt.textContent = dateStr;
    const dclk = $("desk-clock");
    const ddt = $("desk-date");
    if (dclk) dclk.textContent = timeStr;
    if (ddt) ddt.textContent = dateStr;
  }
  updateClock();
  setInterval(updateClock, 1000);

  // Live PC-Dashboard & Stream Deck Telemetry
  async function fetchStats() {
    try {
      const res = await fetch("/api/stats", { cache: "no-store" });
      if (!res.ok) return;
      const s = await res.json();

      $("stat-cpu").textContent = `${s.cpu_percent.toFixed(0)}%`;
      $("bar-cpu").style.width = `${Math.min(100, s.cpu_percent)}%`;
      $("stat-cpu-temp").textContent = `${s.cpu_temp_c.toFixed(0)} °C`;

      $("stat-gpu-name").textContent = s.gpu_name || "GPU";
      $("stat-gpu").textContent = `${s.gpu_percent.toFixed(0)}%`;
      $("bar-gpu").style.width = `${Math.min(100, s.gpu_percent)}%`;
      $("stat-gpu-sub").textContent = `${s.gpu_temp_c.toFixed(0)} °C • ${s.gpu_vram_used_mb.toFixed(0)} / ${s.gpu_vram_total_mb.toFixed(0)} MB`;

      $("stat-ram").textContent = `${s.ram_used_gb.toFixed(1)} GB`;
      const ramPct = s.ram_total_gb > 0 ? (s.ram_used_gb / s.ram_total_gb) * 100 : 0;
      $("bar-ram").style.width = `${Math.min(100, ramPct)}%`;
      $("stat-ram-sub").textContent = `von ${s.ram_total_gb.toFixed(1)} GB (${ramPct.toFixed(0)}%)`;

      $("stat-net-rx").textContent = `${s.net_rx_mbps.toFixed(1)} Mbps`;
      $("stat-net-tx").textContent = `Upload: ${s.net_tx_mbps.toFixed(1)} Mbps`;

      const dCpu = $("desk-cpu");
      const dGpu = $("desk-gpu");
      const dRam = $("desk-ram");
      if (dCpu) dCpu.textContent = `CPU ${s.cpu_percent.toFixed(0)}% · ${s.cpu_temp_c.toFixed(0)}°C`;
      if (dGpu) dGpu.textContent = `GPU ${s.gpu_percent.toFixed(0)}% · ${s.gpu_temp_c.toFixed(0)}°C`;
      if (dRam) dRam.textContent = `RAM ${s.ram_used_gb.toFixed(1)} / ${s.ram_total_gb.toFixed(0)} GB`;
    } catch (_) {
    }
  }

  function formatTime(sec) {
    const s = Math.max(0, Math.floor(sec || 0));
    const m = Math.floor(s / 60);
    const r = s % 60;
    return `${m}:${r < 10 ? "0" : ""}${r}`;
  }

  let isSeeking = false;
  let isSlidingVol = false;
  let lastArtUrl = "";

  async function fetchMedia() {
    try {
      const res = await fetch("/api/media", { cache: "no-store" });
      if (!res.ok) return;
      const m = await res.json();

      const hasTrack = !!(m.title && m.title.length > 0);
      $("sp-player-badge").textContent = m.player ? m.player.toUpperCase() : "SPOTIFY";
      $("sp-title").textContent = hasTrack ? m.title : "Keine Wiedergabe";
      $("sp-artist").textContent = hasTrack ? (m.artist || m.player || "") : "Starte Spotify auf deinem PC";
      $("sp-album").textContent = m.album || "";

      const playBtn = $("sp-play");
      playBtn.innerHTML = m.status === "Playing"
        ? '<svg viewBox="0 0 24 24" fill="currentColor"><rect x="6" y="5" width="4" height="14" rx="1"/><rect x="14" y="5" width="4" height="14" rx="1"/></svg>'
        : '<svg viewBox="0 0 24 24" fill="currentColor"><polygon points="7 5 19 12 7 19"/></svg>';

      $("sp-shuffle").classList.toggle("active", !!m.shuffle);
      const loopBtn = $("sp-loop");
      loopBtn.classList.toggle("active", m.loop && m.loop !== "None");
      loopBtn.style.opacity = (m.loop && m.loop !== "None") ? "1" : "0.75";

      if (!isSeeking) {
        const len = Math.max(0, Number(m.length_sec) || 0);
        const pos = Math.min(len, Math.max(0, Number(m.position_sec) || 0));
        const slider = $("sp-seek");
        slider.max = Math.max(1, Math.floor(len));
        slider.value = Math.floor(pos);
        $("sp-pos").textContent = formatTime(pos);
        $("sp-len").textContent = formatTime(len);
      }

      if (!isSlidingVol) {
        $("sp-vol-slider").value = m.volume_percent || 0;
        $("sp-vol-text").textContent = `${m.volume_percent || 0}%`;
      }

      const volMuteBtn = $("tile-vol-mute");
      volMuteBtn.classList.toggle("muted-on", !!m.volume_muted);
      $("tile-mic-mute").classList.toggle("muted-on", !!m.mic_muted);

      const cover = $("sp-cover");
      const ph = $("sp-cover-placeholder");
      const bg = $("sp-bg-blur");
      const dCover = $("desk-cover");
      const dPh = $("desk-cover-ph");
      const dBg = $("desk-bg-blur");
      const dTitle = $("desk-title");
      const dArtist = $("desk-artist");
      const dPlay = $("desk-play");

      if (dTitle) dTitle.textContent = hasTrack ? m.title : "Keine Wiedergabe";
      if (dArtist) dArtist.textContent = hasTrack ? (m.artist || m.player || "") : "Spotify / Medien";
      if (dPlay) dPlay.innerHTML = playBtn.innerHTML;

      const drTitle = $("dr-title");
      const drArtist = $("dr-artist");
      const drPlay = $("dr-play");
      const drCover = $("dr-cover");
      const drPh = $("dr-cover-ph");
      if (drTitle) drTitle.textContent = hasTrack ? m.title : "Keine Wiedergabe";
      if (drArtist) drArtist.textContent = hasTrack ? (m.artist || m.player || "") : "Spotify";
      if (drPlay) drPlay.innerHTML = playBtn.innerHTML;

      if (m.art_url && m.art_url !== lastArtUrl) {
        lastArtUrl = m.art_url;
        cover.src = m.art_url;
        cover.classList.remove("hidden");
        ph.classList.add("hidden");
        bg.style.backgroundImage = `url("${m.art_url}")`;
        if (dCover) { dCover.src = m.art_url; dCover.classList.remove("hidden"); }
        if (dPh) dPh.classList.add("hidden");
        if (dBg) dBg.style.backgroundImage = `url("${m.art_url}")`;
        if (drCover) { drCover.src = m.art_url; drCover.classList.remove("hidden"); }
        if (drPh) drPh.classList.add("hidden");
      } else if (!m.art_url) {
        lastArtUrl = "";
        cover.classList.add("hidden");
        ph.classList.remove("hidden");
        bg.style.backgroundImage = "none";
        if (dCover) dCover.classList.add("hidden");
        if (dPh) dPh.classList.remove("hidden");
        if (dBg) dBg.style.backgroundImage = "none";
        if (drCover) drCover.classList.add("hidden");
        if (drPh) drPh.classList.remove("hidden");
      }
    } catch (_) {}
  }

  // App-Mixer (per-app PipeWire volume sliders)
  let mixerSliding = false;
  async function fetchMixer() {
    if (mixerSliding) return;
    const container = $("mixer-list");
    if (!container) return;
    try {
      const res = await fetch("/api/mixer", { cache: "no-store" });
      if (!res.ok) return;
      const apps = await res.json();
      if (!apps.length) {
        container.innerHTML = '<div class="row"><span class="row-sub">Keine aktiven Audio-Apps</span></div>';
        return;
      }
      container.innerHTML = "";
      for (const app of apps) {
        const row = document.createElement("div");
        row.className = "mixer-row";

        const nameEl = document.createElement("span");
        nameEl.className = "mixer-name";
        nameEl.textContent = app.name;

        const muteBtn = document.createElement("button");
        muteBtn.className = "sp-pill-btn" + (app.muted ? " muted-on" : "");
        muteBtn.innerHTML = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8"><polygon points="11 5 6 9 2 9 2 15 6 15 11 19 11 5"/><path d="M15.5 8.5a5 5 0 0 1 0 7"/></svg>';
        muteBtn.addEventListener("click", async () => {
          await fetch(`/api/mixer-mute?id=${app.id}`, { method: "POST" }).catch(() => {});
          setTimeout(fetchMixer, 200);
        });

        const slider = document.createElement("input");
        slider.type = "range";
        slider.min = "0";
        slider.max = "100";
        slider.value = String(Math.min(100, app.volume));
        slider.className = "sp-slider";

        const valEl = document.createElement("span");
        valEl.className = "mono sp-vol-label";
        valEl.textContent = `${app.volume}%`;

        slider.addEventListener("input", () => {
          mixerSliding = true;
          valEl.textContent = `${slider.value}%`;
        });
        slider.addEventListener("change", async () => {
          mixerSliding = false;
          await fetch(`/api/mixer-vol?id=${app.id}&val=${slider.value}`, { method: "POST" }).catch(() => {});
          setTimeout(fetchMixer, 200);
        });

        row.append(nameEl, muteBtn, slider, valEl);
        container.appendChild(row);
      }
    } catch (_) {}
  }

  function startMediaPolling() {
    stopStatsPolling();
    fetchMixer();
    statsTimer = setInterval(() => {
      fetchMedia();
      fetchMixer();
    }, 1500);
  }

  // In-App Search & Direct Playback (shared by Spotify tab + In-Monitor Spotify Drawer)
  async function runSearchInto(inputEl, listEl) {
    if (!inputEl || !listEl) return;
    const q = inputEl.value.trim();
    if (!q) return;
    inputEl.blur();
    listEl.innerHTML = '<div class="row"><span class="row-sub">Suche läuft …</span></div>';
    try {
      const res = await fetch(`/api/search-results?q=${encodeURIComponent(q)}`, { cache: "no-store" });
      if (!res.ok) throw new Error("HTTP " + res.status);
      const items = await res.json();
      if (!items.length) {
        listEl.innerHTML = '<div class="row"><span class="row-sub">Keine Treffer gefunden.</span></div>';
        return;
      }
      listEl.innerHTML = "";
      for (const item of items) {
        const row = document.createElement("div");
        row.className = "search-item";

        const img = document.createElement("img");
        img.className = "search-thumb";
        img.src = item.art || "";
        img.alt = "";

        const info = document.createElement("div");
        info.className = "search-info";
        const t = document.createElement("div");
        t.className = "search-title";
        t.textContent = item.title || "";
        const a = document.createElement("div");
        a.className = "search-artist";
        a.textContent = `${item.artist || ""}${item.source ? " · " + item.source.toUpperCase() : ""}`;
        info.append(t, a);

        const playBtn = document.createElement("button");
        playBtn.className = "search-play-btn";
        playBtn.innerHTML = '<svg viewBox="0 0 24 24" fill="currentColor"><polygon points="7 5 19 12 7 19"/></svg>';

        row.addEventListener("click", async () => {
          await fetch(`/api/play?uri=${encodeURIComponent(item.uri)}`, { method: "POST" }).catch(() => {});
          setTimeout(fetchMedia, 800);
        });

        row.append(img, info, playBtn);
        listEl.appendChild(row);
      }
    } catch (_) {
      listEl.innerHTML = '<div class="row"><span class="row-sub">Suche fehlgeschlagen.</span></div>';
    }
  }
  const btnSearch = $("sp-search-btn");
  const searchInput = $("sp-search-input");
  if (btnSearch) btnSearch.addEventListener("click", () => runSearchInto(searchInput, $("sp-search-results")));
  if (searchInput) {
    searchInput.addEventListener("keydown", (e) => {
      if (e.key === "Enter") runSearchInto(searchInput, $("sp-search-results"));
    });
  }

  // In-Monitor Spotify Drawer toggle (Zweitmonitor + Spotify gleichzeitig!)
  const hudSpotifyBtn = $("hud-spotify-btn");
  const hudSpotifyDrawer = $("hud-spotify-drawer");
  let drawerTimer = null;
  function closeSpotifyDrawer() {
    if (!hudSpotifyDrawer || hudSpotifyDrawer.classList.contains("hidden")) return;
    hudSpotifyDrawer.classList.add("hidden");
    clearInterval(drawerTimer);
    drawerTimer = null;
  }
  if (hudSpotifyBtn && hudSpotifyDrawer) {
    hudSpotifyBtn.addEventListener("click", () => {
      const opening = hudSpotifyDrawer.classList.contains("hidden");
      if (opening) {
        hudSpotifyDrawer.classList.remove("hidden");
        fetchMedia();
        clearInterval(drawerTimer);
        drawerTimer = setInterval(fetchMedia, 1500);
      } else {
        closeSpotifyDrawer();
      }
    });
  }
  const drSearchBtn = $("dr-search-btn");
  const drSearchInput = $("dr-search-input");
  if (drSearchBtn) drSearchBtn.addEventListener("click", () => runSearchInto(drSearchInput, $("dr-search-results")));
  if (drSearchInput) {
    drSearchInput.addEventListener("keydown", (e) => {
      if (e.key === "Enter") runSearchInto(drSearchInput, $("dr-search-results"));
    });
  }

  // Standby / Desk Mode
  let deskTimer = null;
  function openDeskMode() {
    if (!deskView) return;
    deskView.classList.remove("hidden");
    requestWakeLock();
    fetchMedia();
    fetchStats();
    clearInterval(deskTimer);
    deskTimer = setInterval(() => {
      fetchMedia();
      fetchStats();
    }, 1500);
  }
  function closeDeskMode() {
    if (!deskView) return;
    deskView.classList.add("hidden");
    clearInterval(deskTimer);
    deskTimer = null;
  }
  const openDeskBtn = $("open-desk-btn");
  const closeDeskBtn = $("desk-close-btn");
  if (openDeskBtn) openDeskBtn.addEventListener("click", openDeskMode);
  if (closeDeskBtn) closeDeskBtn.addEventListener("click", closeDeskMode);

  // Experimental WebAudio PCM Stream (/ws-audio)
  let audioWs = null;
  let audioCtx = null;
  let nextAudioTime = 0;

  function ensureAudioContext() {
    const AudioCtx = window.AudioContext || window.webkitAudioContext;
    if (!AudioCtx) return null;
    if (!audioCtx || audioCtx.state === "closed") {
      audioCtx = new AudioCtx({ sampleRate: 48000 });
    }
    if (audioCtx.state === "suspended") {
      audioCtx.resume().catch(() => {});
    }
    return audioCtx;
  }

  // Unlock Safari WebAudio on first user gesture so remote PC toggle plays immediately
  document.addEventListener("pointerdown", () => {
    if (audioCtx && audioCtx.state === "suspended") audioCtx.resume().catch(() => {});
  }, { passive: true });

  function startAudioStream() {
    if (audioWs && audioWs.readyState <= WebSocket.OPEN) return;
    const ctx = ensureAudioContext();
    if (!ctx) return;
    nextAudioTime = ctx.currentTime + 0.04;

    const proto = window.location.protocol === "https:" ? "wss:" : "ws:";
    audioWs = new WebSocket(`${proto}//${window.location.host}/ws-audio?target=ipad`);
    audioWs.binaryType = "arraybuffer";

    audioWs.onopen = () => {
      if (hudAudioBtn) {
        hudAudioBtn.classList.remove("hidden");
        hudAudioBtn.textContent = "Audio: An";
      }
    };
    audioWs.onmessage = (ev) => {
      if (!audioCtx || !(ev.data instanceof ArrayBuffer)) return;
      const int16 = new Int16Array(ev.data);
      const frames = int16.length / 2;
      if (frames <= 0) return;

      const buf = audioCtx.createBuffer(2, frames, 48000);
      const ch0 = buf.getChannelData(0);
      const ch1 = buf.getChannelData(1);
      for (let i = 0; i < frames; i++) {
        ch0[i] = int16[i * 2] / 32768.0;
        ch1[i] = int16[i * 2 + 1] / 32768.0;
      }

      const src = audioCtx.createBufferSource();
      src.buffer = buf;
      src.connect(audioCtx.destination);

      const now = audioCtx.currentTime;
      if (nextAudioTime < now || nextAudioTime - now > 0.15) {
        nextAudioTime = now + 0.03;
      }
      src.start(nextAudioTime);
      nextAudioTime += buf.duration;
    };
    audioWs.onclose = () => {
      if (hudAudioBtn) hudAudioBtn.textContent = "Audio: Aus";
    };
  }

  function stopAudioStream() {
    if (audioWs) {
      try { audioWs.close(); } catch (_) {}
      audioWs = null;
    }
    if (hudAudioBtn) hudAudioBtn.textContent = "Audio: Aus";
  }

  if (hudAudioBtn) {
    hudAudioBtn.addEventListener("click", () => {
      const turnOn = !audioWs;
      fetch(`/api/ipad-audio?on=${turnOn ? 1 : 0}`, { method: "POST" }).catch(() => {});
      if (turnOn) startAudioStream();
      else stopAudioStream();
    });
  }

  function startStatsPolling() {
    stopStatsPolling();
    statsTimer = setInterval(fetchStats, 1500);
  }

  function stopStatsPolling() {
    clearInterval(statsTimer);
    statsTimer = null;
  }

  // Spotify HUD Seekbar & Volume Slider
  const spSeek = $("sp-seek");
  if (spSeek) {
    spSeek.addEventListener("input", () => {
      isSeeking = true;
      $("sp-pos").textContent = formatTime(Number(spSeek.value));
    });
    spSeek.addEventListener("change", async () => {
      const target = Number(spSeek.value);
      isSeeking = false;
      try { await fetch(`/api/seek?pos=${target}`, { method: "POST" }); } catch (_) {}
      setTimeout(fetchMedia, 200);
    });
  }

  const spVol = $("sp-vol-slider");
  if (spVol) {
    spVol.addEventListener("input", () => {
      isSlidingVol = true;
      $("sp-vol-text").textContent = `${spVol.value}%`;
    });
    spVol.addEventListener("change", async () => {
      const val = Number(spVol.value);
      isSlidingVol = false;
      try { await fetch(`/api/volume?val=${val}`, { method: "POST" }); } catch (_) {}
      setTimeout(fetchMedia, 200);
    });
  }

  // Action buttons (Spotify HUD + Quick buttons)
  document.querySelectorAll("[data-action]").forEach((btn) => {
    btn.addEventListener("click", async () => {
      const id = btn.dataset.action;
      try {
        await fetch(`/api/action?id=${encodeURIComponent(id)}`, { method: "POST" });
        setTimeout(() => (activeTab === "deck" ? fetchMedia() : fetchStats()), 250);
      } catch (_) {}
    });
  });

  // Second Monitor WebSocket
  function setStatus(kind, text) {
    statusDot.className = "dot " + kind;
    statusText.textContent = text;
  }

  function currentResolution() {
    const raw = (isKioskMode && kioskRes) ? kioskRes : (optRes ? optRes.value : "1620x1215");
    const [w, h] = raw.split("x").map(Number);
    return { width: w || 1620, height: h || 1215 };
  }

  function connect() {
    ensureAudioContext();
    clearTimeout(reconnectTimer);
    if (ws) {
      try { ws.close(); } catch (_) {}
      ws = null;
    }

    userDisconnected = false;
    totalFrames = 0;
    setStatus("warn", "Verbinde …");
    monitorWaitingText.textContent = "Verbinde mit PC …";
    monitorWaiting.classList.remove("hidden");

    const proto = window.location.protocol === "https:" ? "wss:" : "ws:";
    ws = new WebSocket(`${proto}//${window.location.host}/ws`);
    ws.binaryType = "arraybuffer";

    ws.onopen = () => {
      const { width, height } = currentResolution();
      const urlPin = new URLSearchParams(window.location.search).get("pin") || localStorage.getItem("glassdesk_pin") || "";
      const codecSel = $("opt-codec") ? $("opt-codec").value : "auto";
      const canWebCodecs = (typeof window.VideoDecoder === "function" && typeof window.EncodedVideoChunk === "function");
      const chosenCodec = (codecSel === "h264" && canWebCodecs) || (codecSel === "auto" && canWebCodecs) ? "h264" : "jpeg";
      ws.send(JSON.stringify({
        type: "hello",
        width,
        height,
        fps: (isKioskMode && kioskFps) ? kioskFps : (Number(optFps.value) || 60),
        quality: (isKioskMode && kioskQuality) ? kioskQuality : (Number(optQuality.value) || 75),
        codec: chosenCodec,
        bitrate: 6000,
        dock: (optDock && optDock.value) || "right",
        anchor: savedAnchor || "pc",
        pin: urlPin,
      }));
      startPing();
    };

    ws.onmessage = (ev) => {
      if (typeof ev.data === "string") handleControl(JSON.parse(ev.data));
      else handleBinaryFrame(ev.data);
    };

    ws.onclose = () => {
      stopPing();
      if (userDisconnected) {
        setStatus("ok", "PC bereit");
        monitorView.classList.add("hidden");
        return;
      }
      if (optReconnect.checked) {
        setStatus("warn", "Wiederverbinden …");
        monitorWaitingText.textContent = "Verbindung unterbrochen – verbinde neu …";
        monitorWaiting.classList.remove("hidden");
        reconnectTimer = setTimeout(connect, 2000);
      } else {
        setStatus("err", "Verbindung verloren");
        monitorView.classList.add("hidden");
      }
    };

    ws.onerror = () => setStatus("err", "WebSocket-Verbindungsfehler");
  }

  function disconnect() {
    userDisconnected = true;
    clearTimeout(reconnectTimer);
    stopPing();
    stopAudioStream();
    releaseWakeLock();
    if (ws && ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify({ type: "disconnect" }));
      ws.close();
    }
    ws = null;
    monitorView.classList.add("hidden");
    setStatus("ok", "PC bereit");
  }

  let hudHideTimer = null;
  function showHudTemporarily(ms = 3500) {
    if (isKioskMode) return;
    hudBar.classList.remove("hidden");
    clearTimeout(hudHideTimer);
    if (ms > 0) {
      hudHideTimer = setTimeout(() => {
        if (!hudSpotifyDrawer || hudSpotifyDrawer.classList.contains("hidden")) {
          hudBar.classList.add("hidden");
        }
      }, ms);
    }
  }

  function handleControl(msg) {
    if (msg.type === "hello_ack") {
      if (pcName) pcName.textContent = msg.server || "PC";
      const suffix = msg.client_id ? ` #${msg.client_id}` : "";
      hudServer.textContent = (msg.server || "Verbunden") + suffix;
      setStatus("ok", `Verbunden mit ${msg.server || "PC"}`);
      monitorWaitingText.textContent = "Warte auf ersten Frame vom PC …";
      monitorView.classList.remove("hidden");
      showHudTemporarily(4000);
      requestWakeLock();
      if (hudAudioBtn) {
        const audioOn = !!msg.ipad_audio || (optAudio && optAudio.checked);
        hudAudioBtn.classList.remove("hidden");
        if (audioOn) startAudioStream();
      }
    } else if (msg.type === "ipad_audio") {
      if (msg.enabled) startAudioStream();
      else stopAudioStream();
    } else if (msg.type === "auth_error") {
      disconnect();
      const entered = window.prompt("GlassDesk Pairing-PIN (4-stellig, siehe PC Control App):");
      if (entered && entered.trim()) {
        localStorage.setItem("glassdesk_pin", entered.trim());
        connect();
      } else {
        setStatus("err", "PIN erforderlich");
      }
    } else if (msg.type === "server_disconnect") {
      disconnect();
      setStatus("ok", "Vom PC getrennt");
    } else if (msg.type === "cursor_state") {
      if (msg.present) {
        closeSpotifyDrawer();
      }
      if (msg.top) {
        // PC cursor is at top edge of 2nd screen -> show top bar!
        showHudTemporarily(0);
      } else {
        // Cursor left top edge -> auto-hide after 2s
        showHudTemporarily(2000);
      }
    } else if (msg.type === "cursor_entered") {
      closeSpotifyDrawer();
    } else if (msg.type === "pong") {
      const rtt = Math.max(0, performance.now() - Number(msg.t));
      const label = `${rtt.toFixed(1)} ms`;
      hudLatency.textContent = label;
      diagLatency.textContent = label;
    }
  }

  let h264Decoder = null;
  let h264NeedsKey = true;

  function ensureH264Decoder() {
    if (h264Decoder && h264Decoder.state !== "closed") return h264Decoder;
    if (typeof window.VideoDecoder !== "function") return null;
    h264NeedsKey = true;
    h264Decoder = new VideoDecoder({
      output: (frame) => {
        if (canvas.width !== frame.displayWidth || canvas.height !== frame.displayHeight) {
          canvas.width = frame.displayWidth;
          canvas.height = frame.displayHeight;
        }
        ctx.drawImage(frame, 0, 0);
        frame.close();
        if (totalFrames === 0) {
          monitorWaiting.classList.add("hidden");
          setTimeout(applyDockPosition, 600);
        }
        totalFrames++;
        framesThisSec++;
        const now = performance.now();
        if (now - lastFpsTick >= 1000) {
          const fpsText = `${framesThisSec} FPS`;
          hudFps.textContent = fpsText;
          diagFps.textContent = fpsText;
          framesThisSec = 0;
          lastFpsTick = now;
        }
      },
      error: () => { h264NeedsKey = true; },
    });
    h264Decoder.configure({
      codec: "avc1.42E01F",
      optimizeForLatency: true,
      hardwareAcceleration: "prefer-hardware",
    });
    return h264Decoder;
  }

  function handleBinaryFrame(buffer) {
    const view = new DataView(buffer);
    if (buffer.byteLength <= 12) return;
    const m0 = view.getUint8(0), m1 = view.getUint8(1), m2 = view.getUint8(2), m3 = view.getUint8(3);
    // H.264 Annex-B ('MSSH') via WebCodecs
    if (m0 === 0x4d && m1 === 0x53 && m2 === 0x53 && m3 === 0x48) {
      const dec = ensureH264Decoder();
      if (!dec) return;
      const isKey = (view.getUint8(4) & 1) !== 0;
      if (h264NeedsKey && !isKey) return;
      h264NeedsKey = false;
      try {
        dec.decode(new EncodedVideoChunk({
          type: isKey ? "key" : "delta",
          timestamp: Math.round(performance.now() * 1000),
          data: new Uint8Array(buffer, 12),
        }));
      } catch (_) { h264NeedsKey = true; }
      return;
    }
    // MJPEG ('MSSJ')
    if (m0 !== 0x4d || m1 !== 0x53 || m2 !== 0x53 || m3 !== 0x4a) return;
    const blob = new Blob([new Uint8Array(buffer, 12)], { type: "image/jpeg" });
    if (decoding) { pendingBlob = blob; return; }
    renderBlob(blob);
  }

  // On-screen & physical keyboard forwarding (X11 Keysyms -> GNOME RemoteDesktop Portal)
  const KEY_TO_KEYSYM = {
    Backspace: 0xff08, Tab: 0xff09, Enter: 0xff0d, Escape: 0xff1b, Delete: 0xffff,
    Home: 0xff50, ArrowLeft: 0xff51, ArrowUp: 0xff52, ArrowRight: 0xff53, ArrowDown: 0xff54,
    PageUp: 0xff55, PageDown: 0xff56, End: 0xff57,
    Shift: 0xffe1, Control: 0xffe3, Alt: 0xffe9, Meta: 0xffeb,
    " ": 0x0020,
  };
  function keyToKeysym(key) {
    if (KEY_TO_KEYSYM[key]) return KEY_TO_KEYSYM[key];
    if (key && key.length === 1) {
      const cp = key.codePointAt(0);
      if (cp >= 0x20 && cp <= 0xff) return cp;
      if (cp > 0xff) return 0x01000000 | cp;
    }
    return 0;
  }
  function sendKey(kind, keysym) {
    if (!keysym || !ws || ws.readyState !== WebSocket.OPEN) return;
    ws.send(JSON.stringify({ type: "input", kind, keysym }));
  }
  const hudKbBtn = $("hud-kb-btn");
  const kbProxy = $("kb-proxy");
  if (hudKbBtn && kbProxy) {
    hudKbBtn.addEventListener("click", () => {
      kbProxy.value = "";
      kbProxy.focus();
    });
    kbProxy.addEventListener("input", () => {
      const val = kbProxy.value;
      kbProxy.value = "";
      for (const ch of val) {
        const ks = keyToKeysym(ch);
        if (ks) { sendKey("keydown", ks); sendKey("keyup", ks); }
      }
    });
  }
  window.addEventListener("keydown", (e) => {
    if (monitorView.classList.contains("hidden")) return;
    if (document.activeElement && document.activeElement.id === "dr-search-input") return;
    const ks = keyToKeysym(e.key);
    if (ks) {
      if (document.activeElement !== kbProxy || e.key.length > 1) {
        sendKey("keydown", ks);
        if (e.key === "Backspace" || e.key === "Tab" || e.key === "Enter" || e.key.startsWith("Arrow")) {
          e.preventDefault();
        }
      }
    }
  });
  window.addEventListener("keyup", (e) => {
    if (monitorView.classList.contains("hidden")) return;
    if (document.activeElement && document.activeElement.id === "dr-search-input") return;
    const ks = keyToKeysym(e.key);
    if (ks && (document.activeElement !== kbProxy || e.key.length > 1)) {
      sendKey("keyup", ks);
    }
  });

  function decodeViaImage(blob) {
    return new Promise((resolve, reject) => {
      const url = URL.createObjectURL(blob);
      const img = new Image();
      img.onload = () => { URL.revokeObjectURL(url); resolve(img); };
      img.onerror = (err) => { URL.revokeObjectURL(url); reject(err); };
      img.src = url;
    });
  }

  async function renderBlob(blob) {
    decoding = true;
    try {
      let drawable;
      if (typeof createImageBitmap === "function") {
        try { drawable = await createImageBitmap(blob); }
        catch (_) { drawable = await decodeViaImage(blob); }
      } else {
        drawable = await decodeViaImage(blob);
      }
      if (canvas.width !== drawable.width || canvas.height !== drawable.height) {
        canvas.width = drawable.width;
        canvas.height = drawable.height;
      }
      ctx.drawImage(drawable, 0, 0);
      if (typeof drawable.close === "function") drawable.close();

      if (totalFrames === 0) {
        monitorWaiting.classList.add("hidden");
        setTimeout(applyDockPosition, 600);
      }
      totalFrames++;
      framesThisSec++;
      const now = performance.now();
      if (now - lastFpsTick >= 1000) {
        const fpsText = `${framesThisSec} FPS`;
        hudFps.textContent = fpsText;
        diagFps.textContent = fpsText;
        framesThisSec = 0;
        lastFpsTick = now;
      }
    } catch (err) {
      monitorWaitingText.textContent = "Dekodierungsfehler: " + String(err);
      monitorWaiting.classList.remove("hidden");
    } finally {
      decoding = false;
      if (pendingBlob) {
        const next = pendingBlob;
        pendingBlob = null;
        renderBlob(next);
      }
    }
  }

  function startPing() {
    stopPing();
    pingTimer = setInterval(() => {
      if (ws && ws.readyState === WebSocket.OPEN) {
        ws.send(JSON.stringify({ type: "ping", t: Math.round(performance.now()) }));
      }
    }, 1000);
  }

  function stopPing() {
    clearInterval(pingTimer);
    pingTimer = null;
  }

  optQuality.addEventListener("change", () => {
    localStorage.setItem("mss_quality", optQuality.value);
    if (ws && ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify({ type: "quality", quality: Number(optQuality.value) }));
    }
  });

  connectBtn.addEventListener("click", connect);
  $("hud-disconnect-btn").addEventListener("click", () => {
    closeSpotifyDrawer();
    disconnect();
  });
  $("hud-hide-btn").addEventListener("click", () => {
    closeSpotifyDrawer();
    hudBar.classList.add("hidden");
  });

  function mapCoords(clientX, clientY) {
    const rect = canvas.getBoundingClientRect();
    if (!canvas.width || !canvas.height || !rect.width || !rect.height) return { x: 0, y: 0 };
    const videoAspect = canvas.width / canvas.height;
    const rectAspect = rect.width / rect.height;
    let drawW = rect.width, drawH = rect.height, offX = 0, offY = 0;
    if (rectAspect > videoAspect) {
      drawW = rect.height * videoAspect;
      offX = (rect.width - drawW) / 2;
    } else {
      drawH = rect.width / videoAspect;
      offY = (rect.height - drawH) / 2;
    }
    return {
      x: Math.min(1, Math.max(0, (clientX - rect.left - offX) / drawW)),
      y: Math.min(1, Math.max(0, (clientY - rect.top - offY) / drawH)),
    };
  }

  function sendInput(kind, x, y, btn = 1) {
    if (!ws || ws.readyState !== WebSocket.OPEN) return;
    ws.send(JSON.stringify({ type: "input", kind, x, y, btn }));
  }

  let pointerActive = false;
  let tapTimes = [];
  let longPressTimer = null;
  let rightClicked = false;
  let activePointers = new Map();
  let lastTwoFingerY = null;

  canvas.addEventListener("touchstart", (e) => e.preventDefault(), { passive: false });

  canvas.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    closeSpotifyDrawer();
    activePointers.set(e.pointerId, { x: e.clientX, y: e.clientY });

    if (activePointers.size === 2) {
      // Two-finger scroll mode
      clearTimeout(longPressTimer);
      pointerActive = false;
      const pts = Array.from(activePointers.values());
      lastTwoFingerY = (pts[0].y + pts[1].y) / 2;
      return;
    }

    const now = performance.now();
    tapTimes = tapTimes.filter((t) => now - t < 500);
    tapTimes.push(now);
    if (tapTimes.length >= 3) {
      hudBar.classList.toggle("hidden");
      tapTimes = [];
      return;
    }

    pointerActive = true;
    rightClicked = false;
    const { x, y } = mapCoords(e.clientX, e.clientY);
    sendInput("down", x, y, 1);

    // Long-press (480 ms without moving) triggers right-click!
    const startX = e.clientX, startY = e.clientY;
    clearTimeout(longPressTimer);
    longPressTimer = setTimeout(() => {
      if (!pointerActive || activePointers.size !== 1) return;
      const cur = activePointers.get(e.pointerId);
      if (!cur || Math.hypot(cur.x - startX, cur.y - startY) > 12) return;
      rightClicked = true;
      sendInput("up", x, y, 1);
      sendInput("down", x, y, 2);
      setTimeout(() => sendInput("up", x, y, 2), 40);
    }, 480);
  });

  canvas.addEventListener("pointermove", (e) => {
    if (activePointers.has(e.pointerId)) {
      activePointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
    }
    if (activePointers.size === 2 && lastTwoFingerY !== null) {
      e.preventDefault();
      const pts = Array.from(activePointers.values());
      const midY = (pts[0].y + pts[1].y) / 2;
      const delta = midY - lastTwoFingerY;
      if (Math.abs(delta) >= 18) {
        if (ws && ws.readyState === WebSocket.OPEN) {
          ws.send(JSON.stringify({ type: "input", kind: "scroll", x: 0.5, y: 0.5, btn: 1, dx: 0, dy: delta > 0 ? -1 : 1 }));
        }
        lastTwoFingerY = midY;
      }
      return;
    }
    if (!pointerActive && e.pointerType === "touch") return;
    e.preventDefault();
    const { x, y } = mapCoords(e.clientX, e.clientY);
    sendInput("move", x, y, 1);
  });

  function endPointer(e) {
    activePointers.delete(e.pointerId);
    if (activePointers.size < 2) lastTwoFingerY = null;
    clearTimeout(longPressTimer);
    if (!pointerActive) return;
    e.preventDefault();
    pointerActive = false;
    if (!rightClicked) {
      const { x, y } = mapCoords(e.clientX, e.clientY);
      sendInput("up", x, y, 1);
    }
  }
  canvas.addEventListener("pointerup", endPointer);
  canvas.addEventListener("pointercancel", endPointer);

  if (isKioskMode) {
    const kDock = urlParams.get("dock");
    if (kDock) {
      savedDock && localStorage.setItem("mss_dock", kDock);
      if (optDock) optDock.value = kDock;
    }
    const kAnchor = urlParams.get("anchor");
    if (kAnchor) savedAnchor = kAnchor;
    connect();
  }
})();
