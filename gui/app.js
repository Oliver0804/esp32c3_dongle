(() => {
  "use strict";

  const DEMO_CONN_ID = -1;

  // BLE SIG 標準 Service UUID（16-bit 轉大寫 0xXXXX 或標準 128-bit 大寫）
  const STD_SERVICES = {
    "0X1800": "Generic Access (一般存取)",
    "0X1801": "Generic Attribute (GATT 服務)",
    "0X1802": "Immediate Alert (即時警示)",
    "0X1803": "Link Loss (連線中斷警示)",
    "0X1804": "Tx Power (發射功率)",
    "0X180A": "Device Information (裝置資訊)",
    "0X180D": "Heart Rate (心率服務)",
    "0X180F": "Battery Service (電池電量)",
    "0X1810": "Blood Pressure (血壓)",
    "0X1812": "Human Interface Device (HID)",
    "0X1816": "Cycling Speed and Cadence",
    "0X181A": "Environmental Sensing (環境感測)",
    "0X181C": "User Data (使用者資料)",
    "0XFE95": "Xiaomi MiBeacon",
    "0XFEAA": "Google Eddystone",
    "0XFEF3": "Google Nearby",
    "6E400001-B5A3-F393-E0A9-E50E24DCCA9E": "Nordic UART Service (NUS)",
  };

  const STD_CHARS = {
    "0X2A00": "Device Name (裝置名稱)",
    "0X2A01": "Appearance (外觀類型)",
    "0X2A04": "Peripheral Preferred Conn Params",
    "0X2A05": "Service Changed",
    "0X2A19": "Battery Level (電量百分比)",
    "0X2A23": "System ID",
    "0X2A24": "Model Number (型號)",
    "0X2A25": "Serial Number (序號)",
    "0X2A26": "Firmware Revision (韌體版本)",
    "0X2A27": "Hardware Revision (硬體版本)",
    "0X2A28": "Software Revision (軟體版本)",
    "0X2A29": "Manufacturer Name (製造商)",
    "0X2A37": "Heart Rate Measurement",
    "0X2A38": "Body Sensor Location",
    "0X2A4D": "HID Report",
    "0X2A50": "PnP ID",
    "0X2A6E": "Temperature (溫度)",
    "0X2A6F": "Humidity (濕度)",
    "0X2AA6": "Central Address Resolution",
    "6E400002-B5A3-F393-E0A9-E50E24DCCA9E": "NUS RX (寫入至裝置)",
    "6E400003-B5A3-F393-E0A9-E50E24DCCA9E": "NUS TX (裝置通知輸出)",
  };

  const STD_DSCS = {
    "0X2900": "Characteristic Extended Properties",
    "0X2901": "Characteristic User Description",
    "0X2902": "Client Characteristic Configuration (CCCD)",
    "0X2903": "Server Characteristic Configuration",
    "0X2904": "Characteristic Presentation Format",
    "0X2905": "Characteristic Aggregate Format",
    "0X2908": "Report Reference",
  };

  const DEMO_DATA = {
    conn: {
      conn: DEMO_CONN_ID,
      addr: "D0:3F:27:AA:18:90",
      addr_type: "random",
      mtu: 247,
      encrypted: false,
      discovered: true,
      name: "ESP32-EnvSensor (範例)",
    },
    gatt: {
      svcs: [
        { uuid: "0x1800", start: "0x0001", end: "0x0007" },
        { uuid: "0x180a", start: "0x0008", end: "0x000f" },
        { uuid: "0x180f", start: "0x0010", end: "0x0014" },
        { uuid: "6e400001-b5a3-f393-e0a9-e50e24dcca9e", start: "0x0015", end: "0x001d" },
      ],
      chrs: [
        { handle: "0x0003", uuid: "0x2a00", props: "R", cccd: "0x0000" },
        { handle: "0x0005", uuid: "0x2a01", props: "R", cccd: "0x0000" },
        { handle: "0x000a", uuid: "0x2a29", props: "R", cccd: "0x0000" },
        { handle: "0x000c", uuid: "0x2a26", props: "R", cccd: "0x0000" },
        { handle: "0x0012", uuid: "0x2a19", props: "R|N", cccd: "0x0013" },
        { handle: "0x0017", uuid: "6e400002-b5a3-f393-e0a9-e50e24dcca9e", props: "W|WNR", cccd: "0x0000" },
        { handle: "0x001a", uuid: "6e400003-b5a3-f393-e0a9-e50e24dcca9e", props: "N", cccd: "0x001b" },
      ],
      dscs: [
        { handle: "0x0013", uuid: "0x2902", chr: "0x0012" },
        { handle: "0x001b", uuid: "0x2902", chr: "0x001a" },
        { handle: "0x001c", uuid: "0x2901", chr: "0x001a" },
      ],
    },
    initialValues: [
      { handle: "0x0003", hex: "45535033322d456e7653656e736f72", ascii: "ESP32-EnvSensor", len: 15, source: "READ" },
      { handle: "0x000a", hex: "457370726573736966", ascii: "Espressif", len: 9, source: "READ" },
      { handle: "0x0012", hex: "5c", ascii: "\\", len: 1, source: "NOTIFY" },
      { handle: "0x001a", hex: "543d32342e3843", ascii: "T=24.8C", len: 7, source: "NOTIFY" },
    ],
  };

  const state = {
    serialConnected: false,
    serialPort: null,
    dongleMac: "--:--:--:--:--:--",
    scanning: false,
    scanDevices: new Map(),
    listQuickFilter: "",
    connections: new Map(),
    activeConn: null,
    gattByConn: new Map(),
    subsByConn: new Map(),
    lastValues: new Map(), // `${conn}|${handle.toLowerCase()}` -> { hex, ascii, len, time, source }
    writeDrafts: new Map(), // `${conn}|${handle.toLowerCase()}` -> { mode, text }
    collapsedNodes: new Set(),
    selectedNode: null, // { conn, type: "device"|"svc"|"chr"|"dsc", key }
    gattViewMode: "tree", // "tree" | "diagram"
    gattSearch: "",
    logFilterOnlySelected: false,
    demoMode: false,
    dataLogs: [],
    txpwr: { default: null, adv: null, scan: null, init: null, conns: new Map() },
    dtmState: "idle",
    cmdHistory: [],
    historyIdx: -1,
    gattRenderTimer: null,
    toastTimer: null,
    resyncTimer: null,
    eventSource: null,
  };

  const el = (id) => document.getElementById(id);

  function nowStr() {
    return new Date().toTimeString().slice(0, 8);
  }

  function normalizeUuidKey(uuid) {
    const raw = String(uuid || "").trim().toUpperCase();
    if (/^[0-9A-F]{4}$/.test(raw)) return `0X${raw}`;
    if (/^0X[0-9A-F]{4}$/.test(raw)) return raw;
    const baseMatch = /^0000([0-9A-F]{4})-0000-1000-8000-00805F9B34FB$/.exec(raw);
    if (baseMatch) return `0X${baseMatch[1]}`;
    return raw;
  }

  function resolveUuidInfo(kind, uuid) {
    const key = normalizeUuidKey(uuid);
    const dict = kind === "svc" ? STD_SERVICES : kind === "chr" ? STD_CHARS : STD_DSCS;
    if (dict[key]) {
      return { name: dict[key], isStandard: true };
    }
    const fallback = kind === "svc" ? "自訂服務 (Custom Service)"
      : kind === "chr" ? "自訂特徵值 (Custom Characteristic)"
      : "描述符 (Descriptor)";
    return { name: fallback, isStandard: false };
  }

  function decodeHexPayload(hexStr) {
    const clean = String(hexStr || "").replace(/[^0-9a-fA-F]/g, "");
    const bytes = [];
    for (let i = 0; i + 1 < clean.length; i += 2) {
      bytes.push(parseInt(clean.slice(i, i + 2), 16));
    }
    const hexSpaced = bytes.map((b) => b.toString(16).padStart(2, "0").toUpperCase()).join(" ") || "(empty)";

    let utf8 = "";
    if (bytes.length > 0) {
      try {
        utf8 = new TextDecoder("utf-8", { fatal: false }).decode(new Uint8Array(bytes));
        utf8 = utf8.replace(/[\x00-\x08\x0B\x0C\x0E-\x1F\x7F]/g, ".");
      } catch {
        utf8 = bytes.map((b) => (b >= 32 && b < 127 ? String.fromCharCode(b) : ".")).join("");
      }
    }

    let numericHint = null;
    if (bytes.length === 1) {
      numericHint = `${bytes[0]} (uint8)`;
    } else if (bytes.length === 2) {
      const u16 = bytes[0] | (bytes[1] << 8);
      numericHint = `${u16} (uint16 LE)`;
    } else if (bytes.length === 4) {
      const u32 = (bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (bytes[3] << 24)) >>> 0;
      numericHint = `${u32} (uint32 LE)`;
    }

    return { bytes, hexSpaced, utf8, numericHint };
  }

  function showToast(msg, isError = false) {
    const banner = el("toastBanner");
    banner.textContent = msg;
    banner.classList.toggle("toast-error", isError);
    banner.classList.remove("hidden");
    clearTimeout(state.toastTimer);
    state.toastTimer = setTimeout(() => {
      banner.classList.add("hidden");
    }, isError ? 4800 : 2800);
  }

  function copyText(text, label = "內容") {
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(text).then(
        () => showToast(`已複製${label}：${text}`),
        () => showToast("複製失敗，請手動選取文字", true)
      );
    }
  }

  function appendConsole(text, kind = "rx") {
    const log = el("consoleLog");
    const row = document.createElement("div");
    row.className = "log-line" + (kind === "tx" ? " log-tx" : kind === "err" ? " log-err" : "");
    const lineText = `[${nowStr()}] ${text}`;
    row.textContent = lineText;
    log.appendChild(row);
    while (log.childElementCount > 400) {
      log.removeChild(log.firstChild);
    }
    log.scrollTop = log.scrollHeight;
    el("consolePreview").textContent = lineText;
  }

  async function apiGet(url) {
    const resp = await fetch(url, { cache: "no-store" });
    return resp.json();
  }

  async function apiPost(url, body) {
    const resp = await fetch(url, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(body),
    });
    const data = await resp.json();
    if (!resp.ok || data.ok === false) {
      throw new Error(data.error || `HTTP ${resp.status}`);
    }
    return data;
  }

  async function sendCmd(cmd) {
    if (!state.serialConnected) {
      showToast("請先連線 ESP32-C3 Dongle 序列埠", true);
      return false;
    }
    try {
      await apiPost("/api/cmd", { cmd });
      return true;
    } catch (err) {
      showToast(`指令傳送失敗：${err.message}`, true);
      return false;
    }
  }

  function rssiToBars(rssi) {
    if (rssi >= -55) return 5;
    if (rssi >= -65) return 4;
    if (rssi >= -75) return 3;
    if (rssi >= -85) return 2;
    return 1;
  }

  function findDeviceNameByAddr(addr) {
    for (const dev of state.scanDevices.values()) {
      if (dev.addr && dev.addr.toUpperCase() === String(addr || "").toUpperCase()) {
        if (dev.name && dev.name !== "(unknown)") return dev.name;
      }
    }
    return null;
  }

  function updateStepper() {
    const s1 = el("step1");
    const s2 = el("step2");
    const s3 = el("step3");

    const usbReady = state.serialConnected;
    const bleReady = state.connections.size > 0;
    const gattReady = bleReady && state.activeConn !== null && (state.gattByConn.get(state.activeConn)?.svcs?.length || 0) > 0;

    s1.className = "step-item " + (usbReady ? "done" : "active");
    s2.className = "step-item " + (bleReady ? "done" : usbReady ? "active" : "idle");
    s3.className = "step-item " + (gattReady ? "done" : bleReady || state.demoMode ? "active" : "idle");
  }

  function updateControlsEnabled() {
    const online = state.serialConnected;
    const hasRealConn = state.activeConn !== null && state.connections.has(state.activeConn);
    const anyRealConn = state.connections.size > 0;

    el("serialToggleBtn").textContent = online ? "中斷 Dongle" : "連線 Dongle";
    el("serialToggleBtn").className = online ? "btn btn-danger" : "btn btn-primary";
    el("portSelect").disabled = online;
    el("refreshPortsBtn").disabled = online;

    const pill = el("connPill");
    pill.className = "status-pill " + (online ? "status-online" : "status-offline");
    el("connPillText").textContent = online ? `已連線 (${state.serialPort})` : "未連線";
    el("dongleMacText").textContent = `MAC ${state.dongleMac}`;

    el("scanStartBtn").disabled = !online || state.scanning;
    el("scanStopBtn").disabled = !online || !state.scanning;
    el("manualConnectBtn").disabled = !online;
    el("disconnectAllBtn").disabled = !online || !anyRealConn;

    el("discoverBtn").disabled = !online || !hasRealConn;
    el("mtuBtn").disabled = !online || !hasRealConn;
    el("rssiBtn").disabled = !online || !hasRealConn;
    el("pairBtn").disabled = !online || !hasRealConn;
    el("disconnectOneBtn").disabled = !online || !hasRealConn;

    el("txpwrRefreshBtn").disabled = !online;
    el("txpwrApplyBtn").disabled = !online;
    el("phyDefaultBtn").disabled = !online;
    el("phyGetBtn").disabled = !online || !hasRealConn;
    el("phySetBtn").disabled = !online || !hasRealConn;

    el("dtmTxBtn").disabled = !online || anyRealConn;
    el("dtmRxBtn").disabled = !online || anyRealConn;
    el("dtmStopBtn").disabled = !online;

    el("consoleInput").disabled = !online;
    el("consoleSendBtn").disabled = !online;

    const scanBadge = el("scanBadge");
    if (state.scanning) {
      scanBadge.textContent = "掃描中";
      scanBadge.className = "badge badge-emerald";
    } else {
      scanBadge.textContent = "待機";
      scanBadge.className = "badge badge-neutral";
    }

    const dtmBadge = el("dtmBadge");
    if (state.dtmState === "tx") {
      dtmBadge.textContent = "DTM TX 運作中";
      dtmBadge.className = "badge badge-amber";
    } else if (state.dtmState === "rx") {
      dtmBadge.textContent = "DTM RX 運作中";
      dtmBadge.className = "badge badge-blue";
    } else {
      dtmBadge.textContent = "待機";
      dtmBadge.className = "badge badge-neutral";
    }

    el("demoBanner").classList.toggle("hidden", !state.demoMode);
    updateStepper();
  }

  async function refreshPorts() {
    const sel = el("portSelect");
    const prev = sel.value;
    try {
      const data = await apiGet("/api/ports");
      const ports = data.ports || [];
      sel.innerHTML = "";
      if (ports.length === 0) {
        const opt = document.createElement("option");
        opt.value = "";
        opt.textContent = "找不到可用 USB 序列埠";
        sel.appendChild(opt);
        return;
      }
      ports.forEach((p) => {
        const opt = document.createElement("option");
        opt.value = p.device;
        const tag = p.recommended ? "★ 推薦 ESP32-C3" : p.description || "Serial";
        opt.textContent = `${p.device} (${tag})`;
        sel.appendChild(opt);
      });
      if (prev && ports.some((p) => p.device === prev)) {
        sel.value = prev;
      }
    } catch (err) {
      showToast(`讀取序列埠失敗：${err.message}`, true);
    }
  }

  function renderScanList() {
    const list = el("scanList");
    const q = state.listQuickFilter.trim().toLowerCase();
    const allItems = Array.from(state.scanDevices.values());
    const items = q
      ? allItems.filter((dev) => {
          const name = (dev.name || "").toLowerCase();
          const addr = (dev.addr || "").toLowerCase();
          const uuids = (dev.uuids || "").toLowerCase();
          return name.includes(q) || addr.includes(q) || uuids.includes(q);
        })
      : allItems;

    items.sort((a, b) => (b.rssi ?? -127) - (a.rssi ?? -127));
    el("scanCount").textContent = q ? `${items.length}/${allItems.length}` : String(allItems.length);

    if (items.length === 0) {
      list.innerHTML = "";
      const empty = document.createElement("div");
      empty.className = "empty-state";
      if (allItems.length > 0 && q) {
        empty.textContent = `沒有符合「${state.listQuickFilter}」的掃描裝置。`;
      } else {
        empty.textContent = state.serialConnected
          ? "尚無掃描結果，點擊上方「開始掃描」探索附近 BLE 裝置。"
          : "請先於上方選擇 USB 序列埠並點擊「連線 Dongle」，接著點擊「開始掃描」。";
      }
      list.appendChild(empty);
      return;
    }

    const frag = document.createDocumentFragment();
    items.forEach((dev) => {
      const card = document.createElement("div");
      card.className = "device-card";

      const top = document.createElement("div");
      top.className = "device-top";

      const nameEl = document.createElement("span");
      const hasName = dev.name && dev.name !== "(unknown)";
      nameEl.className = "device-name" + (hasName ? "" : " unknown");
      nameEl.textContent = hasName ? dev.name : "(未命名裝置)";

      const rssiWrap = document.createElement("span");
      rssiWrap.className = "rssi-meter";
      const bars = document.createElement("span");
      bars.className = "rssi-bars";
      const lit = rssiToBars(dev.rssi);
      for (let i = 1; i <= 5; i++) {
        const bar = document.createElement("i");
        if (i <= lit) bar.className = "on";
        bars.appendChild(bar);
      }
      const rssiTxt = document.createElement("span");
      rssiTxt.textContent = `${dev.rssi} dBm`;
      rssiWrap.append(bars, rssiTxt);
      top.append(nameEl, rssiWrap);

      const sub = document.createElement("div");
      sub.className = "device-sub";

      const meta = document.createElement("div");
      meta.className = "device-meta";

      const macSpan = document.createElement("span");
      macSpan.className = "mono";
      macSpan.textContent = dev.addr;

      const typeBadge = document.createElement("span");
      typeBadge.className = "badge " + (dev.addr_type === "public" ? "badge-blue" : "badge-neutral");
      typeBadge.textContent = dev.addr_type;

      meta.append(macSpan, typeBadge);

      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "btn btn-sm " + (dev.connectable ? "btn-primary" : "btn-secondary");
      btn.textContent = dev.connectable ? "連線" : "嘗試連線";
      btn.disabled = !state.serialConnected;
      btn.addEventListener("click", () => {
        const typeArg = dev.addr_type === "random" ? "random" : "public";
        sendCmd(`connect ${dev.addr} ${typeArg}`);
      });

      sub.append(meta, btn);
      card.append(top, sub);

      if (dev.uuids) {
        const uLine = document.createElement("div");
        uLine.className = "uuid-line mono";
        uLine.textContent = `UUID: ${dev.uuids}`;
        card.appendChild(uLine);
      }

      frag.appendChild(card);
    });

    list.innerHTML = "";
    list.appendChild(frag);
  }

  function getActiveConnContext() {
    if (state.demoMode) {
      return {
        connId: DEMO_CONN_ID,
        connObj: DEMO_DATA.conn,
        gatt: state.gattByConn.get(DEMO_CONN_ID) || DEMO_DATA.gatt,
        isDemo: true,
      };
    }
    if (state.activeConn !== null && state.connections.has(state.activeConn)) {
      return {
        connId: state.activeConn,
        connObj: state.connections.get(state.activeConn),
        gatt: state.gattByConn.get(state.activeConn) || null,
        isDemo: false,
      };
    }
    return null;
  }

  function renderConnections() {
    const list = el("activeConnList");
    const conns = Array.from(state.connections.values());
    el("connCount").textContent = String(conns.length);

    if (conns.length === 0) {
      if (!state.demoMode) {
        state.activeConn = null;
        el("activeConnLabel").textContent = "尚未選擇連線";
      } else {
        el("activeConnLabel").textContent = `${DEMO_DATA.conn.name} · ${DEMO_DATA.conn.addr} · MTU ${DEMO_DATA.conn.mtu}`;
      }
      list.innerHTML = '<div class="empty-state empty-compact">尚未連線任何 BLE 裝置。</div>';
      renderGattTree();
      renderNodeInspector();
      updateControlsEnabled();
      return;
    }

    if (state.activeConn === null || !state.connections.has(state.activeConn)) {
      state.activeConn = conns[0].conn;
    }

    const activeObj = state.connections.get(state.activeConn);
    const activeName = activeObj.name || findDeviceNameByAddr(activeObj.addr);
    const namePrefix = activeName ? `${activeName} · ` : "";
    el("activeConnLabel").textContent = `${namePrefix}conn=${activeObj.conn} · ${activeObj.addr} · MTU ${activeObj.mtu || 23}`;

    const frag = document.createDocumentFragment();
    conns.forEach((c) => {
      const cName = c.name || findDeviceNameByAddr(c.addr);
      const row = document.createElement("div");
      row.className = "conn-item" + (c.conn === state.activeConn && !state.demoMode ? " active" : "");
      row.addEventListener("click", () => {
        state.demoMode = false;
        state.activeConn = c.conn;
        state.selectedNode = { conn: c.conn, type: "device", key: `dev:${c.conn}` };
        renderConnections();
        renderGattTree();
        renderNodeInspector();
        updateControlsEnabled();
      });

      const info = document.createElement("div");
      info.className = "conn-item-info";
      const t = document.createElement("div");
      t.className = "conn-item-title";
      t.textContent = cName ? `${cName} (conn=${c.conn})` : `conn=${c.conn} · ${c.addr}`;
      const s = document.createElement("div");
      s.className = "conn-item-sub mono";
      s.textContent = `${c.addr} · MTU ${c.mtu || 23} · ${c.encrypted ? "已加密" : "未加密"}`;
      info.append(t, s);

      const discBtn = document.createElement("button");
      discBtn.type = "button";
      discBtn.className = "btn btn-danger btn-xs";
      discBtn.textContent = "斷線";
      discBtn.addEventListener("click", (ev) => {
        ev.stopPropagation();
        sendCmd(`disconnect ${c.conn}`);
      });

      row.append(info, discBtn);
      frag.appendChild(row);
    });

    list.innerHTML = "";
    list.appendChild(frag);
    updateControlsEnabled();
  }

  function scheduleGattRender() {
    clearTimeout(state.gattRenderTimer);
    state.gattRenderTimer = setTimeout(() => {
      renderGattTree();
      renderNodeInspector();
      updateControlsEnabled();
    }, 60);
  }

  function buildGattHierarchy(connId, gatt) {
    const parseH = (h) => parseInt(String(h || "0"), 16) || 0;
    const svcs = [...(gatt.svcs || [])].sort((a, b) => parseH(a.start) - parseH(b.start));
    const chrs = [...(gatt.chrs || [])].sort((a, b) => parseH(a.handle) - parseH(b.handle));
    const dscs = [...(gatt.dscs || [])].sort((a, b) => parseH(a.handle) - parseH(b.handle));

    const assignedChrHandles = new Set();

    const svcNodes = svcs.map((svc) => {
      const startNum = parseH(svc.start);
      const endNum = parseH(svc.end);
      const svcChrs = chrs
        .filter((c) => {
          const h = parseH(c.handle);
          const inRange = h >= startNum && h <= endNum;
          if (inRange) assignedChrHandles.add(c.handle);
          return inRange;
        })
        .map((chr) => {
          const chrDscs = dscs.filter((d) => String(d.chr).toLowerCase() === String(chr.handle).toLowerCase());
          return {
            key: `chr:${connId}:${chr.handle}`,
            chr,
            info: resolveUuidInfo("chr", chr.uuid),
            dscs: chrDscs.map((d) => ({
              key: `dsc:${connId}:${d.handle}`,
              dsc: d,
              chr,
              info: resolveUuidInfo("dsc", d.uuid),
            })),
          };
        });

      return {
        key: `svc:${connId}:${svc.start}`,
        svc,
        info: resolveUuidInfo("svc", svc.uuid),
        chrs: svcChrs,
      };
    });

    const orphanChrs = chrs.filter((c) => !assignedChrHandles.has(c.handle));
    if (orphanChrs.length > 0) {
      svcNodes.push({
        key: `svc:${connId}:orphan`,
        svc: { uuid: "unknown", start: orphanChrs[0].handle, end: orphanChrs[orphanChrs.length - 1].handle },
        info: { name: "其他特徵值 (未歸屬服務)", isStandard: false },
        chrs: orphanChrs.map((chr) => ({
          key: `chr:${connId}:${chr.handle}`,
          chr,
          info: resolveUuidInfo("chr", chr.uuid),
          dscs: dscs
            .filter((d) => String(d.chr).toLowerCase() === String(chr.handle).toLowerCase())
            .map((d) => ({
              key: `dsc:${connId}:${d.handle}`,
              dsc: d,
              chr,
              info: resolveUuidInfo("dsc", d.uuid),
            })),
        })),
      });
    }

    return svcNodes;
  }

  function filterHierarchy(svcNodes, query) {
    const q = String(query || "").trim().toLowerCase();
    if (!q) return { svcNodes, forceExpand: false };

    const matchText = (...parts) => parts.some((p) => String(p || "").toLowerCase().includes(q));
    const filtered = [];

    svcNodes.forEach((sNode) => {
      const svcMatched = matchText(sNode.info.name, sNode.svc.uuid, sNode.svc.start, sNode.svc.end);
      if (svcMatched) {
        filtered.push(sNode);
        return;
      }

      const matchedChrs = [];
      sNode.chrs.forEach((cNode) => {
        const chrMatched = matchText(cNode.info.name, cNode.chr.uuid, cNode.chr.handle, cNode.chr.props);
        if (chrMatched) {
          matchedChrs.push(cNode);
          return;
        }
        const matchedDscs = cNode.dscs.filter((dNode) =>
          matchText(dNode.info.name, dNode.dsc.uuid, dNode.dsc.handle)
        );
        if (matchedDscs.length > 0) {
          matchedChrs.push({ ...cNode, dscs: matchedDscs });
        }
      });

      if (matchedChrs.length > 0) {
        filtered.push({ ...sNode, chrs: matchedChrs });
      }
    });

    return { svcNodes: filtered, forceExpand: true };
  }

  function createPropPills(propsStr) {
    const wrap = document.createElement("span");
    wrap.className = "prop-pills";
    const props = String(propsStr || "").split("|").filter(Boolean);
    props.forEach((p) => {
      const pill = document.createElement("span");
      pill.className = "prop-pill " + (
        p === "R" ? "prop-r"
          : (p === "W" || p === "WNR") ? "prop-w"
          : (p === "N" || p === "I") ? "prop-n"
          : "prop-other"
      );
      pill.textContent = p;
      wrap.appendChild(pill);
    });
    return wrap;
  }

  function isSelected(connId, key) {
    return state.selectedNode && state.selectedNode.conn === connId && state.selectedNode.key === key;
  }

  function selectNode(connId, type, key) {
    state.selectedNode = { conn: connId, type, key };
    renderGattTree();
    renderNodeInspector();
    if (state.logFilterOnlySelected) {
      renderDataLogs();
    }
  }

  function toggleCollapse(key) {
    if (state.collapsedNodes.has(key)) {
      state.collapsedNodes.delete(key);
    } else {
      state.collapsedNodes.add(key);
    }
    renderGattTree();
  }

  function getLastValueChipText(connId, handle) {
    const val = state.lastValues.get(`${connId}|${String(handle || "").toLowerCase()}`);
    if (!val) return null;
    const dec = decodeHexPayload(val.hex);
    if (dec.numericHint && val.bytesLen === 1 && !/^[A-Za-z0-9]/.test(dec.utf8)) {
      return dec.numericHint.split(" ")[0];
    }
    if (dec.utf8 && /^[ -~]+$/.test(dec.utf8) && dec.utf8.length <= 16) {
      return `"${dec.utf8}"`;
    }
    return `0x${val.hex.slice(0, 12)}${val.hex.length > 12 ? "…" : ""}`;
  }

  function triggerQuickRead(ctx, chr) {
    if (ctx.isDemo) {
      const existing = state.lastValues.get(`${ctx.connId}|${chr.handle.toLowerCase()}`);
      const mockHex = existing ? existing.hex : "4F4B";
      const dec = decodeHexPayload(mockHex);
      state.lastValues.set(`${ctx.connId}|${chr.handle.toLowerCase()}`, {
        hex: mockHex,
        ascii: dec.utf8,
        bytesLen: dec.bytes.length,
        time: nowStr(),
        source: "DEMO READ",
      });
      pushDataLog({
        time: nowStr(),
        label: "DEMO READ",
        badgeClass: "badge-blue",
        conn: ctx.connId,
        handle: chr.handle,
        len: dec.bytes.length,
        hex: mockHex,
        ascii: dec.utf8,
      });
      renderGattTree();
      renderNodeInspector();
      return;
    }
    sendCmd(`read h:${chr.handle} ${ctx.connId}`);
  }

  function triggerQuickSub(ctx, chr, canNotify) {
    const subKey = `${ctx.connId}|${chr.cccd}`;
    if (ctx.isDemo) {
      if (state.subsByConn.has(subKey)) {
        state.subsByConn.delete(subKey);
      } else {
        state.subsByConn.set(subKey, canNotify ? "notify" : "indicate");
      }
      renderGattTree();
      renderNodeInspector();
      return;
    }
    if (state.subsByConn.has(subKey)) {
      sendCmd(`unsub h:${chr.handle} ${ctx.connId}`);
    } else {
      sendCmd(`sub h:${chr.handle} ${canNotify ? "notify" : "indicate"} ${ctx.connId}`);
    }
  }

  function renderHierarchicalTree(tree, ctx, svcNodes, forceExpand) {
    const root = document.createElement("div");
    root.className = "tree-root";

    const devKey = `dev:${ctx.connId}`;
    const devItem = document.createElement("div");
    devItem.className = "tree-item";

    const devRow = document.createElement("div");
    devRow.className = "tree-row kind-dev" + (isSelected(ctx.connId, devKey) ? " selected" : "");
    devRow.addEventListener("click", () => selectNode(ctx.connId, "device", devKey));

    const devMain = document.createElement("div");
    devMain.className = "tree-row-main";
    const devBadge = document.createElement("span");
    devBadge.className = "node-kind-badge kind-badge-dev";
    devBadge.textContent = "DEV";
    const devTitles = document.createElement("div");
    devTitles.className = "tree-titles";
    const devP = document.createElement("div");
    devP.className = "tree-primary";
    const devName = ctx.connObj.name || findDeviceNameByAddr(ctx.connObj.addr) || ctx.connObj.addr;
    devP.textContent = devName;
    const devS = document.createElement("div");
    devS.className = "tree-secondary mono";
    devS.textContent = `${ctx.connObj.addr} (${ctx.connObj.addr_type}) · MTU ${ctx.connObj.mtu || 23}`;
    devTitles.append(devP, devS);
    devMain.append(devBadge, devTitles);

    const devRight = document.createElement("div");
    devRight.className = "tree-row-right";
    const svcCountBadge = document.createElement("span");
    svcCountBadge.className = "badge badge-neutral";
    svcCountBadge.textContent = `${svcNodes.length} Services`;
    devRight.appendChild(svcCountBadge);
    devRow.append(devMain, devRight);
    devItem.appendChild(devRow);

    const svcChildren = document.createElement("div");
    svcChildren.className = "tree-children";

    svcNodes.forEach((sNode) => {
      const sCollapsed = !forceExpand && state.collapsedNodes.has(sNode.key);
      const sItem = document.createElement("div");
      sItem.className = "tree-item" + (sCollapsed ? " is-collapsed" : "");

      const sRow = document.createElement("div");
      sRow.className = "tree-row kind-svc" + (isSelected(ctx.connId, sNode.key) ? " selected" : "");
      sRow.addEventListener("click", () => selectNode(ctx.connId, "svc", sNode.key));

      const sMain = document.createElement("div");
      sMain.className = "tree-row-main";

      const chev = document.createElement("button");
      chev.type = "button";
      chev.className = "tree-chevron";
      chev.textContent = "▼";
      chev.title = "展開或收合此服務";
      chev.addEventListener("click", (ev) => {
        ev.stopPropagation();
        toggleCollapse(sNode.key);
      });

      const sBadge = document.createElement("span");
      sBadge.className = "node-kind-badge kind-badge-svc";
      sBadge.textContent = "SVC";

      const sTitles = document.createElement("div");
      sTitles.className = "tree-titles";
      const sP = document.createElement("div");
      sP.className = "tree-primary";
      sP.textContent = sNode.info.name;
      const sS = document.createElement("div");
      sS.className = "tree-secondary mono";
      sS.textContent = `${sNode.svc.uuid} · handles ${sNode.svc.start}..${sNode.svc.end}`;
      sTitles.append(sP, sS);
      sMain.append(chev, sBadge, sTitles);

      const sRight = document.createElement("div");
      sRight.className = "tree-row-right";
      const cBadge = document.createElement("span");
      cBadge.className = "badge badge-neutral";
      cBadge.textContent = `${sNode.chrs.length} CHR`;
      sRight.appendChild(cBadge);

      sRow.append(sMain, sRight);
      sItem.appendChild(sRow);

      if (sNode.chrs.length > 0) {
        const chrChildren = document.createElement("div");
        chrChildren.className = "tree-children";

        sNode.chrs.forEach((cNode) => {
          const chr = cNode.chr;
          const hasDsc = cNode.dscs.length > 0;
          const cCollapsed = !forceExpand && hasDsc && state.collapsedNodes.has(cNode.key);
          const props = String(chr.props || "").split("|").filter(Boolean);
          const canRead = props.includes("R");
          const canNotify = props.includes("N");
          const canIndicate = props.includes("I");
          const hasCccd = (canNotify || canIndicate) && chr.cccd && chr.cccd !== "0x0000";
          const isSubbed = hasCccd && state.subsByConn.has(`${ctx.connId}|${chr.cccd}`);

          const cItem = document.createElement("div");
          cItem.className = "tree-item" + (cCollapsed ? " is-collapsed" : "");

          const cRow = document.createElement("div");
          cRow.className = "tree-row kind-chr" + (isSelected(ctx.connId, cNode.key) ? " selected" : "");
          cRow.addEventListener("click", () => selectNode(ctx.connId, "chr", cNode.key));

          const cMain = document.createElement("div");
          cMain.className = "tree-row-main";

          if (hasDsc) {
            const cChev = document.createElement("button");
            cChev.type = "button";
            cChev.className = "tree-chevron";
            cChev.textContent = "▼";
            cChev.title = "展開或收合描述符";
            cChev.addEventListener("click", (ev) => {
              ev.stopPropagation();
              toggleCollapse(cNode.key);
            });
            cMain.appendChild(cChev);
          } else {
            const spacer = document.createElement("span");
            spacer.className = "tree-spacer";
            cMain.appendChild(spacer);
          }

          const cBadge = document.createElement("span");
          cBadge.className = "node-kind-badge kind-badge-chr";
          cBadge.textContent = "CHR";

          const cTitles = document.createElement("div");
          cTitles.className = "tree-titles";
          const cP = document.createElement("div");
          cP.className = "tree-primary";
          cP.textContent = cNode.info.name;
          const cS = document.createElement("div");
          cS.className = "tree-secondary mono";
          cS.textContent = `${chr.handle} · ${chr.uuid}`;
          cTitles.append(cP, cS);
          cMain.append(cBadge, cTitles);

          const cRight = document.createElement("div");
          cRight.className = "tree-row-right";

          if (isSubbed) {
            const dot = document.createElement("span");
            dot.className = "sub-active-dot";
            dot.title = "正在接收 Notify/Indicate";
            cRight.appendChild(dot);
          }

          const valPreview = getLastValueChipText(ctx.connId, chr.handle);
          if (valPreview !== null) {
            const valChip = document.createElement("span");
            valChip.className = "inline-value-chip";
            valChip.textContent = valPreview;
            valChip.title = "最新讀取或通知數值";
            cRight.appendChild(valChip);
          }

          cRight.appendChild(createPropPills(chr.props));

          if (canRead) {
            const rBtn = document.createElement("button");
            rBtn.type = "button";
            rBtn.className = "btn btn-secondary btn-xs";
            rBtn.textContent = "讀";
            rBtn.title = "讀取此特徵值";
            rBtn.addEventListener("click", (ev) => {
              ev.stopPropagation();
              selectNode(ctx.connId, "chr", cNode.key);
              triggerQuickRead(ctx, chr);
            });
            cRight.appendChild(rBtn);
          }

          if (hasCccd) {
            const sBtn = document.createElement("button");
            sBtn.type = "button";
            sBtn.className = "btn btn-xs " + (isSubbed ? "btn-emerald" : "btn-secondary");
            sBtn.textContent = isSubbed ? "訂閱中" : "訂";
            sBtn.title = isSubbed ? "點擊取消訂閱" : "點擊訂閱 Notify / Indicate";
            sBtn.addEventListener("click", (ev) => {
              ev.stopPropagation();
              selectNode(ctx.connId, "chr", cNode.key);
              triggerQuickSub(ctx, chr, canNotify);
            });
            cRight.appendChild(sBtn);
          }

          cRow.append(cMain, cRight);
          cItem.appendChild(cRow);

          if (hasDsc) {
            const dChildren = document.createElement("div");
            dChildren.className = "tree-children";
            cNode.dscs.forEach((dNode) => {
              const dItem = document.createElement("div");
              dItem.className = "tree-item";

              const dRow = document.createElement("div");
              dRow.className = "tree-row kind-dsc" + (isSelected(ctx.connId, dNode.key) ? " selected" : "");
              dRow.addEventListener("click", () => selectNode(ctx.connId, "dsc", dNode.key));

              const dMain = document.createElement("div");
              dMain.className = "tree-row-main";
              const dBadge = document.createElement("span");
              dBadge.className = "node-kind-badge kind-badge-dsc";
              dBadge.textContent = "DSC";
              const dTitles = document.createElement("div");
              dTitles.className = "tree-titles";
              const dP = document.createElement("div");
              dP.className = "tree-primary";
              dP.textContent = dNode.info.name;
              const dS = document.createElement("div");
              dS.className = "tree-secondary mono";
              dS.textContent = `${dNode.dsc.handle} · ${dNode.dsc.uuid}`;
              dTitles.append(dP, dS);
              dMain.append(dBadge, dTitles);

              dRow.appendChild(dMain);
              dItem.appendChild(dRow);
              dChildren.appendChild(dItem);
            });
            cItem.appendChild(dChildren);
          }

          chrChildren.appendChild(cItem);
        });

        sItem.appendChild(chrChildren);
      }

      svcChildren.appendChild(sItem);
    });

    devItem.appendChild(svcChildren);
    root.appendChild(devItem);
    tree.innerHTML = "";
    tree.appendChild(root);
  }

  function renderDiagramView(tree, ctx, svcNodes) {
    const canvas = document.createElement("div");
    canvas.className = "diagram-canvas";

    // 左側 Root 裝置節點
    const rootCol = document.createElement("div");
    rootCol.className = "diag-root-col";
    const devKey = `dev:${ctx.connId}`;
    const devCard = document.createElement("div");
    devCard.className = "diag-card diag-card-dev" + (isSelected(ctx.connId, devKey) ? " selected" : "");
    devCard.addEventListener("click", () => selectNode(ctx.connId, "device", devKey));
    const devBadge = document.createElement("span");
    devBadge.className = "node-kind-badge kind-badge-dev";
    devBadge.textContent = "DEVICE";
    const devName = document.createElement("div");
    devName.className = "tree-primary";
    devName.textContent = ctx.connObj.name || findDeviceNameByAddr(ctx.connObj.addr) || ctx.connObj.addr;
    const devSub = document.createElement("div");
    devSub.className = "tree-secondary mono";
    devSub.textContent = `${ctx.connObj.addr} · MTU ${ctx.connObj.mtu || 23}`;
    devCard.append(devBadge, devName, devSub);
    rootCol.appendChild(devCard);
    canvas.appendChild(rootCol);

    // Service -> Char -> Desc 拓樸枝
    const svcsCol = document.createElement("div");
    svcsCol.className = "diag-services-col";

    svcNodes.forEach((sNode) => {
      const sGroup = document.createElement("div");
      sGroup.className = "diag-svc-group";

      const sCard = document.createElement("div");
      sCard.className = "diag-card diag-card-svc" + (isSelected(ctx.connId, sNode.key) ? " selected" : "");
      sCard.addEventListener("click", () => selectNode(ctx.connId, "svc", sNode.key));
      const sb = document.createElement("span");
      sb.className = "node-kind-badge kind-badge-svc";
      sb.textContent = "SERVICE";
      const sn = document.createElement("div");
      sn.className = "tree-primary";
      sn.textContent = sNode.info.name;
      const ss = document.createElement("div");
      ss.className = "tree-secondary mono";
      ss.textContent = `${sNode.svc.uuid} (${sNode.svc.start}..${sNode.svc.end})`;
      sCard.append(sb, sn, ss);
      sGroup.appendChild(sCard);

      if (sNode.chrs.length > 0) {
        const chrsCol = document.createElement("div");
        chrsCol.className = "diag-chrs-col";

        sNode.chrs.forEach((cNode) => {
          const chr = cNode.chr;
          const cRow = document.createElement("div");
          cRow.className = "diag-chr-row";

          const cCard = document.createElement("div");
          cCard.className = "diag-card diag-card-chr" + (isSelected(ctx.connId, cNode.key) ? " selected" : "");
          cCard.addEventListener("click", () => selectNode(ctx.connId, "chr", cNode.key));

          const topLine = document.createElement("div");
          topLine.className = "device-top";
          const cb = document.createElement("span");
          cb.className = "node-kind-badge kind-badge-chr";
          cb.textContent = `CHR ${chr.handle}`;
          topLine.append(cb, createPropPills(chr.props));

          const cn = document.createElement("div");
          cn.className = "tree-primary";
          cn.textContent = cNode.info.name;
          const cs = document.createElement("div");
          cs.className = "tree-secondary mono";
          cs.textContent = chr.uuid;
          cCard.append(topLine, cn, cs);

          const valPreview = getLastValueChipText(ctx.connId, chr.handle);
          if (valPreview !== null) {
            const valChip = document.createElement("span");
            valChip.className = "inline-value-chip";
            valChip.textContent = `值: ${valPreview}`;
            cCard.appendChild(valChip);
          }

          cRow.appendChild(cCard);

          if (cNode.dscs.length > 0) {
            const dCol = document.createElement("div");
            dCol.className = "diag-dscs-col";
            cNode.dscs.forEach((dNode) => {
              const dCard = document.createElement("div");
              dCard.className = "diag-card diag-card-dsc" + (isSelected(ctx.connId, dNode.key) ? " selected" : "");
              dCard.addEventListener("click", () => selectNode(ctx.connId, "dsc", dNode.key));
              const db = document.createElement("span");
              db.className = "node-kind-badge kind-badge-dsc";
              db.textContent = `DSC ${dNode.dsc.handle}`;
              const dn = document.createElement("div");
              dn.className = "tree-secondary";
              dn.textContent = dNode.info.name;
              dCard.append(db, dn);
              dCol.appendChild(dCard);
            });
            cRow.appendChild(dCol);
          }

          chrsCol.appendChild(cRow);
        });

        sGroup.appendChild(chrsCol);
      }

      svcsCol.appendChild(sGroup);
    });

    canvas.appendChild(svcsCol);
    tree.innerHTML = "";
    tree.appendChild(canvas);
  }

  function renderGattTree() {
    const tree = el("gattTree");
    const stats = el("gattStats");
    const ctx = getActiveConnContext();

    if (!ctx) {
      stats.textContent = "—";
      tree.innerHTML = "";
      const hero = document.createElement("div");
      hero.className = "empty-hero";
      hero.innerHTML = `
        <div class="empty-hero-title">尚未選擇已連線的 BLE 裝置</div>
        <p class="empty-hero-desc">請先從左側掃描並連線 BLE 裝置，Dongle 會自動探索完整的 Service → Characteristic → Descriptor 階層樹。</p>
      `;
      const demoBtn = document.createElement("button");
      demoBtn.id = "loadDemoTreeBtn";
      demoBtn.type = "button";
      demoBtn.className = "btn btn-secondary btn-sm";
      demoBtn.textContent = "預覽範例 GATT 樹";
      demoBtn.addEventListener("click", enterDemoMode);
      hero.appendChild(demoBtn);
      tree.appendChild(hero);
      return;
    }

    const gatt = ctx.gatt;
    if (!gatt || gatt.svcs.length === 0) {
      stats.textContent = "探索中或尚無服務";
      tree.innerHTML = '<div class="empty-state">尚未取得 GATT 服務表，可點擊上方「重新探索」。</div>';
      return;
    }

    stats.textContent = `SVC ${gatt.svcs.length} · CHR ${gatt.chrs.length} · DSC ${gatt.dscs.length}`;
    const fullNodes = buildGattHierarchy(ctx.connId, gatt);
    const { svcNodes, forceExpand } = filterHierarchy(fullNodes, state.gattSearch);

    if (svcNodes.length === 0) {
      tree.innerHTML = `<div class="empty-state">找不到符合「${state.gattSearch}」的 Service 或 Characteristic。</div>`;
      return;
    }

    if (state.gattViewMode === "diagram") {
      renderDiagramView(tree, ctx, svcNodes);
    } else {
      renderHierarchicalTree(tree, ctx, svcNodes, forceExpand);
    }
  }

  function findSelectedPayload(ctx) {
    if (!ctx || !ctx.gatt || !state.selectedNode || state.selectedNode.conn !== ctx.connId) {
      return null;
    }
    const { type, key } = state.selectedNode;
    const nodes = buildGattHierarchy(ctx.connId, ctx.gatt);
    if (type === "device") {
      return { type: "device", nodes };
    }
    for (const sNode of nodes) {
      if (type === "svc" && sNode.key === key) return { type: "svc", sNode };
      for (const cNode of sNode.chrs) {
        if (type === "chr" && cNode.key === key) return { type: "chr", cNode, sNode };
        for (const dNode of cNode.dscs) {
          if (type === "dsc" && dNode.key === key) return { type: "dsc", dNode, cNode, sNode };
        }
      }
    }
    return null;
  }

  function formatWriteArg(mode, text) {
    if (mode === "hex") {
      return text.trim().replace(/\s+/g, "");
    }
    const escaped = text.replace(/\\/g, "\\\\").replace(/"/g, '\\"');
    return `"str:${escaped}"`;
  }

  function renderNodeInspector() {
    const body = el("nodeInspector");
    const badge = el("inspectorKindBadge");
    const ctx = getActiveConnContext();
    const sel = findSelectedPayload(ctx);

    if (!ctx || !sel) {
      badge.textContent = "未選取";
      badge.className = "badge badge-neutral";
      body.innerHTML = '<div class="empty-state">點擊左側樹狀結構中的任一 Service、Characteristic 或 Descriptor 節點，即可在此讀取、寫入、訂閱與解碼數值。</div>';
      return;
    }

    body.innerHTML = "";

    if (sel.type === "device") {
      badge.textContent = "DEVICE";
      badge.className = "badge badge-neutral";
      const devName = ctx.connObj.name || findDeviceNameByAddr(ctx.connObj.addr) || "(未命名裝置)";
      const head = document.createElement("div");
      head.className = "inspector-head-card";
      head.innerHTML = `
        <div class="inspector-name">${devName}</div>
        <div class="hint-text mono">${ctx.connObj.addr} · ${ctx.connObj.addr_type}</div>
      `;
      const grid = document.createElement("div");
      grid.className = "inspector-meta-grid";
      grid.innerHTML = `
        <div class="meta-cell"><span>連線代號</span><strong class="mono">${ctx.isDemo ? "DEMO" : `conn=${ctx.connId}`}</strong></div>
        <div class="meta-cell"><span>ATT MTU</span><strong class="mono">${ctx.connObj.mtu || 23} Bytes</strong></div>
        <div class="meta-cell"><span>加密狀態</span><strong>${ctx.connObj.encrypted ? "已配對加密" : "未加密"}</strong></div>
        <div class="meta-cell"><span>GATT 總數</span><strong class="mono">${ctx.gatt?.svcs.length || 0} SVC / ${ctx.gatt?.chrs.length || 0} CHR</strong></div>
      `;
      body.append(head, grid);
      return;
    }

    if (sel.type === "svc") {
      badge.textContent = "SERVICE";
      badge.className = "badge badge-blue";
      const { sNode } = sel;
      const head = document.createElement("div");
      head.className = "inspector-head-card";
      head.innerHTML = `<div class="inspector-name">${sNode.info.name}</div>`;
      const uuidRow = document.createElement("div");
      uuidRow.className = "btn-group";
      const uTxt = document.createElement("span");
      uTxt.className = "mono hint-text";
      uTxt.textContent = `UUID: ${sNode.svc.uuid}`;
      const copyBtn = document.createElement("button");
      copyBtn.type = "button";
      copyBtn.className = "btn btn-ghost btn-xs";
      copyBtn.textContent = "複製 UUID";
      copyBtn.addEventListener("click", () => copyText(sNode.svc.uuid, "Service UUID"));
      uuidRow.append(uTxt, copyBtn);
      head.appendChild(uuidRow);

      const grid = document.createElement("div");
      grid.className = "inspector-meta-grid";
      grid.innerHTML = `
        <div class="meta-cell"><span>Handle 範圍</span><strong class="mono">${sNode.svc.start} .. ${sNode.svc.end}</strong></div>
        <div class="meta-cell"><span>包含特徵值</span><strong class="mono">${sNode.chrs.length} 個 Characteristic</strong></div>
      `;

      body.append(head, grid);

      if (sNode.chrs.length > 0) {
        const subTitle = document.createElement("div");
        subTitle.className = "hint-text";
        subTitle.textContent = "點擊以下項目快速選取特徵值：";
        body.appendChild(subTitle);

        sNode.chrs.forEach((cNode) => {
          const item = document.createElement("button");
          item.type = "button";
          item.className = "conn-item";
          item.style.width = "100%";
          item.style.textAlign = "left";
          item.addEventListener("click", () => selectNode(ctx.connId, "chr", cNode.key));
          const left = document.createElement("div");
          left.className = "conn-item-info";
          left.innerHTML = `
            <div class="conn-item-title">${cNode.info.name}</div>
            <div class="conn-item-sub mono">${cNode.chr.handle} · ${cNode.chr.uuid}</div>
          `;
          item.append(left, createPropPills(cNode.chr.props));
          body.appendChild(item);
        });
      }
      return;
    }

    if (sel.type === "dsc") {
      badge.textContent = "DESCRIPTOR";
      badge.className = "badge badge-amber";
      const { dNode, cNode } = sel;
      const head = document.createElement("div");
      head.className = "inspector-head-card";
      head.innerHTML = `
        <div class="inspector-name">${dNode.info.name}</div>
        <div class="hint-text mono">UUID: ${dNode.dsc.uuid}</div>
      `;
      const grid = document.createElement("div");
      grid.className = "inspector-meta-grid";
      grid.innerHTML = `
        <div class="meta-cell"><span>Handle</span><strong class="mono">${dNode.dsc.handle}</strong></div>
        <div class="meta-cell"><span>所屬特徵值</span><strong class="mono">${cNode.chr.handle} (${cNode.info.name})</strong></div>
      `;
      const note = document.createElement("div");
      note.className = "rf-note";
      note.textContent = normalizeUuidKey(dNode.dsc.uuid) === "0X2902"
        ? "此為 CCCD 描述符，用於開關 Notify / Indicate 通知。請切回所屬 Characteristic 節點使用「訂閱 / 取消訂閱」控制。"
        : "此描述符提供所屬特徵值的中繼屬性或格式資訊。";
      const jumpBtn = document.createElement("button");
      jumpBtn.type = "button";
      jumpBtn.className = "btn btn-secondary btn-sm";
      jumpBtn.textContent = "前往所屬 Characteristic";
      jumpBtn.addEventListener("click", () => selectNode(ctx.connId, "chr", cNode.key));
      body.append(head, grid, note, jumpBtn);
      return;
    }

    // Characteristic 檢視器
    const { cNode, sNode } = sel;
    const chr = cNode.chr;
    const props = String(chr.props || "").split("|").filter(Boolean);
    const canRead = props.includes("R");
    const canWrite = props.includes("W");
    const canWnr = props.includes("WNR");
    const canNotify = props.includes("N");
    const canIndicate = props.includes("I");
    const hasCccd = (canNotify || canIndicate) && chr.cccd && chr.cccd !== "0x0000";
    const subKey = `${ctx.connId}|${chr.cccd}`;
    const isSubbed = hasCccd && state.subsByConn.has(subKey);

    badge.textContent = "CHARACTERISTIC";
    badge.className = "badge badge-blue";

    const head = document.createElement("div");
    head.className = "inspector-head-card";
    const titleEl = document.createElement("div");
    titleEl.className = "inspector-name";
    titleEl.textContent = cNode.info.name;
    const subEl = document.createElement("div");
    subEl.className = "hint-text";
    subEl.textContent = `所屬服務：${sNode.info.name}`;
    const uuidBar = document.createElement("div");
    uuidBar.className = "btn-group";
    const uuidTxt = document.createElement("span");
    uuidTxt.className = "mono hint-text";
    uuidTxt.textContent = `${chr.handle} · ${chr.uuid}`;
    const copyUuidBtn = document.createElement("button");
    copyUuidBtn.type = "button";
    copyUuidBtn.className = "btn btn-ghost btn-xs";
    copyUuidBtn.textContent = "複製 UUID";
    copyUuidBtn.addEventListener("click", () => copyText(chr.uuid, "Characteristic UUID"));
    uuidBar.append(uuidTxt, copyUuidBtn);
    head.append(titleEl, subEl, uuidBar, createPropPills(chr.props));
    body.appendChild(head);

    // 動作列（讀取 / 訂閱）
    if (canRead || hasCccd) {
      const actBar = document.createElement("div");
      actBar.className = "btn-group";
      if (canRead) {
        const rBtn = document.createElement("button");
        rBtn.type = "button";
        rBtn.className = "btn btn-secondary btn-sm";
        rBtn.textContent = "讀取數值 (Read)";
        rBtn.addEventListener("click", () => triggerQuickRead(ctx, chr));
        actBar.appendChild(rBtn);
      }
      if (hasCccd) {
        const sBtn = document.createElement("button");
        sBtn.type = "button";
        sBtn.className = "btn btn-sm " + (isSubbed ? "btn-emerald" : "btn-secondary");
        sBtn.textContent = isSubbed ? "取消訂閱" : `訂閱 ${canNotify ? "Notify" : "Indicate"}`;
        sBtn.addEventListener("click", () => triggerQuickSub(ctx, chr, canNotify));
        actBar.appendChild(sBtn);
      }
      body.appendChild(actBar);
    }

    // 最新數值多格式解碼盒
    const lastVal = state.lastValues.get(`${ctx.connId}|${chr.handle.toLowerCase()}`);
    const decodeBox = document.createElement("div");
    decodeBox.className = "value-decode-grid";
    if (!lastVal) {
      decodeBox.innerHTML = '<div class="hint-text">尚未收到數值；可點擊上方「讀取數值」或開啟訂閱。</div>';
    } else {
      const dec = decodeHexPayload(lastVal.hex);
      const headerRow = document.createElement("div");
      headerRow.className = "decode-row";
      headerRow.innerHTML = `
        <span class="badge badge-emerald">${lastVal.source}</span>
        <span class="mono hint-text">${lastVal.time} · ${dec.bytes.length} bytes</span>
      `;
      const hexRow = document.createElement("div");
      hexRow.className = "decode-row";
      hexRow.innerHTML = `<span class="decode-label">HEX</span><span class="decode-val mono">${dec.hexSpaced}</span>`;
      const copyHexBtn = document.createElement("button");
      copyHexBtn.type = "button";
      copyHexBtn.className = "btn btn-ghost btn-xs";
      copyHexBtn.textContent = "複製";
      copyHexBtn.addEventListener("click", () => copyText(lastVal.hex, "HEX"));
      hexRow.appendChild(copyHexBtn);

      const utfRow = document.createElement("div");
      utfRow.className = "decode-row";
      utfRow.innerHTML = `<span class="decode-label">UTF-8</span><span class="decode-val mono">"${dec.utf8}"</span>`;

      decodeBox.append(headerRow, hexRow, utfRow);
      if (dec.numericHint) {
        const numRow = document.createElement("div");
        numRow.className = "decode-row";
        numRow.innerHTML = `<span class="decode-label">整數解碼</span><span class="decode-val mono">${dec.numericHint}</span>`;
        decodeBox.appendChild(numRow);
      }
    }
    body.appendChild(decodeBox);

    // 寫入表單
    if (canWrite || canWnr) {
      const draftKey = `${ctx.connId}|${chr.handle.toLowerCase()}`;
      const draft = state.writeDrafts.get(draftKey) || { mode: "hex", text: "" };

      const wBox = document.createElement("div");
      wBox.className = "write-box";

      const wLabel = document.createElement("div");
      wLabel.className = "hint-text";
      wLabel.textContent = "寫入資料至特徵值（按 Enter 可直接送出）";

      const wRow = document.createElement("div");
      wRow.className = "write-input-row";

      const modeSel = document.createElement("select");
      modeSel.innerHTML = '<option value="hex">HEX</option><option value="str">UTF-8</option>';
      modeSel.value = draft.mode;

      const valInput = document.createElement("input");
      valInput.type = "text";
      valInput.className = "mono";
      valInput.value = draft.text;
      valInput.placeholder = draft.mode === "hex" ? "例如 0102FF" : "輸入 UTF-8 文字";

      modeSel.addEventListener("change", () => {
        state.writeDrafts.set(draftKey, { mode: modeSel.value, text: valInput.value });
        valInput.placeholder = modeSel.value === "hex" ? "例如 0102FF" : "輸入 UTF-8 文字";
      });
      valInput.addEventListener("input", () => {
        state.writeDrafts.set(draftKey, { mode: modeSel.value, text: valInput.value });
      });

      const doSendWrite = (withResponse) => {
        const raw = valInput.value.trim();
        if (!raw) {
          showToast("請輸入要寫入的資料", true);
          return;
        }
        if (ctx.isDemo) {
          let hex = raw.replace(/\s+/g, "");
          if (modeSel.value === "str") {
            const bytes = Array.from(new TextEncoder().encode(valInput.value));
            hex = bytes.map((b) => b.toString(16).padStart(2, "0")).join("");
          }
          const dec = decodeHexPayload(hex);
          pushDataLog({
            time: nowStr(),
            label: withResponse ? "DEMO WRITE" : "DEMO WNR",
            badgeClass: "badge-emerald",
            conn: ctx.connId,
            handle: chr.handle,
            len: dec.bytes.length,
            hex,
            ascii: dec.utf8,
          });
          showToast("範例預覽：已模擬送出寫入資料");
          return;
        }
        const arg = formatWriteArg(modeSel.value, valInput.value);
        sendCmd(`${withResponse ? "write" : "wnr"} h:${chr.handle} ${arg} ${ctx.connId}`);
      };

      valInput.addEventListener("keydown", (ev) => {
        if (ev.key === "Enter") {
          ev.preventDefault();
          doSendWrite(canWrite);
        }
      });

      wRow.append(modeSel, valInput);

      const wBtns = document.createElement("div");
      wBtns.className = "btn-group";
      if (canWrite) {
        const wBtn = document.createElement("button");
        wBtn.type = "button";
        wBtn.className = "btn btn-primary btn-sm";
        wBtn.textContent = "寫入 (Write)";
        wBtn.addEventListener("click", () => doSendWrite(true));
        wBtns.appendChild(wBtn);
      }
      if (canWnr) {
        const wnrBtn = document.createElement("button");
        wnrBtn.type = "button";
        wnrBtn.className = "btn btn-secondary btn-sm";
        wnrBtn.textContent = "無回應寫入 (WNR)";
        wnrBtn.addEventListener("click", () => doSendWrite(false));
        wBtns.appendChild(wnrBtn);
      }

      wBox.append(wLabel, wRow, wBtns);
      body.appendChild(wBox);
    }
  }

  function pushDataLog(entry) {
    state.dataLogs.unshift(entry);
    if (state.dataLogs.length > 200) {
      state.dataLogs.length = 200;
    }
    renderDataLogs();
  }

  function getSelectedHandleForFilter() {
    const ctx = getActiveConnContext();
    const sel = findSelectedPayload(ctx);
    if (!sel) return null;
    if (sel.type === "chr") return sel.cNode.chr.handle.toLowerCase();
    if (sel.type === "dsc") return sel.dNode.dsc.handle.toLowerCase();
    return null;
  }

  function renderDataLogs() {
    const list = el("dataLogList");
    let logs = state.dataLogs;

    if (state.logFilterOnlySelected) {
      const targetHandle = getSelectedHandleForFilter();
      if (targetHandle) {
        logs = logs.filter((item) => String(item.handle || "").toLowerCase() === targetHandle);
      }
    }

    if (logs.length === 0) {
      list.innerHTML = `<div class="empty-state empty-compact">${
        state.logFilterOnlySelected ? "選中的特徵值尚無收發紀錄。" : "尚無 Read / Write / Notify 資料紀錄。"
      }</div>`;
      return;
    }

    const frag = document.createDocumentFragment();
    logs.forEach((item) => {
      const box = document.createElement("div");
      box.className = "data-entry";

      const head = document.createElement("div");
      head.className = "data-entry-head";

      const badge = document.createElement("span");
      badge.className = `badge ${item.badgeClass}`;
      badge.textContent = item.label;

      const meta = document.createElement("span");
      meta.className = "mono hint-text";
      meta.textContent = `${item.time} · ${item.conn === DEMO_CONN_ID ? "DEMO" : `conn=${item.conn}`} · ${item.handle}`;

      head.append(badge, meta);
      box.appendChild(head);

      const body = document.createElement("div");
      body.className = "data-entry-payload mono";
      if (item.hex !== undefined) {
        const hexLine = document.createElement("div");
        hexLine.textContent = `HEX (${item.len}): ${item.hex || "(empty)"}`;
        const ascLine = document.createElement("div");
        ascLine.textContent = `UTF-8: "${item.ascii || ""}"`;
        body.append(hexLine, ascLine);
      } else {
        const msgLine = document.createElement("div");
        msgLine.textContent = item.detail || "";
        body.appendChild(msgLine);
      }
      box.appendChild(body);
      frag.appendChild(box);
    });

    list.innerHTML = "";
    list.appendChild(frag);
  }

  function renderTxPwr() {
    const fmt = (v) => (v === null || v === undefined ? "--" : `${v >= 0 ? "+" : ""}${v} dBm`);
    el("pwrDefault").textContent = fmt(state.txpwr.default);
    el("pwrAdv").textContent = fmt(state.txpwr.adv);
    el("pwrScan").textContent = fmt(state.txpwr.scan);
    el("pwrInit").textContent = fmt(state.txpwr.init);
  }

  function enterDemoMode() {
    state.demoMode = true;
    state.gattByConn.set(DEMO_CONN_ID, DEMO_DATA.gatt);
    DEMO_DATA.initialValues.forEach((v) => {
      state.lastValues.set(`${DEMO_CONN_ID}|${v.handle.toLowerCase()}`, {
        hex: v.hex,
        ascii: v.ascii,
        bytesLen: v.len,
        time: nowStr(),
        source: v.source,
      });
    });
    state.subsByConn.set(`${DEMO_CONN_ID}|0x0013`, "notify");
    state.selectedNode = { conn: DEMO_CONN_ID, type: "chr", key: `chr:${DEMO_CONN_ID}:0x0012` };
    renderConnections();
    renderGattTree();
    renderNodeInspector();
    updateControlsEnabled();
    showToast("已載入範例 GATT 樹狀結構，可點選節點或切換拓樸圖體驗。");
  }

  function exitDemoMode() {
    state.demoMode = false;
    state.gattByConn.delete(DEMO_CONN_ID);
    if (state.selectedNode && state.selectedNode.conn === DEMO_CONN_ID) {
      state.selectedNode = state.activeConn !== null
        ? { conn: state.activeConn, type: "device", key: `dev:${state.activeConn}` }
        : null;
    }
    renderConnections();
    renderGattTree();
    renderNodeInspector();
    updateControlsEnabled();
  }

  function handleJsonEvent(obj) {
    const ev = obj.event;
    switch (ev) {
      case "ready":
        clearTimeout(state.resyncTimer);
        if (obj.mac) state.dongleMac = obj.mac;
        updateControlsEnabled();
        break;

      case "status":
        clearTimeout(state.resyncTimer);
        if (obj.mac) state.dongleMac = obj.mac;
        state.scanning = Boolean(obj.scanning);
        if (obj.conns === 0) {
          state.connections.clear();
          if (!state.demoMode) state.activeConn = null;
          renderConnections();
        }
        updateControlsEnabled();
        break;

      case "conn_item": {
        state.demoMode = false;
        const c = {
          conn: obj.conn,
          addr: obj.addr,
          addr_type: obj.addr_type,
          mtu: obj.mtu,
          encrypted: obj.encrypted,
          discovered: obj.discovered,
          name: findDeviceNameByAddr(obj.addr),
        };
        state.connections.set(c.conn, c);
        if (obj.default || state.activeConn === null) state.activeConn = c.conn;
        if (!state.selectedNode || state.selectedNode.conn === DEMO_CONN_ID) {
          state.selectedNode = { conn: state.activeConn, type: "device", key: `dev:${state.activeConn}` };
        }
        renderConnections();
        if (c.discovered && !state.gattByConn.has(c.conn)) {
          sendCmd(`services ${c.conn}`);
        }
        break;
      }

      case "scan_start":
        state.scanning = true;
        updateControlsEnabled();
        break;

      case "scan": {
        const key = `${obj.addr}|${obj.addr_type}`;
        state.scanDevices.set(key, obj);
        renderScanList();
        break;
      }

      case "scan_complete":
      case "scan_stop":
        state.scanning = false;
        updateControlsEnabled();
        break;

      case "connect":
        state.demoMode = false;
        state.scanning = false;
        state.connections.set(obj.conn, {
          conn: obj.conn,
          addr: obj.addr,
          addr_type: obj.addr_type,
          mtu: 23,
          encrypted: false,
          discovered: false,
          name: findDeviceNameByAddr(obj.addr),
        });
        state.activeConn = obj.conn;
        state.selectedNode = { conn: obj.conn, type: "device", key: `dev:${obj.conn}` };
        renderConnections();
        renderGattTree();
        renderNodeInspector();
        showToast(`已連線至 ${obj.addr} (conn=${obj.conn})`);
        break;

      case "disconnect":
        state.connections.delete(obj.conn);
        state.gattByConn.delete(obj.conn);
        Array.from(state.subsByConn.keys()).forEach((k) => {
          if (k.startsWith(`${obj.conn}|`)) state.subsByConn.delete(k);
        });
        if (state.selectedNode && state.selectedNode.conn === obj.conn) {
          state.selectedNode = null;
        }
        el("passkeyBar").classList.add("hidden");
        renderConnections();
        showToast(`連線已中斷 (conn=${obj.conn})`);
        break;

      case "mtu": {
        const c = state.connections.get(obj.conn);
        if (c && obj.mtu) {
          c.mtu = obj.mtu;
          renderConnections();
          renderNodeInspector();
        }
        break;
      }

      case "enc_change": {
        const c = state.connections.get(obj.conn);
        if (c && obj.status === 0) {
          c.encrypted = true;
          renderConnections();
          renderNodeInspector();
          showToast(`conn=${obj.conn} 配對加密成功`);
        } else if (obj.status !== 0) {
          showToast(`conn=${obj.conn} 配對失敗 (status=${obj.status})`, true);
        }
        el("passkeyBar").classList.add("hidden");
        break;
      }

      case "passkey_req":
        el("passkeyConn").textContent = String(obj.conn);
        el("passkeyInput").value = "";
        el("passkeyBar").classList.remove("hidden");
        el("passkeyInput").focus();
        break;

      case "discover": {
        state.gattByConn.set(obj.conn, { svcs: [], chrs: [], dscs: [] });
        const c = state.connections.get(obj.conn);
        if (c) c.discovered = true;
        scheduleGattRender();
        break;
      }

      case "gatt_svc": {
        if (!state.gattByConn.has(obj.conn)) {
          state.gattByConn.set(obj.conn, { svcs: [], chrs: [], dscs: [] });
        }
        state.gattByConn.get(obj.conn).svcs.push(obj);
        scheduleGattRender();
        break;
      }

      case "gatt_chr": {
        if (!state.gattByConn.has(obj.conn)) {
          state.gattByConn.set(obj.conn, { svcs: [], chrs: [], dscs: [] });
        }
        state.gattByConn.get(obj.conn).chrs.push(obj);
        scheduleGattRender();
        break;
      }

      case "gatt_dsc": {
        if (!state.gattByConn.has(obj.conn)) {
          state.gattByConn.set(obj.conn, { svcs: [], chrs: [], dscs: [] });
        }
        state.gattByConn.get(obj.conn).dscs.push(obj);
        scheduleGattRender();
        break;
      }

      case "read":
        if (obj.status !== undefined && obj.status !== 0) {
          pushDataLog({
            time: nowStr(),
            label: "READ FAIL",
            badgeClass: "badge-amber",
            conn: obj.conn,
            handle: obj.handle,
            detail: `status=0x${obj.status.toString(16)}`,
          });
        } else {
          state.lastValues.set(`${obj.conn}|${String(obj.handle || "").toLowerCase()}`, {
            hex: obj.hex || "",
            ascii: obj.ascii || "",
            bytesLen: obj.len || 0,
            time: nowStr(),
            source: "READ",
          });
          pushDataLog({
            time: nowStr(),
            label: "READ",
            badgeClass: "badge-blue",
            conn: obj.conn,
            handle: obj.handle,
            len: obj.len,
            hex: obj.hex,
            ascii: obj.ascii,
          });
          renderGattTree();
          renderNodeInspector();
        }
        break;

      case "write":
        pushDataLog({
          time: nowStr(),
          label: obj.status === 0 ? "WRITE OK" : "WRITE FAIL",
          badgeClass: obj.status === 0 ? "badge-emerald" : "badge-amber",
          conn: obj.conn,
          handle: obj.handle,
          detail: `status=${obj.status}`,
        });
        break;

      case "wnr":
        pushDataLog({
          time: nowStr(),
          label: "WNR SENT",
          badgeClass: "badge-emerald",
          conn: obj.conn,
          handle: obj.handle,
          detail: `len=${obj.len}`,
        });
        break;

      case "sub": {
        const subKey = `${obj.conn}|${obj.cccd}`;
        if (obj.status === 0) {
          if (obj.mode === "unsub") {
            state.subsByConn.delete(subKey);
          } else {
            state.subsByConn.set(subKey, obj.mode);
          }
          renderGattTree();
          renderNodeInspector();
        }
        pushDataLog({
          time: nowStr(),
          label: obj.mode === "unsub" ? "UNSUB" : "SUB",
          badgeClass: obj.status === 0 ? "badge-emerald" : "badge-amber",
          conn: obj.conn,
          handle: obj.cccd,
          detail: `mode=${obj.mode} status=${obj.status}`,
        });
        break;
      }

      case "notify":
      case "indicate":
        state.lastValues.set(`${obj.conn}|${String(obj.handle || "").toLowerCase()}`, {
          hex: obj.hex || "",
          ascii: obj.ascii || "",
          bytesLen: obj.len || 0,
          time: nowStr(),
          source: ev.toUpperCase(),
        });
        pushDataLog({
          time: nowStr(),
          label: ev.toUpperCase(),
          badgeClass: "badge-emerald",
          conn: obj.conn,
          handle: obj.handle,
          len: obj.len,
          hex: obj.hex,
          ascii: obj.ascii,
        });
        renderGattTree();
        renderNodeInspector();
        break;

      case "rssi":
        showToast(`conn=${obj.conn} 目前 RSSI：${obj.rssi} dBm`);
        break;

      case "txpwr":
        if (obj.default !== undefined) {
          state.txpwr.default = obj.default;
          state.txpwr.adv = obj.adv;
          state.txpwr.scan = obj.scan;
          state.txpwr.init = obj.init;
        } else if (obj.scope) {
          if (obj.scope === "all") {
            state.txpwr.default = obj.dbm;
            state.txpwr.adv = obj.dbm;
            state.txpwr.scan = obj.dbm;
            state.txpwr.init = obj.dbm;
          } else if (obj.scope in state.txpwr) {
            state.txpwr[obj.scope] = obj.dbm;
          }
          showToast(`已設定 ${obj.scope} TX 功率為 ${obj.dbm >= 0 ? "+" : ""}${obj.dbm} dBm`);
        }
        renderTxPwr();
        break;

      case "phy":
        el("phyStatusText").textContent = `conn=${obj.conn} · TX=${obj.tx_phy} · RX=${obj.rx_phy}`;
        break;

      case "phy_default":
        showToast(`預設偏好 PHY 已更新 (tx=0x${obj.tx_mask.toString(16)}, rx=0x${obj.rx_mask.toString(16)})`);
        break;

      case "phy_update": {
        const phyName = (v) => (v === 2 ? "2M" : v === 3 ? "Coded" : "1M");
        el("phyStatusText").textContent = `conn=${obj.conn} · TX=${phyName(obj.tx_phy)} · RX=${phyName(obj.rx_phy)} (status=${obj.status})`;
        break;
      }

      case "dtm_tx":
        state.dtmState = "tx";
        updateControlsEnabled();
        showToast(`DTM TX 已啟動：ch=${obj.ch} (${obj.freq_mhz} MHz)`);
        break;

      case "dtm_rx":
        state.dtmState = "rx";
        updateControlsEnabled();
        showToast(`DTM RX 已啟動：ch=${obj.ch} (${obj.freq_mhz} MHz)`);
        break;

      case "dtm_stop":
        state.dtmState = "idle";
        updateControlsEnabled();
        showToast("DTM 測試已停止");
        break;

      case "error":
        showToast(`Dongle 回報錯誤：${obj.op} (code=${obj.code})`, true);
        break;

      default:
        break;
    }
  }

  function scheduleSyncAfterPageReload() {
    clearTimeout(state.resyncTimer);
    if (!state.serialConnected || state.dongleMac !== "--:--:--:--:--:--") return;
    state.resyncTimer = setTimeout(async () => {
      if (!state.serialConnected || state.dongleMac !== "--:--:--:--:--:--") return;
      await sendCmd("format json");
      await sendCmd("status");
      await sendCmd("txpwr");
    }, 650);
  }

  function startSse() {
    if (state.eventSource) {
      state.eventSource.close();
    }
    const es = new EventSource("/api/events");
    state.eventSource = es;

    es.onmessage = (msgEv) => {
      let msg;
      try {
        msg = JSON.parse(msgEv.data);
      } catch {
        return;
      }

      if (msg.type === "serial_connected") {
        state.serialConnected = true;
        state.serialPort = msg.port;
        updateControlsEnabled();
        renderScanList();
        appendConsole(`=== 已開啟序列埠 ${msg.port} (${msg.baud} bps) ===`);
        scheduleSyncAfterPageReload();
        return;
      }

      if (msg.type === "serial_disconnected") {
        clearTimeout(state.resyncTimer);
        state.serialConnected = false;
        state.serialPort = null;
        state.dongleMac = "--:--:--:--:--:--";
        state.scanning = false;
        state.dtmState = "idle";
        state.connections.clear();
        if (!state.demoMode) {
          state.gattByConn.clear();
          state.selectedNode = null;
        }
        state.subsByConn.clear();
        renderConnections();
        renderScanList();
        updateControlsEnabled();
        appendConsole("=== 序列埠已中斷 ===");
        return;
      }

      if (msg.type === "serial_error") {
        appendConsole(`[SERIAL ERR] ${msg.message}`, "err");
        showToast(`序列埠錯誤：${msg.message}`, true);
        return;
      }

      if (msg.type === "tx_cmd") {
        appendConsole(`> ${msg.cmd}`, "tx");
        return;
      }

      if (msg.type === "json") {
        appendConsole(msg.raw, msg.data?.event === "error" ? "err" : "rx");
        handleJsonEvent(msg.data);
        return;
      }

      if (msg.type === "raw") {
        appendConsole(msg.raw, "rx");
      }
    };

    es.onerror = () => {
      appendConsole("[SSE] 連線暫時中斷，嘗試重新連線中...", "err");
    };
  }

  function bindEvents() {
    el("refreshPortsBtn").addEventListener("click", refreshPorts);

    el("serialToggleBtn").addEventListener("click", async () => {
      if (state.serialConnected) {
        try {
          await apiPost("/api/serial/disconnect", {});
        } catch (err) {
          showToast(`中斷失敗：${err.message}`, true);
        }
      } else {
        const port = el("portSelect").value;
        if (!port) {
          showToast("請先選擇可用的 USB 序列埠", true);
          return;
        }
        try {
          await apiPost("/api/serial/connect", { port, baud: 115200 });
        } catch (err) {
          showToast(`連線失敗：${err.message}`, true);
        }
      }
    });

    el("scanStartBtn").addEventListener("click", () => {
      const sec = Math.max(0, parseInt(el("scanSec").value || "6", 10));
      const parts = ["scan", "start", String(sec)];
      const filter = el("scanFilter").value.trim();
      if (filter) {
        const escaped = filter.replace(/\\/g, "\\\\").replace(/"/g, '\\"');
        parts.push(`"name=${escaped}"`);
      }
      const rssiVal = el("scanRssi").value.trim();
      if (rssiVal !== "") {
        parts.push(`rssi=${rssiVal}`);
      }
      if (el("scanPassive").checked) {
        parts.push("passive");
      }
      state.scanDevices.clear();
      renderScanList();
      sendCmd(parts.join(" "));
    });

    el("scanStopBtn").addEventListener("click", () => sendCmd("scan stop"));

    el("scanClearBtn").addEventListener("click", () => {
      state.scanDevices.clear();
      renderScanList();
    });

    el("listQuickFilter").addEventListener("input", () => {
      state.listQuickFilter = el("listQuickFilter").value;
      renderScanList();
    });

    el("manualConnectBtn").addEventListener("click", () => {
      const mac = el("manualMac").value.trim();
      const addrType = el("manualAddrType").value;
      if (!mac) {
        showToast("請輸入目標 BLE 裝置 MAC 位址", true);
        return;
      }
      sendCmd(`connect ${mac} ${addrType}`);
    });

    el("disconnectAllBtn").addEventListener("click", () => sendCmd("disconnect all"));
    el("discoverBtn").addEventListener("click", () => {
      if (state.activeConn !== null && !state.demoMode) sendCmd(`discover ${state.activeConn}`);
    });
    el("mtuBtn").addEventListener("click", () => {
      if (state.activeConn === null || state.demoMode) return;
      const mtu = Math.min(517, Math.max(23, parseInt(el("mtuInput").value || "517", 10)));
      sendCmd(`mtu ${mtu} ${state.activeConn}`);
    });
    el("rssiBtn").addEventListener("click", () => {
      if (state.activeConn !== null && !state.demoMode) sendCmd(`rssi ${state.activeConn}`);
    });
    el("pairBtn").addEventListener("click", () => {
      if (state.activeConn !== null && !state.demoMode) sendCmd(`pair ${state.activeConn}`);
    });
    el("disconnectOneBtn").addEventListener("click", () => {
      if (state.activeConn !== null && !state.demoMode) sendCmd(`disconnect ${state.activeConn}`);
    });

    el("passkeySendBtn").addEventListener("click", () => {
      const pin = el("passkeyInput").value.trim();
      const conn = el("passkeyConn").textContent;
      if (!/^\d{6}$/.test(pin)) {
        showToast("請輸入 6 位數字 PIN 碼", true);
        return;
      }
      sendCmd(`passkey ${pin} ${conn}`);
      el("passkeyBar").classList.add("hidden");
    });

    // 樹控制列與檢視模式
    el("gattSearchInput").addEventListener("input", () => {
      state.gattSearch = el("gattSearchInput").value;
      renderGattTree();
    });

    el("treeExpandAllBtn").addEventListener("click", () => {
      state.collapsedNodes.clear();
      renderGattTree();
    });

    el("treeCollapseAllBtn").addEventListener("click", () => {
      const ctx = getActiveConnContext();
      if (!ctx || !ctx.gatt) return;
      const nodes = buildGattHierarchy(ctx.connId, ctx.gatt);
      nodes.forEach((sNode) => state.collapsedNodes.add(sNode.key));
      renderGattTree();
    });

    document.querySelectorAll(".view-btn").forEach((btn) => {
      btn.addEventListener("click", () => {
        state.gattViewMode = btn.dataset.view;
        document.querySelectorAll(".view-btn").forEach((b) => {
          b.classList.toggle("active", b === btn);
        });
        renderGattTree();
      });
    });

    const loadDemoBtn = el("loadDemoTreeBtn");
    if (loadDemoBtn) {
      loadDemoBtn.addEventListener("click", enterDemoMode);
    }
    el("exitDemoTreeBtn").addEventListener("click", exitDemoMode);

    // 資料流篩選
    el("logFilterAll").addEventListener("click", () => {
      state.logFilterOnlySelected = false;
      el("logFilterAll").classList.add("active");
      el("logFilterSelected").classList.remove("active");
      renderDataLogs();
    });
    el("logFilterSelected").addEventListener("click", () => {
      state.logFilterOnlySelected = true;
      el("logFilterSelected").classList.add("active");
      el("logFilterAll").classList.remove("active");
      renderDataLogs();
    });

    el("clearDataLogBtn").addEventListener("click", () => {
      state.dataLogs = [];
      renderDataLogs();
    });

    // 分頁切換
    document.querySelectorAll(".tab-btn").forEach((btn) => {
      btn.addEventListener("click", () => {
        const target = btn.dataset.tab;
        document.querySelectorAll(".tab-btn").forEach((b) => {
          const active = b === btn;
          b.classList.toggle("active", active);
          b.setAttribute("aria-selected", active ? "true" : "false");
        });
        document.querySelectorAll(".tab-pane").forEach((pane) => {
          pane.classList.toggle("active", pane.id === `tab-${target}`);
        });
      });
    });

    // RF 控制事件
    el("txpwrRefreshBtn").addEventListener("click", () => sendCmd("txpwr"));
    el("txpwrApplyBtn").addEventListener("click", () => {
      const dbm = el("txpwrDbm").value;
      const scope = el("txpwrScope").value;
      if (scope === "conn") {
        if (state.activeConn === null) {
          showToast("scope=conn 需要先建立 BLE 連線", true);
          return;
        }
        sendCmd(`txpwr set ${dbm} conn ${state.activeConn}`);
      } else {
        sendCmd(`txpwr set ${dbm} ${scope}`);
      }
    });

    el("phyDefaultBtn").addEventListener("click", () => {
      sendCmd(`phy default ${el("phyDefaultSel").value}`);
    });
    el("phyGetBtn").addEventListener("click", () => {
      if (state.activeConn !== null) sendCmd(`phy get ${state.activeConn}`);
    });
    el("phySetBtn").addEventListener("click", () => {
      if (state.activeConn !== null) {
        sendCmd(`phy set ${el("phyConnSel").value} ${state.activeConn}`);
      }
    });

    el("dtmCh").addEventListener("input", () => {
      const ch = parseInt(el("dtmCh").value, 10);
      el("dtmFreqLabel").textContent = `${2402 + ch * 2} MHz`;
    });
    el("dtmTxBtn").addEventListener("click", () => {
      const ch = el("dtmCh").value;
      const len = el("dtmLen").value || "37";
      const payload = el("dtmPayload").value;
      const phy = el("dtmPhy").value;
      sendCmd(`dtm tx ${ch} ${len} ${payload} ${phy}`);
    });
    el("dtmRxBtn").addEventListener("click", () => {
      const ch = el("dtmCh").value;
      let phy = el("dtmPhy").value;
      if (phy === "coded_s2" || phy === "coded_s8") phy = "coded";
      sendCmd(`dtm rx ${ch} ${phy}`);
    });
    el("dtmStopBtn").addEventListener("click", () => sendCmd("dtm stop"));

    // 底部監看台
    el("consoleToggleBtn").addEventListener("click", () => {
      const body = el("consoleBody");
      const collapsed = body.classList.toggle("collapsed");
      el("consoleToggleBtn").setAttribute("aria-expanded", collapsed ? "false" : "true");
      el("consoleToggleBtn").querySelector(".console-toggle-label").textContent =
        (collapsed ? "▶ " : "▼ ") + "原始指令與事件監看台";
    });
    el("clearConsoleBtn").addEventListener("click", () => {
      el("consoleLog").innerHTML = "";
      el("consolePreview").textContent = "已清空";
    });
    el("consoleForm").addEventListener("submit", (ev) => {
      ev.preventDefault();
      const input = el("consoleInput");
      const cmd = input.value.trim();
      if (!cmd) return;
      state.cmdHistory.unshift(cmd);
      if (state.cmdHistory.length > 50) state.cmdHistory.length = 50;
      state.historyIdx = -1;
      input.value = "";
      sendCmd(cmd);
    });
    el("consoleInput").addEventListener("keydown", (ev) => {
      const input = el("consoleInput");
      if (ev.key === "ArrowUp") {
        if (state.historyIdx + 1 < state.cmdHistory.length) {
          state.historyIdx++;
          input.value = state.cmdHistory[state.historyIdx];
          ev.preventDefault();
        }
      } else if (ev.key === "ArrowDown") {
        if (state.historyIdx > 0) {
          state.historyIdx--;
          input.value = state.cmdHistory[state.historyIdx];
        } else {
          state.historyIdx = -1;
          input.value = "";
        }
        ev.preventDefault();
      }
    });
  }

  async function init() {
    bindEvents();
    updateControlsEnabled();
    renderGattTree();
    renderNodeInspector();
    await refreshPorts();
    startSse();
  }

  init();
})();
