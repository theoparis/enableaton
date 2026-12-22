#include "app.h"

namespace {
float dbPos(float peak) { // meter position 0..1 for -61..+3 dB, stretched near the top like the reference scale
    if (peak < 1e-4f) return 0;
    float db = 20 * std::log10(peak);
    static constexpr float d[] = {-61, -40, -30, -20, -14, -10, -6, -3, 0, 3}, y[] = {0, .09f, .2f, .39f, .54f, .64f, .75f, .83f, .915f, 1};
    if (db <= d[0]) return 0;
    for (size_t i = 1; i < std::size(d); ++i) if (db < d[i]) return y[i - 1] + (y[i] - y[i - 1]) * (db - d[i - 1]) / (d[i] - d[i - 1]);
    return 1;
}
Color heat(float t, bool lit) {
    Color c = t < .5f ? mix(Color(0x138a1c), Color(0x8fa82a), t * 2) : t < .9f ? mix(Color(0x8fa82a), Color(0xf0c84a), (t - .5f) * 2.5f) : Color(0xd06a30);
    return lit ? c : mix(c, Color(0x0a1008), .72f);
}
void meterBar(Gfx& g, Rect r, float v, float hold) {
    g.rect(r, skin::line);
    Rect i = r.in(1);
    constexpr int N = 12;
    float lit = i.b() - i.h * v;
    for (int pass = 0; pass < 2; ++pass)
        for (int k = 0; k < N; ++k) {
            float t0 = float(k) / N, t1 = float(k + 1) / N, y1 = i.b() - i.h * t0, y0 = i.b() - i.h * t1;
            if (pass) { if (y1 <= lit) break; if (y0 < lit) { t1 = v; y0 = lit; } }
            g.vgrad({i.x, y0, i.w, y1 - y0}, heat(t1 - .001f, pass), heat(t0, pass));
        }
    if (hold > .01f) g.rect({i.x, i.b() - i.h * hold, i.w, 1}, heat(hold, true));
}
} // namespace

void App::mixer(SubWindow& w, Rect r) {
    using namespace skin;
    // --- title ---
    if (ui.button({r.x + 4, r.y + 4, 15, 15}, "menu", false, "Mixer menu"))
        ui.menu(r.x + 4, r.y + 20, {{"Rename track...", [this, i = p.curMix] { rename("Rename mixer track", p.mix[size_t(i)].name, [this, i](std::string s) { p.mix[size_t(i)].name = std::move(s); }); }},
                                    {"Route selected channel here", [this] { if (auto* c = p.channel(p.curChannel)) { c->mixer = p.curMix; edit(); } }},
                                    {"Reset track levels", [this] { auto& m = p.mix[size_t(p.curMix)]; m.vol = kUnity; m.pan = m.sep = 0; m.sends.assign(kSends, 0.f); edit(); }},
                                    {"Unmute all", [this] { for (auto& m : p.mix) m.mute = false; edit(); }}});
    if (ui.button({r.r() - 19, r.y + 4, 15, 15}, "x", false, "Close (F9)")) w.open = false;
    Rect body{r.x, r.y + 23, r.w, r.h - 23};
    g.rect({r.x, body.y - 1, r.w, 1}, line);

    // Master, a scrolling bank of inserts, sends, then a mirror of the selected track.
    constexpr float P = 40;
    float rightW = 214 + 38, fixed = P * (1 + kSends + 1) + 2;
    float bankW = std::max(P, std::floor((r.w - rightW - fixed) / P) * P);
    float total = kInserts * P;
    Rect sb{r.x + 25, r.y + 4, 119, 15};
    float maxs = std::max(0.f, total - bankW);
    if (ui.over({r.x, body.y, r.w - rightW, 135}) && ui.in.wheel != 0) mixScroll -= ui.in.wheel * P;
    ui.hint(sb, "Scroll inserts");
    if (ui.drag(uid("mixsb"), sb)) mixScroll = std::clamp((ui.in.x - sb.x - 9) / (sb.w - 18), 0.f, 1.f) * maxs;
    mixScroll = std::clamp(mixScroll, 0.f, maxs);
    g.rect(sb, line);
    g.vgrad(sb.in(1), {0x3a4348}, {0x434d52});
    float thw = std::max(18.f, sb.w * bankW / total), thx = sb.x + 1 + (maxs > 0 ? mixScroll / maxs : 0) * (sb.w - thw - 2);
    g.vgrad({thx, sb.y + 1, thw, sb.h - 2}, {0x727d82}, {0x566065});
    g.bevel({thx, sb.y + 1, thw, sb.h - 2}, {0x8f999e}, {0x434c51});
    ui.titleText(r.x + 149, r.y + 12, "Mixer - " + p.mix[size_t(p.curMix)].name);

    auto strip = [&](int i, float x, bool mirror) {
        auto& m = p.mix[size_t(i)];
        bool sel = i == p.curMix && !mirror, send = i >= kFirstSend;
        int64_t key = i + (mirror ? 1000 : 0);
        Rect top{x, body.y, P, 135}, low{x, body.y + 136, P, body.h - 137};
        g.rect({x, body.y, P, body.h}, line);
        g.vgrad({x + 1, top.y + 1, P - 1, top.h - 1}, Color(sel ? 0x747f86 : 0x465057), Color(sel ? 0x5d676d : 0x394248));
        g.vgrad({x + 1, low.y, P - 1, low.h}, Color(sel ? 0x707b80 : 0x656f74), Color(sel ? 0x69747a : 0x5e686d));
        g.rect({x + 1, low.y, P - 1, 1}, {0x858f94});
        g.rect({x + 1, top.y + 1, 1, body.h - 2}, Color(0xffffff, .14f));

        for (int c = 0; c < 2; ++c) meterBar(g, {x + 4 + float(c) * 7, top.y + 2, 8, 132}, dbPos(meter[size_t(i)][size_t(c)]), dbPos(hold[size_t(i)][size_t(c)]));
        // Track badge
        Rect bd{x + 23, top.y + 10, 14, 13};
        if (i == 0 || mirror) {
            bd = {x + 22, top.y + 2, 15, 20};
            g.rect(bd, line);
            g.vgrad(bd.in(1), Color(mirror ? 0x59646a : 0xaab4b8), Color(mirror ? 0x434d52 : 0x6e797e));
            g.text(Font::Bold, 12, bd.x + (mirror ? 3.5f : 2.5f), bd.cy(), mirror ? "S" : "M", Color(mirror ? 0x98a3a7 : 0xffffff));
        } else {
            g.tech(x + 23, top.y + 5, 5, send ? "SND" : "INS", {0x87939a}, 1);
            g.rect(bd, line);
            g.rect(bd.in(1), Color(send ? 0x27323a : 0x4a3a38));
            std::string n = std::format("{:2}", send ? i - kFirstSend + 1 : i);
            g.lcd(bd.r() - Gfx::lcdW(9, n), bd.cy(), 9, n, {0xf2ecea}, Color(0xffffff, .09f));
        }
        std::string nm = g.fit(Font::Sans, 12, mirror ? "Selected" : m.name, 100);
        g.textUp(Font::Sans, 12, x + 31, top.b() - 4, nm, Color(0x000000, .5f));
        g.textUp(Font::Sans, 12, x + 30, top.b() - 5, nm, Color(sel ? 0xffffff : i == 0 || (!send && !mirror) ? 0xd5dcde : 0x95a1a6));
        if (!mirror) {
            ui.hint(top, m.name + " - click to select, double-click to rename");
            if (ui.press(top) || ui.press(top, 1)) {
                if (ui.in.dbl) rename("Rename mixer track", m.name, [this, i](std::string s) { p.mix[size_t(i)].name = std::move(s); });
                else { p.curMix = i; sync(); }
            }
        }

        // Panning arc
        float ax = x + 19, ay = low.y + 20;
        g.arc(ax, ay, 13.5f, -1.45f, 1.45f, 5, {0x2f393f});
        if (m.pan != 0) g.arc(ax, ay, 13.5f, std::min(0.f, m.pan * 1.4f), std::max(0.f, m.pan * 1.4f), 4, {0xb9c6cc});
        g.tri(ax - 5, ay - 4, ax - 5, ay + 3, ax - 1, ay - .5f, {0x9aa6ab});
        g.tri(ax + 5, ay - 4, ax + 5, ay + 3, ax + 1, ay - .5f, {0x9aa6ab});
        Rect pr{x + 2, low.y + 2, 34, 22};
        ui.hint(pr, std::format("{} panning: {:+.0f}%", m.name, m.pan * 100));
        if (ui.over(pr) && ui.in.dbl && ui.in.pressed[0]) { m.pan = 0; edit(); }
        else if (ui.drag(uid("mpan", key), pr) && !ui.first() && ui.in.dx != 0) { m.pan = std::clamp(m.pan + ui.in.dx * .02f, -1.f, 1.f); edit(); }

        // Ruler dots beside the fader
        for (float y = low.y + 32; y < low.b() - 10; y += 4) for (float q : {-8.f, 6.f}) g.rect({x + 12 + q, y, 3, 1}, Color(0x4a545a, .8f));
        float gain = faderGain(m.vol);
        if (ui.fader(uid("mvolf", key), {x + 5, low.y + 31, 14, low.h - 40}, m.vol, kUnity, std::format("{} volume: {:.1f} dB", m.name, 20 * std::log10(std::max(gain, 1e-5f))), true)) edit();

        float bx = x + 23;
        if (ui.led(x + 29, low.y + 33, !m.mute, m.mute ? "Unmute" : "Mute track (right-click to solo)")) { m.mute = !m.mute; edit(); }
        if (ui.press({x + 23, low.y + 27, 13, 13}, 1) && i) {
            bool solo = !m.mute;
            for (int k = 1; k < kFirstSend; ++k) solo &= k == i || p.mix[size_t(k)].mute;
            for (int k = 1; k < kFirstSend; ++k) p.mix[size_t(k)].mute = !solo && k != i;
            edit();
        }
        if (float v = m.sep * .5f + .5f; ui.knob(uid("msep", key), x + 29, low.y + 54, 6.2f, v, .5f, std::format("Stereo separation: {:+.0f}%", m.sep * 100))) { m.sep = std::fabs(v - .5f) < .008f ? 0 : v * 2 - 1; edit(); }

        auto flat = [&](float y, const char* icon, bool on, const char* hint, bool amberOn = true) {
            Rect b{bx, y, 14, 14};
            Color f = on ? (amberOn ? amber : Color(0xc9d4d6)) : Color(0x89959b);
            g.vgrad(b, on ? light(f, .25f) : f, on ? f : Color(0x7b878d));
            if (on) g.round({b.x - 2, b.y - 2, 18, 18}, 4, Color(0xffb050, .16f));
            if (*icon == 'F') g.text(Font::Bold, 8, b.x + 1.5f, b.cy(), "FX", Color(on ? 0x8a4a08 : 0x596469));
            else g.icon(icon, b.cx(), b.cy(), 12, Color(on ? 0x7a4208 : 0x49555a), 1.2f);
            ui.hint(b, hint);
            return ui.press(b);
        };
        if (flat(low.y + 70, "slip", m.invert, "Invert polarity")) { m.invert = !m.invert; edit(); }
        if (flat(low.y + 87, "swap", m.swap, "Swap left and right")) { m.swap = !m.swap; edit(); }
        bool any = std::ranges::any_of(m.slots, [](auto& s) { return !s.plugin.uid.empty(); });
        if (any || !m.fx) { if (flat(low.b() - 54, "FX", m.fx && any, "Enable this track's effects")) { m.fx = !m.fx; edit(); } }
        else { g.rect({bx, low.b() - 54, 14, 14}, Color(0x6a757a, .5f)); g.text(Font::Bold, 8, bx + 1.5f, low.b() - 47, "FX", Color(0x566166, .5f)); }
        int lat = 0;
        for (auto& s : m.slots) if (s.plugin.inst && s.on) lat += s.plugin.inst->latency();
        // Clock: a drawn face rather than an icon, lit when plugins add latency.
        std::string lh = lat ? std::format("Plugin latency: {} samples ({:.1f} ms)", lat, lat * 1000. / eng.sr) : "No plugin latency on this track";
        flat(low.b() - 36, "", lat > 0, lh.c_str());
        g.ring(bx + 7, low.b() - 29, 5, 1.2f, Color(lat ? 0x7a4208 : 0x49555a));
        g.line(bx + 7, low.b() - 32, bx + 7, low.b() - 29, 1, Color(lat ? 0x7a4208 : 0x49555a));
        g.line(bx + 7, low.b() - 29, bx + 9.5f, low.b() - 29, 1, Color(lat ? 0x7a4208 : 0x49555a));
        if (i) { if (flat(low.b() - 18, "save", m.arm, "Write this track as its own stem when exporting")) { m.arm = !m.arm; edit(); } }
    };

    float x = r.x + 2;
    strip(0, x, false);
    x += P;
    g.push({x, body.y, bankW, body.h});
    for (int i = 1; i < kFirstSend; ++i) {
        float sx = x + float(i - 1) * P - mixScroll;
        if (sx + P > x && sx < x + bankW) strip(i, sx, false);
    }
    g.pop();
    x += bankW;
    for (int i = kFirstSend; i < kMixTracks; ++i, x += P) strip(i, x, false);
    strip(p.curMix, x, true);
    x += P;

    // --- large meter of the selected track ---
    auto cm = size_t(p.curMix);
    g.rect({x, body.y, 38, body.h}, line);
    g.vgrad({x + 1, body.y + 1, 37, body.h - 2}, {0x5f696e}, {0x59636a});
    float mh = body.h - 5;
    for (int c = 0; c < 2; ++c) meterBar(g, {x + 4 + float(c) * 7, body.y + 2, 8, mh}, dbPos(meter[cm][size_t(c)]), dbPos(hold[cm][size_t(c)]));
    for (int db : {2, 0, -2, -4, -6, -8, -10, -12, -14, -16, -18, -20, -24, -28, -32, -36, -40, -50}) {
        float y = body.y + 2 + mh * (1 - dbPos(std::pow(10.f, float(db) / 20)));
        std::string s = std::format("{}{}", db > 0 ? "+" : "", db);
        g.tech(x + 36 - Gfx::techW(5, s), y, 5, s, {0xc3cccf}, 1);
        g.rect({x + 19, y, 2, 1}, {0x9aa6ab});
    }
    x += 38;

    // --- effect slots of the selected track ---
    auto& m = p.mix[cm];
    Rect q{x, body.y, r.r() - x, body.h};
    g.rect(q, line);
    g.vgrad(q.in(1), {0x626c71}, {0x5b656a});
    auto tag = [&](float cy, const char* s) {
        g.hgrad({q.x + 6, cy - 6, 16, 12}, Color(0x808b90, 0.f), Color(0x808b90, .5f));
        g.text(Font::Italic, 14, q.x + 13, cy + 1, s, {0x4c565b});
        g.text(Font::Italic, 14, q.x + 13, cy, s, {0x909ca1});
    };
    tag(q.y + 13, "IN");
    int fed = int(std::ranges::count(p.channels, p.curMix, &Channel::mixer));
    ui.combo({q.x + 56, q.y + 5, q.w - 62, 18}, fed ? std::format("{} channel{}", fed, fed > 1 ? "s" : "") : "(none)", "Channels feeding this track", [this] {
        std::vector<MenuItem> v{{"Route channel to this track", {}}};
        for (auto& c : p.channels) v.push_back({c.name, [this, id = c.id] { if (auto* t = p.channel(id)) { t->mixer = t->mixer == p.curMix ? 0 : p.curMix; edit(); } }, c.mixer == p.curMix});
        return v;
    });
    for (int s = 0; s < kSlots; ++s) {
        Rect row{q.x + 1, q.y + 27 + float(s) * 21, q.w - 2, 21};
        g.rect({row.x, row.y, row.w, 1}, line);
        g.rect({row.x, row.y + 1, row.w, 1}, {0x7d878c});
        auto& sl = m.slots[size_t(s)];
        bool used = !sl.plugin.uid.empty();
        Rect dd{row.x + 1, row.y + 2, 12, 18};
        g.rect(dd, line);
        g.vgrad(dd.in(1), {0x4c565b}, {0x2f383c});
        g.tri(dd.cx() - 3.5f, dd.cy() - 1.5f, dd.cx() + 3.5f, dd.cy() - 1.5f, dd.cx(), dd.cy() + 2, {0xb9c4c7});
        ui.hint(dd, used ? "Slot menu" : "Insert an effect");
        Rect nr{row.x + 15, row.y + 3, row.w - 50, 16};
        if (ui.press(dd) || ui.press(nr, 1) || (!used && ui.press(nr))) ui.menu(dd.x, dd.b(), insertMenu(p.curMix, s));
        if (used) {
            ui.inset(nr, {0x405654});
            g.text(Font::Bold, 11, nr.x + 5, nr.cy(), g.fit(Font::Bold, 11, sl.plugin.name, nr.w - 10), Color(sl.plugin.inst ? 0xc6ddd0 : 0xd08a80));
            ui.hint(nr, sl.plugin.inst ? "Open " + sl.plugin.name : sl.plugin.name + " is not installed (settings kept)");
            if (ui.press(nr)) openPlugin(std::format("fx:{}:{}", p.curMix, s));
        } else {
            g.hgrad({nr.x + 5, nr.y + 2, 26, 12}, Color(0x808b90, 0.f), Color(0x808b90, .35f));
            g.text(Font::Italic, 14, nr.x + 28, nr.cy() + 1, std::to_string(s + 1), {0x4c565b});
            g.text(Font::Italic, 14, nr.x + 28, nr.cy(), std::to_string(s + 1), {0x98a4a9});
            ui.hint(nr, "Empty slot - click to insert a VST3 effect");
        }
        if (ui.led(row.r() - 27, row.cy() + 1, sl.on, "Bypass this effect")) { sl.on = !sl.on; edit(); }
        if (ui.knob(uid("slot", s), row.r() - 10, row.cy() + 1, 6.2f, sl.mix, 1, std::format("Effect mix: {:.0f}%", sl.mix * 100))) edit();
    }

    // --- EQ panel: a front end for the track's Enable EQ plugin ---
    float ey = q.y + 27 + 21 * kSlots + 1;
    g.rect({q.x + 1, ey - 1, q.w - 2, 1}, line);
    g.rect({q.x + 1, ey, q.w - 2, 1}, {0x7d878c});
    Rect eg{q.x + 6, ey + 7, 90, 60};
    auto* eq = trackEq(p.curMix, false);
    // band order in the plugin: gain, freq, q for low / mid / high
    static constexpr float defF[3] = {110, 1000, 6000};
    float gdb[3]{}, fq[3], qv[3] = {.7f, .9f, .7f};
    for (uint32_t b = 0; b < 3; ++b) {
        fq[b] = defF[b];
        if (eq) { gdb[b] = float(eq->plain(b * 3, eq->get(b * 3))); fq[b] = float(eq->plain(b * 3 + 1, eq->get(b * 3 + 1))); qv[b] = float(eq->plain(b * 3 + 2, eq->get(b * 3 + 2))); }
    }
    g.frame(eg, {0x7d888d});
    for (int i = 1; i < 12; ++i) g.rect({eg.x + float(i) * 7.5f, eg.y + 1, 1, eg.h - 2}, Color(0x6d787d, .45f));
    for (int i = 1; i < 8; ++i) g.rect({eg.x + 1, eg.y + float(i) * 7.5f, eg.w - 2, 1}, Color(0x6d787d, .45f));
    auto fx = [&](float hz) { return eg.x + eg.w * std::log(hz / 30) / std::log(20000.f / 30); };
    for (float hz : {100.f, 1000.f, 5000.f}) g.rect({fx(hz), eg.y, 1, eg.h}, {0x7d888d});
    g.rect({eg.x, eg.b() + 1, eg.w, 9}, {0x6d787d});
    g.tech(fx(100) + 2, eg.b() + 5.5f, 5, "100", {0xc8d1d3}, 1); g.tech(fx(1000) + 2, eg.b() + 5.5f, 5, "1K", {0xc8d1d3}, 1); g.tech(fx(5000) + 1, eg.b() + 5.5f, 5, "5K", {0xc8d1d3}, 1);
    float lx = 0, ly = 0;
    g.push(eg);
    for (int i = 0; i <= 45; ++i) {
        // Display approximation: shelves as sigmoids, the peak as a bell.
        float hz = 30 * std::pow(20000.f / 30, float(i) / 45), o0 = std::log2(hz / fq[0]), o1 = std::log2(hz / fq[1]), o2 = std::log2(hz / fq[2]);
        float db = gdb[0] / (1 + std::exp(o0 * 3 * (.6f + qv[0]))) + gdb[1] * std::exp(-o1 * o1 * qv[1] * 1.4f) + gdb[2] / (1 + std::exp(-o2 * 3 * (.6f + qv[2])));
        float px = eg.x + float(i) * eg.w / 45, py = eg.cy() - db * eg.h / 40;
        if (i) g.line(lx, ly, px, py, 1.3f, {0xe2e9ea});
        lx = px; ly = py;
    }
    g.pop();
    ui.hint(eg, eq ? "Track EQ - drives this track's Enable EQ plugin" : "Moving an EQ control inserts the Enable EQ plugin");
    static const char* bn[3] = {"Low", "Mid", "High"};
    for (uint32_t b = 0; b < 3; ++b) {
        float cx = q.x + 107 + float(b) * 20;
        auto send = [&](uint32_t k, float v) { if (auto* e = trackEq(p.curMix, true)) { e->set(b * 3 + k, v); touched(); } };
        auto norm = [&](uint32_t k) { return eq ? float(eq->get(b * 3 + k)) : k == 0 ? .5f : -1.f; };
        if (float v = norm(0); ui.fader(uid("eqg", b), {cx - 6, ey + 5, 12, 66}, v, .5f, std::format("{} gain: {:+.1f} dB", bn[b], gdb[b]), false)) send(0, v);
        g.icon(b == 0 ? "back" : b == 1 ? "plus" : "slip", cx, ey + 79, 8, {0xb9c4c7}, 1);
        static constexpr float d1[3] = {.4357f, .5f, .5981f}, d2[3] = {.3271f, .3345f, .3271f};
        if (float v = std::max(0.f, norm(1)) + (eq ? 0 : d1[b]); ui.knob(uid("eqf", b), cx, ey + 93, 6.2f, v, d1[b], std::format("{} frequency: {:.0f} Hz", bn[b], fq[b]))) send(1, v);
        if (float v = std::max(0.f, norm(2)) + (eq ? 0 : d2[b]); ui.knob(uid("eqq", b), cx, ey + 113, 6.2f, v, d2[b], std::format("{} width: {:.2f}", bn[b], qv[b]))) send(2, v);
    }

    // Sends
    float sx = q.x + 6;
    for (int s = 0; s < kSends; ++s) {
        float cx = sx + 10 + float(s) * 46;
        bool can = p.curMix > 0 && p.curMix < kFirstSend;
        float v = can ? m.sends[size_t(s)] : 0;
        auto& sn = p.mix[size_t(kFirstSend + s)].name;
        if (ui.knob(uid("send", s), cx, ey + 97, 7.5f, v, 0, can ? std::format("Send to {}: {:.0f}%", sn, v * 100) : "Only inserts can use sends") && can) { m.sends[size_t(s)] = v; edit(); }
        g.text(Font::Sans, 9.5f, cx - 9, ey + 113, g.fit(Font::Sans, 9.5f, sn, 42), {0xb9c4c7});
    }

    // Stereo column: polarity / swap mirrors, separation, pan, volume and an XY pad
    float vx = q.r() - 11;
    if (ui.button({vx - 41, ey + 5, 14, 12}, "slip", m.invert, "Invert polarity")) { m.invert = !m.invert; edit(); }
    if (ui.button({vx - 41, ey + 24, 14, 12}, "swap", m.swap, "Swap left and right")) { m.swap = !m.swap; edit(); }
    if (float v = m.sep * .5f + .5f; ui.knob(uid("psep"), vx, ey + 11, 6.5f, v, .5f, std::format("Stereo separation: {:+.0f}%", m.sep * 100))) { m.sep = v * 2 - 1; edit(); }
    if (float v = m.pan * .5f + .5f; ui.knob(uid("ppan"), vx, ey + 30, 6.5f, v, .5f, std::format("Panning: {:+.0f}%", m.pan * 100))) { m.pan = v * 2 - 1; edit(); }
    for (float yy : {11.f, 30.f}) { g.tri(vx - 23, ey + yy - 3, vx - 23, ey + yy + 3, vx - 19, ey + yy, {0xaab5b9}); g.tri(vx - 13, ey + yy - 3, vx - 13, ey + yy + 3, vx - 17, ey + yy, {0xaab5b9}); }
    Rect xy{vx - 42, ey + 45, 31, 60};
    g.frame(xy, {0x7d888d});
    g.rect({xy.x + (m.pan * .5f + .5f) * (xy.w - 1), xy.y, 1, xy.h}, {0xc8d1d3});
    g.rect({xy.x, xy.y + (1 - m.vol) * (xy.h - 1), xy.w, 1}, {0xc8d1d3});
    ui.hint(xy, "Pan / volume pad");
    if (ui.drag(uid("xy"), xy)) {
        float np = std::clamp((ui.in.x - xy.x) / xy.w, 0.f, 1.f) * 2 - 1, nv = std::clamp(1 - (ui.in.y - xy.y) / xy.h, 0.f, 1.f);
        if (np != m.pan || nv != m.vol) { m.pan = np; m.vol = nv; edit(); }
    }
    if (ui.fader(uid("pvol"), {vx - 6, ey + 43, 12, 64}, m.vol, kUnity, std::format("Volume: {:.0f}%", faderGain(m.vol) * 100), false)) edit();

    // Output routing
    float oy = q.b() - 26;
    g.rect({q.x + 1, oy - 1, q.w - 2, 1}, line);
    g.rect({q.x + 1, oy, q.w - 2, 1}, {0x7d878c});
    tag(oy + 13, "OUT");
    ui.combo({q.x + 56, oy + 4, q.w - 62, 18}, p.curMix == 0 ? "Front L/R" : p.mix[size_t(m.route)].name, "Where this track goes", [this] {
        std::vector<MenuItem> v;
        if (p.curMix == 0) return std::vector<MenuItem>{{"Front L/R (default audio device)", {}, true}};
        v.push_back({"Master", [this] { p.mix[size_t(p.curMix)].route = 0; edit(); }, p.mix[size_t(p.curMix)].route == 0});
        if (p.curMix < kFirstSend)
            for (int s = kFirstSend; s < kMixTracks; ++s) v.push_back({p.mix[size_t(s)].name, [this, s] { p.mix[size_t(p.curMix)].route = s; edit(); }, p.mix[size_t(p.curMix)].route == s});
        return v;
    });
}
