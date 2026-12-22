// Front panel for the bundled Enable Wave plugin, like the mixer's EQ panel is for
// Enable EQ. Every control is an ordinary VST3 parameter; the curves are computed
// from the same wave.h the processor uses.
#include "app.h"
#include "common/wave.h"
#include <map>

namespace w = wave;

namespace {
constexpr float kPanelW = 884, kPanelH = 582, kGap = 4;
constexpr int kLowKey = 24, kWhites = 43; // C2 .. C8 as the piano roll names them

struct State {
    std::weak_ptr<vst::Plugin> plug; // a window id can outlive its plugin
    int preset = -1;                 // -1 = none known
    int env = 0, lfo = 0;
    int dragSrc = 0;                 // modulation source being dragged to a knob
    float fromX = 0, fromY = 0;
    int lastKnob = -1, key = -1;
    float acc = 0;
    struct Shape { int table = -1; std::vector<std::array<float, 97>> frames; } shape[2];
};
std::map<std::string, State> states;

Color sourceColor(int s) {
    switch (s) {
    case w::SrcEnv1: case w::SrcEnv2: return {0x7cc6e0};
    case w::SrcLfo1: case w::SrcLfo2: return {0xf0a840};
    case w::SrcMacro1: case w::SrcMacro2: case w::SrcMacro3: case w::SrcMacro4: return {0x8fe07a};
    default: return {0xe0b4c0};
    }
}

struct Panel {
    App& a;
    Ui& ui;
    Gfx& g;
    vst::Plugin& pl;
    std::string id;
    State& st;
    std::weak_ptr<vst::Plugin> weak; // for menu entries, which run later

    float get(int p) const { return float(pl.get(uint32_t(p))); }
    float plain(int p) const { return float(pl.plain(uint32_t(p), pl.get(uint32_t(p)))); }
    int list(int p) const { return int(std::lround(plain(p))); }
    void set(int p, float norm) { pl.set(uint32_t(p), norm); a.touched(); }
    void setPlain(int p, float v) { pl.set(uint32_t(p), pl.normal(uint32_t(p), v)); a.touched(); }
    std::function<void()> later(int p, float v) const { // menu action
        return [&a = a, weak = weak, p, v] { if (auto q = weak.lock()) { q->set(uint32_t(p), q->normal(uint32_t(p), v)); a.touched(); } };
    }
    std::string value(int p) const {
        auto& q = pl.params()[size_t(p)];
        float v = plain(p);
        if (q.units == "Hz") return v >= 1000 ? std::format("{:.2f} kHz", v / 1000) : v >= 100 ? std::format("{:.0f} Hz", v) : std::format("{:.2f} Hz", v);
        if (q.units == "s") return v < 1 ? std::format("{:.0f} ms", v * 1000) : std::format("{:.2f} s", v);
        if (q.units == "%") return std::format("{:.0f}%", v);
        if (q.units == "ct" || q.units == "deg") return std::format("{:.0f} {}", v, q.units);
        if (q.steps && v == 0 && !q.units.empty()) return "0";
        return pl.display(uint32_t(p)) + (q.units.empty() || q.steps ? "" : " " + q.units);
    }
    std::string describe(int p) const { return pl.params()[size_t(p)].name + ": " + value(p); }
    Id uidOf(int p) const { return uid("wave" + id, p); }

    // --- modulation ---
    static int slot(int i, int field) { return w::Mod1 + i * w::kModParams + field; }
    int freeSlot() const {
        for (int i = 0; i < w::kMods; ++i) if (!list(slot(i, w::Source)) || !list(slot(i, w::Dest))) return i;
        return -1;
    }
    void assign(int src, int dest) {
        for (int i = 0; i < w::kMods; ++i)
            if (list(slot(i, w::Source)) == src && list(slot(i, w::Dest)) == dest) { ui.say(std::format("{} already modulates {}", w::kSourceNames[src], w::kDests[dest].name)); return; }
        int i = freeSlot();
        if (i < 0) { ui.say("All modulation slots are in use - clear one in the matrix"); return; }
        setPlain(slot(i, w::Source), float(src));
        setPlain(slot(i, w::Dest), float(dest));
        setPlain(slot(i, w::Amount), 25);
        ui.say(std::format("{} now modulates {} - set the amount in slot {} of the matrix", w::kSourceNames[src], w::kDests[dest].name, i + 1));
    }
    void clearSlot(int i) { for (int f = 0; f < w::kModParams; ++f) setPlain(slot(i, f), 0); }

    std::vector<MenuItem> knobMenu(int p) {
        std::vector<MenuItem> m{{describe(p), {}}, {"Reset to default", [&a = a, weak = weak, p] { if (auto q = weak.lock()) { q->set(uint32_t(p), q->params()[size_t(p)].def); a.touched(); } }}};
        int dest = w::destOf(p);
        if (!dest) return m;
        bool any = false;
        for (int i = 0; i < w::kMods; ++i) {
            int s = list(slot(i, w::Source));
            if (!s || list(slot(i, w::Dest)) != dest) continue;
            if (!any) m.push_back(separator());
            any = true;
            m.push_back({std::format("Remove {} ({:+.0f}%)", w::kSourceNames[s], plain(slot(i, w::Amount))), [&a = a, weak = weak, i] {
                if (auto q = weak.lock()) for (int f = 0; f < w::kModParams; ++f) q->set(uint32_t(slot(i, f)), q->normal(uint32_t(slot(i, f)), 0));
                a.touched();
            }});
        }
        m.push_back(separator());
        int i = freeSlot();
        m.push_back({i < 0 ? "All modulation slots are in use" : "Modulate with", {}});
        if (i >= 0)
            for (int s = 1; s < w::kSources; ++s)
                m.push_back({std::string("   ") + w::kSourceNames[s], [&a = a, weak = weak, i, s, dest] {
                    auto q = weak.lock();
                    if (!q) return;
                    for (auto [f, v] : {std::pair{int(w::Source), float(s)}, {int(w::Dest), float(dest)}, {int(w::Amount), 25.f}}) q->set(uint32_t(slot(i, f)), q->normal(uint32_t(slot(i, f)), v));
                    a.touched();
                }});
        return m;
    }

    // --- controls ---
    void small(float cx, float cy, std::string_view s, Color c = {0xd3dbdc}) {
        float x = std::round(cx - g.width(Font::Sans, 9.5f, s) / 2);
        g.text(Font::Sans, 9.5f, x + 1, cy + 1, s, Color(0x1b2226, .55f));
        g.text(Font::Sans, 9.5f, x, cy, s, c);
    }

    void knob(int p, float cx, float cy, std::string_view label, float rad = 12) {
        float v = get(p);
        int dest = w::destOf(p);
        Rect hit{cx - rad - 5, cy - rad - 5, rad * 2 + 10, rad * 2 + 18};
        bool target = st.dragSrc && dest;
        for (int i = 0; i <= 10; ++i) {
            float t = (float(i) / 10 - .5f) * 4.71f, s = std::sin(t), c = std::cos(t);
            g.line(cx + s * (rad + 3.2f), cy - c * (rad + 3.2f), cx + s * (rad + 5), cy - c * (rad + 5), 1, {0x2f383d});
        }
        if (dest) // reach of each modulation around the knob
            for (int i = 0, ring = 0; i < w::kMods; ++i) {
                int s = list(slot(i, w::Source));
                if (!s || list(slot(i, w::Dest)) != dest) continue;
                float amt = get(slot(i, w::Amount)) * 2 - 1, lo = w::bipolar(s) ? v - std::fabs(amt) : std::min(v, v + amt), hi = w::bipolar(s) ? v + std::fabs(amt) : std::max(v, v + amt);
                lo = std::clamp(lo, 0.f, 1.f); hi = std::clamp(hi, 0.f, 1.f);
                g.arc(cx, cy, rad + 4 + float(ring) * 2.2f, (lo - .5f) * 4.71f, (hi - .5f) * 4.71f, 1.9f, sourceColor(s));
                ring = std::min(ring + 1, 2);
            }
        if (target) {
            bool here = ui.over(hit);
            g.ring(cx, cy, rad + 5, here ? 2.4f : 1.2f, sourceColor(st.dragSrc).fade(here ? 1 : .6f));
            if (here && !ui.in.down[0]) { assign(st.dragSrc, dest); st.dragSrc = 0; }
        }
        std::string tip = describe(p) + (dest ? "  (right-click to modulate)" : "");
        if (ui.knob(uidOf(p), cx, cy, rad, v, float(pl.params()[size_t(p)].def), tip)) { set(p, v); st.lastKnob = p; }
        if (ui.press(hit, 1)) ui.menu(ui.in.x, ui.in.y, knobMenu(p));
        bool show = !st.dragSrc && ((ui.over(hit) && !ui.busy()) || (ui.busy() && st.lastKnob == p));
        small(cx, cy + rad + 11, show ? value(p) : std::string(label), show ? Color(0xb8f0c4) : Color(0xd3dbdc));
    }

    // Whole-number field: drag, wheel or double-click.
    void number(int p, Rect r, std::string_view label) {
        auto& q = pl.params()[size_t(p)];
        if (!label.empty()) {
            g.text(Font::Sans, 9.5f, r.x - g.width(Font::Sans, 9.5f, label) - 4, r.cy(), label, {0xc3cdcf});
        }
        ui.inset(r, skin::field);
        std::string s = value(p);
        g.text(Font::Bold, 10.5f, std::round(r.cx() - g.width(Font::Bold, 10.5f, s) / 2), r.cy(), s, ui.over(r) ? Color(0xe4f4ea) : skin::fieldText);
        ui.hint(r, describe(p) + "  (drag up or down)");
        bool reset = ui.over(r) && ui.in.dbl && ui.in.pressed[0];
        if (reset) { set(p, float(q.def)); return; }
        float move = 0;
        if (ui.drag(uidOf(p), r)) {
            if (ui.first()) st.acc = 0;
            else st.acc -= ui.in.dy / (q.steps ? 7.f : 1.5f);
            st.lastKnob = p;
            move = std::trunc(st.acc);
            st.acc -= move;
        }
        if (ui.over(r) && ui.in.wheel != 0) move = ui.in.wheel > 0 ? 1 : -1;
        if (move != 0) {
            float lo = float(pl.plain(uint32_t(p), 0)), hi = float(pl.plain(uint32_t(p), 1));
            setPlain(p, std::clamp(std::round(plain(p)) + move, lo, hi));
        }
    }

    template <size_t N> void choice(int p, Rect r, const char* const (&names)[N], bool arrows = false) {
        int cur = std::clamp(list(p), 0, int(N) - 1);
        if (arrows) {
            for (int d : {-1, 1}) {
                Rect b{r.r() - (d < 0 ? 30 : 15), r.y, 15, r.h};
                if (ui.button(b, "", false, d < 0 ? "Previous" : "Next")) setPlain(p, float((cur + d + int(N)) % int(N)));
                float f = float(d);
                g.tri(b.cx() - 2 * f, b.cy() - 3.5f, b.cx() - 2 * f, b.cy() + 3.5f, b.cx() + 2.5f * f, b.cy(), {0xe4eaea});
            }
            r.w -= 31;
        }
        ui.combo(r, names[cur], describe(p), [&] {
            std::vector<MenuItem> m;
            for (int i = 0; i < int(N); ++i) m.push_back({names[i], later(p, float(i)), i == cur});
            return m;
        });
        if (ui.over(r) && ui.in.wheel != 0) setPlain(p, float(std::clamp(cur - (ui.in.wheel > 0 ? 1 : -1), 0, int(N) - 1)));
    }
    void toggle(int p, float cx, float cy, std::string_view tip) {
        bool on = list(p);
        if (ui.led(cx, cy, on, tip)) setPlain(p, on ? 0 : 1);
    }

    // --- frames ---
    void box(Rect r, bool lit = true) {
        g.rect(r, skin::line);
        g.vgrad(r.in(1), Color(lit ? 0x6b767b : 0x596368), Color(lit ? 0x4e585d : 0x454e53));
        g.bevel(r.in(1), {0x8d979b}, {0x3a4348});
    }
    Rect head(Rect r, float w = 0) { // title strip; returns its area
        Rect h{r.x + 2, r.y + 2, (w > 0 ? w : r.w) - 4, 19};
        g.vgrad(h, {0x475157}, {0x353e43});
        g.rect({h.x, h.b(), h.w, 1}, skin::line);
        g.rect({h.x, h.b() + 1, h.w, 1}, Color(0xffffff, .13f));
        return h;
    }
    void display(Rect r) {
        g.rect(r, skin::line);
        g.rect({r.x, r.b(), r.w, 1}, Color(0xffffff, .2f));
        g.vgrad(r.in(1), {0x0c171e}, {0x16262f});
    }
    void route(int p, float x, float cy) {
        g.text(Font::Sans, 9.5f, x, cy, "Filter", {0xb9c4c7});
        toggle(p, x + g.width(Font::Sans, 9.5f, "Filter") + 9, cy, "Send through the filter");
    }

    // --- sections ---
    void osc(Rect r, int which) {
        int b = which ? w::OscB : w::OscA;
        bool on = list(b + w::On);
        box(r, on);
        Rect h = head(r);
        toggle(b + w::On, h.x + 10, h.cy(), which ? "Oscillator B on/off" : "Oscillator A on/off");
        ui.titleText(h.x + 20, h.cy(), which ? "OSC B" : "OSC A");
        choice(b + w::Table, {h.x + 64, h.y + 1, h.w - 64 - 56, 17}, w::kTables, true);
        route(b + w::Route, h.r() - 50, h.cy());

        float y = r.y + 27;
        number(b + w::Oct, {r.x + 28, y, 28, 16}, "Oct");
        number(b + w::Semi, {r.x + 85, y, 28, 16}, "Semi");
        number(b + w::Fine, {r.x + 140, y, 40, 16}, "Fine");
        number(b + w::Unison, {r.x + 223, y, 24, 16}, "Unison");
        g.text(Font::Sans, 9.5f, r.x + 250, y + 8, "voices", {0x9aa4a8});

        waveView({r.x + 7, y + 21, r.w - 14, 84}, which, on);

        float k1 = y + 125, k2 = k1 + 47, cw = (r.w - 14) / 6, x0 = r.x + 7 + cw / 2;
        knob(b + w::Pos, x0, k1, "Position");
        knob(b + w::Detune, x0 + cw, k1, "Detune");
        knob(b + w::Blend, x0 + cw * 2, k1, "Blend");
        knob(b + w::Width, x0 + cw * 3, k1, "Width");
        knob(b + w::Pan, x0 + cw * 4, k1, "Pan");
        knob(b + w::Level, x0 + cw * 5, k1, "Level");
        // Warp: mode and amount belong together.
        Rect wr{r.x + 7, k2 - 17, cw * 3 - 4, 42};
        g.round(wr, 3, Color(0x000000, .2f), Color(0x000000, .1f));
        small(wr.x + 40, wr.b() - 8, "Warp mode");
        choice(b + w::Warp, {wr.x + 5, wr.y + 7, 76, 18}, w::kWarps);
        knob(b + w::WarpAmt, wr.r() - 24, k2, list(b + w::Warp) ? "Amount" : "(off)", 11);
        knob(b + w::Phase, x0 + cw * 3.4f, k2, "Phase", 11);
        knob(b + w::Rand, x0 + cw * 4.6f, k2, "Random", 11);
    }

    // The whole table in perspective, the frame being played in front of it.
    void waveView(Rect r, int which, bool on) {
        int b = which ? w::OscB : w::OscA, table = list(b + w::Table), other = which ? w::OscA : w::OscB;
        auto& sh = st.shape[which];
        constexpr size_t N = 96;
        auto sample = [&](int t, float pos, std::array<float, N + 1>& out) { w::frame(t, pos, std::span(out).first(N)); out[N] = out[0]; };
        if (sh.table != table) {
            sh.table = table;
            sh.frames.resize(16);
            for (size_t i = 0; i < 16; ++i) sample(table, float(i) / 15, sh.frames[i]);
        }
        display(r);
        ui.hint(r, describe(b + w::Pos) + "  (drag up or down to move through the table)");
        if (ui.over(r) && ui.in.wheel != 0) set(b + w::Pos, std::clamp(get(b + w::Pos) + ui.in.wheel * .03f, 0.f, 1.f));
        if (ui.drag(uid("wview" + id, which), r) && !ui.first() && ui.in.dy != 0) { set(b + w::Pos, std::clamp(get(b + w::Pos) - ui.in.dy / 90, 0.f, 1.f)); st.lastKnob = b + w::Pos; }
        g.push(r.in(1));
        for (int i = 1; i < 8; ++i) g.rect({r.x + r.w * float(i) / 8, r.y, 1, r.h}, Color(0x2d3e48, .5f));
        for (int i = 1; i < 4; ++i) g.rect({r.x, r.y + r.h * float(i) / 4, r.w, 1}, Color(0x2d3e48, .5f));
        const float skew = 62, rise = 40, amp = 15, ww = r.w - skew - 20, x0 = r.x + 10, y0 = r.b() - amp - 6;
        auto curve = [&](const std::array<float, N + 1>& s, float depth, float width, Color c) {
            float ox = x0 + depth * skew, oy = y0 - depth * rise, lx = ox, ly = oy - s[0] * amp;
            for (size_t i = 1; i <= N; ++i) {
                float x = ox + ww * float(i) / N, y = oy - s[i] * amp;
                g.line(lx, ly, x, y, width, c);
                lx = x; ly = y;
            }
        };
        float pos = get(b + w::Pos);
        for (int i = 15; i >= 0; --i) {
            float d = float(i) / 15;
            curve(sh.frames[size_t(i)], d, 1, mix(Color(0x6fb58c), Color(0x23434a), .25f + d * .7f).fade(on ? .75f : .3f));
        }
        std::array<float, N + 1> cur, out, src;
        sample(table, pos, cur);
        int mode = list(b + w::Warp);
        float amt = get(b + w::WarpAmt);
        bool fm = mode == w::WarpFM && list(other + w::On);
        if (fm) sample(list(other + w::Table), get(other + w::Pos), src);
        auto at = [&](const std::array<float, N + 1>& s, float t) { float x = std::clamp(t, 0.f, 1.f) * N; size_t j = std::min(size_t(x), N - 1); return s[j] + (s[j + 1] - s[j]) * (x - float(j)); };
        for (size_t i = 0; i <= N; ++i) {
            float t = float(i) / N;
            if (i == N) { out[i] = out[0]; break; }
            float q = fm ? w::frac(t + src[i] * amt * amt * 2) : w::warpPhase(mode, t, amt), y = at(cur, q);
            out[i] = mode == w::WarpFold ? w::fold(y, amt) : y;
        }
        curve(out, pos, 3.6f, Color(0xf0c040, on ? .2f : .05f));
        curve(out, pos, 1.5f, Color(0xffd860, on ? 1 : .4f));
        std::string tag = std::format("{:.0f}%", pos * 100);
        g.text(Font::Bold, 10, r.x + 6, r.y + 9, tag, {0xffd860});
        if (mode) g.text(Font::Sans, 10, r.r() - 6 - g.width(Font::Sans, 10, w::kWarps[mode]), r.b() - 9, w::kWarps[mode], {0x9fd0b8});
        if (mode == w::WarpFM && !fm) g.text(Font::Sans, 10, r.x + 6, r.b() - 9, std::format("Turn on OSC {} to use FM", which ? "A" : "B"), {0xf0a840});
        g.pop();
    }

    void sub(Rect r) {
        bool on = list(w::SubOn);
        box(r, on);
        Rect h = head(r);
        toggle(w::SubOn, h.x + 10, h.cy(), "Sub oscillator on/off");
        ui.titleText(h.x + 20, h.cy(), "SUB");
        route(w::SubRoute, h.r() - 50, h.cy());
        // Shapes as pictures: four buttons beat a menu here.
        int cur = list(w::SubShape);
        for (int i = 0; i < 4; ++i) {
            Rect b{r.x + 7 + float(i) * 26, r.y + 28, 25, 20};
            if (ui.button(b, "", i == cur, std::string("Sub shape: ") + w::kSubShapes[i])) setPlain(w::SubShape, float(i));
            float lx = 0, ly = 0;
            for (int k = 0; k <= 24; ++k) {
                float x = b.x + 5 + 15 * float(k) / 24, y = b.cy() - w::basic(i, std::min(.999f, float(k) / 24)) * 5;
                if (k) g.line(lx, ly, x, y, 1.2f, i == cur ? Color(0xa8f0b0) : Color(0xc8d0d2));
                lx = x; ly = y;
            }
        }
        number(w::SubOct, {r.x + 28, r.y + 72, 26, 16}, "Oct");
        knob(w::SubLevel, r.x + 86, r.y + 74, "Level");
    }

    void noise(Rect r) {
        box(r, list(w::NoiseOn));
        Rect h = head(r);
        toggle(w::NoiseOn, h.x + 10, h.cy(), "Noise on/off");
        ui.titleText(h.x + 20, h.cy(), "NOISE");
        route(w::NoiseRoute, h.r() - 50, h.cy());
        Rect d{r.x + 7, r.y + 28, r.w - 14, 26};
        display(d);
        // Smoothed the way the processor colours it.
        float c = get(w::NoiseColor), k = .01f + .99f * c * c * c, y = 0, lv = get(w::NoiseLevel), last = d.cy();
        for (int i = 0; i < int(d.w) - 4; ++i) {
            y += ((2 * w::hash(uint32_t(i) + 99) - 1) - y) * std::max(.12f, k);
            float py = d.cy() - y * lv * 11 / std::sqrt(std::max(.12f, k)) * .8f;
            py = std::clamp(py, d.y + 2, d.b() - 2);
            g.line(d.x + 2 + float(i), last, d.x + 3 + float(i), py, 1, Color(0x8fd0a8, list(w::NoiseOn) ? .9f : .35f));
            last = py;
        }
        knob(w::NoiseColor, r.x + 32, r.y + 78, "Color");
        knob(w::NoiseLevel, r.x + 86, r.y + 78, "Level");
    }

    void filter(Rect r) {
        bool on = list(w::FltOn);
        box(r, on);
        Rect h = head(r);
        toggle(w::FltOn, h.x + 10, h.cy(), "Filter on/off");
        ui.titleText(h.x + 20, h.cy(), "FILTER");
        choice(w::FltType, {h.x + 70, h.y + 1, h.w - 71, 17}, w::kFilters);

        Rect d{r.x + 7, r.y + 27, r.w - 14, 78};
        display(d);
        ui.hint(d, std::format("{}, {}  (drag: sideways for cutoff, up for resonance)", describe(w::Cutoff), describe(w::Reso)));
        if (ui.drag(uid("wflt" + id), d) && !ui.first()) {
            if (ui.in.dx != 0) set(w::Cutoff, std::clamp(get(w::Cutoff) + ui.in.dx / d.w, 0.f, 1.f));
            if (ui.in.dy != 0) set(w::Reso, std::clamp(get(w::Reso) - ui.in.dy / d.h, 0.f, 1.f));
        }
        g.push(d.in(1));
        for (float hz : {100.f, 1000.f, 10000.f}) {
            float x = d.x + d.w * std::log(hz / 20) / std::log(1000.f);
            g.rect({x, d.y, 1, d.h}, {0x2d3e48});
            g.tech(x + 3, d.b() - 7, 5, hz < 1000 ? "100" : hz < 5000 ? "1K" : "10K", {0x6d8088}, 1);
        }
        float zero = d.y + d.h * .42f;
        g.rect({d.x, zero, d.w, 1}, {0x2d3e48});
        int type = list(w::FltType);
        float fc = plain(w::Cutoff), res = get(w::Reso), k = 2 - 1.95f * res, trim = 1 / (1 + .6f * res), m = get(w::FltMix), lx = 0, ly = 0;
        Color c = Color(0x9fe0b4, on ? 1 : .35f);
        for (int i = 0; i <= 78; ++i) {
            float f = 20 * std::pow(1000.f, float(i) / 78) / fc, f2 = f * f;
            auto mag = [&](float q) {
                float den = std::hypot(1 - f2, q * f);
                return (type < 2 ? 1 : type < 4 ? f2 : type == 4 ? f : std::fabs(1 - f2)) / std::max(den, 1e-4f);
            };
            float y = type == 1 || type == 3 ? mag(1.85f) * mag(k) : mag(k);
            float db = 20 * std::log10(std::max(1e-4f, y * trim * m + 1 - m)), x = d.x + d.w * float(i) / 78, py = std::min(d.b() + 2, zero - db * d.h / 72);
            if (i) {
                g.line(lx, ly, x, py, 1.5f, c);
                g.rect({lx, std::max(ly, py), x - lx, std::max(0.f, d.b() - std::max(ly, py))}, c.fade(.1f));
            }
            lx = x; ly = py;
        }
        g.pop();
        float cw = (r.w - 14) / 3, x0 = r.x + 7 + cw / 2, k1 = r.y + 134, k2 = k1 + 60;
        knob(w::Cutoff, x0, k1, "Cutoff", 14);
        knob(w::Reso, x0 + cw, k1, "Reso", 14);
        knob(w::Drive, x0 + cw * 2, k1, "Drive", 14);
        knob(w::FltEnv, x0, k2, "Env 2", 14);
        knob(w::KeyTrack, x0 + cw, k2, "Key", 14);
        knob(w::FltMix, x0 + cw * 2, k2, "Mix", 14);
    }

    // Clicking selects, dragging onto a knob modulates it.
    void source(Rect r, int src, std::string_view label, bool sel, std::string_view tip) {
        bool hot = ui.over(r);
        int uses = 0;
        for (int i = 0; i < w::kMods; ++i) uses += list(slot(i, w::Source)) == src && list(slot(i, w::Dest));
        g.rect(r, skin::line);
        g.vgrad(r.in(1), Color(sel ? 0x6d797f : hot ? 0x566167 : 0x414b50), Color(sel ? 0x566066 : 0x363f44));
        g.bevel(r.in(1), Color(sel ? 0x949fa3 : 0x59646a), Color(sel ? 0x59646a : 0x2c3439));
        Color c = sourceColor(src);
        for (float dy : {-3.f, 0.f, 3.f}) for (float dx : {0.f, 3.f}) g.rect({r.x + 6 + dx, r.cy() + dy - .5f, 1.5f, 1.5f}, c); // grip
        g.text(Font::Bold, 10.5f, r.x + 15, r.cy(), label, Color(sel ? 0xf0f4f4 : 0xb9c4c7));
        if (uses) {
            g.circle(r.r() - 10, r.cy(), 6, c);
            std::string n = std::to_string(uses);
            g.text(Font::Bold, 9.5f, r.r() - 10 - g.width(Font::Bold, 9.5f, n) / 2, r.cy(), n, {0x14191c});
        }
        ui.hint(r, tip);
        if (ui.press(r)) { ui.capture(uid("wsrc" + id, src)); st.dragSrc = src; st.fromX = ui.in.x; st.fromY = ui.in.y; }
    }

    void macros(Rect r) {
        box(r);
        Rect h = head(r);
        ui.titleText(h.x + 8, h.cy(), "MACROS");
        for (int i = 0; i < w::kMacros; ++i) {
            float cx = r.x + 32 + float(i % 2) * 54, y = r.y + 27 + float(i / 2) * 78;
            source({cx - 25, y, 50, 17}, w::SrcMacro1 + i, std::to_string(i + 1), false, std::format("Drag onto a knob to control it with macro {}", i + 1));
            knob(w::Macro1 + i, cx, y + 37, std::format("Macro {}", i + 1), 13);
        }
    }

    void envelope(Rect r) {
        box(r);
        source({r.x + 2, r.y + 2, 74, 20}, w::SrcEnv1, "ENV 1", st.env == 0, "Env 1 shapes the volume - drag onto a knob to modulate it too");
        source({r.x + 76, r.y + 2, 74, 20}, w::SrcEnv2, "ENV 2", st.env == 1, "Env 2 drives the filter's Env 2 knob - drag onto any other knob to modulate it");
        g.text(Font::Sans, 10, r.x + 158, r.y + 12, st.env ? "Filter, free" : "Volume", {0xb9c4c7});
        int b = st.env ? w::Env2 : w::Env1;
        Rect d{r.x + 7, r.y + 28, r.w - 14, 84};
        display(d);
        // Each stage has a fixed share of the width, so a handle's place is its knob's value.
        Rect q = d.in(7, 8);
        const float wa = q.w * .24f, wh = q.w * .14f, wd = q.w * .26f, wr = q.w * .24f;
        float A = get(b + w::Attack), H = get(b + w::Hold), D = get(b + w::Decay), S = get(b + w::Sustain), R = get(b + w::Release);
        float x1 = q.x + 2 + A * wa, x2 = x1 + H * wh, x3 = x2 + 3 + D * wd, x5 = q.r() - wr + R * wr, x4 = q.r() - wr, ys = q.b() - S * q.h;
        g.push(d.in(1));
        for (int i = 1; i < 6; ++i) g.rect({d.x + d.w * float(i) / 6, d.y, 1, d.h}, Color(0x2d3e48, .7f));
        for (int i = 1; i < 4; ++i) g.rect({d.x, d.y + d.h * float(i) / 4, d.w, 1}, Color(0x2d3e48, .7f));
        Color c = sourceColor(w::SrcEnv1);
        float lx = q.x, ly = q.b();
        auto to = [&](float x, float y) {
            for (float px = lx; px < x; px += 2) { float t = (px - lx) / (x - lx), yy = ly + (y - ly) * t; g.rect({px, yy, std::min(2.f, x - px), d.b() - yy}, c.fade(.13f)); }
            g.line(lx, ly, x, y, 1.6f, c);
            lx = x; ly = y;
        };
        to(x1, q.y);
        to(x2, q.y);
        for (int i = 1; i <= 12; ++i) { float t = float(i) / 12; to(x2 + (x3 - x2) * t, ys + (q.y - ys) * (std::exp(-4 * t) - std::exp(-4.f)) / (1 - std::exp(-4.f))); }
        to(x4, ys);
        for (int i = 1; i <= 12; ++i) { float t = float(i) / 12; to(x4 + (x5 - x4) * t, q.b() + (ys - q.b()) * (std::exp(-5 * t) - std::exp(-5.f)) / (1 - std::exp(-5.f))); }
        g.pop();
        auto grip = [&](int n, float x, float y, std::string tip, auto move) {
            Rect hit{x - 6, y - 6, 12, 12};
            bool held = ui.drag(uid("wenv" + id, st.env * 8 + n), hit);
            g.circle(x, y, held || ui.over(hit) ? 4.2f : 3.2f, {0x0a1216});
            g.circle(x, y, held || ui.over(hit) ? 3.2f : 2.2f, {0xf0f6f8});
            ui.hint(hit, tip);
            if (held && !ui.first() && (ui.in.dx != 0 || ui.in.dy != 0)) move();
        };
        auto shift = [&](int p, float v, float by) { set(p, std::clamp(v + by, 0.f, 1.f)); };
        // The later handle wins where two overlap, so a zero hold can still be pulled out.
        grip(3, x5, q.b(), describe(b + w::Release), [&] { shift(b + w::Release, R, ui.in.dx / wr); });
        grip(2, x3, ys, describe(b + w::Decay) + ", " + describe(b + w::Sustain), [&] {
            if (ui.in.dx != 0) shift(b + w::Decay, D, ui.in.dx / wd);
            if (ui.in.dy != 0) shift(b + w::Sustain, S, -ui.in.dy / q.h);
        });
        if (H > .06f) grip(1, x2, q.y, describe(b + w::Hold), [&] { shift(b + w::Hold, H, ui.in.dx / wh); });
        grip(0, x1, q.y, describe(b + w::Attack), [&] { shift(b + w::Attack, A, ui.in.dx / wa); });

        float cw = (r.w - 14) / 5, x0 = r.x + 7 + cw / 2, ky = r.y + 138;
        const char* names[] = {"Attack", "Hold", "Decay", "Sustain", "Release"};
        for (int i = 0; i < 5; ++i) knob(b + i, x0 + cw * float(i), ky, names[i], 13);
    }

    void lfo(Rect r) {
        box(r);
        for (int i = 0; i < 2; ++i) source({r.x + 2 + float(i) * 74, r.y + 2, 74, 20}, w::SrcLfo1 + i, i ? "LFO 2" : "LFO 1", st.lfo == i, "Click to edit, or drag onto a knob to modulate it");
        int b = st.lfo ? w::Lfo2 : w::Lfo1, shape = list(b + w::Shape), sync = list(b + w::Sync);
        choice(b + w::Shape, {r.x + 154, r.y + 3, r.w - 160, 18}, w::kLfoShapes);
        Rect d{r.x + 7, r.y + 28, r.w - 14, 84};
        display(d);
        ui.hint(d, "Click for the next shape");
        if (ui.press(d)) setPlain(b + w::Shape, float((shape + 1) % int(std::size(w::kLfoShapes))));
        g.push(d.in(1));
        for (int i = 1; i < 8; ++i) g.rect({d.x + d.w * float(i) / 8, d.y, 1, d.h}, Color(0x2d3e48, i == 4 ? 1 : .6f));
        g.rect({d.x, d.cy(), d.w, 1}, {0x3a4d58});
        float cycles = shape >= 5 ? 8 : list(b + w::Trig) == 2 ? 1 : 2, lx = 0, ly = 0;
        Color c = sourceColor(w::SrcLfo1);
        constexpr int N = 128;
        for (int i = 0; i <= N; ++i) {
            float t = cycles * std::min(float(i) / N, .9999f), y = d.cy() - w::lfo(shape, w::frac(t), 41 + uint32_t(t)) * (d.h / 2 - 9), x = d.x + d.w * float(i) / N;
            if (i) {
                g.line(lx, ly, x, y, 1.6f, c);
                g.rect({lx, std::min(y, d.cy()), x - lx, std::fabs(d.cy() - y)}, c.fade(.13f));
            }
            lx = x; ly = y;
        }
        g.pop();
        float y = r.y + 126;
        g.text(Font::Sans, 9.5f, r.x + 9, y + 1, "Speed", {0xc3cdcf});
        choice(b + w::Sync, {r.x + 7, y + 8, 68, 18}, w::kSyncs);
        g.text(Font::Sans, 9.5f, r.x + 82, y + 1, "Starts", {0xc3cdcf});
        choice(b + w::Trig, {r.x + 80, y + 8, 84, 18}, w::kTrigs);
        if (sync) { // the tempo sets the speed, so the knob would do nothing
            Rect n{r.x + 173, y - 2, 36, 40};
            g.round(n, 3, Color(0x000000, .16f));
            small(n.cx(), n.cy() - 6, "Tempo", {0xf0c878});
            small(n.cx(), n.cy() + 6, "sync", {0xf0c878});
            ui.hint(n, "Follows the song tempo - choose Hz under Speed for a free rate");
        } else knob(b + w::Rate, r.x + 191, r.y + 138, "Rate", 13);
        knob(b + w::Rise, r.x + 234, r.y + 138, "Rise", 13);
    }

    void matrix(Rect r) {
        box(r);
        Rect h = head(r);
        ui.titleText(h.x + 8, h.cy(), "MODULATION");
        int used = 0;
        for (int i = 0; i < w::kMods; ++i) used += list(slot(i, w::Source)) && list(slot(i, w::Dest));
        std::string n = std::format("{}/{} used", used, w::kMods);
        g.text(Font::Sans, 10, h.r() - 6 - g.width(Font::Sans, 10, n), h.cy(), n, {0x9aa4a8});
        for (int i = 0; i < w::kMods; ++i) {
            float y = r.y + 25 + float(i) * 18;
            int s = list(slot(i, w::Source)), t = list(slot(i, w::Dest));
            bool live = s && t;
            if (live) g.rect({r.x + 3, y + 1, 3, 15}, sourceColor(s));
            matrixCombo(slot(i, w::Source), {r.x + 8, y, 68, 17}, s, w::kSources, [](int k) { return w::kSourceNames[k]; });
            matrixCombo(slot(i, w::Dest), {r.x + 78, y, 84, 17}, t, int(std::size(w::kDests)), [](int k) { return w::kDests[k].name; });
            int am = slot(i, w::Amount);
            float v = get(am);
            Rect f{r.x + 166, y, r.w - 166 - 24, 17};
            if (live) {
                if (ui.hfader(uidOf(am), f, v, .5f, std::format("{} to {}: {:+.0f}%", w::kSourceNames[s], w::kDests[t].name, plain(am)))) set(am, std::fabs(v - .5f) < .012f ? .5f : v);
                if (ui.button({r.r() - 21, y + 1, 15, 15}, "x", false, "Remove this modulation")) clearSlot(i);
            } else g.rect({f.x, f.cy(), f.w, 1}, Color(0x000000, .3f));
        }
    }
    template <class F> void matrixCombo(int p, Rect r, int cur, int n, F name) {
        ui.combo(r, name(cur), describe(p), [&] {
            std::vector<MenuItem> m;
            for (int i = 0; i < n; ++i) m.push_back({i ? name(i) : "None", later(p, float(i)), i == cur});
            return m;
        });
    }

    void keyboard(Rect r, int channel) {
        box(r);
        // Voice settings, left of the keys.
        g.text(Font::Sans, 9.5f, r.x + 9, r.y + 12, "Voices", {0xc3cdcf});
        choice(w::Mode, {r.x + 7, r.y + 20, 64, 18}, w::kModes);
        knob(w::Glide, r.x + 97, r.y + 22, "Glide");
        Rect k{r.x + 124, r.y + 6, r.w - 131, r.h - 12};
        g.rect(k, skin::line);
        static constexpr int white[] = {0, 2, 4, 5, 7, 9, 11};
        float kw = (k.w - 1) / kWhites, bh = k.h * .6f;
        auto keyAt = [&](float x, float y) {
            float pos = std::clamp((x - k.x - 1) / kw, 0.f, kWhites - .01f);
            int i = int(pos), key = kLowKey + i / 7 * 12 + white[i % 7];
            float in = pos - float(i);
            if (y < k.y + bh) {
                if (in > .68f && i % 7 != 2 && i % 7 != 6 && i + 1 < kWhites) return key + 1;
                if (in < .32f && i % 7 != 0 && i % 7 != 3 && i > 0) return key - 1;
            }
            return key;
        };
        ui.hint(k, channel ? "Click or drag to play" : "Only instruments in the channel rack can be played here");
        Id kid = uid("wkeys" + id);
        if (channel && ui.drag(kid, k)) {
            int key = keyAt(ui.in.x, std::clamp(ui.in.y, k.y, k.b() - 1));
            if (ui.first() || key != st.key) a.playNote(channel, st.key = key, std::clamp(.45f + .55f * (ui.in.y - k.y) / k.h, .3f, 1.f)); // louder towards the front
        } else if (st.key >= 0) { a.stopNote(); st.key = -1; }
        for (int i = 0; i < kWhites; ++i) {
            Rect q{k.x + 1 + float(i) * kw, k.y + 1, kw - 1, k.h - 2};
            int key = kLowKey + i / 7 * 12 + white[i % 7];
            bool down = key == st.key;
            g.vgrad(q, Color(down ? 0x7fd08c : 0xb9c0c6), Color(down ? 0xb0f0b8 : 0xe9edf0));
            if (i % 7 == 0) { std::string s = std::format("C{}", key / 12); g.text(Font::Sans, 8.5f, q.cx() - g.width(Font::Sans, 8.5f, s) / 2, q.b() - 6, s, {0x59646a}); }
        }
        for (int i = 0; i + 1 < kWhites; ++i) {
            if (i % 7 == 2 || i % 7 == 6) continue;
            int key = kLowKey + i / 7 * 12 + white[i % 7] + 1;
            Rect q{k.x + 1 + float(i + 1) * kw - kw * .32f, k.y + 1, kw * .64f, bh};
            g.rect(q, {0x0a0e10});
            bool down = key == st.key;
            g.vgrad({q.x + 1, q.y, q.w - 2, q.h - 2}, Color(down ? 0x4f9a5c : 0x1f262a), Color(down ? 0x7fd08c : 0x4a545a));
        }
    }

    // --- presets ---
    float presetValue(const w::Preset& pr, int p) const {
        for (auto& [q, v] : pr.set) if (q == p) return float(pl.normal(uint32_t(p), v));
        return float(pl.params()[size_t(p)].def);
    }
    bool matches(int i) const {
        for (int p = 0; p < w::kParams; ++p) if (std::fabs(get(p) - presetValue(w::presets()[size_t(i)], p)) > 1e-4f) return false;
        return true;
    }
    void loadPreset(int i) {
        auto& pr = w::presets()[size_t(i)];
        for (int p = 0; p < w::kParams; ++p) if (float v = presetValue(pr, p); std::fabs(v - get(p)) > 1e-6f) set(p, v);
        st.preset = i;
    }

    void header(Rect r) {
        box(r);
        g.vgrad(r.in(2), {0x3d474c}, {0x2b3338});
        g.tech(r.x + 12, r.cy() + 1, 12, "ENABLE", Color(0x000000, .5f), 1.6f, .15f);
        float x = r.x + 11;
        x += g.tech(x, r.cy(), 12, "ENABLE", {0xc3cdd0}, 1.6f, .15f) + 7;
        g.tech(x, r.cy(), 12, "WAVE", {0x9ff0a8}, 2, .15f);

        auto& all = w::presets();
        int n = int(all.size());
        bool edited = st.preset >= 0 && !matches(st.preset);
        std::string name = st.preset < 0 ? "Custom sound" : all[size_t(st.preset)].name + std::string(edited ? " *" : "");
        Rect c{r.x + 160, r.y + 5, 210, r.h - 10};
        g.text(Font::Sans, 10, c.x - 40, c.cy(), "Preset", {0xb9c4c7});
        auto shared = weak;
        ui.combo(c, name, "Presets", [&, this] {
            std::vector<MenuItem> m;
            std::string group;
            for (int i = 0; i < n; ++i) {
                std::string s = all[size_t(i)].name, cat = s.substr(0, s.find(" - "));
                if (i && cat != group) m.push_back(separator());
                group = cat;
                m.push_back({s, [&a = a, id = id, shared, i] {
                    if (auto q = shared.lock()) Panel{a, a.ui, a.g, *q, id, states[id], shared}.loadPreset(i);
                }, i == st.preset});
            }
            return m;
        });
        for (int d : {-1, 1}) {
            Rect b{c.r() + (d < 0 ? 2.f : 20.f), c.y, 18, c.h};
            if (ui.button(b, "", false, d < 0 ? "Previous preset" : "Next preset")) loadPreset(st.preset < 0 ? 0 : (st.preset + d + n) % n);
            float f = float(d);
            g.tri(b.cx() - 2 * f, b.cy() - 4, b.cx() - 2 * f, b.cy() + 4, b.cx() + 3 * f, b.cy(), {0xe4eaea});
        }
        g.text(Font::Italic, 10.5f, c.r() + 52, r.cy(), g.fit(Font::Italic, 10.5f, "Drag ENV, LFO or macro tabs onto knobs to modulate", r.r() - 172 - c.r() - 52), {0x93a5a8});
        float v = get(w::Master);
        g.text(Font::Sans, 10, r.r() - 162, r.cy(), "Volume", {0xb9c4c7});
        if (ui.hfader(uidOf(w::Master), {r.r() - 120, r.y + 5, 110, r.h - 10}, v, float(pl.params()[w::Master].def), describe(w::Master))) set(w::Master, v);
    }

    void draw(Rect r, int channel) {
        g.rect(r, {0x1d2529});
        float y = r.y + 1, x = r.x + 1;
        const float c0 = 118, co = 292, H1 = 232, H2 = 176, W = r.w - 2, cf = W - c0 - 2 * co - 3 * kGap;
        header({x, y, W, 30});
        y += 30 + kGap;
        sub({x, y, c0, 112});
        noise({x, y + 112 + kGap, c0, H1 - 112 - kGap});
        osc({x + c0 + kGap, y, co, H1}, 0);
        osc({x + c0 + co + 2 * kGap, y, co, H1}, 1);
        filter({x + c0 + 2 * co + 3 * kGap, y, cf, H1});
        y += H1 + kGap;
        const float ce = 236, cl = 262;
        macros({x, y, c0, H2});
        envelope({x + c0 + kGap, y, ce, H2});
        lfo({x + c0 + ce + 2 * kGap, y, cl, H2});
        matrix({x + c0 + ce + cl + 3 * kGap, y, W - c0 - ce - cl - 3 * kGap, H2});
        y += H2 + kGap;
        keyboard({x, y, W, r.b() - y - 1}, channel);

        if (!st.dragSrc) return;
        bool moved = std::hypot(ui.in.x - st.fromX, ui.in.y - st.fromY) > 5;
        if (ui.in.down[0]) {
            if (!moved) return;
            std::string s = w::kSourceNames[st.dragSrc];
            Rect t{ui.in.x + 10, ui.in.y + 8, g.width(Font::Bold, 10.5f, s) + 14, 17};
            g.round(t, 3, {0x0a1013});
            g.round(t.in(1), 2, sourceColor(st.dragSrc));
            g.text(Font::Bold, 10.5f, t.x + 7, t.cy(), s, {0x14191c});
            ui.hintText = "Drop " + s + " on a highlighted knob";
        } else { // a click, or dropped on nothing
            if (!moved) {
                if (st.dragSrc == w::SrcEnv1 || st.dragSrc == w::SrcEnv2) st.env = st.dragSrc - w::SrcEnv1;
                if (st.dragSrc == w::SrcLfo1 || st.dragSrc == w::SrcLfo2) st.lfo = st.dragSrc - w::SrcLfo1;
            }
            st.dragSrc = 0;
        }
    }
};
} // namespace

bool App::hasPanel(const vst::Plugin& p) {
    return p.desc().name == "Enable Wave" && p.desc().vendor == "enableaton" && p.params().size() == size_t(w::kParams);
}

void App::panelSize(SubWindow& s) {
    s.r.w = s.minW = kPanelW + 10;
    s.r.h = s.minH = kPanelH + 10;
    s.resizable = s.maximised = false;
    // Keep it all in view where there is room.
    if (ui.winArea.w > 0) {
        s.r.x = std::max(ui.winArea.x, std::min(s.r.x, ui.winArea.r() - s.r.w));
        s.r.y = std::max(ui.winArea.y, std::min(s.r.y, ui.winArea.b() - s.r.h));
    }
}

void App::wavePanel(Rect body, const std::string& id, const std::shared_ptr<vst::Plugin>& plug) {
    auto& st = states[id];
    Panel panel{*this, ui, g, *plug, id, st, plug};
    if (st.plug.lock() != plug) { // new window, or another instance behind the same id
        st = State{.plug = plug};
        for (int i = 0; i < int(w::presets().size()) && st.preset < 0; ++i) if (panel.matches(i)) st.preset = i;
    }
    int channel = 0;
    if (id.starts_with("plug:")) channel = std::atoi(id.c_str() + 5);
    panel.draw(body, channel);
}
