(() => {
  const $ = (id) => document.getElementById(id);
  let tvAudioOn = true;
  let ipadAudioOn = false;
  let slidingVol = false;
  let slidingMixer = false;

  async function refreshDevices() {
    try {
      const res = await fetch("/api/devices", { cache: "no-store" });
      if (!res.ok) return;
      const d = await res.json();
      $("ctrl-clients").textContent = `${d.connected_clients || 0} verbunden`;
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

      const list = $("mon-list");
      list.innerHTML = "";
      for (const m of (d.monitors || [])) {
        const row = document.createElement("div");
        row.className = "mon-item";
        row.innerHTML = `<div><div class="row-title">${m.connector}</div><div class="row-sub">${m.product || "Display"}</div></div><span class="mono">${m.mode || ""}</span>`;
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

  $("btn-tv-audio").addEventListener("click", async () => {
    await fetch(`/api/tv-audio?on=${tvAudioOn ? 0 : 1}`, { method: "POST" }).catch(() => {});
    refreshDevices();
  });

  $("btn-ipad-audio").addEventListener("click", async () => {
    await fetch(`/api/ipad-audio?on=${ipadAudioOn ? 0 : 1}`, { method: "POST" }).catch(() => {});
    refreshDevices();
  });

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

  refreshDevices();
  refreshMediaAndStats();
  refreshMixer();
  setInterval(() => { refreshDevices(); refreshMediaAndStats(); refreshMixer(); }, 2000);
})();
