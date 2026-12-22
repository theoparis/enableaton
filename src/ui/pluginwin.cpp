#include "app.h"

// Generic editor: every parameter as a knob, so any VST3 is usable inside the
// DAW. Plugins with their own GUI can also open it in a native window.
void App::pluginWindow(SubWindow& w, Rect r, const std::string& id) {
    using namespace skin;
    std::string title;
    auto* ref = pluginRef(id, title);
    if (!ref || !ref->inst) { w.open = false; return; }
    auto& plug = *ref->inst;
    if (ui.button({r.r() - 19, r.y + 4, 15, 15}, "x", false, "Close")) w.open = false;
    static std::map<std::string, bool> native; // probing creates a view, so remember the answer
    auto it = native.find(ref->uid);
    if (it == native.end()) it = native.emplace(ref->uid, plug.hasEditor()).first;
    float right = r.r() - 24;
    if (it->second) {
        Rect b{right - 62, r.y + 4, 60, 15};
        if (ui.button(b, "", false, "Open the plugin's own interface")) { std::string err; if (!plug.openEditor(err)) ui.say(err); }
        g.tech(b.cx() - Gfx::techW(7, "EDITOR") / 2 + 1, b.cy(), 7, "EDITOR", {0xe8eeee}, 1.2f);
        right = b.x;
    }
    ui.titleText(r.x + 6, r.y + 12, g.fit(Font::Bold, 12, title, right - r.x - 14));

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
