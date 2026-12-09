# Eternal Dance chat server

One live chat room for everyone playing. Each game connects to it over a WebSocket and
shows the chat beside the world.

## Run it

You need [Node.js](https://nodejs.org) 18 or newer.

```
cd chat-server
npm install        # once: downloads the ws library
npm start
```

Leave that window open while you play. Games on the same computer connect by themselves.
Friends on your network start the game with the address the server prints, for example:

```
lifegame --server ws://192.168.1.23:8765
```

The first time, Windows may ask whether Node.js may use the network: allow it on private
networks so friends can connect. To check the server is up, open http://localhost:8765 in
a browser.

Options: `npm start -- --port 8766` uses another port, `npm start -- --host 127.0.0.1`
accepts this computer only. `npm test` checks the server.

## Messages

Every message is one JSON object with a `type`.

From a game to the server:

| type    | fields         | meaning                                                  |
|---------|----------------|----------------------------------------------------------|
| `hello` | `name`, `life` | first message: who is playing; `life` is like "23, Kenya" |
| `chat`  | `text`, `life` | say something                                            |
| `name`  | `name`         | change your name                                         |

From the server to every game:

| type     | fields                         | meaning                               |
|----------|--------------------------------|---------------------------------------|
| `chat`   | `name`, `life`, `text`, `time` | someone said something                |
| `system` | `text`                         | someone joined, left or was renamed   |
| `online` | `names`                        | everyone connected right now          |
| `error`  | `text`                         | only to you: e.g. you sent too fast   |

A game that joins first receives the last 50 chat messages.

## Limits

Names are cut to 20 characters, the life tag to 40 and messages to 200; control
characters are removed. A player can send 5 messages (or name changes) per 5 seconds.
Anything over 4 KB closes that connection, and games that stop answering pings are
dropped within a minute. There are no accounts or passwords, so run it on networks
you trust.
