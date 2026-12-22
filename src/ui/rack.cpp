#include "app.h"

namespace {
// A lane can be shown as step buttons while every note is a plain step on the root key.
bool isSteps(const std::vector<Note>& ns, int root) {
    for (auto& n : ns) if (n.start % kStep || n.len != kStep || n.key != root) return false;
    return true;
}

void stepButton(Gfx& g, float x, float y, bool on, bool alt, float lit) {
    Rect r{x, y, 13, 21};
    g.round({x - 1, y - 1, 15, 24}, 3.5f, Color(0x3a4347), Color(0x7b8589, .8f));
    g.round(r, 3, {0x05080a});
    Color a = on ? (alt ? Color(0xf2d4d2) : Color(0xe6edf0)) : (alt ? Color(0x755f59) : Color(0x59636a));
    Color b = on ? (alt ? Color(0xe2b8b4) : Color(0xb4c0c8)) : (alt ? Color(0x4a3936) : Color(0x363f43));
    if (lit > 0) a = mix(a, Color(0xffe0a0), lit * .6f), b = mix(b, Color(0xe0a050), lit * .4f);
    g.round(r.in(1.5f), 2, a, b);
    g.rect({x + 3, y + 3, 7, 1}, Color(on ? 0xffffff : 0x8a9599, .7f)); // moulded lip
    g.rect({x + 3, y + 4, 2, 1.5f}, Color(0x000000, on ? .5f : .55f));
    g.rect({x + 8, y + 4, 2, 1.5f}, Color(0x000000, on ? .5f : .55f));
    if (on) g.round({x + 1.5f, y + 7, 10, 12}, 2, Color(0xffffff, .55f), Color(0xffffff, .05f));
}
} // namespace

void App::rack(SubWindow& w, Rect r) {
    using namespace skin;
    // --- title bar ---
    Rect t{r.x, r.y, r.w, 24};
    g.vgrad(t, {0x434b4f}, {0x394246});
    g.rect({t.x, t.b(), t.w, 1}, line);
    g.rect({t.x, t.b() + 1, t.w, 1}, {0x7b8589});
    g.vgrad({t.x, t.y, 74, 24}, {0x68737a}, {0x566065}); // lighter tab with a slanted edge
    g.tri(t.x + 74, t.y, t.x + 74, t.b(), t.x + 95, t.y, {0x606b71});
    g.line(t.x + 74, t.b(), t.x + 95, t.y, 1.2f, line);
    g.line(t.x + 90, t.b(), t.x + 111, t.y, 1.2f, line);
    g.icon("slip", t.x + 9, t.cy(), 11, {0xaeb8bb}, 1);
    Rect sw{t.x + 18, t.y + 2, 19, 20};
    g.rect(sw, line);
    g.vgrad(sw.in(1), {0x7d9a96}, {0x4b6763});
    g.rect({sw.x + 5, sw.cy(), 4, 1}, {0x0f1c1b}); g.rect({sw.x + 11, sw.cy(), 4, 1}, {0x0f1c1b});
    ui.hint({t.x, t.y, 37, 24}, "Add a channel");
    if (ui.press({t.x, t.y, 37, 24})) {
        std::vector<MenuItem> m{{"Add channel with instrument", {}}};
        for (auto& d : vst::scan()) if (d.instrument) m.push_back({d.name, [this, d] { addInstrument(d); }});
        ui.menu(sw.x, t.b(), m);
    }
    if (ui.button({t.x + 42, t.y + 5, 15, 14}, "undo", false, "Undo")) undo();
    g.tri(t.x + 88, t.cy() - 3, t.x + 88, t.cy() + 3, t.x + 92, t.cy(), {0x8b979b});

    auto* pat = p.pattern(p.curPattern);
    std::string name = g.fit(Font::Bold, 12, pat ? pat->name : "", 150);
    Rect nr{t.x + 108, t.y + 2, g.width(Font::Bold, 12, name) + 22, 20};
    ui.titleText(t.x + 113, t.cy(), name, pink);
    float ax = nr.r() - 6;
    g.tri(ax - 4, t.cy() - 1, ax + 3, t.cy() - 1, ax - .5f, t.cy() + 3, {0x69767b});
    ui.hint(nr, "Pattern being edited - click to switch, add, clone or rename");
    if (ui.press(nr) || ui.press(nr, 1)) ui.menu(nr.x, t.b(), patternMenu());

    float rx = t.r();
    if (ui.button({rx - 19, t.y + 4, 16, 16}, "x", false, "Close (F6)")) w.open = false;
    if (ui.pill({rx - 49, t.y + 2, 23, 19}, "piano", false, "Piano roll (F7)")) ui.toggle("piano");
    if (ui.pill({rx - 76, t.y + 2, 23, 19}, "mixer", false, "Mixer (F9)")) ui.toggle("mixer");
    g.tech(rx - 154, t.cy() + 2, 6, "SWING", {0xa3adb0}, 1.1f);
    for (int i = 0; i < 9; ++i) g.rect({rx - 126 + float(i) * 4, t.y + 3, 1, i % 4 == 0 ? 6.f : 4.f}, {0x6a757a});
    if (float v = p.swing; ui.hfader(uid("swing"), {rx - 130, t.y + 9, 42, 10}, v, 0, std::format("Swing: {:.0f}%", p.swing * 100))) { p.swing = v; edit(); }

    // --- channel rows ---
    Rect foot{r.x, r.b() - 23, r.w, 23};
    Rect body{r.x, t.b() + 1, r.w, foot.y - t.b() - 1};
    g.vgrad(body, {0x626c71}, {0x5b656a});
    if (!pat) return;
    static float scroll = 0;
    float total = float(p.channels.size()) * 30 + 34;
    if (ui.over(body) && ui.in.wheel != 0 && ui.in.x > r.x + 56) scroll -= ui.in.wheel * 30;
    scroll = std::clamp(scroll, 0.f, std::max(0.f, total - body.h));

    int patTicks = pat->ticks();
    int cols = std::max(16, int((r.w - 172) / 16));
    int page = 0; // follows the playhead through long patterns
    int64_t play = eng.playing ? patternPos() : -1;
    if (play >= 0 && opt.autoscroll) page = int(play / kStep) / cols;
    static int manual = 0;
    if (play < 0) page = manual = std::clamp(manual, 0, std::max(0, (patTicks / kStep - 1) / cols));

    g.push(body);
    float y0 = body.y + 12 - scroll;
    for (size_t i = 0; i < p.channels.size(); ++i) {
        auto& c = p.channels[i];
        float cy = y0 + float(i) * 30;
        if (cy + 15 < body.y || cy - 15 > body.b()) continue;
        if (ui.led(r.x + 10, cy, !c.mute, c.mute ? "Muted - click to unmute, right-click to solo" : "Mute channel (right-click to solo)")) { c.mute = !c.mute; edit(); }
        if (ui.press({r.x + 4, cy - 7, 13, 14}, 1)) {
            bool solo = !c.mute && std::ranges::all_of(p.channels, [&](auto& o) { return o.id == c.id || o.mute; });
            for (auto& o : p.channels) o.mute = !solo && o.id != c.id;
            edit();
        }
        if (float v = c.pan * .5f + .5f; ui.knob(uid("cpan", c.id), r.x + 27, cy, 7.2f, v, .5f, std::format("{} panning: {:+.0f}%", c.name, c.pan * 100))) { c.pan = std::fabs(v - .5f) < .008f ? 0 : v * 2 - 1; edit(); }
        if (ui.knob(uid("cvol", c.id), r.x + 45, cy, 7.2f, c.vol, kUnity, std::format("{} volume: {:.0f}%", c.name, faderGain(c.vol) * 100))) edit();

        // Channel button
        Rect b{r.x + 59, cy - 12, 74, 24};
        bool hot = ui.over(b);
        Color col = c.color;
        g.round({b.x - 1, b.y - 1, 90, 27}, 3, Color(0x3b4549), Color(0x858f93));
        g.rect({b.x, b.y, 88, 24}, line);
        g.vgrad(b.in(1), light(col, hot ? .3f : .22f), dark(col, hot ? .0f : .1f));
        g.bevel(b.in(1), light(col, .42f), dark(col, .3f));
        g.push(b.in(2));
        g.round({b.r() - 20, b.y + 5, 15, 14}, 2.5f, light(col, .5f).fade(.55f), light(col, .5f).fade(.55f), 1);
        g.icon(c.icon, b.r() - 12.5f, b.cy() + 1, 13, Color(0x000000, .35f), 1.3f);
        g.icon(c.icon, b.r() - 12.5f, b.cy(), 13, light(col, .8f), 1.3f);
        std::string nm = g.fit(Font::Sans, 11, c.name, 46);
        float nx = b.x + 4 + (48 - g.width(Font::Sans, 11, nm)) / 2;
        g.text(Font::Sans, 11, nx + 1, b.cy() + 1, nm, Color(0x000000, .5f));
        g.text(Font::Sans, 11, nx, b.cy(), nm, light(col, .82f));
        g.pop();
        for (float k = 0; k < 13; k += 3) { // ribbed grip
            g.rect({b.r() + k, b.y + 1, 2, 22}, {0x687277});
            g.rect({b.r() + k + 2, b.y + 1, 1, 22}, {0x14181a});
        }
        if (hot) {
            ui.hintText = std::format("{} - {} - click opens the plugin, right-click for options", c.name, c.plugin.name.empty() ? "no instrument" : c.plugin.name);
            if (ui.press(b)) { selectChannel(c.id); openPlugin(std::format("plug:{}", c.id)); }
            else if (ui.press(b, 1)) { selectChannel(c.id); ui.menu(ui.in.x, ui.in.y, channelMenu(c.id)); }
        }
        Rect grip{b.r(), b.y, 14, 24};
        ui.hint(grip, std::format("Routed to {} - click to select it in the mixer", p.mix[size_t(c.mixer)].name));
        if (ui.press(grip)) { selectChannel(c.id); if (p.curMix != c.mixer) { p.curMix = c.mixer; sync(); } }

        // Selection LED doubles as activity light
        Rect sl{r.x + 151, cy - 8, 10, 17};
        bool sel = c.id == p.curChannel;
        g.round({sl.x + 2, sl.y, 6, 17}, 3, {0x101a1c});
        g.round({sl.x + 3.5f, sl.y + 2, 3, 13}, 1.5f, mix(Color(sel ? 0x58d848 : 0x46545a), Color(0xffffff), flash[i] * .8f));
        if (sel) g.round({sl.x + 1, sl.y - 1, 8, 19}, 4, Color(0x60ff50, .2f));
        ui.hint(sl, "Select channel");
        if (ui.press(sl)) selectChannel(c.id);

        // Steps, or a miniature piano roll when the lane holds real notes
        float sx = r.x + 167;
        const auto* ns = pat->find(c.id);
        if (!ns || isSteps(*ns, c.root)) {
            for (int s = 0; s < cols; ++s) {
                int step = page * cols + s;
                bool on = ns && std::ranges::any_of(*ns, [&](auto& n) { return n.start == step * kStep; });
                bool inside = step * kStep < patTicks;
                bool here = play >= 0 && int(play / kStep) == step;
                float x = sx + float(s) * 16;
                stepButton(g, x, cy - 10, on, step / 4 % 2, here ? (on ? 1.f : .35f) : 0);
                if (!inside) g.rect({x, cy - 10, 13, 21}, Color(0x5f686d, .6f));
            }
            Rect sr{sx - 1, cy - 11, float(cols) * 16, 23};
            for (int btn : {0, 1}) {
                Id id = uid(btn ? "stepR" : "stepL", c.id);
                if (!ui.drag(id, sr, btn)) continue;
                auto cell = [&](float mx) { return page * cols + std::clamp(int((mx - sx + 1) / 16), 0, cols - 1); };
                int to = cell(ui.in.x), from = ui.first() ? to : cell(ui.in.x - ui.in.dx);
                auto& notes = pat->notes(c.id);
                if (ui.first()) stepPaint = !btn && std::ranges::find(notes, to * kStep, &Note::start) == notes.end();
                // Cover every step crossed since the last frame.
                for (int step = std::min(from, to); step <= std::max(from, to); ++step) {
                auto it = std::ranges::find(notes, step * kStep, &Note::start);
                if (stepPaint && it == notes.end()) { notes.push_back({.start = step * kStep, .key = c.root}); edit(); if (!eng.playing && ui.first() && opt.audition) playNote(c.id, c.root); }
                else if (!stepPaint && it != notes.end()) { notes.erase(it); edit(); }
                }
                selectChannel(c.id);
            }
            ui.hint(sr, "Steps - left adds or removes, right erases, drag to paint");
        } else {
            Rect m{sx - 1, cy - 12, float(cols) * 16 - 1, 25};
            ui.inset(m, {0x46555b});
            clipLane(m.in(2), Pattern{.lanes = {{c.id, *ns}}}, page * cols * kStep, cols * kStep, note);
            if (play >= 0) { float px = m.x + float(play - page * cols * kStep) / float(cols * kStep) * m.w; if (px >= m.x && px < m.r()) g.rect({px, m.y + 1, 1, m.h - 2}, amber); }
            ui.hint(m, "Piano roll data - click to edit");
            if (ui.press(m)) { selectChannel(c.id); ui.raise("piano"); }
        }
    }
    // Adding a channel is also possible from the empty row.
    float ay = y0 + float(p.channels.size()) * 30;
    Rect add{r.x + 59, ay - 10, 88, 20};
    if (ui.button(add, "plus", false, "Add channel")) {
        std::vector<MenuItem> m;
        for (auto& d : vst::scan()) if (d.instrument) m.push_back({d.name, [this, d] { addInstrument(d); }});
        ui.menu(add.x, add.b(), m);
    }
    g.pop();

    // --- footer ---
    g.vgrad(foot, {0x4b555a}, {0x3d464b});
    g.rect({foot.x, foot.y, foot.w, 1}, {0x7b8589});
    ui.combo({foot.x + 2, foot.y + 4, 129, 17}, std::format("{} channels", p.channels.size()), "Select a channel", [this] {
        std::vector<MenuItem> m;
        for (auto& c : p.channels) m.push_back({c.name, [this, id = c.id] { selectChannel(id); }, c.id == p.curChannel});
        return m;
    });
    int pages = std::max(1, (patTicks / kStep + cols - 1) / cols), here = play >= 0 ? int(play / kStep) % cols : -1;
    for (int s = 0; s < 16; ++s) {
        Rect d{r.x + 144 + float(s) * 16, foot.y + 6, 14, 4};
        bool on = here >= 0 ? here * 16 / cols == s : pages > 1 && s * pages / 16 == page;
        g.rect(d, line);
        g.rect(d.in(1), Color(on ? 0x8ff080 : 0x2b3438));
    }
    Rect pg{r.x + 144, foot.y + 2, 256, 14};
    if (pages > 1) ui.hint(pg, std::format("Pattern page {}/{} - click to jump", page + 1, pages));
    if (pages > 1 && ui.press(pg)) manual = std::clamp(int((ui.in.x - pg.x) / pg.w * float(pages)), 0, pages - 1);
}
