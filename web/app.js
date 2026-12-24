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

  const savedDock = localStorage.getItem("mss_dock") || "right";
  if (optDock) optDock.value = savedDock;

  function syncDockUI(pos) {
    if (optDock) optDock.value = pos;
    document.querySelectorAll(".dock-pill").forEach((b) => {
      b.classList.toggle("active", b.dataset.dock === pos);
    });
  }
  syncDockUI(savedDock);

  function applyDockPosition(explicitPos) {
    const pos = explicitPos || (optDock ? optDock.value : "right") || "right";
    localStorage.setItem("mss_dock", pos);
    syncDockUI(pos);
    fetch(`/api/action?id=dock_${encodeURIComponent(pos)}`, { method: "POST" }).catch(() => {});
  }

  if (optDock) {
    optDock.addEventListener("change", () => applyDockPosition(optDock.value));
  }
  document.querySelectorAll(".dock-pill").forEach((btn) => {
    btn.addEventListener("click", () => applyDockPosition(btn.dataset.dock));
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
    const clk = $("dash-clock");
    const dt = $("dash-date");
    if (clk) clk.textContent = now.toLocaleTimeString("de-DE", { hour: "2-digit", minute: "2-digit" });
    if (dt) dt.textContent = now.toLocaleDateString("de-DE", { weekday: "long", day: "numeric", month: "long" });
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

      $("stat-net-rx").textContent = `↓ ${s.net_rx_mbps.toFixed(1)} Mbps`;
      $("stat-net-tx").textContent = `Upload: ↑ ${s.net_tx_mbps.toFixed(1)} Mbps`;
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
      if (m.art_url && m.art_url !== lastArtUrl) {
        lastArtUrl = m.art_url;
        cover.src = m.art_url;
        cover.classList.remove("hidden");
        ph.classList.add("hidden");
        bg.style.backgroundImage = `url("${m.art_url}")`;
      } else if (!m.art_url) {
        lastArtUrl = "";
        cover.classList.add("hidden");
        ph.classList.remove("hidden");
        bg.style.backgroundImage = "none";
      }
    } catch (_) {}
  }

  function startMediaPolling() {
    stopStatsPolling();
    statsTimer = setInterval(fetchMedia, 1000);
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
    const [w, h] = optRes.value.split("x").map(Number);
    return { width: w || 1620, height: h || 1215 };
  }

  function connect() {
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
      ws.send(JSON.stringify({
        type: "hello",
        width,
        height,
        fps: Number(optFps.value) || 60,
        quality: Number(optQuality.value) || 75,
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
    releaseWakeLock();
    if (ws && ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify({ type: "disconnect" }));
      ws.close();
    }
    ws = null;
    monitorView.classList.add("hidden");
    setStatus("ok", "PC bereit");
  }

  function handleControl(msg) {
    if (msg.type === "hello_ack") {
      if (pcName) pcName.textContent = msg.server || "Manu-PC";
      hudServer.textContent = msg.server || "Verbunden";
      setStatus("ok", `Verbunden mit ${msg.server || "PC"}`);
      monitorWaitingText.textContent = "Warte auf ersten Frame vom PC …";
      monitorView.classList.remove("hidden");
      hudBar.classList.remove("hidden");
      requestWakeLock();
    } else if (msg.type === "pong") {
      const rtt = Math.max(0, performance.now() - Number(msg.t));
      const label = `${rtt.toFixed(1)} ms`;
      hudLatency.textContent = label;
      diagLatency.textContent = label;
    }
  }

  function handleBinaryFrame(buffer) {
    const view = new DataView(buffer);
    if (buffer.byteLength <= 12) return;
    if (view.getUint8(0) !== 0x4d || view.getUint8(1) !== 0x53 ||
        view.getUint8(2) !== 0x53 || view.getUint8(3) !== 0x4a) return;
    const blob = new Blob([new Uint8Array(buffer, 12)], { type: "image/jpeg" });
    if (decoding) { pendingBlob = blob; return; }
    renderBlob(blob);
  }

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
    if (ws && ws.readyState === WebSocket.OPEN) {
      ws.send(JSON.stringify({ type: "quality", quality: Number(optQuality.value) }));
    }
  });

  connectBtn.addEventListener("click", connect);
  $("hud-disconnect-btn").addEventListener("click", disconnect);
  $("hud-hide-btn").addEventListener("click", () => hudBar.classList.add("hidden"));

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

  canvas.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    const now = performance.now();
    tapTimes = tapTimes.filter((t) => now - t < 500);
    tapTimes.push(now);
    if (tapTimes.length >= 3) {
      hudBar.classList.toggle("hidden");
      tapTimes = [];
      return;
    }
    pointerActive = true;
    const { x, y } = mapCoords(e.clientX, e.clientY);
    sendInput("down", x, y, 1);
  });

  canvas.addEventListener("pointermove", (e) => {
    if (!pointerActive && e.pointerType === "touch") return;
    e.preventDefault();
    const { x, y } = mapCoords(e.clientX, e.clientY);
    sendInput("move", x, y, 1);
  });

  canvas.addEventListener("pointerup", (e) => {
    if (!pointerActive) return;
    e.preventDefault();
    pointerActive = false;
    const { x, y } = mapCoords(e.clientX, e.clientY);
    sendInput("up", x, y, 1);
  });
})();
