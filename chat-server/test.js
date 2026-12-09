// Checks the chat server end to end with real connections.   Run:  npm test
'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const http = require('http');
const { WebSocket } = require('ws');
const { start, LIMITS } = require('./server');

// A test player: connects, remembers every message, and can wait for a particular one.
function player(url, options) {
  const ws = new WebSocket(url, options);
  const inbox = [];
  const waiting = [];
  ws.on('message', (data) => {
    const msg = JSON.parse(data.toString());
    inbox.push(msg);
    for (const w of [...waiting]) if (w.match(msg)) { waiting.splice(waiting.indexOf(w), 1); w.resolve(msg); }
  });
  const opened = new Promise((resolve, reject) => { ws.once('open', resolve); ws.once('error', reject); });
  return {
    ws, inbox, opened,
    send: (obj) => ws.send(typeof obj === 'string' ? obj : JSON.stringify(obj)),
    // Wait for a message that matches; it may already have arrived.
    next(match, ms = 2000) {
      const seen = inbox.find(match);
      if (seen) { inbox.splice(inbox.indexOf(seen), 1); return Promise.resolve(seen); }
      return new Promise((resolve, reject) => {
        const w = { match, resolve: (m) => { clearTimeout(t); inbox.splice(inbox.indexOf(m), 1); resolve(m); } };
        const t = setTimeout(() => { waiting.splice(waiting.indexOf(w), 1); reject(new Error('timed out waiting for a message')); }, ms);
        waiting.push(w);
      });
    },
    closed: () => new Promise((resolve) => ws.once('close', (code) => resolve(code))),
  };
}

const quiet = (ms = 150) => new Promise((r) => setTimeout(r, ms));
const isText = (text) => (m) => m.text === text;

test('chat server', async (t) => {
  const chat = start({ port: 0, host: '127.0.0.1', heartbeatMs: 150, quiet: true });
  await new Promise((r) => chat.server.once('listening', r));
  const url = `ws://127.0.0.1:${chat.server.address().port}`;
  t.after(() => new Promise((r) => chat.stop(r)));

  const ama = player(url);
  await ama.opened;

  await t.test('messages before hello are ignored', async () => {
    ama.send({ type: 'chat', text: 'too early' });
    await quiet();
    assert.equal(ama.inbox.length, 0);
  });

  await t.test('joining announces you and lists who is online', async () => {
    ama.send({ type: 'hello', name: 'Ama', life: '0, Kenya' });
    await ama.next(isText('Ama joined'));
    assert.deepEqual((await ama.next((m) => m.type === 'online')).names, ['Ama']);
  });

  const kofi = player(url);
  await kofi.opened;
  kofi.send({ type: 'hello', name: '  Ko\nfi\u202e  ', life: '30, Ghana' });

  await t.test('names are cleaned of control and direction characters', async () => {
    await ama.next(isText('Ko fi joined'));
    assert.deepEqual((await ama.next((m) => m.type === 'online')).names, ['Ama', 'Ko fi']);
    await kofi.next(isText('Ko fi joined'));
  });

  await t.test('chat reaches everyone, with the life it was sent from', async () => {
    ama.send({ type: 'chat', text: 'hello world', life: '23, Kenya' });
    for (const p of [ama, kofi]) {
      const m = await p.next((x) => x.type === 'chat');
      assert.equal(m.name, 'Ama');
      assert.equal(m.life, '23, Kenya');
      assert.equal(m.text, 'hello world');
    }
  });

  await t.test('long messages are cut, blank ones dropped', async () => {
    kofi.send({ type: 'chat', text: 'x'.repeat(500) });
    const m = await ama.next((x) => x.type === 'chat');
    assert.equal(m.text.length, LIMITS.text);
    assert.equal(m.life, '30, Ghana');  // falls back to the life from hello
    kofi.send({ type: 'chat', text: ' \n\t ' });
    await quiet();
    assert.equal(ama.inbox.filter((x) => x.type === 'chat').length, 0);
    await kofi.next((x) => x.type === 'chat');
  });

  await t.test('junk is ignored and the connection stays open', async () => {
    kofi.send('not json');
    kofi.send('[1,2,3]');
    kofi.send('null');
    kofi.ws.send(Buffer.from([1, 2, 3]), { binary: true });
    kofi.send({ type: 'chat', text: 42 });  // a number is turned into text "42"
    const m = await ama.next((x) => x.type === 'chat');
    assert.equal(m.text, '42');
    await kofi.next((x) => x.type === 'chat');
    assert.equal(kofi.ws.readyState, WebSocket.OPEN);
  });

  await t.test('sending too fast gets a warning instead of a broadcast', async () => {
    const zara = player(url);
    await zara.opened;
    zara.send({ type: 'hello', name: 'Zara' });
    await zara.next(isText('Zara joined'));
    for (let i = 0; i < LIMITS.burst + 2; i++) zara.send({ type: 'chat', text: `spam ${i}` });
    const warning = await zara.next((x) => x.type === 'error');
    assert.match(warning.text, /Slow down/);
    await quiet();
    assert.equal(ama.inbox.filter((x) => x.type === 'chat' && x.name === 'Zara').length, LIMITS.burst);
    zara.ws.close();
    await ama.next(isText('Zara left'));
  });

  await t.test('newcomers first see the recent chat, oldest first', async () => {
    const check = player(url);
    await check.opened;
    check.send({ type: 'hello', name: 'Check' });
    const first = await check.next((x) => x.type === 'chat');
    assert.equal(first.text, 'hello world');
    await check.next(isText('Check joined'));
    check.ws.close();
    await ama.next(isText('Check left'));
  });

  await t.test('renaming tells everyone', async () => {
    ama.send({ type: 'name', name: 'Ama Mensah' });
    await kofi.next(isText('Ama is now called Ama Mensah'));
    assert.deepEqual((await kofi.next((m) => m.type === 'online' && m.names.includes('Ama Mensah'))).names, ['Ama Mensah', 'Ko fi']);
  });

  await t.test('a message bigger than the limit closes that connection', async () => {
    const big = player(url);
    await big.opened;
    const closed = big.closed();
    big.send({ type: 'hello', name: 'Big', life: 'x'.repeat(LIMITS.payload) });
    assert.equal(await closed, 1009);
  });

  await t.test('a game that stops answering pings is dropped', async () => {
    const ghost = player(url, { autoPong: false });
    await ghost.opened;
    ghost.send({ type: 'hello', name: 'Ghost' });
    await ama.next(isText('Ghost joined'));
    await ama.next(isText('Ghost left'), 2000);
  });

  await t.test('leaving tells everyone', async () => {
    kofi.ws.close();
    await ama.next(isText('Ko fi left'));
    assert.deepEqual((await ama.next((m) => m.type === 'online' && !m.names.includes('Ko fi'))).names, ['Ama Mensah']);
  });

  await t.test('a browser visit shows the server is up', async () => {
    const body = await new Promise((resolve, reject) => {
      http.get(url.replace('ws:', 'http:'), (res) => {
        let text = '';
        res.on('data', (d) => (text += d));
        res.on('end', () => resolve(text));
      }).on('error', reject);
    });
    assert.match(body, /running\. 1 online/);
  });

  ama.ws.close();
});
