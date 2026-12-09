// Eternal Dance chat server: one live chat room that every running game connects to.
//
// Run it:      npm install      (once, to download the ws library)
//              npm start
// Then start the game. It connects to ws://localhost:8765 by default; friends on your
// network start theirs with  lifegame --server ws://YOUR-IP:8765  (the addresses to use
// are printed when the server starts).
//
// Settings:
//   npm start -- --port 8766        listen on another port (default 8765)
//   npm start -- --host 127.0.0.1   only accept this computer (default: every network)
// The environment variables PORT and HOST work too.
//
// Messages are small JSON objects; see README.md for the full list.

'use strict';

const http = require('http');
const os = require('os');
const { WebSocketServer, WebSocket } = require('ws');

const LIMITS = {
  name: 20,           // characters in a player name
  life: 40,           // characters in the "23, Kenya" tag sent with each message
  text: 200,          // characters in one chat message
  history: 50,        // recent messages a newcomer gets to see
  payload: 4096,      // bytes in any one incoming message; bigger ones close the connection
  burst: 5,           // messages (or name changes) a player may send...
  burstMs: 5000,      // ...within this many milliseconds
};

// Turn whatever a client sent into safe, single-line text of at most `max` characters:
// control characters and invisible direction marks become spaces, runs of spaces shrink.
function clean(value, max) {
  const text = String(value ?? '')
    .replace(/[\u0000-\u001f\u007f-\u009f\u200b-\u200f\u2028-\u202e\u2066-\u2069\ufeff]/g, ' ')
    .replace(/\s+/g, ' ')
    .trim();
  return Array.from(text).slice(0, max).join('').trim();  // count characters, not UTF-16 units
}

function time() {
  return new Date().toTimeString().slice(0, 8);
}

function start({ port = 8765, host, heartbeatMs = 30000, quiet = false } = {}) {
  const log = quiet ? () => {} : (...args) => console.log(`[${time()}]`, ...args);
  const players = new Map();  // socket -> { name, life, joined, alive, recent: [timestamps] }
  const history = [];

  const server = http.createServer((req, res) => {
    // Opening the address in a browser shows whether the server is up.
    res.writeHead(200, { 'Content-Type': 'text/plain; charset=utf-8' });
    res.end(`Eternal Dance chat server is running. ${names().length} online.\n`);
  });
  const wss = new WebSocketServer({ server, maxPayload: LIMITS.payload });
  wss.on('error', () => {});  // ws repeats the HTTP server's errors here; they are handled on `server`

  function names() {
    return [...players.values()].filter((p) => p.joined).map((p) => p.name);
  }

  function send(ws, message) {
    if (ws.readyState === WebSocket.OPEN) ws.send(JSON.stringify(message));
  }

  function broadcast(message) {
    for (const ws of players.keys()) if (players.get(ws).joined) send(ws, message);
  }

  function notice(text) {
    broadcast({ type: 'system', text });
    broadcast({ type: 'online', names: names() });
  }

  // True if the player has used up their burst of messages; otherwise counts this one.
  function tooFast(player) {
    const now = Date.now();
    player.recent = player.recent.filter((t) => now - t < LIMITS.burstMs);
    if (player.recent.length >= LIMITS.burst) return true;
    player.recent.push(now);
    return false;
  }

  wss.on('connection', (ws) => {
    const player = { name: 'Player', life: '', joined: false, alive: true, recent: [] };
    players.set(ws, player);
    ws.on('pong', () => { player.alive = true; });
    ws.on('error', (err) => log(`connection error: ${err.message}`));

    ws.on('message', (data, isBinary) => {
      if (isBinary) return;
      let msg;
      try {
        msg = JSON.parse(data.toString('utf8'));
      } catch {
        return;  // not JSON: ignore it
      }
      if (!msg || typeof msg !== 'object') return;

      if (msg.type === 'hello' && !player.joined) {
        // The first message from a game says who is playing. They get the recent chat.
        player.name = clean(msg.name, LIMITS.name) || 'Player';
        player.life = clean(msg.life, LIMITS.life);
        player.joined = true;
        for (const old of history) send(ws, old);
        notice(`${player.name} joined`);
        log(`${player.name} joined (${names().length} online)`);
      } else if (msg.type === 'chat' && player.joined) {
        const text = clean(msg.text, LIMITS.text);
        if (!text) return;
        if (tooFast(player)) return send(ws, { type: 'error', text: 'Slow down a little: too many messages.' });
        player.life = clean(msg.life, LIMITS.life) || player.life;
        const line = { type: 'chat', name: player.name, life: player.life, text, time: Date.now() };
        history.push(line);
        if (history.length > LIMITS.history) history.shift();
        broadcast(line);
        log(`${player.name} (${player.life}): ${text}`);
      } else if (msg.type === 'name' && player.joined) {
        const name = clean(msg.name, LIMITS.name);
        if (!name || name === player.name) return;
        if (tooFast(player)) return send(ws, { type: 'error', text: 'Slow down a little: too many changes.' });
        const old = player.name;
        player.name = name;
        notice(`${old} is now called ${name}`);
        log(`${old} is now called ${name}`);
      }
    });

    ws.on('close', () => {
      players.delete(ws);
      if (player.joined) {
        notice(`${player.name} left`);
        log(`${player.name} left (${names().length} online)`);
      }
    });
  });

  // Every so often, ping everyone; drop connections that did not answer the last ping.
  const heartbeat = setInterval(() => {
    for (const [ws, player] of players) {
      if (!player.alive) {
        ws.terminate();
        continue;
      }
      player.alive = false;
      ws.ping();
    }
  }, heartbeatMs);

  function stop(callback) {
    clearInterval(heartbeat);
    for (const ws of players.keys()) ws.close(1001, 'Server shutting down');
    wss.close();
    server.close(callback);
    setTimeout(() => { for (const ws of players.keys()) ws.terminate(); }, 1000).unref();
  }

  server.listen(port, host);
  return { server, wss, stop, names };
}

// Addresses other computers on this network can use to reach this one.
function lanAddresses() {
  const found = [];
  for (const list of Object.values(os.networkInterfaces())) {
    for (const a of list || []) if (a.family === 'IPv4' && !a.internal) found.push(a.address);
  }
  return found;
}

// The value after a command-line flag, e.g. arg('--port') for "node server.js --port 8766".
function arg(flag) {
  const i = process.argv.indexOf(flag);
  return i > 0 ? process.argv[i + 1] : undefined;
}

if (require.main === module) {
  const port = Number(arg('--port') || process.env.PORT) || 8765;
  const host = arg('--host') || process.env.HOST || undefined;
  const chat = start({ port, host });

  chat.server.on('listening', () => {
    console.log(`Eternal Dance chat server is listening on port ${port}.`);
    if (port === 8765) console.log('  Games on this computer connect by themselves.');
    else console.log(`  Games on this computer:  lifegame --server ws://localhost:${port}`);
    if (!host || host === '0.0.0.0' || host === '::') {
      for (const ip of lanAddresses()) console.log(`  Friends on your network:  lifegame --server ws://${ip}:${port}`);
    }
    console.log('Press Ctrl+C to stop.');
  });
  chat.server.on('error', (err) => {
    if (err.code === 'EADDRINUSE') {
      console.error(`Port ${port} is already in use. Close the program using it, or pick another port:`);
      console.error('  npm start -- --port 8766');
      console.error('and start the game with  lifegame --server ws://localhost:8766');
    } else {
      console.error(`Could not start the chat server: ${err.message}`);
    }
    process.exit(1);
  });
  for (const signal of ['SIGINT', 'SIGTERM']) {
    process.on(signal, () => {
      console.log('\nStopping the chat server...');
      chat.stop(() => process.exit(0));
    });
  }
}

module.exports = { start, clean, LIMITS };
