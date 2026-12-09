// chat.hpp - the game's side of the live chat in chat-server/.
//
// A chat::Client connects to the chat server over a WebSocket and keeps trying again
// whenever the server is not running or goes away. Nothing here makes the game wait: the
// connection lives on its own thread, and the game collects new messages once a frame
// with poll().
//
// This header deliberately includes nothing from raylib or Windows. The WebSocket library
// needs <winsock2.h>, whose names clash with raylib's (Rectangle, DrawText, CloseWindow...),
// so it stays inside chat.cpp.

#pragma once

#include <memory>
#include <string>
#include <vector>

namespace chat {

enum class Status {
    Connecting,   // first attempt still under way
    Online,       // connected; messages go out
    Offline,      // no server right now; retrying every few seconds
    Unavailable,  // this copy of the game was built without chat
};

struct Message {
    enum class Kind { Chat, Notice, Problem };
    Kind kind = Kind::Chat;
    std::string name;  // who said it (chat messages only)
    std::string life;  // their life when they said it, like "23, Kenya"
    std::string text;
};

class Client {
public:
    // Starts connecting straight away, e.g. Client("ws://localhost:8765", "Player 4821").
    Client(std::string url, std::string name);
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    bool say(const std::string& text);      // false if not connected (then nothing is sent)
    void rename(const std::string& name);   // takes effect now, or when the server is back
    void setLife(const std::string& life);  // sent along with everything you say

    std::vector<Message> poll();               // messages that arrived since the last call
    Status status() const;
    std::vector<std::string> online() const;   // everyone connected, you included
    std::string name() const;
    const std::string& url() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace chat
