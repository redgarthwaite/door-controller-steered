const express = require('express');
const http = require('http');
const { WebSocketServer } = require('ws');
const mqtt = require('mqtt');
const fs = require('fs');
const path = require('path');

const PORT = process.env.PORT || 3000;
const MQTT_BROKER = process.env.MQTT_BROKER || 'mqtt://localhost:1883';
const ALLOW_LIST_PATH = path.join(__dirname, 'allow-list.json');

const app = express();
const server = http.createServer(app);

app.use(express.json());
app.use(express.static(path.join(__dirname, 'public')));

const state = {
  online: false,
  doorState: 'locked',
  unlockRemaining: 0,
  lastDistance: null,
  firmwareVersion: null,
  credentials: []
};

function loadAllowList() {
  return JSON.parse(fs.readFileSync(ALLOW_LIST_PATH, 'utf8'));
}

function saveAllowList(data) {
  fs.writeFileSync(ALLOW_LIST_PATH, JSON.stringify(data, null, 2) + '\n');
}

const browserClients = new Set();

function broadcastToBrowsers(msg) {
  const data = JSON.stringify(msg);
  for (const client of browserClients) {
    if (client.readyState === 1) {
      client.send(data);
    }
  }
}

const wssDevice = new WebSocketServer({ noServer: true });
const wssBrowser = new WebSocketServer({ noServer: true });

wssDevice.on('connection', (ws) => {
  console.log('Device connected via WebSocket');

  ws.on('message', (raw) => {
    try {
      const msg = JSON.parse(raw);
      if (msg.distance_cm !== undefined) {
        state.lastDistance = msg.distance_cm;
      }
      if (msg.firmware_version !== undefined) {
        state.firmwareVersion = msg.firmware_version;
      }
      broadcastToBrowsers({ type: 'presence', ...msg });
    } catch (_) {}
  });

  ws.on('close', () => {
    console.log('Device WebSocket disconnected');
  });
});

wssBrowser.on('connection', (ws) => {
  browserClients.add(ws);
  console.log('Browser client connected');

  ws.send(JSON.stringify({
    type: 'snapshot',
    online: state.online,
    doorState: state.doorState,
    unlockRemaining: state.unlockRemaining,
    lastDistance: state.lastDistance,
    firmwareVersion: state.firmwareVersion,
    credentials: state.credentials
  }));

  ws.on('close', () => {
    browserClients.delete(ws);
  });
});

server.on('upgrade', (request, socket, head) => {
  const { pathname } = new URL(request.url, `http://${request.headers.host}`);

  if (pathname === '/ws') {
    wssDevice.handleUpgrade(request, socket, head, (ws) => {
      wssDevice.emit('connection', ws, request);
    });
  } else if (pathname === '/dashboard') {
    wssBrowser.handleUpgrade(request, socket, head, (ws) => {
      wssBrowser.emit('connection', ws, request);
    });
  } else {
    socket.destroy();
  }
});

const mqttClient = mqtt.connect(MQTT_BROKER, {
  reconnectPeriod: 2000,
  keepalive: 15
});

mqttClient.on('connect', () => {
  console.log('Connected to MQTT broker');
  mqttClient.subscribe(['door/status', 'door/credential', 'door/state'], { qos: 1 });
});

mqttClient.on('message', (topic, payload) => {
  const raw = payload.toString();

  if (topic === 'door/status') {
    state.online = raw === '"online"' || raw === 'online';
    broadcastToBrowsers({ type: 'status', online: state.online });
    console.log(`Device status: ${state.online ? 'online' : 'offline'}`);
  }

  if (topic === 'door/credential') {
    try {
      const cred = JSON.parse(raw);
      const allowList = loadAllowList();
      const uid = (cred.uid || '').toUpperCase();
      const allowed = allowList.allowed_uids.map(u => u.toUpperCase()).includes(uid);
      const unlockTime = allowList.default_unlock_time || 5;

      const decision = allowed
        ? { action: 'grant', unlock_time: unlockTime }
        : { action: 'deny' };

      mqttClient.publish('door/command', JSON.stringify(decision), { qos: 1 });

      const entry = {
        uid: cred.uid,
        timestamp: cred.timestamp,
        decision: decision.action,
        time: Date.now()
      };
      state.credentials.unshift(entry);
      if (state.credentials.length > 5) state.credentials.pop();

      broadcastToBrowsers({ type: 'credential', ...entry });
      console.log(`Credential ${cred.uid}: ${decision.action}`);
    } catch (_) {}
  }

  if (topic === 'door/state') {
    try {
      const doorMsg = JSON.parse(raw);
      state.doorState = doorMsg.state || 'locked';
      state.unlockRemaining = doorMsg.remaining || 0;
      broadcastToBrowsers({ type: 'state', doorState: state.doorState, remaining: state.unlockRemaining });
    } catch (_) {}
  }
});

mqttClient.on('error', (err) => {
  console.error('MQTT error:', err.message);
});

mqttClient.on('offline', () => {
  console.log('MQTT client offline, will reconnect');
});

app.get('/api/state', (_req, res) => {
  res.json(state);
});

app.post('/api/unlock', (_req, res) => {
  const allowList = loadAllowList();
  const cmd = { action: 'grant', unlock_time: allowList.default_unlock_time || 5 };
  mqttClient.publish('door/command', JSON.stringify(cmd), { qos: 1 });
  res.json({ ok: true, message: 'Unlock command sent' });
});

app.get('/api/allowlist', (_req, res) => {
  res.json(loadAllowList());
});

app.post('/api/allowlist', (req, res) => {
  try {
    const data = req.body;
    if (!Array.isArray(data.allowed_uids)) {
      return res.status(400).json({ error: 'allowed_uids must be an array' });
    }
    const current = loadAllowList();
    current.allowed_uids = data.allowed_uids.map(u => u.toUpperCase());
    if (data.default_unlock_time !== undefined) {
      current.default_unlock_time = Number(data.default_unlock_time);
    }
    saveAllowList(current);
    res.json(current);
  } catch (err) {
    res.status(500).json({ error: err.message });
  }
});

server.listen(PORT, () => {
  console.log(`Dashboard: http://localhost:${PORT}`);
  console.log(`Device WebSocket: ws://localhost:${PORT}/ws`);
  console.log(`MQTT broker: ${MQTT_BROKER}`);
});
