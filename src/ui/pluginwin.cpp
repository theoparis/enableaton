#include "app.h"
#include "vst/editor_x11.h"

namespace { constexpr float kEdge = 10, kTitle = 23; } // sub-window frame around a native view

bool App::hasNative(const PluginRef& r) {
    static std::map<std::string, bool> known; // probing creates a view, so remember the answer
    auto it = known.find(r.uid);
    if (it == known.end()) it = known.emplace(r.uid, r.inst && r.inst->hasEditor()).first;
    return it->second;
}

// The plugin's own GUI, living inside the sub-window.
void App::nativeView(SubWindow& w, Rect body, vst::Plugin& plug, const std::string& id) {
    bool opened = !plug.editor();
    if (opened) {
        std::string err;
        if (!plug.openEditor(err, x11Window)) { ui.say(err); knobView.insert(id); return; }
    }
    auto& ed = *plug.editor();
    float k = g.scale;
    w.resizable = ed.resizable();
    if (!w.resizable) w.maximised = false;
    w.minW = 180;
    w.minH = 60;
    bool snap = ed.resized();
    if (!snap && w.resizable) {
        ed.request(int(std::lround((w.r.w - kEdge) * k)), int(std::lround((w.r.h - kEdge - kTitle) * k)));
        snap = ed.resized();
    }
    int vw, vh;
    ed.size(vw, vh);
    if (snap || !w.resizable) { w.r.w = float(vw) / k + kEdge; w.r.h = float(vh) / k + kEdge + kTitle; }
    if (opened) { // keep a large GUI on screen
        w.r.x = std::max(ui.winArea.x, std::min(w.r.x, ui.winArea.r() - w.r.w));
        w.r.y = std::max(ui.winArea.y, std::min(w.r.y, ui.winArea.b() - w.r.h));
    }
    g.rect(body, {0x1c2429});
    if (auto* r = [&] { std::string t; return pluginRef(id, t); }()) placements.push_back({id, r->inst, body});
}

// Native views sit above our GL surface, so cut out whatever should cover them.
void App::placeEditors() {
    float k = g.scale;
    auto px = [&](Rect r) {
        int x = int(std::floor(r.x * k)), y = int(std::floor(r.y * k));
        return vst::PxRect{x, y, int(std::ceil(r.r() * k)) - x, int(std::ceil(r.b() * k)) - y};
    };
    auto list = std::move(placements);
    placements.clear();
    for (auto& pl : list) {
        auto* ed = pl.plug->editor();
        auto it = std::ranges::find(ui.wins, pl.id, &SubWindow::id);
        if (!ed || it == ui.wins.end() || !it->open) continue;
        std::vector<vst::PxRect> holes;
        auto cover = [&](Rect r) { if (Rect c = r.cut(pl.body); c.w > 0 && c.h > 0) holes.push_back(px(c)); };
        for (auto up = it + 1; up != ui.wins.end(); ++up) if (up->open) cover(up->maximised ? ui.winArea : up->r);
        cover(ui.modal);
        if (ed->place(int(std::lround(pl.body.x * k)), int(std::lround(pl.body.y * k)), px(pl.body.cut(ui.winArea)), holes)) { ui.closeMenu(); ui.raise(pl.id); }
    }
}

// A plugin's own GUI when it has one, otherwise every parameter as a knob, so
// any VST3 is usable inside the DAW.
void App::pluginWindow(SubWindow& w, Rect r, const std::string& id) {
    using namespace skin;
    std::string title;
    auto* ref = pluginRef(id, title);
    if (!ref || !ref->inst) { w.open = false; return; }
    auto& plug = *ref->inst;
    if (ui.button({r.r() - 19, r.y + 4, 15, 15}, "x", false, "Close")) w.open = false;
    bool panel = hasPanel(plug), native = !panel && hasNative(*ref), embed = native && x11Window && !knobView.contains(id);
    float right = r.r() - 24;
    if (panel || (native && !(embed && plug.params().empty()))) {
        bool own = embed || (panel && !knobView.contains(id));
        const char* label = own ? "KNOBS" : "EDITOR";
        Rect b{right - 62, r.y + 4, 60, 15};
        if (ui.button(b, "", false, own ? "Show all parameters as knobs" : "Show the plugin's own interface")) {
            if (panel) {
                if (own) knobView.insert(id);
                else knobView.erase(id);
            } else if (!x11Window) { std::string err; if (!plug.openEditor(err)) ui.say(err); }
            else if (embed) { knobView.insert(id); w.maximised = false; knobSize(w, plug.params().size()); }
            else knobView.erase(id);
            return;
        }
        g.tech(b.cx() - Gfx::techW(7, label) / 2 + 1, b.cy(), 7, label, {0xe8eeee}, 1.2f);
        right = b.x;
    }
    ui.titleText(r.x + 6, r.y + 12, g.fit(Font::Bold, 12, title, right - r.x - 14));

    if (!w.open) return;
    if (panel && !knobView.contains(id)) { wavePanel({r.x, r.y + kTitle, r.w, r.h - kTitle}, id, ref->inst); return; }
    if (embed) { nativeView(w, {r.x, r.y + kTitle, r.w, r.h - kTitle}, plug, id); return; }

    Rect body{r.x + 1, r.y + 23, r.w - 2, r.h - 24};
    g.rect(body, line);
    g.vgrad(body.in(1), {0x4b565d}, {0x343e44});
    g.bevel(body.in(1), {0x6d797f}, {0x262e33});
    auto& ps = plug.params();
    if (ps.empty()) { g.text(Font::Sans, 11, body.x + 12, body.y + 20, "This plugin has no parameters.", dim); return; }
    constexpr float CW = 62, CH = 66;
    int cols = std::max(1, int((body.w - 14) / CW)), rows = (int(ps.size()) + cols - 1) / cols;
    static std::map<std::string, float> scrolls;
    float& sc = scrolls[id];
    float total = float(rows) * CH + 8;
    bool bar = total > body.h;
    if (bar) ui.scrollV(uid("ps" + id), {body.r() - 13, body.y + 1, 12, body.h - 2}, sc, body.h, total);
    else sc = 0;
    g.push(body.in(1));
    for (size_t i = 0; i < ps.size(); ++i) {
        float x = body.x + 7 + float(int(i) % cols) * CW, y = body.y + 6 + float(int(i) / cols) * CH - sc;
        if (y + CH < body.y || y > body.b()) continue;
        auto& q = ps[i];
        float v = float(plug.get(q.id));
        std::string val = plug.display(q.id);
        if (!q.units.empty()) val += " " + q.units;
        g.round({x + 1, y, CW - 3, CH - 4}, 3, Color(0x000000, .16f), Color(0x000000, .08f));
        std::string nm = g.fit(Font::Sans, 10, q.name, CW - 8);
        g.text(Font::Sans, 10, x + CW / 2 - 1 - g.width(Font::Sans, 10, nm) / 2, y + 8, nm, {0xc9d3d5});
        for (int k = 0; k <= 10; ++k) { float a = (float(k) / 10 - .5f) * 4.71f; g.line(x + CW / 2 - 1 + std::sin(a) * 16, y + 32 - std::cos(a) * 16, x + CW / 2 - 1 + std::sin(a) * 18, y + 32 - std::cos(a) * 18, 1, {0x7d8a90}); }
        if (ui.knob(uid("pp" + id, int64_t(q.id)), x + CW / 2 - 1, y + 32, 12, v, float(q.def), q.name + ": " + val)) {
            if (q.steps > 0) { // steer stepped values by whole steps
                float cur = float(plug.get(q.id)), one = 1.f / float(q.steps);
                static float acc = 0;
                acc += v - cur;
                if (std::fabs(acc) >= std::min(one * .5f, .1f)) { v = std::round(cur / one + (acc > 0 ? 1.f : -1.f)) * one; acc = 0; plug.set(q.id, v); touched(); }
            } else { plug.set(q.id, v); touched(); }
        }
        val = g.fit(Font::Sans, 9.5f, val, CW - 6);
        g.text(Font::Sans, 9.5f, x + CW / 2 - 1 - g.width(Font::Sans, 9.5f, val) / 2, y + 55, val, {0x9fd0b8});
    }
    if (ui.over(body) && ui.in.wheel != 0 && ui.in.shift()) sc -= ui.in.wheel * 40;
    g.pop();
}
