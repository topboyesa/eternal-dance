// chat.cpp - see chat.hpp.
//
// Built on IXWebSocket (the WebSocket connection, with its own thread and automatic
// reconnection) and nlohmann/json (reading and writing messages). CMake downloads both
// and defines ETERNAL_DANCE_CHAT. Built without them, as in the quick g++ command in
// lifegame.cpp, the game still runs and the chat simply says it is not available.

#include "chat.hpp"

#include <mutex>
#include <utility>

#ifdef ETERNAL_DANCE_CHAT
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#endif
#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include <nlohmann/json.hpp>
#endif

namespace chat {

#ifdef ETERNAL_DANCE_CHAT

using nlohmann::json;

namespace {

// A text field of a message from the server, or "" if it is missing or not text.
std::string field(const json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// A message as JSON text. Anything that is not valid UTF-8 is replaced, not rejected.
std::string encode(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }

}  // namespace

struct Client::Impl {
    std::string url;
    ix::WebSocket ws;

    // Everything below is shared with the connection's thread, so it is only touched
    // while holding `lock`. The lock is never held while calling into `ws`.
    mutable std::mutex lock;
    std::string name, life;
    Status status = Status::Connecting;
    std::vector<std::string> online;
    std::vector<Message> inbox;
    bool connected = false;  // has been online since the last drop
    bool warned = false;     // already said the server is missing

    void note(Message::Kind kind, std::string text) { inbox.push_back({kind, "", "", std::move(text)}); }

    // Called on the connection's thread for everything that happens to the connection.
    void onEvent(const ix::WebSocketMessagePtr& msg) {
        if (msg->type == ix::WebSocketMessageType::Open) {
            // Introduce ourselves before anything else can be sent, then count as online.
            std::string hello;
            {
                std::lock_guard<std::mutex> hold(lock);
                hello = encode({{"type", "hello"}, {"name", name}, {"life", life}});
            }
            ws.send(hello);
            std::lock_guard<std::mutex> hold(lock);
            status = Status::Online;
            connected = true;
            warned = false;
            return;
        }
        std::lock_guard<std::mutex> hold(lock);
        switch (msg->type) {
            case ix::WebSocketMessageType::Close:
            case ix::WebSocketMessageType::Error:
                // Retries fail every few seconds while the server is away; say so only once.
                if (connected) note(Message::Kind::Problem, "Lost the chat server. Reconnecting...");
                else if (!warned) note(Message::Kind::Notice, "No chat server at " + url + " yet. Still trying.");
                connected = false;
                warned = true;
                status = Status::Offline;
                online.clear();
                break;
            case ix::WebSocketMessageType::Message:
                read(msg->str);
                break;
            default:  // pings, pongs and fragments are handled by IXWebSocket itself
                break;
        }
    }

    // One message from the server (see chat-server/README.md). Unknown ones are ignored.
    void read(const std::string& text) {
        const json j = json::parse(text, nullptr, false);
        if (j.is_discarded() || !j.is_object()) return;
        const std::string type = field(j, "type");
        if (type == "chat") {
            inbox.push_back({Message::Kind::Chat, field(j, "name"), field(j, "life"), field(j, "text")});
        } else if (type == "system") {
            note(Message::Kind::Notice, field(j, "text"));
        } else if (type == "error") {
            note(Message::Kind::Problem, field(j, "text"));
        } else if (type == "online") {
            online.clear();
            auto names = j.find("names");
            if (names != j.end() && names->is_array())
                for (const auto& n : *names)
                    if (n.is_string()) online.push_back(n.get<std::string>());
        }
    }
};

Client::Client(std::string url, std::string name) : impl_(std::make_unique<Impl>()) {
    ix::initNetSystem();  // starts Windows sockets; does nothing elsewhere
    if (url.find("://") == std::string::npos) url = "ws://" + url;
    Impl* self = impl_.get();
    self->url = url;
    self->name = std::move(name);
    self->ws.setUrl(url);
    self->ws.setPingInterval(25);
    self->ws.enableAutomaticReconnection();
    self->ws.setMinWaitBetweenReconnectionRetries(1000);
    self->ws.setMaxWaitBetweenReconnectionRetries(8000);
    self->ws.setOnMessageCallback([self](const ix::WebSocketMessagePtr& msg) { self->onEvent(msg); });
    self->ws.start();
}

Client::~Client() {
    impl_->ws.stop();  // closes politely and waits for the connection's thread to end
    ix::uninitNetSystem();
}

bool Client::say(const std::string& text) {
    std::string data;
    {
        std::lock_guard<std::mutex> hold(impl_->lock);
        if (impl_->status != Status::Online) return false;
        data = encode({{"type", "chat"}, {"text", text}, {"life", impl_->life}});
    }
    return impl_->ws.send(data).success;
}

void Client::rename(const std::string& name) {
    std::string data;
    {
        std::lock_guard<std::mutex> hold(impl_->lock);
        impl_->name = name;
        if (impl_->status == Status::Online) data = encode({{"type", "name"}, {"name", name}});
    }
    if (!data.empty()) impl_->ws.send(data);
}

void Client::setLife(const std::string& life) {
    std::lock_guard<std::mutex> hold(impl_->lock);
    impl_->life = life;
}

std::vector<Message> Client::poll() {
    std::lock_guard<std::mutex> hold(impl_->lock);
    return std::exchange(impl_->inbox, {});
}

Status Client::status() const {
    std::lock_guard<std::mutex> hold(impl_->lock);
    return impl_->status;
}

std::vector<std::string> Client::online() const {
    std::lock_guard<std::mutex> hold(impl_->lock);
    return impl_->online;
}

std::string Client::name() const {
    std::lock_guard<std::mutex> hold(impl_->lock);
    return impl_->name;
}

const std::string& Client::url() const { return impl_->url; }

#else  // built without the chat libraries: the game runs, the chat stays silent

struct Client::Impl {
    std::string url, name;
    bool told = false;
};

Client::Client(std::string url, std::string name) : impl_(std::make_unique<Impl>()) {
    impl_->url = std::move(url);
    impl_->name = std::move(name);
}

Client::~Client() = default;

bool Client::say(const std::string&) { return false; }
void Client::rename(const std::string& name) { impl_->name = name; }
void Client::setLife(const std::string&) {}

std::vector<Message> Client::poll() {
    if (impl_->told) return {};
    impl_->told = true;
    return {{Message::Kind::Notice, "", "", "This copy of the game was built without chat. Build it with CMake to chat."}};
}

Status Client::status() const { return Status::Unavailable; }
std::vector<std::string> Client::online() const { return {}; }
std::string Client::name() const { return impl_->name; }
const std::string& Client::url() const { return impl_->url; }

#endif

}  // namespace chat
