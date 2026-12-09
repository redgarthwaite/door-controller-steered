(function () {
  const CHART_SECONDS = 60;
  const MAX_LOG_ENTRIES = 5;

  const els = {
    wsIndicator: document.getElementById('ws-indicator'),
    wsStatusText: document.getElementById('ws-status-text'),
    deviceStatus: document.getElementById('device-status'),
    statusText: document.getElementById('status-text'),
    fwVersion: document.getElementById('fw-version'),
    distanceValue: document.getElementById('distance-value'),
    presenceChart: document.getElementById('presence-chart'),
    doorIcon: document.getElementById('door-icon'),
    doorText: document.getElementById('door-text'),
    doorCountdown: document.getElementById('door-countdown'),
    accessLog: document.getElementById('access-log'),
    btnUnlock: document.getElementById('btn-unlock'),
    allowListItems: document.getElementById('allow-list-items'),
    newUid: document.getElementById('new-uid'),
    btnAddUid: document.getElementById('btn-add-uid'),
    unlockTime: document.getElementById('unlock-time')
  };

  let ws = null;
  let reconnectDelay = 1000;
  let countdownInterval = null;
  let allowList = { allowed_uids: [], default_unlock_time: 5 };

  const chartData = [];
  const ctx = els.presenceChart.getContext('2d');

  function resizeChart() {
    const rect = els.presenceChart.getBoundingClientRect();
    els.presenceChart.width = rect.width * window.devicePixelRatio;
    els.presenceChart.height = rect.height * window.devicePixelRatio;
    ctx.scale(window.devicePixelRatio, window.devicePixelRatio);
  }
  resizeChart();
  window.addEventListener('resize', resizeChart);

  function drawChart() {
    const w = els.presenceChart.getBoundingClientRect().width;
    const h = els.presenceChart.getBoundingClientRect().height;

    ctx.clearRect(0, 0, w, h);

    if (chartData.length < 2) {
      ctx.fillStyle = '#555';
      ctx.font = '13px sans-serif';
      ctx.textAlign = 'center';
      ctx.fillText('Waiting for data...', w / 2, h / 2);
      return;
    }

    const now = Date.now();
    const startTime = now - CHART_SECONDS * 1000;
    const visible = chartData.filter(d => d.time >= startTime);
    if (visible.length < 2) return;

    let maxVal = 0;
    for (const d of visible) {
      if (d.value > maxVal) maxVal = d.value;
    }
    maxVal = Math.max(maxVal * 1.1, 50);

    const pad = { top: 10, right: 10, bottom: 24, left: 44 };
    const plotW = w - pad.left - pad.right;
    const plotH = h - pad.top - pad.bottom;

    ctx.strokeStyle = '#1e2d4a';
    ctx.lineWidth = 1;
    for (let i = 0; i <= 4; i++) {
      const y = pad.top + (plotH / 4) * i;
      ctx.beginPath();
      ctx.moveTo(pad.left, y);
      ctx.lineTo(w - pad.right, y);
      ctx.stroke();

      const label = Math.round(maxVal - (maxVal / 4) * i);
      ctx.fillStyle = '#555';
      ctx.font = '11px monospace';
      ctx.textAlign = 'right';
      ctx.fillText(label, pad.left - 6, y + 4);
    }

    ctx.fillStyle = '#555';
    ctx.font = '11px monospace';
    ctx.textAlign = 'center';
    for (let s = 0; s <= CHART_SECONDS; s += 15) {
      const x = pad.left + (s / CHART_SECONDS) * plotW;
      ctx.fillText(`-${CHART_SECONDS - s}s`, x, h - 4);
    }

    ctx.beginPath();
    ctx.strokeStyle = '#e94560';
    ctx.lineWidth = 2;
    ctx.lineJoin = 'round';

    let started = false;
    for (const d of visible) {
      const x = pad.left + ((d.time - startTime) / (CHART_SECONDS * 1000)) * plotW;
      const y = pad.top + plotH - (d.value / maxVal) * plotH;
      if (!started) {
        ctx.moveTo(x, y);
        started = true;
      } else {
        ctx.lineTo(x, y);
      }
    }
    ctx.stroke();

    const gradient = ctx.createLinearGradient(0, pad.top, 0, pad.top + plotH);
    gradient.addColorStop(0, 'rgba(233, 69, 96, 0.3)');
    gradient.addColorStop(1, 'rgba(233, 69, 96, 0)');

    ctx.beginPath();
    started = false;
    for (const d of visible) {
      const x = pad.left + ((d.time - startTime) / (CHART_SECONDS * 1000)) * plotW;
      const y = pad.top + plotH - (d.value / maxVal) * plotH;
      if (!started) {
        ctx.moveTo(x, y);
        started = true;
      } else {
        ctx.lineTo(x, y);
      }
    }
    const lastX = pad.left + ((visible[visible.length - 1].time - startTime) / (CHART_SECONDS * 1000)) * plotW;
    const firstX = pad.left + ((visible[0].time - startTime) / (CHART_SECONDS * 1000)) * plotW;
    ctx.lineTo(lastX, pad.top + plotH);
    ctx.lineTo(firstX, pad.top + plotH);
    ctx.closePath();
    ctx.fillStyle = gradient;
    ctx.fill();

    requestAnimationFrame(drawChart);
  }

  let chartAnimating = false;
  function startChartAnimation() {
    if (!chartAnimating) {
      chartAnimating = true;
      requestAnimationFrame(drawChart);
    }
  }

  function setDeviceStatus(online) {
    els.deviceStatus.className = 'status-badge ' + (online ? 'online' : 'offline');
    els.statusText.textContent = online ? 'Online' : 'Offline';
    els.btnUnlock.disabled = !online;
  }

  function setDoorState(state, remaining) {
    const locked = state === 'locked';
    els.doorIcon.innerHTML = locked ? '&#128274;' : '&#128275;';
    els.doorText.textContent = locked ? 'Locked' : 'Unlocked';
    els.doorText.className = 'door-state-text ' + (locked ? 'locked' : 'unlocked');

    if (countdownInterval) {
      clearInterval(countdownInterval);
      countdownInterval = null;
    }

    if (!locked && remaining > 0) {
      let timeLeft = remaining;
      els.doorCountdown.textContent = `Relocking in ${timeLeft}s`;
      countdownInterval = setInterval(() => {
        timeLeft--;
        if (timeLeft <= 0) {
          clearInterval(countdownInterval);
          countdownInterval = null;
          els.doorCountdown.textContent = '';
        } else {
          els.doorCountdown.textContent = `Relocking in ${timeLeft}s`;
        }
      }, 1000);
    } else {
      els.doorCountdown.textContent = '';
    }
  }

  function formatTime(ts) {
    const d = new Date(typeof ts === 'number' && ts < 1e12 ? ts * 1000 : ts);
    return d.toLocaleTimeString();
  }

  function renderAccessLog(credentials) {
    if (!credentials || credentials.length === 0) {
      els.accessLog.innerHTML = '<div class="log-empty">No credential reads yet</div>';
      return;
    }
    els.accessLog.innerHTML = credentials.slice(0, MAX_LOG_ENTRIES).map(c => `
      <div class="log-entry">
        <span class="uid">${escapeHtml(c.uid)}</span>
        <span class="decision ${c.decision}">${c.decision.toUpperCase()}</span>
        <span class="time">${formatTime(c.time || c.timestamp)}</span>
      </div>
    `).join('');
  }

  function escapeHtml(str) {
    const d = document.createElement('div');
    d.textContent = str;
    return d.innerHTML;
  }

  function renderAllowList() {
    els.allowListItems.innerHTML = allowList.allowed_uids.map(uid => `
      <div class="allow-item">
        <span class="uid">${escapeHtml(uid)}</span>
        <button class="btn-remove" data-uid="${escapeHtml(uid)}">&times;</button>
      </div>
    `).join('');

    els.unlockTime.value = allowList.default_unlock_time || 5;

    els.allowListItems.querySelectorAll('.btn-remove').forEach(btn => {
      btn.addEventListener('click', () => removeUid(btn.dataset.uid));
    });
  }

  function saveAllowList() {
    fetch('/api/allowlist', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(allowList)
    }).then(r => r.json()).then(data => {
      allowList = data;
      renderAllowList();
    });
  }

  function addUid() {
    const uid = els.newUid.value.trim().toUpperCase();
    if (!uid || !/^[0-9A-F]+$/.test(uid)) return;
    if (allowList.allowed_uids.includes(uid)) return;
    allowList.allowed_uids.push(uid);
    els.newUid.value = '';
    saveAllowList();
  }

  function removeUid(uid) {
    allowList.allowed_uids = allowList.allowed_uids.filter(u => u !== uid);
    saveAllowList();
  }

  els.btnAddUid.addEventListener('click', addUid);
  els.newUid.addEventListener('keydown', (e) => {
    if (e.key === 'Enter') addUid();
  });

  els.unlockTime.addEventListener('change', () => {
    allowList.default_unlock_time = parseInt(els.unlockTime.value) || 5;
    saveAllowList();
  });

  els.btnUnlock.addEventListener('click', () => {
    els.btnUnlock.disabled = true;
    fetch('/api/unlock', { method: 'POST' })
      .then(r => r.json())
      .finally(() => { els.btnUnlock.disabled = false; });
  });

  function connect() {
    const proto = location.protocol === 'https:' ? 'wss:' : 'ws:';
    ws = new WebSocket(`${proto}//${location.host}/dashboard`);

    ws.onopen = () => {
      reconnectDelay = 1000;
      els.wsIndicator.className = 'connected';
      els.wsStatusText.textContent = 'Dashboard connected';
    };

    ws.onclose = () => {
      els.wsIndicator.className = 'disconnected';
      els.wsStatusText.textContent = 'Dashboard disconnected';
      setTimeout(connect, reconnectDelay);
      reconnectDelay = Math.min(reconnectDelay * 2, 30000);
    };

    ws.onerror = () => ws.close();

    ws.onmessage = (evt) => {
      const msg = JSON.parse(evt.data);

      switch (msg.type) {
        case 'snapshot':
          setDeviceStatus(msg.online);
          setDoorState(msg.doorState, msg.unlockRemaining);
          if (msg.firmwareVersion) {
            els.fwVersion.textContent = 'v' + msg.firmwareVersion;
          }
          if (msg.lastDistance !== null) {
            els.distanceValue.textContent = msg.lastDistance;
          }
          renderAccessLog(msg.credentials);
          break;

        case 'presence':
          els.distanceValue.textContent = msg.distance_cm;
          chartData.push({ time: Date.now(), value: msg.distance_cm });
          const cutoff = Date.now() - (CHART_SECONDS + 5) * 1000;
          while (chartData.length > 0 && chartData[0].time < cutoff) {
            chartData.shift();
          }
          startChartAnimation();
          if (msg.firmware_version) {
            els.fwVersion.textContent = 'v' + msg.firmware_version;
          }
          break;

        case 'status':
          setDeviceStatus(msg.online);
          break;

        case 'credential':
          const logEntries = Array.from(els.accessLog.querySelectorAll('.log-entry'));
          if (logEntries.length >= MAX_LOG_ENTRIES) {
            logEntries[logEntries.length - 1].remove();
          }
          const empty = els.accessLog.querySelector('.log-empty');
          if (empty) empty.remove();

          const entry = document.createElement('div');
          entry.className = 'log-entry';
          entry.innerHTML = `
            <span class="uid">${escapeHtml(msg.uid)}</span>
            <span class="decision ${msg.decision}">${msg.decision.toUpperCase()}</span>
            <span class="time">${formatTime(msg.time || msg.timestamp)}</span>
          `;
          els.accessLog.prepend(entry);
          break;

        case 'state':
          setDoorState(msg.doorState, msg.remaining);
          break;
      }
    };
  }

  fetch('/api/allowlist').then(r => r.json()).then(data => {
    allowList = data;
    renderAllowList();
  });

  connect();
  requestAnimationFrame(drawChart);
})();
