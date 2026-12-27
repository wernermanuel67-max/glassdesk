(() => {
  const $ = (id) => document.getElementById(id);
  let tvAudioOn = true;
  let ipadAudioOn = false;
  let autoMuteOn = false;
  let pinRequired = false;
  let lastQrUrl = "";
  let slidingVol = false;
  let slidingGain = false;
  let slidingMixer = false;

  // Interactive Drag & Drop Monitor State
  let stageMonitors = [];
  let layoutDirty = false;
  let draggingIdx = -1;
  let dragStart = null;
  let stageScale = 0.05;
  let stageOffsetX = 0;
  let stageOffsetY = 0;

  function renderMonitorStage() {
    const stage = $("mon-stage");
    if (!stage) return;
    stage.innerHTML = "";
    if (!stageMonitors.length) {
      stage.innerHTML = '<div style="display:flex;height:100%;align-items:center;justify-content:center;color:var(--sub);font-size:13px;">Keine Monitore erkannt</div>';
      return;
    }

    const sw = stage.clientWidth || 420;
    const sh = stage.clientHeight || 220;
    let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity;
    for (const m of stageMonitors) {
      minX = Math.min(minX, m.x);
      minY = Math.min(minY, m.y);
      maxX = Math.max(maxX, m.x + m.width);
      maxY = Math.max(maxY, m.y + m.height);
    }
    const spanW = Math.max(1920, maxX - minX);
    const spanH = Math.max(1080, maxY - minY);
    stageScale = Math.min((sw - 44) / spanW, (sh - 44) / spanH, 0.07);
    stageOffsetX = (sw - (maxX - minX) * stageScale) / 2 - minX * stageScale;
    stageOffsetY = (sh - (maxY - minY) * stageScale) / 2 - minY * stageScale;

    stageMonitors.forEach((m, idx) => {
      const box = document.createElement("div");
      box.className = "mon-box" + (m.primary ? " primary" : "") + (draggingIdx === idx ? " dragging" : "");
      box.style.left = `${Math.round(m.x * stageScale + stageOffsetX)}px`;
      box.style.top = `${Math.round(m.y * stageScale + stageOffsetY)}px`;
      box.style.width = `${Math.max(46, Math.round(m.width * stageScale))}px`;
      box.style.height = `${Math.max(34, Math.round(m.height * stageScale))}px`;

      const label = m.primary ? "PC Haupt" : (m.width === 1920 && m.height === 1080 ? "Pi 3 TV" : m.connector);
      box.innerHTML = `<div class="mon-box-name">${label}</div><div class="mon-box-meta">${m.width}×${m.height}</div>`;

      box.addEventListener("pointerdown", (e) => {
        e.preventDefault();
        box.setPointerCapture(e.pointerId);
        draggingIdx = idx;
        dragStart = { px: e.clientX, py: e.clientY, ox: m.x, oy: m.y };
        box.classList.add("dragging");
      });

      box.addEventListener("pointermove", (e) => {
        if (draggingIdx !== idx || !dragStart) return;
        const dx = Math.round((e.clientX - dragStart.px) / stageScale);
        const dy = Math.round((e.clientY - dragStart.py) / stageScale);
        let nx = dragStart.ox + dx;
        let ny = dragStart.oy + dy;

        // Magnetic edge-snapping against other monitors (within 240 logical px)
        const snap = 240;
        for (let j = 0; j < stageMonitors.length; j++) {
          if (j === idx) continue;
          const o = stageMonitors[j];
          if (Math.abs(nx - (o.x + o.width)) < snap) nx = o.x + o.width;
          else if (Math.abs((nx + m.width) - o.x) < snap) nx = o.x - m.width;
          else if (Math.abs(nx - o.x) < snap) nx = o.x;

          if (Math.abs(ny - (o.y + o.height)) < snap) ny = o.y + o.height;
          else if (Math.abs((ny + m.height) - o.y) < snap) ny = o.y - m.height;
          else if (Math.abs(ny - o.y) < snap) ny = o.y;
        }

        m.x = nx;
        m.y = ny;
        layoutDirty = true;
        const applyBtn = $("btn-apply-layout");
        if (applyBtn) applyBtn.style.display = "inline-flex";
        box.style.left = `${Math.round(m.x * stageScale + stageOffsetX)}px`;
        box.style.top = `${Math.round(m.y * stageScale + stageOffsetY)}px`;
      });

      const endDrag = () => {
        if (draggingIdx === idx) {
          draggingIdx = -1;
          dragStart = null;
          renderMonitorStage();
        }
      };
      box.addEventListener("pointerup", endDrag);
      box.addEventListener("pointercancel", endDrag);

      stage.appendChild(box);
    });
  }

  async function refreshDevices() {
    try {
      const res = await fetch("/api/devices", { cache: "no-store" });
      if (!res.ok) return;
      const d = await res.json();
      $("ctrl-clients").textContent = `${d.connected_clients || 0} verbunden`;
      if (d.desktop && $("ctrl-sub")) {
        $("ctrl-sub").textContent = `Zentrale Steuerung · ${d.desktop}`;
      }

      // Audio Toggles & Gains
      tvAudioOn = !!d.tv_audio;
      const btn = $("btn-tv-audio");
      btn.textContent = tvAudioOn ? "TV-Audio: AN" : "TV-Audio: AUS";
      btn.classList.toggle("on", tvAudioOn);

      ipadAudioOn = !!d.ipad_audio;
      const ipadBtn = $("btn-ipad-audio");
      if (ipadBtn) {
        ipadBtn.textContent = ipadAudioOn ? "iPad-Audio: AN" : "iPad-Audio: AUS";
        ipadBtn.classList.toggle("on", ipadAudioOn);
      }

      autoMuteOn = !!d.auto_mute_pc;
      const muteBtn = $("btn-auto-mute");
      if (muteBtn) {
        muteBtn.textContent = autoMuteOn ? "AN" : "AUS";
        muteBtn.classList.toggle("on", autoMuteOn);
      }

      if (!slidingGain) {
        if ($("tv-vol")) { $("tv-vol").value = d.tv_volume ?? 100; $("tv-vol-val").textContent = `${d.tv_volume ?? 100}%`; }
        if ($("ipad-vol")) { $("ipad-vol").value = d.ipad_volume ?? 100; $("ipad-vol-val").textContent = `${d.ipad_volume ?? 100}%`; }
      }

      // QR-Code & Pairing PIN
      pinRequired = !!d.pin_required;
      const pinBtn = $("btn-pin-toggle");
      if (pinBtn) {
        pinBtn.textContent = pinRequired ? "PIN: AN" : "PIN: AUS";
        pinBtn.classList.toggle("on", pinRequired);
      }
      if ($("pin-display")) $("pin-display").textContent = d.pin || "----";

      const lanIp = d.lan_ip || location.hostname;
      const port = d.port || location.port || 8080;
      const qrUrl = `http://${lanIp}:${port}/${pinRequired && d.pin ? `?pin=${d.pin}` : ""}`;
      if (qrUrl !== lastQrUrl) {
        lastQrUrl = qrUrl;
        if ($("qr-url")) $("qr-url").textContent = qrUrl;
        if ($("qr-box") && window.GlassDeskQR) {
          $("qr-box").innerHTML = window.GlassDeskQR.toSvg(qrUrl, 140);
        }
      }

      // Connected & Paused Clients
      const clients = d.clients || [];
      const paused = d.paused_ips || [];
      const btnAll = $("btn-disconnect-all");
      if (btnAll) btnAll.style.display = clients.length > 0 ? "inline-flex" : "none";

      const clist = $("client-list");
      clist.innerHTML = "";
      if (clients.length === 0 && paused.length === 0) {
        clist.innerHTML = '<div class="mon-item"><span class="row-sub">Keine Geräte verbunden</span></div>';
      } else {
        for (const c of clients) {
          const row = document.createElement("div");
          row.className = "mon-item";
          const resInfo = c.width && c.height ? `${c.width}×${c.height} @ ${c.fps} FPS` : "Verbunden";
          row.innerHTML =
            `<div><div class="row-title">${c.label} #${c.id}</div>` +
            `<div class="row-sub">${c.ip} · ${resInfo} (${(c.codec || "").toUpperCase()})</div></div>`;
          const discBtn = document.createElement("button");
          discBtn.className = "btn-danger";
          discBtn.textContent = "Trennen";
          discBtn.addEventListener("click", async () => {
            discBtn.disabled = true;
            discBtn.textContent = "Trenne …";
            await fetch(`/api/disconnect?id=${c.id}`, { method: "POST" }).catch(() => {});
            setTimeout(refreshDevices, 300);
          });
          row.appendChild(discBtn);
          clist.appendChild(row);
        }
        for (const ip of paused) {
          const row = document.createElement("div");
          row.className = "mon-item";
          row.innerHTML =
            `<div><div class="row-title">Pi 3 TV (getrennt)</div>` +
            `<div class="row-sub">${ip} · Auto-Reconnect pausiert</div></div>`;
          const allowBtn = document.createElement("button");
          allowBtn.className = "dock-pill active";
          allowBtn.textContent = "Wieder verbinden";
          allowBtn.addEventListener("click", async () => {
            allowBtn.disabled = true;
            allowBtn.textContent = "Verbinde …";
            await fetch(`/api/allow?ip=${encodeURIComponent(ip)}`, { method: "POST" }).catch(() => {});
            setTimeout(refreshDevices, 1200);
          });
          row.appendChild(allowBtn);
          clist.appendChild(row);
        }
      }

      // Monitors list + Drag & Drop canvas (don't overwrite while user is dragging/editing)
      const mons = d.monitors || [];
      if (!layoutDirty && draggingIdx === -1) {
        stageMonitors = mons.map((m) => ({
          connector: m.connector,
          product: m.product || "Display",
          mode: m.mode || "",
          x: m.x || 0,
          y: m.y || 0,
          width: m.width || 1920,
          height: m.height || 1080,
          primary: !!m.primary,
        }));
        renderMonitorStage();
      }

      const list = $("mon-list");
      list.innerHTML = "";
      for (const m of mons) {
        const row = document.createElement("div");
        row.className = "mon-item";
        row.innerHTML = `<div><div class="row-title">${m.connector}${m.primary ? " (Haupt)" : ""}</div><div class="row-sub">${m.product || "Display"} · (${m.x || 0}, ${m.y || 0})</div></div><span class="mono">${m.mode || ""}</span>`;
        list.appendChild(row);
      }
    } catch (_) {}
  }

  async function refreshMediaAndStats() {
    try {
      const [mRes, sRes] = await Promise.all([
        fetch("/api/media", { cache: "no-store" }),
        fetch("/api/stats", { cache: "no-store" }),
      ]);
      if (mRes.ok) {
        const m = await mRes.json();
        $("c-sp-title").textContent = m.title || "Keine Wiedergabe";
        $("c-sp-artist").textContent = m.artist || m.player || "Spotify";
        $("c-sp-play").textContent = m.status === "Playing" ? "Pause" : "Play";
        if (!slidingVol) {
          $("ctrl-vol").value = m.volume_percent || 0;
          $("ctrl-vol-val").textContent = `${m.volume_percent || 0}%`;
        }
      }
      if (sRes.ok) {
        const s = await sRes.json();
        $("c-stats").textContent =
          `CPU ${s.cpu_percent.toFixed(0)}% (${s.cpu_temp_c.toFixed(0)}°C) · GPU ${s.gpu_percent.toFixed(0)}% (${s.gpu_temp_c.toFixed(0)}°C) · RAM ${s.ram_used_gb.toFixed(1)}/${s.ram_total_gb.toFixed(0)} GB`;
      }
    } catch (_) {}
  }

  async function refreshMixer() {
    if (slidingMixer) return;
    try {
      const res = await fetch("/api/mixer", { cache: "no-store" });
      if (!res.ok) return;
      const apps = await res.json();
      const box = $("c-mixer");
      if (!apps.length) {
        box.innerHTML = '<div class="row"><span class="row-sub">Keine aktiven Audio-Apps</span></div>';
        return;
      }
      box.innerHTML = "";
      for (const app of apps) {
        const row = document.createElement("div");
        row.className = "mixer-row";
        const name = document.createElement("span");
        name.className = "mixer-name";
        name.textContent = app.name;

        const slider = document.createElement("input");
        slider.type = "range"; slider.min = "0"; slider.max = "100";
        slider.value = String(Math.min(100, app.volume));
        slider.className = "sp-slider";

        const val = document.createElement("span");
        val.className = "mono sp-vol-label";
        val.textContent = `${app.volume}%`;

        slider.addEventListener("input", () => { slidingMixer = true; val.textContent = `${slider.value}%`; });
        slider.addEventListener("change", async () => {
          slidingMixer = false;
          await fetch(`/api/mixer-vol?id=${app.id}&val=${slider.value}`, { method: "POST" }).catch(() => {});
        });

        row.append(name, slider, val);
        box.appendChild(row);
      }
    } catch (_) {}
  }

  $("btn-apply-layout").addEventListener("click", async () => {
    const spec = stageMonitors.map((m) => `${m.connector}:${Math.round(m.x)},${Math.round(m.y)}`).join(";");
    await fetch(`/api/layout-coords?spec=${encodeURIComponent(spec)}`, { method: "POST" }).catch(() => {});
    layoutDirty = false;
    $("btn-apply-layout").style.display = "none";
    setTimeout(refreshDevices, 500);
  });

  $("btn-tv-audio").addEventListener("click", async () => {
    await fetch(`/api/tv-audio?on=${tvAudioOn ? 0 : 1}`, { method: "POST" }).catch(() => {});
    refreshDevices();
  });

  $("btn-ipad-audio").addEventListener("click", async () => {
    await fetch(`/api/ipad-audio?on=${ipadAudioOn ? 0 : 1}`, { method: "POST" }).catch(() => {});
    refreshDevices();
  });

  $("btn-auto-mute").addEventListener("click", async () => {
    await fetch(`/api/auto-mute?on=${autoMuteOn ? 0 : 1}`, { method: "POST" }).catch(() => {});
    refreshDevices();
  });

  $("btn-pin-toggle").addEventListener("click", async () => {
    await fetch(`/api/pin?enabled=${pinRequired ? 0 : 1}`, { method: "POST" }).catch(() => {});
    refreshDevices();
  });

  $("btn-pin-regen").addEventListener("click", async () => {
    await fetch("/api/pin?regen=1", { method: "POST" }).catch(() => {});
    refreshDevices();
  });

  for (const [id, target] of [["tv-vol", "tv"], ["ipad-vol", "ipad"]]) {
    const el = $(id);
    if (!el) continue;
    el.addEventListener("input", () => {
      slidingGain = true;
      $(`${id}-val`).textContent = `${el.value}%`;
    });
    el.addEventListener("change", async () => {
      slidingGain = false;
      await fetch(`/api/audio-gain?target=${target}&val=${el.value}`, { method: "POST" }).catch(() => {});
    });
  }

  $("btn-disconnect-all").addEventListener("click", async () => {
    await fetch("/api/disconnect?all=1", { method: "POST" }).catch(() => {});
    setTimeout(refreshDevices, 350);
  });

  $("ctrl-vol").addEventListener("input", () => {
    slidingVol = true;
    $("ctrl-vol-val").textContent = `${$("ctrl-vol").value}%`;
  });
  $("ctrl-vol").addEventListener("change", async () => {
    slidingVol = false;
    await fetch(`/api/volume?val=${$("ctrl-vol").value}`, { method: "POST" }).catch(() => {});
  });

  document.querySelectorAll("[data-act]").forEach((b) => {
    b.addEventListener("click", async () => {
      await fetch(`/api/action?id=${encodeURIComponent(b.dataset.act)}`, { method: "POST" }).catch(() => {});
      setTimeout(refreshMediaAndStats, 250);
    });
  });

  document.querySelectorAll("[data-layout]").forEach((b) => {
    b.addEventListener("click", async () => {
      layoutDirty = false;
      $("btn-apply-layout").style.display = "none";
      await fetch(`/api/layout?preset=${encodeURIComponent(b.dataset.layout)}`, { method: "POST" }).catch(() => {});
      setTimeout(refreshDevices, 500);
    });
  });

  async function doSearch() {
    const q = $("c-search-in").value.trim();
    const list = $("c-search-res");
    if (!q) return;
    list.innerHTML = '<div class="row"><span class="row-sub">Suche läuft …</span></div>';
    try {
      const res = await fetch(`/api/search-results?q=${encodeURIComponent(q)}`, { cache: "no-store" });
      const items = await res.json();
      list.innerHTML = "";
      for (const item of items.slice(0, 6)) {
        const row = document.createElement("div");
        row.className = "search-item";
        row.innerHTML = `<img class="search-thumb" src="${item.art || ""}" alt=""><div class="search-info"><div class="search-title"></div><div class="search-artist"></div></div><button class="dock-pill active">Play</button>`;
        row.querySelector(".search-title").textContent = item.title || "";
        row.querySelector(".search-artist").textContent = item.artist || "";
        row.addEventListener("click", async () => {
          await fetch(`/api/play?uri=${encodeURIComponent(item.uri)}`, { method: "POST" }).catch(() => {});
          setTimeout(refreshMediaAndStats, 800);
        });
        list.appendChild(row);
      }
    } catch (_) {
      list.innerHTML = '<div class="row"><span class="row-sub">Suche fehlgeschlagen.</span></div>';
    }
  }
  $("c-search-btn").addEventListener("click", doSearch);
  $("c-search-in").addEventListener("keydown", (e) => { if (e.key === "Enter") doSearch(); });

  window.addEventListener("resize", renderMonitorStage);
  refreshDevices();
  refreshMediaAndStats();
  refreshMixer();
  setInterval(() => { refreshDevices(); refreshMediaAndStats(); refreshMixer(); }, 2000);
})();
