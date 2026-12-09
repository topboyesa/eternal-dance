// lifegame.cpp - Eternal Dance: live one random life, year by year, in a small 2D world.
//
// You are born in a random country to random parents, go to school, work, maybe marry,
// and eventually die. Every life is different.
//
// The rules of a life are in life.hpp. This file only draws the world and handles input:
// a side-on pixel-art street, drawn at 320x180 and scaled up, in the basic spirit of
// early 2D games like Prince of Persia. The sky follows your life like one long day,
// from dawn at birth to night at the end.
//
// Players can talk in a live chat beside the world. The chat server is a small Node.js
// program in chat-server/ (see its README.md); chat.cpp is the game's side of it.
//
// Build (needs CMake 3.22+ and a C++17 compiler such as Visual Studio or MinGW g++;
// raylib, IXWebSocket and nlohmann/json are downloaded and built the first time):
//     cmake -B build
//     cmake --build build --config Release
// The game is then build/lifegame.exe (build\Release\lifegame.exe with Visual Studio).
//
// Shortcut without chat, for a recent MinGW-w64 g++ (GCC 15): download
// raylib-6.2_win64_mingw-w64.zip from https://github.com/raysan5/raylib/releases, unzip it
// next to this file, rename the folder to raylib, then:
//     g++ -std=c++17 -O2 -Wall -Wextra -o lifegame.exe lifegame.cpp chat.cpp -Iraylib/include -Lraylib/lib -lraylib -lopengl32 -lgdi32 -lwinmm -static
// If that stops with "undefined reference" errors, your g++ is older than the one the zip
// was built with; use the CMake steps instead.
//
// Play:  lifegame                    random life; joins the chat at ws://localhost:8765
//        lifegame 12345              be born into the same life again (same choices, same life)
//        --server ws://HOST:PORT     use another chat server, e.g. a friend's
//        --name Ama                  your name in the chat (or type /name Ama in the chat)
//        --no-chat                   play without the chat
//
// Controls: click a choice or press 1/2. Space pauses, Left/Right change speed.
// T starts typing in the chat, Enter sends, Esc stops typing; C shows or hides the chat.
// Esc quits when you are not typing.

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "chat.hpp"
#include "life.hpp"
#include "raylib.h"
#include "rlgl.h"

using life::Life;
using life::Person;
using life::Tone;
using std::string;

// ================================================================ layout ===
constexpr int W = 1280, H = 720;   // the canvas the interface is laid out on
constexpr int SW = 320, SH = 180;  // the world, in big pixels (each one is 4x4 on the canvas)
constexpr int GROUND = 132;        // world y where buildings stand
constexpr int FEET = 135;          // world y where people walk
constexpr int HOUSE_X = 96;        // world x of the main building's centre
constexpr int GRAVE_X = 70;

constexpr float kYearSeconds[] = {1.0f, 0.5f, 0.25f, 0.125f};
constexpr const char* kSpeedNames[] = {"1x", "2x", "4x", "8x"};
constexpr int kSpeeds = 4;

// ================================================================ colour ===
static Color rgb(int r, int g, int b, int a = 255) {
    return Color{(unsigned char)r, (unsigned char)g, (unsigned char)b, (unsigned char)a};
}
static Color mix(Color a, Color b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return rgb((int)(a.r + (b.r - a.r) * t), (int)(a.g + (b.g - a.g) * t), (int)(a.b + (b.b - a.b) * t),
               (int)(a.a + (b.a - a.a) * t));
}
static Color shade(Color c, float f) {
    return rgb(std::min(255, (int)(c.r * f)), std::min(255, (int)(c.g * f)), std::min(255, (int)(c.b * f)), c.a);
}
static Color faded(Color c, float f) {
    c.a = (unsigned char)(c.a * std::clamp(f, 0.0f, 1.0f));
    return c;
}

constexpr Color kInk{18, 18, 28, 255};
constexpr Color kPanel{14, 16, 28, 228};
constexpr Color kGold{232, 180, 70, 255};
constexpr Color kText{238, 232, 214, 255};
constexpr Color kDim{150, 152, 176, 255};
constexpr Color kGood{132, 216, 122, 255};
constexpr Color kBad{240, 112, 98, 255};

static Color toneColor(Tone t) { return t == Tone::Good ? kGood : t == Tone::Bad ? kBad : kText; }

static unsigned hash3(unsigned a, unsigned b, unsigned c) {
    unsigned h = a * 73856093u ^ b * 19349663u ^ c * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    return h ^ (h >> 15);
}

// ================================================================= state ===
// How a person looks. Purely cosmetic: it never touches the life's own random numbers,
// so the same seed still gives the same life.
struct Look {
    Color skin, hair, shirt, pants;
    bool longHair;
};

struct World {
    std::mt19937 rng;                 // cosmetic dice only
    Look me, mother, father, spouse;
    std::vector<Look> kids;
    std::vector<int> kidBornAt;       // your age when each child was born
    std::vector<Rectangle> skyline;   // distant buildings, in richer countries
    std::vector<Rectangle> hills;     // distant hills, in poorer countries and on farms
    std::vector<Vector2> stars;
    bool dry = false;                 // sandy ground
    float x = 180, dir = 1, walk = 0; // where you are, which way you face, walk-cycle phase
    float sky = 0, night = 0;         // how far through the "day" of your life the sky is
};

enum class Screen { Birth, Living, Dead };

struct Game {
    explicit Game(unsigned seed);
    Life life;
    World world;
    Screen screen = Screen::Birth;
    int speed = 0;
    bool paused = false;
    float clock = 0;      // seconds since the last birthday
    float time = 0;       // seconds since this life began, for animation
    float screenTime = 0; // seconds on the current screen, for fades
    size_t seen = 0;      // story entries already shown as a pop-up
    string toast;
    Tone toastTone = Tone::Neutral;
    float toastAge = 99;
    float walkMax = 292;  // how far right people walk (less while the chat covers that side)
};

// The chat, as the game shows it. It outlives each Game, so a new life keeps the same chat.
struct ChatView {
    std::unique_ptr<chat::Client> client;  // empty when playing with --no-chat
    std::vector<chat::Message> log;        // everything received, newest last
    string input;                          // the line being typed
    bool typing = false;                   // the text box has the keyboard
    bool open = false;                     // the chat column is on screen
    bool chosen = false;                   // the player opened or closed it themselves
    bool hinted = false;                   // already explained how to start the server
    bool everOnline = false;               // has reached a server at least once
    int unread = 0;
};

static Look randomLook(std::mt19937& r) {
    static const Color skins[] = {rgb(244, 208, 177), rgb(226, 178, 136), rgb(196, 140, 98),
                                  rgb(160, 104, 66),  rgb(118, 76, 48),   rgb(84, 54, 36)};
    static const Color hairs[] = {rgb(28, 22, 20),  rgb(28, 22, 20),  rgb(62, 40, 28),
                                  rgb(104, 68, 40), rgb(150, 80, 44), rgb(212, 176, 104)};
    static const Color shirts[] = {rgb(198, 72, 62),  rgb(70, 118, 200), rgb(88, 160, 92),  rgb(222, 172, 64),
                                   rgb(150, 92, 172), rgb(62, 160, 160), rgb(230, 130, 62), rgb(236, 232, 216)};
    static const Color pants[] = {rgb(48, 50, 70), rgb(84, 62, 42), rgb(42, 62, 104), rgb(92, 92, 96)};
    auto pick = [&r](const auto& arr) {
        return arr[std::uniform_int_distribution<int>(0, (int)std::size(arr) - 1)(r)];
    };
    Look l;
    l.skin = pick(skins);
    l.hair = pick(hairs);
    l.shirt = pick(shirts);
    l.pants = pick(pants);
    l.longHair = std::uniform_int_distribution<int>(0, 1)(r) == 1;
    return l;
}

// Children take after both parents.
static Look childOf(const Look& a, const Look& b, std::mt19937& r) {
    Look l = randomLook(r);
    l.skin = mix(a.skin, b.skin, std::uniform_real_distribution<float>(0.2f, 0.8f)(r));
    l.hair = std::uniform_int_distribution<int>(0, 1)(r) ? a.hair : b.hair;
    return l;
}

Game::Game(unsigned seed) : life(seed) {
    World& w = world;
    w.rng.seed(seed ^ 0x9E3779B9u);
    w.mother = randomLook(w.rng);
    w.father = randomLook(w.rng);
    w.me = childOf(w.mother, w.father, w.rng);
    w.spouse = randomLook(w.rng);

    const string& name = life.country().name;
    w.dry = name == "Niger" || name == "Afghanistan" || name == "Egypt";

    int wealth = life.country().wealth;
    auto uni = [&w](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(w.rng); };
    for (float x = -6; x < SW;) {  // a city skyline: more and taller buildings in richer countries
        float bw = std::floor(uni(8, 20)), bh = std::floor(uni(8, 14.0f + wealth * 9.0f));
        w.skyline.push_back({x, (float)GROUND - bh, bw, bh});
        x += bw + std::floor(uni(0, 3));
    }
    for (float x = -20; x < SW + 20;) {  // rolling hills
        float r = std::floor(uni(24, 44));
        w.hills.push_back({x, (float)GROUND, r, r});
        x += r + std::floor(uni(4, 22));
    }
    for (int i = 0; i < 60; ++i) w.stars.push_back({std::floor(uni(0, SW)), std::floor(uni(0, GROUND - 30))});
}

// ============================================================ the world ===
enum class Place { Home, School, University, Field, Shop, Site, Mansion, Bus, Factory, Office, Clinic, Lab, Grave };

static Place jobPlace(const string& job) {
    if (job == "subsistence farmer") return Place::Field;
    if (job == "street vendor" || job == "shop assistant" || job == "tailor") return Place::Shop;
    if (job == "day laborer") return Place::Site;
    if (job == "domestic worker") return Place::Mansion;
    if (job == "driver") return Place::Bus;
    if (job == "factory worker" || job == "technician") return Place::Factory;
    if (job == "teacher") return Place::School;
    if (job == "nurse" || job == "doctor") return Place::Clinic;
    if (job == "scientist") return Place::Lab;
    return Place::Office;  // office clerk, engineer, lawyer
}

static bool studying(const Person& p) {
    static const int leaves[] = {0, 13, 18, 22};  // the age you leave each level of school
    return p.age >= 6 && p.age < leaves[p.edu];
}

static Place placeFor(const Life& L) {
    const Person& p = L.person();
    if (!p.alive) return Place::Grave;
    if (p.retired) return Place::Home;
    if (p.age >= p.workStart && p.job != "none") return jobPlace(p.job);
    if (studying(p)) return p.edu == 3 ? Place::University : Place::School;
    return Place::Home;
}

// Children live in their parents' home; retirees in whatever their savings bought.
static int homeLevel(const Life& L) {
    const Person& p = L.person();
    if (!p.retired) return L.parentIncome();
    int m = p.money;
    return m < 0 ? 1 : m < 60 ? 2 : m < 200 ? 3 : m < 500 ? 4 : 5;
}

// ------------------------------------------------------------ primitives ---
static void box(int x, int y, int w, int h, Color c) { DrawRectangle(x, y, w, h, c); }

static void tri(float x1, float y1, float x2, float y2, float x3, float y3, Color c) {
    // raylib only fills counter-clockwise triangles, so put the points in that order
    if ((x2 - x1) * (y3 - y1) - (y2 - y1) * (x3 - x1) > 0) {
        std::swap(x2, x3);
        std::swap(y2, y3);
    }
    DrawTriangle({x1, y1}, {x2, y2}, {x3, y3}, c);
}

static void window(int x, int y, int w, int h, bool lit) {
    box(x - 1, y - 1, w + 2, h + 2, rgb(70, 52, 42));
    box(x, y, w, h, lit ? rgb(252, 214, 120) : rgb(72, 104, 146));
    if (!lit) box(x, y, w, 1, rgb(150, 182, 214));
}

static void door(int cx, int base, int w, int h, Color c) {
    box(cx - w / 2, base - h, w, h, c);
    box(cx - w / 2, base - h, w, 1, shade(c, 1.3f));
    box(cx + w / 2 - 2, base - h / 2, 1, 1, rgb(232, 200, 96));
}

static void tree(int x, bool dry) {
    box(x - 1, GROUND - 12, 3, 12, rgb(110, 76, 50));
    if (dry) {  // flat-topped acacia
        DrawEllipse(x, GROUND - 15, 13, 4, rgb(108, 130, 64));
        DrawEllipse(x - 2, GROUND - 16, 9, 2, rgb(128, 150, 74));
        return;
    }
    Color leaf = rgb(70, 132, 68);
    DrawCircle(x, GROUND - 18, 7, shade(leaf, 0.85f));
    DrawCircle(x - 4, GROUND - 14, 5, leaf);
    DrawCircle(x + 4, GROUND - 14, 5, shade(leaf, 1.12f));
}

// --------------------------------------------------------------- places ---
static void drawHome(int cx, int level, bool lit) {
    const int g = GROUND;
    if (level <= 1) {  // mud hut with a thatched roof
        Color wall = rgb(176, 124, 80), thatch = rgb(200, 168, 96);
        box(cx - 16, g - 18, 32, 18, wall);
        box(cx - 16, g - 4, 32, 4, shade(wall, 0.82f));
        tri(cx - 21, g - 16, cx + 21, g - 16, cx, g - 31, thatch);
        for (int i = -19; i <= 19; i += 3) box(cx + i, g - 17, 1, 2, shade(thatch, 0.72f));
        door(cx - 4, g, 6, 11, rgb(70, 46, 32));
        window(cx + 8, g - 13, 4, 3, lit);
    } else if (level == 2) {  // brick house with a tin roof
        Color wall = rgb(166, 92, 64), tin = rgb(150, 156, 164);
        box(cx - 19, g - 22, 38, 22, wall);
        for (int y = g - 19; y < g; y += 4) box(cx - 19, y, 38, 1, shade(wall, 0.8f));
        box(cx - 22, g - 25, 44, 3, tin);
        for (int x = cx - 22; x < cx + 22; x += 3) box(x, g - 25, 1, 3, shade(tin, 1.18f));
        door(cx - 6, g, 7, 13, rgb(60, 84, 120));
        window(cx + 6, g - 16, 6, 5, lit);
    } else if (level == 3) {  // concrete house with a water tank on the roof
        Color wall = rgb(214, 196, 160);
        box(cx - 23, g - 26, 46, 26, wall);
        box(cx - 24, g - 29, 48, 3, shade(wall, 0.85f));
        box(cx + 8, g - 36, 9, 7, rgb(70, 120, 170));
        box(cx + 8, g - 36, 9, 1, rgb(110, 160, 210));
        door(cx, g, 8, 14, rgb(120, 70, 50));
        window(cx - 16, g - 20, 7, 6, lit);
        window(cx + 9, g - 20, 7, 6, lit);
    } else if (level == 4) {  // family house with a tiled roof
        Color wall = rgb(236, 222, 190), tile = rgb(168, 72, 56);
        box(cx + 12, g - 46, 6, 14, rgb(120, 80, 70));  // chimney
        box(cx - 25, g - 28, 50, 28, wall);
        tri(cx - 31, g - 27, cx + 31, g - 27, cx, g - 45, tile);
        door(cx, g, 8, 15, rgb(92, 120, 70));
        window(cx - 18, g - 21, 8, 7, lit);
        window(cx + 10, g - 21, 8, 7, lit);
    } else {  // two-storey house with a garden
        Color wall = rgb(244, 240, 232), slate = rgb(70, 78, 96);
        box(cx + 14, g - 62, 6, 14, rgb(150, 110, 100));  // chimney
        box(cx - 29, g - 44, 58, 44, wall);
        tri(cx - 35, g - 43, cx + 35, g - 43, cx, g - 63, slate);
        for (int row = 0; row < 2; ++row) {
            window(cx - 21, g - 38 + row * 17, 8, 8, lit);
            window(cx + 13, g - 38 + row * 17, 8, 8, lit);
        }
        window(cx - 4, g - 38, 8, 8, lit);
        door(cx, g, 9, 16, rgb(60, 70, 110));
        for (int s : {-1, 1}) {  // hedges
            box(cx + s * 38 - 6, g - 7, 12, 7, rgb(60, 120, 60));
            box(cx + s * 38 - 6, g - 7, 12, 1, rgb(96, 156, 84));
        }
    }
}

static void drawSchool(int cx, float t, bool lit) {
    const int g = GROUND;
    Color brick = rgb(180, 96, 70), trim = rgb(236, 226, 200);
    int fx = cx + 50;  // flag pole, with a plain flag that flutters
    box(fx, g - 42, 1, 42, rgb(200, 200, 205));
    int wave = (int)(t * 3) % 2;
    box(fx + 1, g - 42, 5, 5, kGold);
    box(fx + 6, g - 42 + wave, 4, 5, shade(kGold, 0.85f));
    box(cx - 7, g - 48, 14, 13, brick);  // bell tower with a clock
    tri(cx - 9, g - 47, cx + 9, g - 47, cx, g - 57, rgb(96, 62, 50));
    box(cx - 40, g - 32, 80, 32, brick);
    box(cx - 42, g - 35, 84, 3, trim);
    DrawCircle(cx, g - 42, 4, trim);
    box(cx, g - 45, 1, 3, kInk);
    box(cx, g - 42, 2, 1, kInk);
    for (int i = 0; i < 5; ++i)
        if (i != 2) window(cx - 33 + i * 15, g - 24, 6, 7, lit);
    door(cx, g, 12, 16, rgb(80, 60, 50));
    box(cx, g - 16, 1, 16, rgb(50, 40, 34));
}

static void drawUniversity(int cx, bool lit) {
    const int g = GROUND;
    Color stone = rgb(226, 220, 204), shadow = rgb(176, 168, 150);
    box(cx - 44, g - 4, 88, 4, shadow);  // steps
    box(cx - 40, g - 7, 80, 3, stone);
    box(cx - 38, g - 36, 76, 29, shadow);  // the hall behind the columns
    window(cx - 24, g - 26, 6, 8, lit);
    window(cx + 18, g - 26, 6, 8, lit);
    for (int i = 0; i < 6; ++i) {
        int x = cx - 37 + i * 14;
        box(x, g - 35, 5, 28, stone);
        box(x - 1, g - 35, 7, 2, stone);
        box(x + 4, g - 33, 1, 26, shade(stone, 0.88f));
    }
    box(cx - 42, g - 40, 84, 5, stone);
    tri(cx - 44, g - 39, cx + 44, g - 39, cx, g - 53, stone);
    tri(cx - 34, g - 41, cx + 34, g - 41, cx, g - 49, shadow);
    door(cx, g - 7, 8, 18, rgb(70, 54, 44));
}

static void drawField(int cx) {
    const int g = GROUND;
    Color wood = rgb(140, 96, 60);
    box(cx - 44, g - 14, 18, 14, wood);  // shed
    tri(cx - 47, g - 13, cx - 23, g - 13, cx - 35, g - 21, rgb(110, 74, 48));
    door(cx - 35, g, 5, 9, rgb(70, 48, 32));
    for (int i = 0; i < 9; ++i) {  // rows of grain
        int x = cx - 16 + i * 8, h = 6 + (i * 5) % 4;
        box(x, g - h, 2, h, rgb(70, 140, 60));
        box(x - 2, g - h + 2, 2, 1, rgb(96, 172, 72));
        box(x + 2, g - h + 3, 2, 1, rgb(96, 172, 72));
        box(x, g - h - 2, 2, 2, rgb(220, 190, 90));
    }
    for (int x = cx - 20; x <= cx + 58; x += 8) box(x, g - 6, 1, 6, wood);  // fence
    box(cx - 20, g - 4, 79, 1, wood);
}

static void drawShop(int cx, bool lit) {
    const int g = GROUND;
    Color wall = rgb(96, 150, 150), red = rgb(200, 70, 60);
    box(cx - 26, g - 30, 52, 30, wall);
    box(cx - 28, g - 33, 56, 3, shade(wall, 0.8f));
    box(cx - 20, g - 19, 40, 9, lit ? rgb(252, 214, 120) : rgb(60, 90, 110));  // shop window
    for (int i = 0; i < 14; ++i) box(cx - 28 + i * 4, g - 27, 4, 6, i % 2 ? rgb(240, 236, 220) : red);
    box(cx - 28, g - 21, 56, 1, shade(red, 0.7f));
    box(cx - 22, g - 10, 44, 10, rgb(130, 90, 60));  // counter with goods on it
    box(cx - 22, g - 10, 44, 1, rgb(170, 120, 80));
    const Color goods[] = {rgb(230, 130, 60), rgb(120, 190, 80), rgb(220, 70, 60), rgb(240, 200, 80)};
    for (int i = 0; i < 10; ++i) box(cx - 20 + i * 4, g - 13, 3, 3, goods[i % 4]);
}

static void drawSite(int cx, float t) {
    const int g = GROUND;
    Color concrete = rgb(176, 176, 172), wood = rgb(176, 130, 70), yellow = rgb(230, 180, 50);
    int mx = cx + 42;  // crane
    box(mx, g - 74, 3, 74, yellow);
    for (int y = g - 72; y < g; y += 4) box(mx, y, 3, 1, shade(yellow, 0.8f));
    box(mx - 52, g - 74, 68, 2, yellow);
    box(mx + 10, g - 72, 6, 4, rgb(90, 90, 96));
    int hookX = mx - 30 + (int)std::lround(std::sin(t * 0.8f) * 2.0f);
    box(hookX, g - 72, 1, 30, rgb(60, 60, 60));
    box(hookX - 3, g - 42, 7, 4, rgb(170, 100, 60));
    for (int c = 0; c < 4; ++c) box(cx - 32 + c * 16, g - 34, 3, 34, concrete);  // concrete frame
    for (int f = 0; f < 3; ++f) box(cx - 34, g - 2 - f * 16, 56, 2, concrete);
    for (int x = cx - 38; x <= cx + 24; x += 10) box(x, g - 40, 1, 40, wood);  // scaffolding
    for (int y = g - 38; y < g; y += 9) box(cx - 38, y, 63, 1, wood);
    for (int i = 0; i < 3; ++i) box(cx + 26 + i * 2, g - 3 - i * 3, 12 - i * 4, 3, rgb(170, 90, 60));  // bricks
}

static void drawBus(int cx, bool lit) {
    const int g = GROUND;
    box(cx + 42, g - 30, 1, 30, rgb(120, 120, 130));  // bus stop
    box(cx + 38, g - 35, 9, 6, rgb(60, 110, 190));
    box(cx + 40, g - 33, 5, 1, rgb(230, 230, 240));
    int bx = cx - 34, by = g - 19;
    Color paint = rgb(226, 176, 54);
    box(bx, by, 64, 16, paint);
    box(bx, by, 64, 1, shade(paint, 1.15f));
    box(bx, by + 11, 64, 2, rgb(200, 80, 50));
    for (int i = 0; i < 6; ++i) window(bx + 4 + i * 9, by + 3, 6, 5, lit);
    box(bx + 59, by + 3, 4, 12, rgb(80, 100, 120));
    for (int wx : {bx + 12, bx + 50}) {
        DrawCircle(wx, g - 2, 3, kInk);
        DrawCircle(wx, g - 2, 1, rgb(150, 150, 150));
    }
}

static void drawFactory(int cx, float t, bool lit) {
    const int g = GROUND;
    Color wall = rgb(120, 130, 150), roofc = rgb(80, 86, 104);
    for (int k = 0; k < 2; ++k) {  // chimneys, with smoke drifting up
        int x = cx + 14 + k * 12;
        box(x, g - 58, 5, 32, rgb(150, 90, 70));
        box(x, g - 54, 5, 2, rgb(230, 230, 230));
        for (int i = 0; i < 4; ++i) {
            float age = std::fmod(t * 0.35f + i * 0.25f + k * 0.13f, 1.0f);
            DrawCircle(x + 2 + (int)(age * 10), g - 61 - (int)(age * 26), 2 + age * 4,
                       faded(rgb(214, 214, 220), 0.8f * (1 - age)));
        }
    }
    box(cx - 38, g - 26, 76, 26, wall);
    for (int i = 0; i < 4; ++i) {  // saw-tooth roof
        int x = cx - 38 + i * 19;
        tri(x, g - 26, x + 19, g - 26, x + 19, g - 36, roofc);
        box(x + 18, g - 36, 1, 10, rgb(150, 190, 220));
    }
    for (int i = 0; i < 3; ++i) window(cx + 6 + i * 10, g - 19, 6, 5, lit);
    box(cx - 30, g - 18, 22, 18, rgb(70, 76, 90));  // loading door
    for (int y = g - 16; y < g; y += 3) box(cx - 30, y, 22, 1, rgb(90, 96, 112));
}

static void drawOffice(int cx, float t, bool lit, unsigned seed) {
    const int g = GROUND;
    Color glass = rgb(92, 124, 156), frame = rgb(60, 72, 92);
    box(cx, g - 92, 1, 12, rgb(170, 170, 180));  // antenna with a blinking light
    if ((int)(t * 2) % 2) box(cx, g - 93, 1, 1, rgb(240, 60, 50));
    box(cx - 22, g - 80, 44, 80, frame);
    for (int r = 0; r < 11; ++r)
        for (int c = 0; c < 6; ++c) {
            bool on = lit && hash3(seed, (unsigned)r, (unsigned)c) % 3 != 0;
            box(cx - 19 + c * 7, g - 76 + r * 6, 5, 4, on ? rgb(252, 214, 120) : glass);
        }
    box(cx - 10, g - 12, 20, 2, frame);
    box(cx - 8, g - 10, 16, 10, rgb(40, 48, 60));
}

static void drawClinic(int cx, bool lit) {
    const int g = GROUND;
    Color wall = rgb(240, 240, 236), trim = rgb(110, 170, 160), cross = rgb(60, 170, 90);
    box(cx - 32, g - 34, 64, 34, wall);
    box(cx - 33, g - 36, 66, 2, trim);
    box(cx - 2, g - 32, 4, 10, cross);
    box(cx - 5, g - 29, 10, 4, cross);
    for (int i : {-26, -16, 10, 20}) window(cx + i, g - 26, 6, 6, lit);
    box(cx - 9, g - 16, 18, 2, trim);
    door(cx, g, 12, 13, rgb(120, 170, 190));
}

static void drawLab(int cx, bool lit) {
    const int g = GROUND;
    Color wall = rgb(200, 204, 214);
    DrawCircle(cx + 14, g - 30, 12, rgb(222, 226, 234));  // observatory dome
    box(cx + 13, g - 42, 3, 10, rgb(40, 50, 70));
    box(cx - 28, g - 30, 56, 30, wall);
    box(cx - 29, g - 32, 58, 2, rgb(150, 156, 170));
    for (int i : {-22, -10, 14}) window(cx + i, g - 22, 7, 7, lit);
    door(cx + 4, g, 8, 13, rgb(70, 90, 120));
}

static void drawGrave(int cx) {
    const int g = FEET;
    Color stone = rgb(150, 150, 162);
    DrawEllipse(cx - 20, GROUND - 22, 4, 20, rgb(36, 70, 52));  // cypress
    box(cx - 21, GROUND - 3, 2, 3, rgb(80, 60, 44));
    box(cx - 12, g - 2, 24, 3, rgb(84, 64, 50));  // mound
    box(cx - 10, g - 4, 20, 2, rgb(96, 74, 56));
    box(cx - 5, g - 16, 10, 13, stone);
    DrawCircle(cx, g - 16, 5, stone);
    box(cx - 3, g - 14, 6, 1, shade(stone, 0.7f));
    box(cx - 2, g - 11, 4, 1, shade(stone, 0.7f));
    const Color flowers[] = {rgb(240, 120, 140), rgb(250, 220, 110), rgb(170, 140, 240)};
    for (int i = 0; i < 3; ++i) {
        box(cx - 10 + i * 3, g - 6, 1, 3, rgb(60, 130, 60));
        box(cx - 10 + i * 3, g - 7, 1, 1, flowers[i]);
    }
}

static void drawPlace(const Game& g, Place place, bool lit) {
    const int cx = HOUSE_X;
    const float t = g.time;
    switch (place) {
        case Place::Home: drawHome(cx, homeLevel(g.life), lit); break;
        case Place::School: drawSchool(cx, t, lit); break;
        case Place::University: drawUniversity(cx, lit); break;
        case Place::Field: drawField(cx); break;
        case Place::Shop: drawShop(cx, lit); break;
        case Place::Site: drawSite(cx, t); break;
        case Place::Mansion: drawHome(cx, 5, lit); break;
        case Place::Bus: drawBus(cx, lit); break;
        case Place::Factory: drawFactory(cx, t, lit); break;
        case Place::Office: drawOffice(cx, t, lit, g.life.seed()); break;
        case Place::Clinic: drawClinic(cx, lit); break;
        case Place::Lab: drawLab(cx, lit); break;
        case Place::Grave: drawGrave(GRAVE_X); break;
    }
}

// --------------------------------------------------------------- people ---
struct Build {
    int head, bodyW, bodyH, legH, limbW;
};

static Build buildFor(int age) {
    if (age < 8) return {5, 4, 5, 4, 1};
    if (age < 13) return {5, 4, 7, 6, 1};
    if (age < 17) return {6, 5, 8, 7, 2};
    return {6, 6, 9, 8, 2};
}

// A side-on person standing on `feet`, facing dir (+1 right, -1 left).
static void drawPerson(int x, int feet, const Look& lk, int age, float phase, int dir, bool moving) {
    const Build b = buildFor(age);
    const bool old = age >= 65;
    const int swing = moving ? (int)std::lround(std::sin(phase) * (b.legH >= 7 ? 2.0f : 1.0f)) : 0;
    const int legTop = feet - b.legH, bodyTop = legTop - b.bodyH;
    const int lean = old ? dir : 0;
    const Color hair = old ? mix(lk.hair, rgb(226, 226, 226), 0.8f) : lk.hair;
    const int lx = x - b.limbW / 2;

    // legs: thigh shifts half as far as the shin, which gives a simple stride
    for (int s : {-1, 1}) {
        int off = swing * s * dir;
        Color c = s < 0 ? shade(lk.pants, 0.75f) : lk.pants;
        box(lx + off / 2, legTop, b.limbW, b.legH / 2, c);
        box(lx + off, legTop + b.legH / 2, b.limbW, b.legH - b.legH / 2, c);
        box(lx + off + (dir > 0 ? 0 : -1), feet - 1, b.limbW + 1, 1, kInk);  // shoe
    }
    // body, with the back arm behind it and the front arm in front
    const int armLen = b.bodyH - 1, upper = armLen / 2;
    box(lx + lean - swing * dir / 2, bodyTop + 1 + upper, b.limbW, armLen - upper, shade(lk.skin, 0.8f));
    box(x - b.bodyW / 2 + lean, bodyTop, b.bodyW, b.bodyH, lk.shirt);
    box(x - b.bodyW / 2 + lean, bodyTop + b.bodyH - 1, b.bodyW, 1, shade(lk.shirt, 0.8f));
    box(lx + lean, bodyTop + 1, b.limbW, upper, shade(lk.shirt, 0.88f));
    box(lx + lean + swing * dir / 2, bodyTop + 1 + upper, b.limbW, armLen - upper, lk.skin);
    // head and hair; the eye is on the side you face
    const int hx = x - b.head / 2 + lean + (old ? dir : 0), hy = bodyTop - b.head + (old ? 1 : 0);
    box(hx, hy, b.head, b.head, lk.skin);
    box(hx, hy, b.head, b.head >= 6 ? 2 : 1, hair);
    const int back = dir > 0 ? hx : hx + b.head - (b.head >= 6 ? 2 : 1);
    box(back, hy, b.head >= 6 ? 2 : 1, lk.longHair ? b.head + 3 : b.head / 2 + 1, hair);
    box(dir > 0 ? hx + b.head - 2 : hx + 1, hy + b.head / 2 - 1, 1, 1, kInk);
    if (old)  // walking stick
        box(x + dir * (b.bodyW / 2 + 2), bodyTop + 4, 1, feet - bodyTop - 4, rgb(120, 84, 52));
}

static void drawCradle(int x, int feet, const Look& baby, float t) {
    const int rock = (int)std::lround(std::sin(t * 2.5f));
    const Color wood = rgb(150, 100, 60), dark = shade(wood, 0.7f);
    box(x - 9, feet - 1, 18, 1, dark);  // rocker
    box(x - 7, feet - 3, 1, 2, dark);
    box(x + 6, feet - 3, 1, 2, dark);
    box(x + 3 + rock, feet - 12, 6, 5, wood);  // hood
    box(x + 3 + rock, feet - 12, 6, 1, shade(wood, 1.2f));
    box(x - 6 + rock, feet - 11, 4, 4, baby.skin);  // the baby, tucked in
    box(x - 6 + rock, feet - 11, 4, 1, baby.hair);
    box(x - 3 + rock, feet - 9, 1, 1, kInk);
    box(x - 2 + rock, feet - 9, 8, 3, rgb(240, 236, 224));  // blanket
    box(x - 8 + rock, feet - 7, 17, 4, wood);  // basket
    box(x - 8 + rock, feet - 7, 17, 1, shade(wood, 1.2f));
}

static void drawPram(int x, int feet, const Look& baby, int dir) {
    const Color body = rgb(90, 110, 150);
    box(x - 5, feet - 9, 10, 5, body);
    box(x + (dir > 0 ? 1 : -5), feet - 12, 4, 3, body);  // hood
    box(x - 3 * dir - 1, feet - 8, 3, 2, baby.skin);
    box(x - (dir > 0 ? 8 : -5), feet - 12, 1, 4, kInk);  // handle
    DrawCircle(x - 3, feet - 2, 2, kInk);
    DrawCircle(x + 3, feet - 2, 2, kInk);
}

static void drawPeople(const Game& g) {
    const Life& L = g.life;
    const Person& p = L.person();
    const World& w = g.world;

    if (!p.alive) {  // family at the graveside
        int x = GRAVE_X + 20;
        if (p.married) {
            drawPerson(x, FEET, w.spouse, p.age, 0, -1, false);
            x += 10;
        }
        for (size_t i = 0; i < w.kids.size() && i < 5; ++i, x += 9)
            drawPerson(x, FEET, w.kids[i], p.age - w.kidBornAt[i], 0, -1, false);
        return;
    }
    if (p.age < 3) {  // a baby in a cradle, parents watching
        drawPerson(HOUSE_X + 28, FEET, w.mother, p.age + 27, 0, 1, false);
        drawCradle(HOUSE_X + 44, FEET, w.me, g.time);
        drawPerson(HOUSE_X + 61, FEET, w.father, p.age + 30, 0, -1, false);
        return;
    }
    if (placeFor(L) == Place::Home && p.age < 18) {
        drawPerson(HOUSE_X + 28, FEET, w.mother, p.age + 27, 0, 1, false);
        drawPerson(HOUSE_X + 40, FEET, w.father, p.age + 30, 0, 1, false);
    }

    const int x = (int)std::lround(w.x), dir = w.dir > 0 ? 1 : -1;
    const bool moving = !g.paused;
    int behind = 0;  // children follow on the left; babies ride in a pram
    for (size_t i = 0; i < w.kids.size() && behind < 4; ++i) {
        int kidAge = p.age - w.kidBornAt[i];
        if (kidAge >= 25) continue;  // grown up and moved out
        int kx = x - 11 - behind * 9;
        if (kidAge < 3) drawPram(kx, FEET, w.kids[i], dir);
        else drawPerson(kx, FEET, w.kids[i], kidAge, w.walk + 1.3f * (float)(i + 1), dir, moving);
        ++behind;
    }
    drawPerson(x, FEET, w.me, p.age, w.walk, dir, moving);
    if (p.married) drawPerson(x + 11, FEET, w.spouse, p.age, w.walk + 0.7f, dir, moving);
}

// ------------------------------------------------------------------ sky ---
struct SkyKey {
    float t;
    Color top, bottom;
};
// Your life as one day: dawn at birth, noon in your prime, dusk near the end.
static const SkyKey kSky[] = {
    {0.00f, rgb(40, 44, 96), rgb(236, 150, 120)},  {0.18f, rgb(78, 128, 196), rgb(196, 220, 236)},
    {0.50f, rgb(64, 140, 214), rgb(176, 214, 240)}, {0.78f, rgb(86, 112, 176), rgb(238, 196, 140)},
    {0.92f, rgb(72, 54, 112), rgb(244, 132, 86)},   {1.00f, rgb(34, 30, 72), rgb(148, 78, 110)},
};

static void skyAt(float t, float night, Color& top, Color& bottom) {
    t = std::clamp(t, 0.0f, 1.0f);
    size_t i = 0;
    while (i + 2 < std::size(kSky) && t > kSky[i + 1].t) ++i;
    float f = (t - kSky[i].t) / (kSky[i + 1].t - kSky[i].t);
    top = mix(mix(kSky[i].top, kSky[i + 1].top, f), rgb(10, 12, 30), night);
    bottom = mix(mix(kSky[i].bottom, kSky[i + 1].bottom, f), rgb(34, 36, 72), night);
}

static void drawWorld(const Game& g) {
    const World& w = g.world;
    const Life& L = g.life;
    const float t = w.sky, night = w.night;
    Color top, bottom;
    skyAt(t, night, top, bottom);
    DrawRectangleGradientV(0, 0, SW, GROUND, top, bottom);

    float starsOn = std::max(night, std::clamp((t - 0.9f) * 6.0f, 0.0f, 0.6f));
    for (size_t i = 0; i < w.stars.size() && starsOn > 0; ++i) {
        float twinkle = 0.55f + 0.45f * std::sin(g.time * 2.0f + (float)i);
        box((int)w.stars[i].x, (int)w.stars[i].y, 1, 1, faded(rgb(240, 240, 255), starsOn * twinkle));
    }
    // the sun crosses the sky once over a whole life, and sets when it ends
    if (const float sunUp = 1 - std::min(1.0f, night * 2.5f); sunUp > 0) {
        float sx = 44 + t * 244, sy = 106 - std::sin(t * PI) * 70;
        Color sun = mix(rgb(255, 160, 90), rgb(255, 244, 200), std::sin(t * PI));
        DrawCircle((int)sx, (int)sy, 11, faded(sun, 0.18f * sunUp));
        DrawCircle((int)sx, (int)sy, 8, faded(sun, 0.3f * sunUp));
        DrawCircle((int)sx, (int)sy, 6, faded(sun, sunUp));
    }
    if (night > 0) {  // crescent moon
        DrawCircle(128, 34, 6, faded(rgb(236, 236, 214), night));
        DrawCircle(131, 32, 5, mix(top, bottom, 32.0f / GROUND));  // sky colour, to cut the crescent
    }
    Color cloud = faded(mix(rgb(250, 250, 255), bottom, 0.35f), 0.9f * (1 - night * 0.7f));
    for (int i = 0; i < 4; ++i) {
        int x = (int)std::fmod(i * 97.0f + g.time * (2.0f + i * 0.7f), SW + 60.0f) - 40;
        int y = 40 + (i * 23) % 28;
        box(x, y + 3, 26, 4, cloud);
        box(x + 4, y, 10, 4, cloud);
        box(x + 12, y - 2, 9, 5, cloud);
    }

    const int wealth = L.country().wealth;
    const Place place = placeFor(L);
    const float lightsOn = std::max(night, std::clamp((t - 0.82f) * 8.0f, 0.0f, 1.0f));
    if (wealth >= 3 && place != Place::Field) {  // distant city
        Color far = mix(bottom, rgb(40, 44, 70), 0.45f);
        for (size_t i = 0; i < w.skyline.size(); ++i) {
            const Rectangle& b = w.skyline[i];
            box((int)b.x, (int)b.y, (int)b.width, (int)b.height, far);
            if (lightsOn <= 0) continue;
            for (int y = (int)b.y + 2; y < GROUND - 2; y += 4)
                for (int x = (int)b.x + 2; x < (int)(b.x + b.width) - 2; x += 3)
                    if (hash3((unsigned)i, (unsigned)x, (unsigned)y) % 4 == 0)
                        box(x, y, 1, 2, faded(rgb(250, 210, 120), lightsOn));
        }
    } else {  // countryside
        Color hill = mix(bottom, w.dry ? rgb(172, 130, 86) : rgb(60, 108, 68), 0.7f);
        for (const Rectangle& b : w.hills)
            DrawCircle((int)(b.x + b.width / 2), GROUND + (int)(b.width * 0.55f), b.width, hill);
    }

    // ground and road; roads get better with the country's wealth
    const float dark = 1 - night * 0.5f;
    const Color soil = w.dry ? rgb(206, 170, 112) : rgb(96, 150, 74);
    DrawRectangleGradientV(0, GROUND, SW, SH - GROUND, shade(soil, dark), shade(soil, dark * 0.72f));
    box(0, GROUND, SW, 1, shade(soil, 1.12f * dark));
    for (unsigned i = 0; i < 70; ++i) {  // tufts of grass, or pebbles on dry ground
        unsigned h = hash3(i, 7, 11);
        int x = (int)(h % SW), y = FEET + 9 + (int)((h >> 9) % (SH - FEET - 10));
        Color c = shade(soil, (w.dry ? 0.8f : 1.2f) * dark);
        box(x, y, w.dry ? 2 : 1, 1, c);
        if (!w.dry) box(x + 1, y - 1, 1, 1, c);
        if (!w.dry && h % 9 == 0) box(x + 1, y - 2, 1, 1, shade(h % 2 ? rgb(244, 220, 120) : rgb(236, 140, 160), dark));
    }
    const int roadY = FEET + 2;
    if (wealth <= 2) {
        box(0, roadY, SW, 6, shade(rgb(150, 112, 72), 1 - night * 0.5f));
        for (int x = 3; x < SW; x += 11) box(x, roadY + 2 + (x % 3), 2, 1, shade(rgb(120, 88, 56), 1 - night * 0.5f));
    } else {
        box(0, roadY - 1, SW, 1, shade(rgb(176, 176, 180), 1 - night * 0.5f));
        box(0, roadY, SW, 6, shade(wealth >= 4 ? rgb(58, 58, 66) : rgb(86, 86, 92), 1 - night * 0.4f));
        if (wealth >= 4)
            for (int x = 0; x < SW; x += 16) box(x, roadY + 3, 8, 1, rgb(220, 220, 200));
    }

    const bool lit = lightsOn > 0.5f;
    if (place != Place::Grave) {
        tree(16, w.dry);
        if (!w.dry) tree(304, false);
    }
    drawPlace(g, place, lit);
    drawPeople(g);
}

// ============================================================ interface ===
static void panel(Rectangle r, float a = 1) {
    DrawRectangleRec(r, faded(kPanel, a));
    DrawRectangleLinesEx({r.x + 4, r.y + 4, r.width - 8, r.height - 8}, 2, faded(kGold, a * 0.85f));
}

static void textCentered(const string& s, float cx, float y, int size, Color c) {
    DrawText(s.c_str(), (int)(cx - MeasureText(s.c_str(), size) / 2.0f), (int)y, size, c);
}

// Break text into lines no wider than maxW, between words where possible.
static std::vector<string> wrap(const string& s, int size, int maxW) {
    auto fits = [&](const string& t) { return MeasureText(t.c_str(), size) <= maxW; };
    std::vector<string> lines;
    string line;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(' ', i);
        if (j == string::npos) j = s.size();
        string word = s.substr(i, j - i);
        i = j + 1;
        string trial = line.empty() ? word : line + " " + word;
        if (fits(trial)) {
            line = trial;
            continue;
        }
        if (!line.empty()) lines.push_back(line);
        while (word.size() > 1 && !fits(word)) {  // a word wider than a whole line gets cut
            size_t n = word.size() - 1;
            while (n > 1 && !fits(word.substr(0, n))) --n;
            while (n > 1 && (word[n] & 0xC0) == 0x80) --n;  // not inside a UTF-8 character
            lines.push_back(word.substr(0, n));
            word.erase(0, n);
        }
        line = word;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

// An immediate-mode button: draws itself and says whether it was clicked.
static bool button(Rectangle r, const string& label, Vector2 mouse, bool on = false, bool alignLeft = false) {
    const bool hover = CheckCollisionPointRec(mouse, r);
    DrawRectangleRec(r, on ? kGold : hover ? rgb(62, 66, 100) : rgb(34, 36, 58));
    DrawRectangleLinesEx(r, 2, on || hover ? kGold : rgb(96, 98, 132));
    const int size = 20, tw = MeasureText(label.c_str(), size);
    const float tx = alignLeft ? r.x + 18 : r.x + (r.width - tw) / 2;
    DrawText(label.c_str(), (int)tx, (int)(r.y + (r.height - size) / 2), size, on ? kInk : kText);
    return hover && IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
}

static void bar(float x, float y, float w, int value, Color c) {
    DrawRectangle((int)x, (int)y, (int)w, 14, rgb(40, 42, 64));
    DrawRectangle((int)x, (int)y, (int)(w * std::clamp(value, 0, 100) / 100.0f), 14, c);
    DrawRectangleLinesEx({x, y, w, 14}, 1, rgb(90, 92, 126));
}

static string capitalized(string s) {
    if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
    return s;
}

static string stageLabel(const Life& L) {
    const Person& p = L.person();
    if (p.retired) return "Retired " + p.job;
    switch (placeFor(L)) {
        case Place::Home:
            if (p.age < 3) return "Baby";
            if (p.age <= 6) return "Little child";
            return p.edu == 0 ? "Helping at home" : "Out of school";
        case Place::School:
            if (p.job == "teacher" && p.age >= p.workStart) return "Teacher";
            return p.edu >= 2 ? "Secondary school" : "Primary school";
        case Place::University: return "University";
        default: return capitalized(p.job);
    }
}

// What the player clicked or pressed this frame.
struct Input {
    Vector2 mouse{};
    int choose = -1, speed = -1;
    bool begin = false, pause = false, again = false, quit = false;
};

static void drawHud(const Game& g) {
    const Life& L = g.life;
    const Person& p = L.person();
    panel({16, 16, 460, 108});
    const string age = "Age " + std::to_string(p.age);
    DrawText(age.c_str(), 38, 30, 40, kGold);
    DrawText(stageLabel(L).c_str(), 38 + MeasureText(age.c_str(), 40) + 18, 44, 20, kText);
    const string where = L.country().name + ", family income " + std::to_string(L.parentIncome()) + "/5";
    DrawText(where.c_str(), 38, 76, 20, kDim);
    string fam;
    if (p.age < 18) fam = "Lives with parents";
    else fam = string(p.married ? "Married" : "Single") + ", " +
               (p.kids == 0 ? "no children" : std::to_string(p.kids) + (p.kids == 1 ? " child" : " children"));
    DrawText(fam.c_str(), 38, 98, 20, kDim);

    const float px = W - 16 - 460;
    panel({px, 16, 460, 108});
    struct Row { const char* name; int value; Color color; };
    const Row rows[] = {{"Health", p.health, mix(kBad, kGood, p.health / 100.0f)},
                        {"Smarts", p.smarts, rgb(110, 160, 236)},
                        {"Happiness", p.happy, kGold}};
    for (int i = 0; i < 3; ++i) {
        float y = 30 + i * 22.0f;
        DrawText(rows[i].name, (int)px + 26, (int)y - 2, 20, kText);
        bar(px + 160, y, 220, rows[i].value, rows[i].color);
        DrawText(std::to_string(rows[i].value).c_str(), (int)px + 396, (int)y - 2, 20, kDim);
    }
    DrawText("Savings", (int)px + 26, 94, 20, kText);
    DrawText(std::to_string(p.money).c_str(), (int)px + 160, 94, 20, p.money < 0 ? kBad : kGood);
}

static void drawStory(const Game& g) {
    const Rectangle r{16, 568, 876, 136};
    panel(r);
    struct Line { string age, text; Color c; };
    std::vector<Line> lines;  // newest last, at most 4 lines on screen
    const auto& story = g.life.story();
    for (size_t i = story.size(); i-- > 0 && lines.size() < 4;) {
        auto parts = wrap(story[i].text, 20, (int)r.width - 150);
        for (size_t k = parts.size(); k-- > 0 && lines.size() < 4;)
            lines.insert(lines.begin(), Line{k == 0 ? "Age " + std::to_string(story[i].age) : "", parts[k],
                                             toneColor(story[i].tone)});
    }
    if (lines.empty()) lines.push_back({"", "Your story begins...", kDim});
    for (size_t i = 0; i < lines.size(); ++i) {
        float y = r.y + 20 + i * 26.0f;
        DrawText(lines[i].age.c_str(), (int)r.x + 24, (int)y, 20, kDim);
        DrawText(lines[i].text.c_str(), (int)r.x + 118, (int)y, 20, lines[i].c);
    }
}

static void drawSpeed(const Game& g, Input& in, bool withChat) {
    const Rectangle r{908, 568, 356, 136};
    panel(r);
    DrawText(g.paused ? "PAUSED" : "SPEED", (int)r.x + 24, (int)r.y + 18, 20, g.paused ? kGold : kDim);
    if (button({r.x + 24, r.y + 48, 56, 40}, "II", in.mouse, g.paused)) in.pause = true;
    for (int i = 0; i < kSpeeds; ++i)
        if (button({r.x + 88 + i * 62.0f, r.y + 48, 56, 40}, kSpeedNames[i], in.mouse, !g.paused && g.speed == i))
            in.speed = i;
    DrawText(withChat ? "Space pause   T chat" : "Space pause   < > speed", (int)r.x + 24, (int)r.y + 100, 20, kDim);
}

// Pop-ups and dialogs centre on the space the chat column leaves free.
static void drawToast(const Game& g, float cx) {
    if (g.toast.empty() || g.toastAge > 2.6f) return;
    float a = std::min(1.0f, (2.6f - g.toastAge) / 0.5f);
    int tw = MeasureText(g.toast.c_str(), 20);
    Rectangle r{cx - tw / 2.0f - 20, 146, tw + 40.0f, 40};
    DrawRectangleRec(r, faded(kPanel, a));
    DrawRectangleLinesEx(r, 2, faded(toneColor(g.toastTone), a * 0.8f));
    textCentered(g.toast, cx, r.y + 10, 20, faded(toneColor(g.toastTone), a));
}

static void drawChoice(const Game& g, Input& in, float cx) {
    const auto& c = g.life.choice();
    DrawRectangle(0, 0, W, H, faded(BLACK, 0.35f));
    const auto question = wrap(c.question, 30, 560);
    const float h = 88 + question.size() * 38.0f + c.options.size() * 54.0f + 44;
    const Rectangle r{cx - 320, (H - h) / 2 - 30, 640, h};
    panel(r);
    textCentered("A CHOICE AT AGE " + std::to_string(g.life.person().age), cx, r.y + 26, 20, kGold);
    float y = r.y + 62;
    for (const auto& line : question) {
        textCentered(line, cx, y, 30, kText);
        y += 38;
    }
    y += 14;
    for (size_t i = 0; i < c.options.size(); ++i, y += 54)
        if (button({r.x + 40, y, 560, 44}, std::to_string(i + 1) + "   " + c.options[i], in.mouse, false, true))
            in.choose = (int)i;
    textCentered("Click, or press the number", cx, y + 6, 20, kDim);
}

static void drawBirth(const Game& g, Input& in) {
    const Life& L = g.life;
    const float a = std::min(1.0f, g.screenTime / 0.6f);
    const Rectangle r{W - 16 - 600, 160, 600, 360};
    panel(r, a);
    const float cx = r.x + r.width / 2;
    textCentered("ETERNAL DANCE", cx, r.y + 26, 20, faded(kDim, a));
    textCentered("YOU ARE BORN", cx, r.y + 58, 40, faded(kGold, a));
    textCentered("in " + L.country().name, cx, r.y + 108, 30, faded(kText, a));
    textCentered("Your mother is " + life::withArticle(L.mother()) + ".", cx, r.y + 158, 20, faded(kText, a));
    textCentered("Your father is " + life::withArticle(L.father()) + ".", cx, r.y + 184, 20, faded(kText, a));
    const string income = "Family income";
    const float ix = cx - 130;
    DrawText(income.c_str(), (int)ix, (int)r.y + 222, 20, faded(kDim, a));
    for (int i = 0; i < 5; ++i)
        DrawRectangle((int)ix + 170 + i * 20, (int)r.y + 223, 14, 14,
                      faded(i < L.parentIncome() ? kGold : rgb(60, 62, 90), a));
    if (button({cx - 130, r.y + 266, 260, 48}, "Begin life", in.mouse)) in.begin = true;
    const string seed = "seed " + std::to_string(L.seed());
    DrawText(seed.c_str(), (int)r.x + 24, (int)(r.y + r.height - 34), 20, faded(rgb(90, 92, 120), a));
}

static void drawDeath(const Game& g, Input& in) {
    const Life& L = g.life;
    const Person& p = L.person();
    const float a = std::clamp((g.screenTime - 0.8f) / 1.2f, 0.0f, 1.0f);
    if (a <= 0) return;
    const auto cause = wrap("You died of " + L.causeOfDeath() + " at age " + std::to_string(p.age) + ".", 20, 560);
    const std::vector<string> lived = {
        "Life expectancy where you were born: about " + std::to_string(L.country().lifeExp) + ".",
        "You lived " + std::to_string(p.age) + "."};
    const float h = 80 + cause.size() * 26.0f + 18 + 7 * 30 + 12 + lived.size() * 26.0f + 26 + 48 + 62;
    const Rectangle r{W - 16 - 640, (H - h) / 2, 640, h};
    panel(r, a);
    const float cx = r.x + r.width / 2;
    textCentered("YOU DIED", cx, r.y + 28, 40, faded(kBad, a));
    float y = r.y + 80;
    for (const auto& line : cause) {
        textCentered(line, cx, y, 20, faded(kText, a));
        y += 26;
    }
    y += 18;
    const string family = string(p.married ? "married" : "never married") + ", " + std::to_string(p.kids) +
                          (p.kids == 1 ? " child" : " children");
    const std::pair<const char*, string> rows[] = {
        {"Born in", L.country().name + " (family income " + std::to_string(L.parentIncome()) + "/5)"},
        {"Education", life::kEduNames[p.edu]},
        {"Career", p.job},
        {"Family", family},
        {"Savings", std::to_string(p.money)},
        {"Happiness", std::to_string(p.happy) + "/100"},
        {"Life score", std::to_string(L.score())},
    };
    for (const auto& [name, value] : rows) {
        DrawText(name, (int)r.x + 64, (int)y, 20, faded(kDim, a));
        DrawText(value.c_str(), (int)r.x + 220, (int)y, 20, faded(string(name) == "Life score" ? kGold : kText, a));
        y += 30;
    }
    y += 12;
    for (const auto& line : lived) {
        textCentered(line, cx, y, 20, faded(kDim, a));
        y += 26;
    }
    const float by = y + 26;
    if (button({cx - 270, by, 300, 48}, "Live another life", in.mouse)) in.again = true;
    if (button({cx + 50, by, 220, 48}, "Quit", in.mouse)) in.quit = true;
    const string seed = "seed " + std::to_string(L.seed());
    DrawText(seed.c_str(), (int)r.x + 24, (int)(r.y + r.height - 38), 20, faded(rgb(90, 92, 120), a));
}

// ================================================================== chat ===
// The chat column: who is online, the latest messages, and a box to type in.

static bool chatShown(const ChatView& c, const Game& g) { return c.client && c.open && g.screen != Screen::Birth; }

static Rectangle chatRect(const Game& g) {
    // beside the world while living; top left at the end, clear of the life summary
    return g.screen == Screen::Dead ? Rectangle{16, 16, 420, 380} : Rectangle{908, 136, 356, 420};
}

// The middle of the space the chat column leaves free, for pop-ups and choices.
static float freeCentre(const ChatView& c, const Game& g) {
    return chatShown(c, g) && g.screen == Screen::Living ? (16 + 892) / 2.0f : W / 2.0f;
}

// The tag that goes with everything you say, like "23, Kenya".
static string lifeTag(const Game& g) {
    const Person& p = g.life.person();
    const string& where = g.life.country().name;
    if (g.screen == Screen::Birth) return "newborn, " + where;
    if (!p.alive) return "died at " + std::to_string(p.age) + ", " + where;
    return std::to_string(p.age) + ", " + where;
}

static Color nameColor(const string& name) {
    static const Color colors[] = {rgb(232, 180, 70),  rgb(110, 200, 220), rgb(236, 140, 170),
                                   rgb(150, 206, 110), rgb(240, 150, 90),  rgb(176, 156, 240)};
    unsigned h = 2166136261u;
    for (unsigned char ch : name) h = (h ^ ch) * 16777619u;
    return colors[h % std::size(colors)];
}

static void note(ChatView& c, chat::Message::Kind kind, string text) { c.log.push_back({kind, "", "", std::move(text)}); }

static string trimmed(const string& s) {
    const size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == string::npos ? "" : s.substr(a, b - a + 1);
}

static void startTyping(ChatView& c) {
    c.open = c.chosen = c.typing = true;
    c.unread = 0;
    while (GetCharPressed() > 0) {}  // forget the T that opened the box
}

// Enter was pressed: send the line, or carry out a /command.
static void submit(ChatView& c) {
    using Kind = chat::Message::Kind;
    const string text = trimmed(c.input);
    c.input.clear();
    if (text == "/help") {
        note(c, Kind::Notice, "Type and press Enter to talk. /name Ama changes your name. Esc stops typing; C hides the chat.");
    } else if (text == "/name" || text.rfind("/name ", 0) == 0) {
        const string name = trimmed(text.substr(5)).substr(0, 20);
        if (name.empty()) {
            note(c, Kind::Notice, "You are " + c.client->name() + ". To change it: /name Ama");
        } else {
            c.client->rename(name);
            if (c.client->status() != chat::Status::Online) note(c, Kind::Notice, "You will be " + name + " when the chat is back.");
        }
    } else if (text[0] == '/') {
        note(c, Kind::Problem, "Unknown command. Try /help");
    } else if (c.client->status() == chat::Status::Unavailable) {
        note(c, Kind::Problem, "This copy of the game was built without chat.");
    } else if (!c.client->say(text)) {
        note(c, Kind::Problem, "Not connected, so that was not sent.");
    }
}

// The chat's keys. Returns true when the chat used the keyboard this frame, so the game
// ignores it: while typing, a space must not pause and a 1 must not answer a choice.
static bool chatKeys(ChatView& c, const Game& g) {
    if (!c.client || g.screen == Screen::Birth) return false;
    if (!c.typing) {
        if (IsKeyPressed(KEY_T)) {
            startTyping(c);
            return true;
        }
        if (IsKeyPressed(KEY_C)) {
            c.open = !c.open;
            c.chosen = true;
            if (c.open) c.unread = 0;
            return true;
        }
        return false;
    }
    for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed())
        if (ch >= 32 && ch < 127 && c.input.size() < 200) c.input += (char)ch;  // the font has plain letters only
    if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !c.input.empty()) c.input.pop_back();
    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) {
        if (trimmed(c.input).empty()) c.typing = false;  // Enter on an empty line: back to the game
        else submit(c);
    } else if (IsKeyPressed(KEY_ESCAPE)) {
        c.typing = false;
    }
    return true;
}

// Once a frame: collect new messages and keep the chat's picture of you up to date.
static void pumpChat(ChatView& c, const Game& g) {
    if (!c.client) return;
    c.client->setLife(lifeTag(g));
    for (auto& m : c.client->poll()) {
        if (!c.open && m.kind == chat::Message::Kind::Chat) ++c.unread;
        c.log.push_back(std::move(m));
    }
    const chat::Status s = c.client->status();
    const string& url = c.client->url();
    if (s == chat::Status::Online) c.everOnline = true;
    if (s == chat::Status::Offline && !c.everOnline && !c.hinted &&
        (url.find("localhost") != string::npos || url.find("127.0.0.1") != string::npos)) {
        c.hinted = true;  // first time without a server on this computer: say how to start one
        note(c, chat::Message::Kind::Notice, "To chat, start the server: in chat-server, run npm install once, then npm start.");
    }
    if (s == chat::Status::Online && !c.open && !c.chosen) c.open = true;  // a server is up: show the chat
    if (c.log.size() > 200) c.log.erase(c.log.begin(), c.log.end() - 200);
}

struct ChatLine {
    string head, body;  // a coloured name (or nothing), then the rest of the line
    Color headColor, bodyColor;
};

// How one message looks: the speaker and the life they spoke from, then the words.
static std::vector<ChatLine> layout(const chat::Message& m, int maxW) {
    std::vector<ChatLine> out;
    if (m.kind == chat::Message::Kind::Chat) {
        string life = m.life.empty() ? "" : "  " + m.life;
        const int nameW = MeasureText(m.name.c_str(), 20);
        while (!life.empty() && nameW + MeasureText(life.c_str(), 20) > maxW) life.pop_back();
        out.push_back({m.name, life, nameColor(m.name), kDim});
        for (auto& line : wrap(m.text, 20, maxW)) out.push_back({"", line, kText, kText});
    } else {
        const Color c = m.kind == chat::Message::Kind::Problem ? kBad : kDim;
        for (auto& line : wrap(m.text, 20, maxW)) out.push_back({"", line, c, c});
    }
    return out;
}

static void drawChat(ChatView& c, const Game& g, const Input& in) {
    if (!chatShown(c, g)) return;
    const Rectangle r = chatRect(g);
    const chat::Status s = c.client->status();
    const std::vector<string> who = c.client->online();
    const int maxW = (int)r.width - 44;
    panel(r);

    // header: title, how many are here, and a button to hide the column
    DrawText("CHAT", (int)r.x + 22, (int)r.y + 18, 20, kGold);
    string state = "not built in";
    Color stateColor = kDim;
    if (s == chat::Status::Online) {
        state = std::to_string(who.size()) + " online";
        stateColor = kGood;
    } else if (s == chat::Status::Connecting) {
        state = "connecting";
    } else if (s == chat::Status::Offline) {
        state = "offline";
        stateColor = kBad;
    }
    DrawText(state.c_str(), (int)(r.x + r.width - 56 - MeasureText(state.c_str(), 20)), (int)r.y + 18, 20, stateColor);
    if (button({r.x + r.width - 46, r.y + 14, 28, 28}, "x", in.mouse)) {
        c.open = c.typing = false;
        c.chosen = true;
    }

    // who is here; when not connected, where the game is trying to connect
    string here = c.client->url();
    if (s == chat::Status::Online) {
        for (size_t shown = who.size();; --shown) {
            here.clear();
            for (size_t i = 0; i < shown; ++i) here += (i ? ", " : "") + who[i];
            if (shown < who.size()) here += " +" + std::to_string(who.size() - shown);
            if (shown == 0 || MeasureText(here.c_str(), 20) <= maxW) break;
        }
    }
    DrawText(here.c_str(), (int)r.x + 22, (int)r.y + 44, 20, kDim);

    // the newest messages that fit, stacked up from the bottom
    const float top = r.y + 78, bottom = r.y + r.height - 64;
    std::vector<std::vector<ChatLine>> blocks;  // newest first
    float used = 0;
    for (size_t i = c.log.size(); i-- > 0;) {
        auto block = layout(c.log[i], maxW);
        const float h = block.size() * 24.0f + 6;
        if (used + h > bottom - top) break;
        used += h;
        blocks.push_back(std::move(block));
    }
    float y = bottom - used;
    for (size_t b = blocks.size(); b-- > 0; y += 6) {
        for (const ChatLine& line : blocks[b]) {
            DrawText(line.head.c_str(), (int)r.x + 22, (int)y, 20, line.headColor);
            DrawText(line.body.c_str(), (int)r.x + 22 + MeasureText(line.head.c_str(), 20), (int)y, 20, line.bodyColor);
            y += 24;
        }
    }

    // the box you type in; a long line shows its end
    const Rectangle box{r.x + 16, r.y + r.height - 54, r.width - 32, 38};
    const bool hover = CheckCollisionPointRec(in.mouse, box);
    DrawRectangleRec(box, rgb(24, 26, 44));
    DrawRectangleLinesEx(box, 2, c.typing ? kGold : hover ? rgb(130, 132, 170) : rgb(80, 82, 116));
    string shown = c.input;
    Color shownColor = c.typing ? kText : kDim;
    if (shown.empty() && !c.typing) {
        shown = s == chat::Status::Online        ? "Press T to chat"
                : s == chat::Status::Unavailable ? "Chat is not in this build"
                                                 : "Waiting for the chat server";
        shownColor = rgb(110, 112, 140);
    }
    while (!shown.empty() && MeasureText((shown + "_").c_str(), 20) > (int)box.width - 20) shown.erase(0, 1);
    if (c.typing && std::fmod(GetTime(), 1.0) < 0.6) shown += "_";
    DrawText(shown.c_str(), (int)box.x + 10, (int)box.y + 9, 20, shownColor);

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (hover) startTyping(c);
        else if (!CheckCollisionPointRec(in.mouse, r)) c.typing = false;  // clicked somewhere else
    }
}

// The small chat button: in the speed panel while living, top left at the end.
static void drawChatChip(ChatView& c, const Game& g, const Input& in) {
    if (!c.client || g.screen == Screen::Birth || (g.screen == Screen::Dead && c.open)) return;
    const Rectangle r = g.screen == Screen::Dead ? Rectangle{16, 16, 150, 36} : Rectangle{1108, 580, 132, 30};
    string label = "No chat";
    switch (c.client->status()) {
        case chat::Status::Online:
            label = c.unread ? "Chat +" + std::to_string(c.unread) : "Chat (" + std::to_string(c.client->online().size()) + ")";
            break;
        case chat::Status::Connecting: label = "Chat ..."; break;
        case chat::Status::Offline: label = "Chat off"; break;
        case chat::Status::Unavailable: break;
    }
    if (button(r, label, in.mouse, c.open)) {
        c.open = !c.open;
        c.chosen = true;
        if (c.open) c.unread = 0;
        else c.typing = false;
    }
}

// ================================================================ update ===
static void readKeys(const Game& g, Input& in) {
    switch (g.screen) {
        case Screen::Birth:
            if (IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_ENTER)) in.begin = true;
            break;
        case Screen::Living:
            if (g.life.waiting()) {
                for (int i = 0; i < (int)g.life.choice().options.size() && i < 9; ++i)
                    if (IsKeyPressed(KEY_ONE + i) || IsKeyPressed(KEY_KP_1 + i)) in.choose = i;
            }
            if (IsKeyPressed(KEY_SPACE)) in.pause = true;
            if (IsKeyPressed(KEY_RIGHT)) in.speed = std::min(kSpeeds - 1, g.speed + 1);
            if (IsKeyPressed(KEY_LEFT)) in.speed = std::max(0, g.speed - 1);
            break;
        case Screen::Dead:
            if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_R)) in.again = true;
            break;
    }
}

// After the life moves on: give new children a face and pop up the newest news.
static void noticeChanges(Game& g) {
    World& w = g.world;
    const Person& p = g.life.person();
    while ((int)w.kids.size() < p.kids) {
        w.kids.push_back(childOf(w.me, w.spouse, w.rng));
        w.kidBornAt.push_back(p.age);
    }
    const auto& story = g.life.story();
    if (story.size() > g.seen) {
        g.toast = story.back().text;
        g.toastTone = story.back().tone;
        g.toastAge = 0;
        g.seen = story.size();
    }
}

static void update(Game& g, const Input& in, float dt) {
    if (in.begin && g.screen == Screen::Birth) {
        g.screen = Screen::Living;
        g.screenTime = 0;
    }
    if (g.screen == Screen::Living) {
        if (in.pause) g.paused = !g.paused;
        if (in.speed >= 0) {
            g.speed = in.speed;
            g.paused = false;
        }
        if (in.choose >= 0 && g.life.waiting()) {
            g.life.choose(in.choose);
            noticeChanges(g);
        } else if (!g.paused && !g.life.waiting() && !g.life.over()) {
            g.clock += dt;
            if (g.clock >= kYearSeconds[g.speed]) {
                g.clock = 0;
                g.life.nextYear();
                noticeChanges(g);
            }
        }
        if (g.life.over()) {
            g.screen = Screen::Dead;
            g.screenTime = 0;
        }
    }

    g.time += dt;
    g.screenTime += dt;
    g.toastAge += dt;

    World& w = g.world;
    const Person& p = g.life.person();
    float target = std::min(1.0f, p.age / (float)(g.life.country().lifeExp + 8));
    w.sky += (target - w.sky) * std::min(1.0f, dt * 1.5f);
    w.night += ((p.alive ? 0.0f : 1.0f) - w.night) * std::min(1.0f, dt * 1.2f);

    // walk back and forth along the street, leaving room for the family
    if (p.alive && p.age >= 3 && !(g.paused && g.screen == Screen::Living)) {
        int behind = 0;
        for (size_t i = 0; i < w.kids.size(); ++i) behind += p.age - w.kidBornAt[i] < 25;
        float left = 44 + 9.0f * std::min(behind, 4) + (behind > 0 ? 4 : 0);
        float right = g.walkMax - (p.married ? 12.0f : 0.0f);
        float speed = p.age >= 65 ? 7.0f : p.age < 8 ? 9.0f : 12.0f;
        // turn round at the ends; if the room shrank (a spouse, or the chat opening),
        // walk back into it rather than jumping
        if (w.x >= right) w.dir = -1;
        if (w.x <= left) w.dir = 1;
        w.x += w.dir * speed * dt;
        w.walk += dt * speed * 0.9f;
    }
}

// ================================================================= frame ===
// Draw the world at 320x180, blow it up onto the 1280x720 canvas, then the interface on top.
static void drawFrame(const Game& game, ChatView& chatView, Input& in, const RenderTexture2D& world,
                      const RenderTexture2D& canvas) {
    // Translucent things (sun glow, smoke, panels) blend their colour as usual but leave the
    // canvas opaque; otherwise the black window behind would show through them.
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ZERO, RL_ONE, RL_FUNC_ADD, RL_FUNC_ADD);

    BeginTextureMode(world);
    BeginBlendMode(BLEND_CUSTOM_SEPARATE);
    ClearBackground(BLACK);
    drawWorld(game);
    EndBlendMode();
    EndTextureMode();

    BeginTextureMode(canvas);
    BeginBlendMode(BLEND_CUSTOM_SEPARATE);
    ClearBackground(BLACK);
    DrawTexturePro(world.texture, {0, 0, (float)SW, -(float)SH}, {0, 0, (float)W, (float)H}, {0, 0}, 0, WHITE);
    switch (game.screen) {
        case Screen::Birth:
            drawHud(game);
            drawBirth(game, in);
            break;
        case Screen::Living:
            drawHud(game);
            drawStory(game);
            drawSpeed(game, in, chatView.client != nullptr);
            drawChatChip(chatView, game, in);
            drawChat(chatView, game, in);
            if (game.life.waiting()) drawChoice(game, in, freeCentre(chatView, game));
            else drawToast(game, freeCentre(chatView, game));
            break;
        case Screen::Dead:
            drawDeath(game, in);
            drawChat(chatView, game, in);
            drawChatChip(chatView, game, in);
            break;
    }
    EndBlendMode();
    EndTextureMode();
}

// ================================================================== main ===
static void fitWindowToMonitor() {
    const int mon = GetCurrentMonitor();
    const int mw = GetMonitorWidth(mon), mh = GetMonitorHeight(mon);
    if (mw <= 0 || mh <= 0) return;
    const float s = std::min(1.0f, std::min(mw * 0.92f / W, mh * 0.85f / H));
    if (s >= 1) return;
    const int ww = (int)(W * s), wh = (int)(H * s);
    const Vector2 pos = GetMonitorPosition(mon);
    SetWindowSize(ww, wh);
    SetWindowPosition((int)pos.x + (mw - ww) / 2, (int)pos.y + (mh - wh) / 2);
}

// A new random seed. The clock is mixed in because some older MinGW compilers give the
// same "random" device numbers on every run.
static unsigned freshSeed() {
    return std::random_device{}() ^ (unsigned)std::chrono::system_clock::now().time_since_epoch().count();
}

struct Options {
    unsigned seed = freshSeed();
    string server = "ws://localhost:8765";
    string name;
    bool chat = true, help = false;
};

static Options readOptions(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const string a = argv[i];
        if (a == "--server" && i + 1 < argc) o.server = argv[++i];
        else if (a == "--name" && i + 1 < argc) o.name = argv[++i];
        else if (a == "--no-chat") o.chat = false;
        else if (a == "--help" || a == "-h" || a == "/?") o.help = true;
        else {
            try {
                o.seed = (unsigned)std::stoul(a);
            } catch (...) {
                // not a number: just live a random life
            }
        }
    }
    if (o.name.empty()) o.name = "Player " + std::to_string(1000 + freshSeed() % 9000);
    return o;
}

int main(int argc, char** argv) {
    const Options opt = readOptions(argc, argv);
    if (opt.help) {
        std::printf("Eternal Dance: live one random life.\n"
                    "  lifegame [seed] [--server ws://HOST:PORT] [--name NAME] [--no-chat]\n"
                    "The chat server is in chat-server/ (npm install, then npm start).\n");
        return 0;
    }

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(W, H, "Eternal Dance");
    SetWindowMinSize(W / 2, H / 2);
    SetExitKey(KEY_NULL);  // Esc first stops typing in the chat; it quits only otherwise
    fitWindowToMonitor();
    SetTargetFPS(60);

    RenderTexture2D world = LoadRenderTexture(SW, SH);
    RenderTexture2D canvas = LoadRenderTexture(W, H);

    ChatView chatView;
    if (opt.chat) chatView.client = std::make_unique<chat::Client>(opt.server, opt.name);
    Game game(opt.seed);
    bool quit = false;
    while (!quit && !WindowShouldClose()) {
        const float dt = std::min(GetFrameTime(), 0.1f);

        // the canvas keeps its shape: scale it to fit the window, with bars if needed
        const float scale = std::min(GetScreenWidth() / (float)W, GetScreenHeight() / (float)H);
        const Rectangle dst{(GetScreenWidth() - W * scale) / 2, (GetScreenHeight() - H * scale) / 2,
                            W * scale, H * scale};
        SetTextureFilter(canvas.texture, scale < 1 ? TEXTURE_FILTER_BILINEAR : TEXTURE_FILTER_POINT);
        Input in;
        const Vector2 m = GetMousePosition();
        in.mouse = {(m.x - dst.x) / scale, (m.y - dst.y) / scale};
        if (!chatKeys(chatView, game)) {  // while typing, the keyboard belongs to the chat
            readKeys(game, in);
            if (IsKeyPressed(KEY_ESCAPE)) quit = true;
        }
        pumpChat(chatView, game);
        game.walkMax = chatShown(chatView, game) && game.screen == Screen::Living ? 222.0f : 292.0f;
        drawFrame(game, chatView, in, world, canvas);

        BeginDrawing();
        ClearBackground(BLACK);
        DrawTexturePro(canvas.texture, {0, 0, (float)W, -(float)H}, dst, {0, 0}, 0, WHITE);
        EndDrawing();

        if (in.again) {
            const int speed = game.speed;
            game = Game(freshSeed());
            game.speed = speed;
        }
        if (in.quit) quit = true;
        update(game, in, dt);
    }

    chatView.client.reset();  // leave the chat politely
    UnloadRenderTexture(canvas);
    UnloadRenderTexture(world);
    CloseWindow();
    return 0;
}
