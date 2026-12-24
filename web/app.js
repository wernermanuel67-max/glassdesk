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
  const optQuality = $("opt-quality");
  const optReconnect = $("opt-reconnect");

  pcHost.textContent = window.location.host;

  let ws = null;
  let userDisconnected = false;
  let reconnectTimer = null;
  let pingTimer = null;
  let wakeLock = null;
  let decoding = false;

  async function requestWakeLock() {
    if (!("wakeLock" in navigator)) return;
    try {
      wakeLock = await navigator.wakeLock.request("screen");
    } catch (_) {
    }
  }

  function releaseWakeLock() {
    if (wakeLock) {
      wakeLock.release().catch(() => {});
      wakeLock = null;
    }
  }

  document.addEventListener("visibilitychange", () => {
    if (document.visibilityState === "visible" && ws && ws.readyState === WebSocket.OPEN) {
      requestWakeLock();
    }
  });
  let pendingBlob = null;
  let framesThisSec = 0;
  let totalFrames = 0;
  let lastFpsTick = performance.now();

  // Tabs
  document.querySelectorAll(".tab-btn").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll(".tab-btn").forEach((b) => b.classList.remove("active"));
      document.querySelectorAll(".tab-panel").forEach((p) => p.classList.remove("active"));
      btn.classList.add("active");
      $("tab-" + btn.dataset.tab).classList.add("active");
    });
  });

  // Theme toggle
  $("theme-toggle").addEventListener("click", () => {
    const cur = document.documentElement.getAttribute("data-theme");
    document.documentElement.setAttribute("data-theme", cur === "dark" ? "light" : "dark");
  });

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
    const url = `${proto}//${window.location.host}/ws`;
    ws = new WebSocket(url);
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
      if (typeof ev.data === "string") {
        handleControl(JSON.parse(ev.data));
      } else {
        handleBinaryFrame(ev.data);
      }
    };

    ws.onclose = () => {
      stopPing();
      if (userDisconnected) {
        setStatus("", "Getrennt");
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

    ws.onerror = () => {
      setStatus("err", "WebSocket-Verbindungsfehler");
    };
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
    setStatus("", "Getrennt");
  }

  function handleControl(msg) {
    if (msg.type === "hello_ack") {
      pcName.textContent = msg.server || "CachyOS PC";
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
        view.getUint8(2) !== 0x53 || view.getUint8(3) !== 0x4a) {
      return;
    }
    const blob = new Blob([new Uint8Array(buffer, 12)], { type: "image/jpeg" });
    if (decoding) {
      pendingBlob = blob;
      return;
    }
    renderBlob(blob);
  }

  function decodeViaImage(blob) {
    return new Promise((resolve, reject) => {
      const url = URL.createObjectURL(blob);
      const img = new Image();
      img.onload = () => {
        URL.revokeObjectURL(url);
        resolve(img);
      };
      img.onerror = (err) => {
        URL.revokeObjectURL(url);
        reject(err);
      };
      img.src = url;
    });
  }

  async function renderBlob(blob) {
    decoding = true;
    try {
      let drawable;
      if (typeof createImageBitmap === "function") {
        try {
          drawable = await createImageBitmap(blob);
        } catch (_) {
          drawable = await decodeViaImage(blob);
        }
      } else {
        drawable = await decodeViaImage(blob);
      }

      if (canvas.width !== drawable.width || canvas.height !== drawable.height) {
        canvas.width = drawable.width;
        canvas.height = drawable.height;
      }
      ctx.drawImage(drawable, 0, 0);
      if (typeof drawable.close === "function") {
        drawable.close();
      }

      if (totalFrames === 0) {
        monitorWaiting.classList.add("hidden");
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
    if (!canvas.width || !canvas.height || !rect.width || !rect.height) {
      return { x: 0, y: 0 };
    }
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
    const x = Math.min(1, Math.max(0, (clientX - rect.left - offX) / drawW));
    const y = Math.min(1, Math.max(0, (clientY - rect.top - offY) / drawH));
    return { x, y };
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
