(() => {
  const STAGES = {
    curing: {
      label: "腌制期",
      tempAlarmHigh: 6.0,
      tempAlarmLow: 0.5,
      humHighOn: 85,
      humHighOff: 79,
      humLowOn: 72,
      humLowOff: 77,
      humAlarmHigh: 92,
      humAlarmLow: 65,
    },
    drying: {
      label: "风干平衡期",
      tempAlarmHigh: 14.0,
      tempAlarmLow: 6.0,
      humHighOn: 75,
      humHighOff: 69,
      humLowOn: 62,
      humLowOff: 67,
      humAlarmHigh: 82,
      humAlarmLow: 52,
    },
    aging: {
      label: "发酵熟化期",
      tempAlarmHigh: 18.0,
      tempAlarmLow: 4.0,
      humHighOn: 78,
      humHighOff: 72,
      humLowOn: 65,
      humLowOff: 70,
      humAlarmHigh: 85,
      humAlarmLow: 55,
    },
  };

  const state = {
    mode: localStorage.getItem("ham_mode") || "sim", // sim | real
    deviceUrl: localStorage.getItem("ham_url") || "http://ham-monitor.local",
    chartMode: "both",
    online: true,
    temp: 13.6,
    hum: 73.2,
    ip: "演示环境",
    rssi: -52,
    relays: { dehum: false, hum: false, fan: false },
    alarm: { active: false, silenced: false, reason: "" },
    config: {
      stage: "aging",
      autoMode: true,
      ...STAGES.aging,
      minSwitchSec: 180,
      alarmDelaySec: 300,
    },
    history: [],
    simTick: 0,
  };

  // 初始化 30 条演示历史数据
  function seedSimHistory() {
    state.history = [];
    let t = 13.4;
    let h = 73.5;
    for (let i = 0; i < 30; i++) {
      t += Math.sin(i / 4) * 0.25 + (Math.random() - 0.5) * 0.25;
      h += Math.cos(i / 5) * 0.8 + (Math.random() - 0.5) * 0.9;
      state.history.push({ ts: i * 60, temp: round1(t), hum: round1(h) });
    }
    state.temp = state.history[state.history.length - 1].temp;
    state.hum = state.history[state.history.length - 1].hum;
  }

  const $ = (id) => document.getElementById(id);
  const round1 = (n) => Math.round(n * 10) / 10;
  let toastTimer = null;

  function showToast(msg) {
    const el = $("toast");
    el.textContent = msg;
    el.classList.add("show");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => el.classList.remove("show"), 2200);
  }

  function normalizeUrl(url) {
    return url.trim().replace(/\/+$/, "");
  }

  function fillConfigForm() {
    const c = state.config;
    $("cfgTempHigh").value = c.tempAlarmHigh;
    $("cfgTempLow").value = c.tempAlarmLow;
    $("cfgHumHighOn").value = c.humHighOn;
    $("cfgHumHighOff").value = c.humHighOff;
    $("cfgHumLowOn").value = c.humLowOn;
    $("cfgHumLowOff").value = c.humLowOff;
    $("cfgHumAlarmHigh").value = c.humAlarmHigh;
    $("cfgHumAlarmLow").value = c.humAlarmLow;
    $("cfgMinSwitch").value = c.minSwitchSec;
    $("cfgAlarmDelay").value = c.alarmDelaySec;
  }

  function render() {
    const c = state.config;
    const dot = $("connDot");
    dot.className = "dot " + (state.mode === "sim" ? "" : state.online ? "online" : "offline");
    $("connLabel").textContent = state.mode === "sim" ? "演示模式" : state.online ? "已连接" : "离线";

    const stageLabel = STAGES[c.stage]?.label || "自定义";
    $("statusLine").textContent =
      state.mode === "sim"
        ? `${stageLabel} · 模拟传感器运行中`
        : state.online
        ? `${stageLabel} · ${state.ip} (${state.rssi} dBm)`
        : `无法连接 ${state.deviceUrl}`;

    // 报警条
    const banner = $("alarmBanner");
    if (state.alarm.active) {
      banner.classList.remove("hidden");
      $("alarmTitle").textContent = `环境异常：${state.alarm.reason}`;
      $("alarmDesc").textContent = state.alarm.silenced ? "蜂鸣器已静音，仍请尽快检查窖房" : "蜂鸣器报警中，点击右侧静音";
      $("silenceBtn").textContent = state.alarm.silenced ? "已静音" : "静音";
      $("silenceBtn").disabled = state.alarm.silenced;
    } else {
      banner.classList.add("hidden");
    }

    // 温湿度数值与状态徽章
    $("tempVal").textContent = state.temp.toFixed(1);
    $("humVal").textContent = state.hum.toFixed(1);
    $("tempRange").textContent = `安全区间 ${c.tempAlarmLow}°C ~ ${c.tempAlarmHigh}°C`;
    $("humRange").textContent = `控湿区间 ${c.humLowOn}% ~ ${c.humHighOn}%`;

    const tPct = Math.max(0, Math.min(100, ((state.temp - 0) / 30) * 100));
    const hPct = Math.max(0, Math.min(100, state.hum));
    $("tempBar").style.width = `${tPct}%`;
    $("humBar").style.width = `${hPct}%`;

    setBadge($("tempBadge"), state.temp, c.tempAlarmLow, c.tempAlarmHigh, "偏冷", "偏热");
    setBadge($("humBadge"), state.hum, c.humLowOn, c.humHighOn, "偏干", "偏湿", c.humAlarmLow, c.humAlarmHigh);

    // 开关与模式
    $("autoModeToggle").checked = !!c.autoMode;
    setRelayUI("btnDehum", "stateDehum", state.relays.dehum);
    setRelayUI("btnHum", "stateHum", state.relays.hum);
    setRelayUI("btnFan", "stateFan", state.relays.fan);
    $("controlHint").textContent = c.autoMode
      ? "自动托管开启中：系统按回差区间自动启停设备并保护压缩机。"
      : "手动控制中：点击任意设备卡片可立即开关。";

    // 阶段按钮高亮
    document.querySelectorAll(".stage-btn").forEach((btn) => {
      btn.classList.toggle("active", btn.dataset.stage === c.stage);
    });

    drawChart();
  }

  function setBadge(el, val, low, high, lowTxt, highTxt, hardLow, hardHigh) {
    el.className = "badge";
    if ((hardLow !== undefined && val < hardLow) || (hardHigh !== undefined && val > hardHigh)) {
      el.classList.add("bad");
      el.textContent = val < hardLow ? lowTxt : highTxt;
    } else if (val < low) {
      el.classList.add("warn");
      el.textContent = lowTxt;
    } else if (val > high) {
      el.classList.add("warn");
      el.textContent = highTxt;
    } else {
      el.textContent = "正常";
    }
  }

  function setRelayUI(btnId, stateId, on) {
    $(btnId).classList.toggle("on", !!on);
    $(stateId).textContent = on ? "运行中" : "已关闭";
  }

  function drawChart() {
    const canvas = $("trendChart");
    const dpr = window.devicePixelRatio || 1;
    const rect = canvas.getBoundingClientRect();
    canvas.width = Math.max(10, Math.floor(rect.width * dpr));
    canvas.height = Math.max(10, Math.floor(rect.height * dpr));
    const ctx = canvas.getContext("2d");
    ctx.scale(dpr, dpr);

    const w = rect.width;
    const h = rect.height;
    const pad = { l: 30, r: 10, t: 12, b: 18 };
    const pw = w - pad.l - pad.r;
    const ph = h - pad.t - pad.b;

    ctx.clearRect(0, 0, w, h);

    // 背景网格
    ctx.strokeStyle = "#eee7dd";
    ctx.lineWidth = 1;
    for (let i = 0; i <= 4; i++) {
      const y = pad.t + (ph / 4) * i;
      ctx.beginPath();
      ctx.moveTo(pad.l, y);
      ctx.lineTo(w - pad.r, y);
      ctx.stroke();
    }

    const pts = state.history;
    if (!pts.length) return;

    const showTemp = state.chartMode === "both" || state.chartMode === "temp";
    const showHum = state.chartMode === "both" || state.chartMode === "hum";

    const drawSeries = (key, minV, maxV, color, bandLow, bandHigh) => {
      if (bandLow !== undefined && state.chartMode !== "both") {
        const yTop = pad.t + ph * (1 - (bandHigh - minV) / (maxV - minV));
        const yBot = pad.t + ph * (1 - (bandLow - minV) / (maxV - minV));
        ctx.fillStyle = "rgba(38, 125, 87, 0.08)";
        ctx.fillRect(pad.l, yTop, pw, yBot - yTop);
      }

      ctx.strokeStyle = color;
      ctx.lineWidth = 2.2;
      ctx.lineJoin = "round";
      ctx.beginPath();
      pts.forEach((p, idx) => {
        const x = pad.l + (pts.length === 1 ? pw / 2 : (idx / (pts.length - 1)) * pw);
        const norm = Math.max(0, Math.min(1, (p[key] - minV) / (maxV - minV)));
        const y = pad.t + ph * (1 - norm);
        if (idx === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      });
      ctx.stroke();

      // 左侧刻度
      ctx.fillStyle = "#8a7e77";
      ctx.font = "10px -apple-system, sans-serif";
      ctx.textAlign = "right";
      ctx.textBaseline = "middle";
      if (state.chartMode !== "both" || key === "hum") {
        ctx.fillText(String(maxV), pad.l - 5, pad.t + 2);
        ctx.fillText(String(Math.round((minV + maxV) / 2)), pad.l - 5, pad.t + ph / 2);
        ctx.fillText(String(minV), pad.l - 5, pad.t + ph);
      }
    };

    if (showHum) drawSeries("hum", 40, 100, "#2f7ea1", state.config.humLowOn, state.config.humHighOn);
    if (showTemp) drawSeries("temp", 0, 30, "#c8553d", state.config.tempAlarmLow, state.config.tempAlarmHigh);
  }

  // 模拟模式推进
  function stepSim() {
    state.simTick++;
    const c = state.config;
    let dT = (Math.random() - 0.49) * 0.3;
    let dH = (Math.random() - 0.48) * 1.1;

    if (state.relays.dehum) dH -= 0.9;
    if (state.relays.hum) dH += 1.0;
    if (state.relays.fan) {
      dT -= 0.25;
      dH -= 0.3;
    }

    state.temp = round1(Math.max(0, Math.min(28, state.temp + dT)));
    state.hum = round1(Math.max(40, Math.min(96, state.hum + dH)));

    if (c.autoMode) {
      if (state.hum >= c.humHighOn) {
        state.relays.dehum = true;
        state.relays.hum = false;
      } else if (state.hum <= c.humHighOff) {
        state.relays.dehum = false;
      }
      if (state.hum <= c.humLowOn) {
        state.relays.hum = true;
        state.relays.dehum = false;
      } else if (state.hum >= c.humLowOff) {
        state.relays.hum = false;
      }
      if (state.temp >= c.tempAlarmHigh || state.hum >= c.humAlarmHigh) {
        state.relays.fan = true;
      } else if (state.temp <= c.tempAlarmHigh - 1.5 && state.hum <= c.humHighOff) {
        state.relays.fan = false;
      }
    }

    let reason = "";
    if (state.temp > c.tempAlarmHigh) reason = "温度过高";
    else if (state.temp < c.tempAlarmLow) reason = "温度过低";
    else if (state.hum > c.humAlarmHigh) reason = "湿度过高";
    else if (state.hum < c.humAlarmLow) reason = "湿度过低";

    if (reason) {
      state.alarm.active = true;
      state.alarm.reason = reason;
    } else {
      state.alarm.active = false;
      state.alarm.silenced = false;
      state.alarm.reason = "";
    }

    if (state.simTick % 2 === 0) {
      state.history.push({ ts: Date.now() / 1000, temp: state.temp, hum: state.hum });
      if (state.history.length > 60) state.history.shift();
    }
    state.online = true;
    render();
  }

  async function fetchRealStatus() {
    try {
      const res = await fetch(`${normalizeUrl(state.deviceUrl)}/api/status`, { cache: "no-store" });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const data = await res.json();
      state.online = true;
      state.temp = data.temp;
      state.hum = data.hum;
      state.ip = data.ip || state.deviceUrl;
      state.rssi = data.rssi ?? 0;
      state.relays = data.relays || state.relays;
      state.alarm = data.alarm || state.alarm;
      if (data.config) {
        state.config = { ...state.config, ...data.config };
        fillConfigForm();
      }
      render();
    } catch (e) {
      state.online = false;
      render();
    }
  }

  async function fetchRealHistory() {
    if (state.mode !== "real") return;
    try {
      const res = await fetch(`${normalizeUrl(state.deviceUrl)}/api/history`, { cache: "no-store" });
      if (!res.ok) return;
      const data = await res.json();
      if (Array.isArray(data.points)) {
        state.history = data.points;
        drawChart();
      }
    } catch (_) {}
  }

  async function sendControl(payload) {
    if (state.mode === "sim") {
      if (typeof payload.autoMode === "boolean") state.config.autoMode = payload.autoMode;
      if (typeof payload.dehum === "boolean") { state.config.autoMode = false; state.relays.dehum = payload.dehum; }
      if (typeof payload.hum === "boolean")   { state.config.autoMode = false; state.relays.hum = payload.hum; }
      if (typeof payload.fan === "boolean")   { state.config.autoMode = false; state.relays.fan = payload.fan; }
      render();
      return;
    }
    try {
      const res = await fetch(`${normalizeUrl(state.deviceUrl)}/api/control`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload),
      });
      if (!res.ok) throw new Error();
      await fetchRealStatus();
    } catch (_) {
      showToast("指令发送失败，请检查设备连接");
    }
  }

  async function sendConfig(patch, toastMsg) {
    state.config = { ...state.config, ...patch };
    fillConfigForm();
    if (state.mode === "sim") {
      render();
      showToast(toastMsg || "已在演示模式应用设置");
      return;
    }
    try {
      const res = await fetch(`${normalizeUrl(state.deviceUrl)}/api/config`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(state.config),
      });
      if (!res.ok) throw new Error();
      showToast(toastMsg || "已保存并下发到 ESP32");
      await fetchRealStatus();
    } catch (_) {
      showToast("下发失败，请确认 ESP32 在线");
    }
  }

  async function sendSilence() {
    if (state.mode === "sim") {
      state.alarm.silenced = true;
      render();
      showToast("已静音");
      return;
    }
    try {
      await fetch(`${normalizeUrl(state.deviceUrl)}/api/silence`, { method: "POST" });
      state.alarm.silenced = true;
      render();
      showToast("已静音蜂鸣器");
    } catch (_) {
      showToast("静音指令失败");
    }
  }

  // 事件绑定
  $("autoModeToggle").addEventListener("change", (e) => {
    sendControl({ autoMode: e.target.checked });
    showToast(e.target.checked ? "已开启自动托管" : "已切换为手动模式");
  });

  $("btnDehum").addEventListener("click", () => sendControl({ dehum: !state.relays.dehum }));
  $("btnHum").addEventListener("click", () => sendControl({ hum: !state.relays.hum }));
  $("btnFan").addEventListener("click", () => sendControl({ fan: !state.relays.fan }));
  $("silenceBtn").addEventListener("click", sendSilence);

  document.querySelectorAll(".seg").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll(".seg").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      state.chartMode = btn.dataset.chart;
      drawChart();
    });
  });

  document.querySelectorAll(".stage-btn").forEach((btn) => {
    btn.addEventListener("click", () => {
      const key = btn.dataset.stage;
      const preset = STAGES[key];
      if (!preset) return;
      const { label, ...vals } = preset;
      sendConfig({ stage: key, ...vals }, `已切换为「${label}」`);
    });
  });

  $("configForm").addEventListener("submit", (e) => {
    e.preventDefault();
    sendConfig({
      tempAlarmHigh: Number($("cfgTempHigh").value),
      tempAlarmLow: Number($("cfgTempLow").value),
      humHighOn: Number($("cfgHumHighOn").value),
      humHighOff: Number($("cfgHumHighOff").value),
      humLowOn: Number($("cfgHumLowOn").value),
      humLowOff: Number($("cfgHumLowOff").value),
      humAlarmHigh: Number($("cfgHumAlarmHigh").value),
      humAlarmLow: Number($("cfgHumAlarmLow").value),
      minSwitchSec: Number($("cfgMinSwitch").value),
      alarmDelaySec: Number($("cfgAlarmDelay").value),
    });
  });

  // 连接设置弹窗
  const dialog = $("connDialog");
  $("modeToggleBtn").addEventListener("click", () => {
    $("modeSelect").value = state.mode;
    $("deviceUrlInput").value = state.deviceUrl;
    $("urlField").classList.toggle("hidden", state.mode === "sim");
    dialog.showModal();
  });
  $("modeSelect").addEventListener("change", (e) => {
    $("urlField").classList.toggle("hidden", e.target.value === "sim");
  });
  $("cancelConnBtn").addEventListener("click", () => dialog.close());
  $("saveConnBtn").addEventListener("click", () => {
    state.mode = $("modeSelect").value;
    state.deviceUrl = normalizeUrl($("deviceUrlInput").value || "http://ham-monitor.local");
    localStorage.setItem("ham_mode", state.mode);
    localStorage.setItem("ham_url", state.deviceUrl);
    dialog.close();
    if (state.mode === "sim") {
      seedSimHistory();
      render();
      showToast("已切换到演示模式");
    } else {
      fetchRealStatus();
      fetchRealHistory();
      showToast("正在连接 ESP32...");
    }
  });

  window.addEventListener("resize", drawChart);

  // 启动
  seedSimHistory();
  fillConfigForm();
  render();

  if (state.mode === "real") {
    fetchRealStatus();
    fetchRealHistory();
  }

  setInterval(() => {
    if (state.mode === "sim") stepSim();
    else fetchRealStatus();
  }, 2500);

  setInterval(() => {
    if (state.mode === "real") fetchRealHistory();
  }, 60000);
})();
