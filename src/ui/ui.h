// Immediate-mode toolkit: input routing, sub-windows, menus and the skin's widgets.
#pragma once
#include "gfx/gfx.h"
#include <cmath>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace skin {
inline constexpr Color body{0x5f686d}, bodyHi{0x7a858a}, bodyLo{0x41484e}, line{0x000206}, text{0xd6dcdd}, dim{0x9aa4a8};
inline constexpr Color desk{0x28353e}, field{0x334547}, fieldText{0xb9cfc6}, title{0xe4e8e8};
inline constexpr Color ledOn{0x6cf05a}, amber{0xf0a840}, note{0xa3d1ac}, grid{0x2d3e48}, screen{0x0f1c25}, pink{0xe0b4c0};
}

enum Mod { kShift = 1, kCtrl = 2, kAlt = 4 };

struct Input {
    float x = -1, y = -1, dx = 0, dy = 0, wheel = 0;
    bool down[3]{}, pressed[3]{}, released[3]{}; // left, right, middle
    bool dbl = false;
    int mods = 0;
    bool shift() const { return mods & kShift; }
    bool ctrl() const { return mods & kCtrl; }
    bool alt() const { return mods & kAlt; }
};

struct MenuItem {
    std::string label;
    std::function<void()> fn; // empty = header/disabled
    bool checked = false, sep = false;
};
inline MenuItem separator() { return {"", {}, false, true}; }

struct SubWindow {
    std::string id;
    Rect r;
    float minW = 200, minH = 120;
    bool open = true, resizable = true, maximised = false;
    Rect restore{};
    std::function<void(SubWindow&, Rect)> draw; // client rect inside the frame, title bar included
    float titleH = 24;
    std::function<void()> closed;
};

using Id = uint64_t;
Id uid(std::string_view s, int64_t n = 0);

class Ui {
public:
    explicit Ui(Gfx& g) : g(g) {}

    void begin(Input in, Rect screen);
    void end(); // menus, prompt, tooltips

    // --- input queries, all aware of clipping, z-order and modal state ---
    bool over(Rect r) const;
    bool press(Rect r, int b = 0) const { return in.pressed[b] && !active && over(r); }
    // Starts capturing on press; true while held. first() tells the initial frame.
    bool drag(Id id, Rect r, int b = 0);
    bool first() const { return activeFirst; }
    bool ended(Id id) const { return lastActive == id; } // released this frame
    void capture(Id id, int b = 0) { active = id; activeBtn = b; activeFirst = true; }
    void cancel() { active = 0; }
    void hint(Rect r, std::string_view s) { if (over(r) || active) { if (!active) hintText = s; } }
    void say(std::string s, double secs = 4) { status = std::move(s); statusUntil = time + secs; }

    // --- windows ---
    SubWindow& window(const std::string& id);
    SubWindow* findWindow(const std::string& id);
    void raise(const std::string& id);
    void toggle(const std::string& id);
    void windows(Rect area);
    bool focused(const std::string& id) const { return !wins.empty() && wins.back().id == id && wins.back().open; }
    std::vector<SubWindow> wins; // back to front

    // --- modal ---
    void menu(float x, float y, std::vector<MenuItem> items);
    void prompt(std::string title, std::string value, std::function<void(std::string)> done);
    bool typing() const { return promptDone != nullptr; }
    void closeMenu() { menuItems.clear(); }
    Rect modal{}; // area covered by an open menu or prompt
    bool menuOpen() const { return !menuItems.empty(); }
    void typed(std::string_view s);
    void key(int sdlKey); // enter/escape/backspace while modal

    // --- widgets; `v` is always 0..1 unless noted ---
    bool knob(Id id, float cx, float cy, float rad, float& v, float def, std::string_view name, bool ringed = true);
    bool fader(Id id, Rect track, float& v, float def, std::string_view name, bool big);  // vertical
    bool hfader(Id id, Rect track, float& v, float def, std::string_view name);
    bool led(float cx, float cy, bool on, std::string_view name, Color on_c = skin::ledOn); // clicked
    bool square(float x, float y, bool on, std::string_view name);                            // red option LED
    bool button(Rect r, std::string_view icon, bool on, std::string_view name, Color c = {0xc8d0d2});
    bool metal(Rect r, std::string_view icon, std::string_view name);                         // light title-bar button
    bool pill(Rect r, std::string_view icon, bool on, std::string_view name);                 // green toolbar button
    void combo(Rect r, const std::string& value, std::string_view name, std::function<std::vector<MenuItem>()> items);
    void scrollH(Id id, Rect r, float& pos, float view, float total); // pos in content units
    void scrollV(Id id, Rect r, float& pos, float view, float total);
    void inset(Rect r, Color fill); // sunken field with skin border
    void etched(Rect r);            // raised panel edge
    void titleText(float x, float cy, std::string_view s, Color c = skin::title);

    Gfx& g;
    Input in;
    double time = 0;
    std::string hintText, status;
    double statusUntil = 0;
    Rect screen, winArea;
    bool busy() const { return active || in.down[0] || in.down[1] || in.down[2]; }

private:
    void frame(SubWindow& w);
    void drawMenu();
    void drawPrompt();
    Id active = 0, lastActive = 0;
    int activeBtn = 0;
    bool activeFirst = false, claimed = false, blocked = false;
    std::string hover, current; // window under the mouse / being drawn
    std::vector<MenuItem> menuItems;
    float menuX = 0, menuY = 0, menuScroll = 0;
    bool menuFresh = false;
    std::string promptTitle, promptValue;
    std::function<void(std::string)> promptDone;
    float grabX = 0, grabY = 0;
    Rect grabR{};
    int grabEdge = 0;
    float acc = 0;
};
