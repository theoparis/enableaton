#include "ui/ui.h"
#include <SDL3/SDL_keycode.h>
#include <algorithm>

Id uid(std::string_view s, int64_t n) {
    uint64_t h = 1469598103934665603ull;
    for (char c : s) h = (h ^ uint8_t(c)) * 1099511628211ull;
    h = (h ^ uint64_t(n)) * 1099511628211ull;
    return h | 1;
}

void Ui::begin(Input i, Rect s) {
    in = i;
    screen = s;
    hintText.clear();
    lastActive = 0;
    activeFirst = false;
    if (active && !in.down[activeBtn]) { lastActive = active; active = 0; }
    hover = "";
    if (winArea.has(in.x, in.y))
        for (auto& w : wins) if (w.open && (w.maximised || w.r.has(in.x, in.y))) hover = w.id;
    current = "";
    blocked = menuOpen() || typing();
}

bool Ui::over(Rect r) const {
    return !blocked && hover == current && r.has(in.x, in.y) && g.clip().has(in.x, in.y);
}
bool Ui::drag(Id id, Rect r, int b) {
    if (active == id) return true;
    if (press(r, b)) { capture(id, b); return true; }
    return false;
}

// ---------------------------------------------------------------- windows

SubWindow* Ui::findWindow(const std::string& id) {
    for (auto& w : wins) if (w.id == id) return &w;
    return nullptr;
}
SubWindow& Ui::window(const std::string& id) {
    if (auto* w = findWindow(id)) return *w;
    return wins.emplace_back(SubWindow{.id = id});
}
void Ui::raise(const std::string& id) {
    auto it = std::ranges::find(wins, id, &SubWindow::id);
    if (it == wins.end()) return;
    it->open = true;
    std::rotate(it, it + 1, wins.end());
}
void Ui::toggle(const std::string& id) {
    auto* w = findWindow(id);
    if (!w) return;
    if (w->open && focused(id)) w->open = false;
    else raise(id);
    // Focus falls to the next visible window, so keep hidden ones at the back.
    std::ranges::stable_partition(wins, [](auto& s) { return !s.open; });
}

void Ui::windows(Rect area) {
    winArea = area;
    g.push(area);
    if (!blocked && (in.pressed[0] || in.pressed[1]) && !hover.empty() && area.has(in.x, in.y)) raise(hover);
    // Windows may be opened/raised by callbacks: draw from a stable list of ids.
    std::vector<std::string> ids;
    for (auto& w : wins) if (w.open) ids.push_back(w.id);
    for (auto& id : ids) {
        auto* w = findWindow(id);
        if (!w || !w->open) continue;
        SubWindow local = *w; // draw may reallocate `wins`
        if (local.maximised) local.r = area;
        local.r.w = std::clamp(local.r.w, local.minW, std::max(local.minW, area.w));
        local.r.h = std::clamp(local.r.h, local.minH, std::max(local.minH, area.h));
        local.r.x = std::clamp(local.r.x, area.x - local.r.w + 60, area.r() - 60);
        local.r.y = std::clamp(local.r.y, area.y, std::max(area.y, area.b() - 30));
        current = id;
        Rect clip = local.r;
        g.round({clip.x + 3, clip.y + 4, clip.w, clip.h}, 4, Color(0x000000, .35f));
        frame(local);
        current = "";
        if (auto* back = findWindow(id)) {
            back->r = local.maximised ? back->r : local.r;
            if (back->maximised != local.maximised) {
                back->maximised = local.maximised;
                if (local.maximised) back->restore = local.restore;
            }
            if (back->open && !local.open) {
                back->open = false;
                if (local.closed) local.closed();
                std::ranges::stable_partition(wins, [](auto& s) { return !s.open; });
            }
        }
    }
    g.pop();
}

void Ui::frame(SubWindow& w) {
    constexpr float B = 6;
    Rect r = w.r;
    // Double-ridged metal frame, sampled from the reference skin.
    g.frame(r, skin::line);
    g.vgrad(r.in(1), {0x858a8e}, {0x5a5f64});
    g.frame(r.in(1), {0x8f959a});
    g.rect(r.in(3), skin::line);
    g.frame(r.in(4), {0x8a8f93});
    g.vgrad(r.in(5), {0x656e73}, {0x5b6469});
    for (float cx : {r.x, r.r() - 9}) for (float cy : {r.y, r.b() - 9}) { // corner notches
        g.rect({cx == r.x ? r.x + 9 : r.r() - 10, cy == r.y ? r.y + 1 : r.b() - 3, 1, 2}, skin::line);
        g.rect({cx == r.x ? r.x + 1 : r.r() - 3, cy == r.y ? r.y + 9 : r.b() - 10, 2, 1}, skin::line);
    }

    // Border resize takes priority over the contents.
    Id rid = uid("resize:" + w.id), mid = uid("move:" + w.id);
    if (w.resizable && !w.maximised && over(r) && !active) {
        int e = (in.x < r.x + B ? 1 : 0) | (in.x >= r.r() - B ? 2 : 0) | (in.y >= r.b() - B ? 4 : 0);
        if (e) {
            hintText = "Drag to resize";
            if (in.pressed[0]) { capture(rid); grabEdge = e; grabX = in.x; grabY = in.y; grabR = r; }
        }
    }
    if (active == rid) {
        float dx = in.x - grabX, dy = in.y - grabY;
        if (grabEdge & 1) { float nw = std::max(w.minW, grabR.w - dx); w.r.x = grabR.r() - nw; w.r.w = nw; }
        if (grabEdge & 2) w.r.w = std::max(w.minW, grabR.w + dx);
        if (grabEdge & 4) w.r.h = std::max(w.minH, grabR.h + dy);
    }

    Rect client = r.in(5);
    g.push(client);
    if (w.draw) w.draw(w, client);
    g.pop();

    // Whatever the title bar's own widgets left unclaimed moves the window.
    Rect title{client.x, client.y - 5, client.w, w.titleH + 5};
    if (!active && w.open && over(title) && in.pressed[0]) {
        if (in.dbl && w.resizable) {
            w.maximised = !w.maximised;
            if (w.maximised) w.restore = w.r;
        } else if (!w.maximised) { capture(mid); grabX = in.x - w.r.x; grabY = in.y - w.r.y; }
    }
    if (active == mid && !activeFirst) { w.r.x = std::round(in.x - grabX); w.r.y = std::round(in.y - grabY); }
}

// ---------------------------------------------------------------- modal

void Ui::menu(float x, float y, std::vector<MenuItem> items) {
    if (items.empty()) return;
    menuItems = std::move(items);
    menuX = x; menuY = y; menuScroll = 0;
    menuFresh = true;
}
void Ui::prompt(std::string title, std::string value, std::function<void(std::string)> done) {
    promptTitle = std::move(title);
    promptValue = std::move(value);
    promptDone = std::move(done);
}
void Ui::typed(std::string_view s) { if (typing() && promptValue.size() < 200) promptValue += s; }
void Ui::key(int k) {
    if (menuOpen()) { if (k == SDLK_ESCAPE) menuItems.clear(); return; }
    if (!typing()) return;
    if (k == SDLK_ESCAPE) promptDone = nullptr;
    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
        auto fn = std::move(promptDone);
        promptDone = nullptr;
        if (!promptValue.empty()) fn(promptValue);
    } else if (k == SDLK_BACKSPACE && !promptValue.empty()) {
        while (promptValue.size() > 1 && (uint8_t(promptValue.back()) & 0xc0) == 0x80) promptValue.pop_back();
        promptValue.pop_back();
    }
}

void Ui::drawMenu() {
    constexpr float H = 19;
    float w = 120, h = 8;
    for (auto& m : menuItems) { w = std::max(w, g.width(Font::Sans, 11, m.label) + 44); h += m.sep ? 7 : H; }
    float vis = std::min(h, screen.h - 8);
    float x = std::clamp(menuX, 2.f, std::max(2.f, screen.w - w - 4)), y = std::clamp(menuY, 2.f, std::max(2.f, screen.h - vis - 4));
    Rect r{x, y, w, vis};
    modal = r;
    g.round({x + 3, y + 4, w, vis}, 4, Color(0x000000, .45f));
    g.rect(r, skin::line);
    g.vgrad(r.in(1), {0x59656b}, {0x465157});
    g.bevel(r.in(1), {0x7d888d}, {0x384247});
    bool inside = r.has(in.x, in.y);
    if (inside) menuScroll -= in.wheel * 40;
    menuScroll = std::clamp(menuScroll, 0.f, h - vis);
    std::function<void()> fire;
    bool shut = !menuFresh && (in.pressed[0] || in.pressed[1]) && !inside;
    g.push(r.in(2));
    float cy = y + 4 - menuScroll;
    for (auto& m : menuItems) {
        if (m.sep) { g.rect({x + 6, cy + 3, w - 12, 1}, {0x30393e}); g.rect({x + 6, cy + 4, w - 12, 1}, {0x6d787d}); cy += 7; continue; }
        Rect row{x + 3, cy, w - 6, H};
        bool hot = row.has(in.x, in.y) && m.fn;
        if (hot) { g.vgrad(row, {0x7fa38f}, {0x5d8270}); if (!menuFresh && in.pressed[0]) { fire = m.fn; shut = true; } }
        if (m.checked) g.circle(x + 13, row.cy(), 3, {0xb8f0a8});
        g.text(Font::Sans, 11, x + 24, row.cy(), m.label, m.fn ? Color(hot ? 0xffffff : 0xdde4e4) : Color(0x9fb0ae));
        cy += H;
    }
    g.pop();
    menuFresh = false;
    if (shut) menuItems.clear();
    if (fire) fire();
}

void Ui::drawPrompt() {
    g.rect(screen, Color(0x000000, .4f));
    Rect r{std::round(screen.cx() - 170), std::round(screen.cy() - 50), 340, 92};
    modal = r;
    g.rect(r, skin::line);
    g.vgrad(r.in(1), {0x656e73}, {0x5b6469});
    g.bevel(r.in(1), {0x8a8f93}, {0x3d4246});
    titleText(r.x + 12, r.y + 16, promptTitle);
    Rect f{r.x + 12, r.y + 32, r.w - 24, 24};
    inset(f, skin::field);
    g.push(f.in(3));
    float w = g.width(Font::Bold, 12, promptValue), x = f.x + 7 - std::max(0.f, w - f.w + 20);
    g.text(Font::Bold, 12, x, f.cy(), promptValue, skin::fieldText);
    if (std::fmod(time, 1.) < .55) g.rect({x + w + 1, f.y + 5, 1, 14}, {0xffffff});
    g.pop();
    g.text(Font::Sans, 11, r.x + 12, r.b() - 16, "Enter to accept, Esc to cancel", skin::dim);
}

void Ui::end() {
    modal = {};
    blocked = false;
    if (menuOpen()) drawMenu();
    if (typing()) drawPrompt();
}

// ---------------------------------------------------------------- widgets

void Ui::titleText(float x, float cy, std::string_view s, Color c) {
    g.text(Font::Bold, 12, x + 1, cy + 1, s, Color(0x20272b, .8f));
    g.text(Font::Bold, 12, x, cy, s, c);
}
void Ui::inset(Rect r, Color fill) {
    g.rect(r, skin::line);
    g.rect({r.x, r.b(), r.w, 1}, Color(0xffffff, .16f));
    g.rect({r.r(), r.y, 1, r.h}, Color(0xffffff, .1f));
    g.vgrad(r.in(1), dark(fill, .12f), light(fill, .05f));
}
void Ui::etched(Rect r) {
    g.frame(r, skin::line);
    g.bevel(r.in(1), {0x8d969a}, {0x49525a});
}

bool Ui::knob(Id id, float cx, float cy, float rad, float& v, float def, std::string_view name, bool ringed) {
    Rect r{cx - rad - 1, cy - rad - 1, rad * 2 + 2, rad * 2 + 2};
    bool ch = false;
    bool hot = over(r) || active == id;
    if (over(r) || active == id) hintText = name;
    if (over(r) && in.dbl && in.pressed[0]) { v = def; ch = true; }
    else if (drag(id, r) && in.dy != 0 && !activeFirst) {
        v = std::clamp(v - in.dy * (in.ctrl() ? .001f : .006f), 0.f, 1.f);
        ch = true;
    }
    if (over(r) && in.wheel != 0) { v = std::clamp(v + in.wheel * (in.ctrl() ? .005f : .03f), 0.f, 1.f); ch = true; }

    if (ringed) g.circle(cx, cy, rad + 1.6f, Color(hot ? 0xaab6ba : 0x87929a), {0x767f84});
    g.circle(cx, cy, rad, {0x15191c});
    g.circle(cx, cy - .3f, rad - 1, {0x7b868b}, {0x1d2327});
    g.circle(cx, cy + .3f, rad - 2, {0x4e585d}, {0x2a3135});
    float a = (v - .5f) * 4.71f, s = std::sin(a), c = -std::cos(a);
    g.line(cx + s * rad * .15f, cy + c * rad * .15f, cx + s * (rad - 2), cy + c * (rad - 2), std::max(1.3f, rad * .2f), {0xe8eef0});
    return ch;
}

bool Ui::fader(Id id, Rect t, float& v, float def, std::string_view name, bool big) {
    float hw = big ? 12 : 11, hh = big ? 20 : 9;
    float span = t.h - hh, y = t.y + hh / 2 + (1 - v) * span;
    Rect r{t.cx() - hw / 2 - 2, t.y, hw + 4, t.h}, handle{t.cx() - hw / 2, y - hh / 2, hw, hh};
    bool ch = false;
    if (over(r) || active == id) hintText = name;
    if (over(r) && in.dbl && in.pressed[0]) { v = def; ch = true; }
    else if (drag(id, r)) {
        if (activeFirst) grabY = handle.has(in.x, in.y) ? in.y - y : 0;
        float nv = std::clamp(1 - (in.y - grabY - t.y - hh / 2) / span, 0.f, 1.f);
        if (std::fabs(nv - v) > 1e-4f) { v = nv; ch = true; }
    }
    if (over(r) && in.wheel != 0) { v = std::clamp(v + in.wheel * .02f, 0.f, 1.f); ch = true; }
    y = t.y + hh / 2 + (1 - v) * span;
    // Groove: dark above the handle, lit below.
    if (big) {
        g.rect({t.cx() - 2, t.y, 4, t.h}, {0x2a3238});
        g.rect({t.cx() - 1, t.y, 2, y - t.y}, {0x39434a});
        g.rect({t.cx() - 1, y, 2, t.b() - y - 1}, {0xb4bfc3});
        g.round({t.cx() - hw / 2 + 1, y - hh / 2 + 2, hw, hh}, 2, Color(0x000000, .4f));
        g.round({t.cx() - hw / 2, y - hh / 2, hw, hh}, 2, {0x14181a});
        g.vgrad({t.cx() - hw / 2 + 1, y - hh / 2 + 1, hw - 2, hh - 2}, {0x585d60}, {0x2b2f31});
        Rect f{t.cx() - hw / 2 + 2, y - 6, hw - 4, 11};
        g.vgrad(f, {0xa9aeb0}, {0x6d7274});
        for (float k : {-3.f, 0.f, 3.f}) g.rect({f.x, y - .5f + k, f.w, 1}, {0x3c4144});
    } else {
        g.rect({t.cx() - 1.5f, t.y, 3, t.h}, {0x0c1013});
        g.rect({t.cx() + 1.5f, t.y, 1, t.h}, Color(0xffffff, .18f));
        g.round({t.cx() - hw / 2, y - hh / 2, hw, hh}, 1.5f, {0x101416});
        g.vgrad({t.cx() - hw / 2 + 1, y - hh / 2 + 1, hw - 2, hh - 2}, {0xa7adaf}, {0x45494b});
        g.rect({t.cx() - hw / 2 + 1, y - .5f, hw - 2, 1}, {0x1a1e20});
    }
    return ch;
}

bool Ui::hfader(Id id, Rect t, float& v, float def, std::string_view name) {
    float x = t.x + 5 + v * (t.w - 10);
    bool ch = false;
    if (over(t) || active == id) hintText = name;
    if (over(t) && in.dbl && in.pressed[0]) { v = def; ch = true; }
    else if (drag(id, t)) {
        float nv = std::clamp((in.x - t.x - 5) / (t.w - 10), 0.f, 1.f);
        if (std::fabs(nv - v) > 1e-4f) { v = nv; ch = true; }
    }
    if (over(t) && in.wheel != 0) { v = std::clamp(v + in.wheel * .04f, 0.f, 1.f); ch = true; }
    x = t.x + 5 + v * (t.w - 10);
    g.rect({t.x, t.cy() - 1, t.w, 2}, {0x14191c});
    g.rect({t.x, t.cy() + 1, t.w, 1}, Color(0xffffff, .2f));
    g.round({x - 5, t.cy() - 3.5f, 10, 7}, 1.5f, {0x0f1214});
    g.vgrad({x - 4, t.cy() - 2.5f, 8, 5}, {0x6d7173}, {0x34383a});
    g.rect({x - .5f, t.cy() - 2.5f, 1, 5}, {0xe05a4a});
    return ch;
}

bool Ui::led(float cx, float cy, bool on, std::string_view name, Color c) {
    Rect r{cx - 6, cy - 6, 12, 12};
    if (over(r)) hintText = name;
    if (on) g.circle(cx, cy, 5.5f, c.fade(.18f));
    g.circle(cx, cy, 3.8f, {0x8e999c}, {0x788387});
    g.circle(cx, cy, 3.2f, {0x0d1f0d});
    g.circle(cx, cy, 2, on ? c : Color(0x33423a));
    if (on) g.circle(cx - .5f, cy - .6f, .9f, {0xeaffe0});
    return press(r);
}

bool Ui::square(float x, float y, bool on, std::string_view name) {
    Rect r{x, y, 12, 12};
    if (over({x, y, 34, 13})) hintText = name;
    g.rect(r, skin::line);
    g.bevel(r.in(1), Color(on ? 0xffc8b8 : 0x745a58), Color(on ? 0x9a4030 : 0x3a2726));
    g.vgrad(r.in(2), Color(on ? 0xf09078 : 0x4e3735), Color(on ? 0xd05a42 : 0x3b2927));
    if (on) { g.circle(x + 6, y + 5.5f, 2, Color(0xffe8dc, .9f)); g.round({x - 2, y - 2, 16, 16}, 4, Color(0xff7050, .16f)); }
    return press({x, y, 34, 13});
}

bool Ui::button(Rect r, std::string_view icon, bool on, std::string_view name, Color c) {
    bool hot = over(r);
    if (hot) hintText = name;
    g.rect(r, skin::line);
    Rect i = r.in(1);
    if (on) { g.vgrad(i, {0x2f373b}, {0x3f494e}); g.bevel(i, {0x23292d}, {0x59646a}); }
    else { g.vgrad(i, Color(hot ? 0x7a858a : 0x687277), {0x525b60}); g.bevel(i, {0x8b959a}, {0x444d52}); }
    float s = std::min(r.w, r.h) - 5;
    g.icon(icon, r.cx() + 1, r.cy() + 1, s, Color(0x101416, .7f), 1.4f);
    g.icon(icon, r.cx(), r.cy(), s, on ? Color(0xf2f6f6) : c, 1.4f);
    return press(r);
}

bool Ui::metal(Rect r, std::string_view icon, std::string_view name) {
    bool hot = over(r);
    if (hot) hintText = name;
    g.rect(r, skin::line);
    g.vgrad(r.in(1), Color(hot ? 0xd8dfe0 : 0xaab2b5), Color(hot ? 0x98a2a5 : 0x757e82));
    g.bevel(r.in(1), {0xd4dadb}, {0x596266});
    g.icon(icon, r.cx(), r.cy(), std::min(r.w, r.h) - 3, {0x0e1214}, 1.6f);
    return press(r);
}

bool Ui::pill(Rect r, std::string_view icon, bool on, std::string_view name) {
    bool hot = over(r);
    if (hot) hintText = name;
    g.round({r.x - 1, r.y - 1, r.w + 2, r.h + 3}, 9, Color(0x2a3237), {0x8d989c});
    g.round(r, 8, {0x0a1213});
    g.round(r.in(1), 7, Color(on ? 0x5f8c82 : hot ? 0x5a8078 : 0x476660), Color(on ? 0x24443f : 0x182c2a));
    g.round({r.x + 3, r.y + 2, r.w - 6, r.h * .42f}, 6, Color(0xffffff, .2f), Color(0xffffff, .03f));
    g.icon(icon, r.cx() + .8f, r.cy() + 1, 18, Color(0x000000, .5f), 1.4f);
    g.icon(icon, r.cx(), r.cy(), 18, Color(on ? 0xffffff : 0xcfe2dc), 1.4f);
    return press(r);
}

void Ui::combo(Rect r, const std::string& value, std::string_view name, std::function<std::vector<MenuItem>()> items) {
    if (over(r)) hintText = name;
    g.rect(r, skin::line);
    g.rect({r.x, r.b(), r.w, 1}, Color(0xffffff, .18f));
    g.vgrad(r.in(1), {0x1f2b30}, {0x0e161a});
    g.text(Font::Bold, 11, r.x + 6, r.cy(), g.fit(Font::Bold, 11, value, r.w - 22), {0xb6c6c4});
    float x = r.r() - 10, y = r.cy();
    g.tri(x - 4, y - 2, x + 4, y - 2, x, y + 2.5f, {0x5d6c70});
    if (press(r)) menu(r.x, r.b(), items());
}

void Ui::scrollH(Id id, Rect r, float& pos, float view, float total) {
    Rect a{r.x, r.y, 16, r.h}, b{r.r() - 16, r.y, 16, r.h}, t{r.x + 16, r.y, r.w - 32, r.h};
    float maxp = std::max(0.f, total - view);
    if (over(a) && in.down[0]) pos -= view * .02f;
    if (over(b) && in.down[0]) pos += view * .02f;
    float tw = std::max(24.f, t.w * std::min(1.f, view / std::max(total, 1.f)));
    float tx = t.x + (maxp > 0 ? pos / maxp : 0) * (t.w - tw);
    if (drag(id, t)) {
        if (activeFirst) grabX = Rect{tx, t.y, tw, t.h}.has(in.x, in.y) ? in.x - tx : tw / 2;
        if (t.w > tw) pos = (in.x - grabX - t.x) / (t.w - tw) * maxp;
    }
    pos = std::clamp(pos, 0.f, maxp);
    tx = t.x + (maxp > 0 ? pos / maxp : 0) * (t.w - tw);
    g.rect(r, skin::line);
    g.vgrad(t.in(0, 1), {0x3a4348}, {0x434d52});
    Rect th{tx, t.y + 1, tw, t.h - 2};
    g.vgrad(th, Color(active == id ? 0x78838a : 0x6a7479), {0x5d666b});
    g.bevel(th, {0x8b959a}, {0x434c51});
    g.rect({th.x + 4, th.y + 3, 1, th.h - 6}, {0x4a5358});
    for (auto [q, d] : {std::pair{a, -1.f}, {b, 1.f}}) {
        g.vgrad(q.in(1), {0x697378}, {0x545d62});
        g.bevel(q.in(1), {0x8b959a}, {0x434c51});
        g.tri(q.cx() - 2 * d, q.cy() - 4, q.cx() - 2 * d, q.cy() + 4, q.cx() + 3 * d, q.cy(), skin::line);
    }
}

void Ui::scrollV(Id id, Rect r, float& pos, float view, float total) {
    float maxp = std::max(0.f, total - view);
    float th = std::max(24.f, r.h * std::min(1.f, view / std::max(total, 1.f)));
    float ty = r.y + (maxp > 0 ? pos / maxp : 0) * (r.h - th);
    if (drag(id, r)) {
        if (activeFirst) grabY = Rect{r.x, ty, r.w, th}.has(in.x, in.y) ? in.y - ty : th / 2;
        if (r.h > th) pos = (in.y - grabY - r.y) / (r.h - th) * maxp;
    }
    pos = std::clamp(pos, 0.f, maxp);
    ty = r.y + (maxp > 0 ? pos / maxp : 0) * (r.h - th);
    g.rect(r, skin::line);
    g.hgrad(r.in(1, 0), {0x384146}, {0x424b50});
    Rect h{r.x + 1, ty, r.w - 2, th};
    g.hgrad(h, Color(active == id ? 0x7c878c : 0x6c767b), {0x596267});
    g.bevel(h, {0x8b959a}, {0x3a4348});
    for (float k = -4; k <= 4; k += 4) g.rect({h.x + 3, h.cy() + k, h.w - 6, 1}, {0x3f484d});
}
