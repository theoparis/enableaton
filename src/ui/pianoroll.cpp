#include "app.h"

namespace {
constexpr const char* kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
bool isBlack(int k) { int n = k % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }
std::string keyName(int k) { return std::format("{}{}", kNames[k % 12], k / 12); }
int floorTo(float t, int s) { return int(std::floor(t / float(s))) * s; }
} // namespace

// Shared tool strip in the title bars of the piano roll and playlist.
float App::tools(float x, float y, View& v, bool slip) {
    struct T { Tool t; const char *icon, *name; };
    static constexpr T all[] = {{Tool::Draw, "pencil", "Draw"}, {Tool::Paint, "brush", "Paint"}, {Tool::Delete, "delete", "Delete"}, {Tool::Mute, "mute", "Mute"}, {Tool::Slip, "slip", "Slip: move the contents inside the clip"},
                                {Tool::Slice, "slice", "Slice"}, {Tool::Select, "select", "Select"}, {Tool::Zoom, "zoom", "Zoom: left in, right out"}};
    g.rect({x - 1, y - 1, slip ? 138.f : 104.f, 19}, skin::line);
    for (auto& t : all) {
        if (!slip && (t.t == Tool::Slip || t.t == Tool::Mute)) continue;
        if (ui.button({x, y, 17, 17}, t.icon, v.tool == t.t, t.name)) v.tool = t.t;
        x += 17;
    }
    return x;
}

// Miniature notes, normalised to the used key range.
void App::clipLane(Rect r, const Pattern& pat, int offset, int len, Color c) {
    int lo = 127, hi = 0;
    for (auto& l : pat.lanes) for (auto& n : l.notes) { lo = std::min(lo, n.key); hi = std::max(hi, n.key); }
    if (hi < lo) return;
    // Drum-style lanes all sit on one key: spread them by channel instead.
    bool drums = hi == lo && pat.lanes.size() > 1;
    float range = drums ? float(pat.lanes.size()) : float(hi - lo + 1), nh = drums ? 5.f : std::clamp(r.h / range, 2.5f, 5.f);
    if (drums) { float h = std::min(r.h, range * 10); r = {r.x, r.cy() - h / 2, r.w, h}; }
    g.push(r);
    for (size_t li = 0; li < pat.lanes.size(); ++li)
        for (auto& n : pat.lanes[li].notes) {
            float x0 = float(n.start - offset) / float(len) * r.w, x1 = float(n.start + n.len - offset) / float(len) * r.w;
            if (x1 <= 0 || x0 >= r.w) continue;
            float k = drums ? float(li) : float(hi - n.key), y = range <= 1 ? r.cy() - nh / 2 : r.y + k / (range - 1) * (r.h - nh);
            g.rect({r.x + x0, y, std::max(1.f, x1 - x0 - .6f), nh}, c.fade(.45f + .55f * n.vel));
        }
    g.pop();
}

void App::pianoRoll(SubWindow& w, Rect r) {
    using namespace skin;
    auto* pat = p.pattern(p.curPattern);
    auto* ch = p.channel(p.curChannel);
    float& KH = roll.keyH; // key height, the vertical zoom

    // --- title bar ---
    if (ui.button({r.x + 1, r.y + 4, 17, 17}, "menu", false, "Piano roll menu")) {
        std::vector<MenuItem> m{{"Select all    Ctrl+A", [this] { editNotes('a'); }}, {"Duplicate    Ctrl+B", [this] { editNotes('b'); }}, separator()};
        auto each = [this](const char* n, auto fn) { return MenuItem{n, [this, fn] {
            auto* q = p.pattern(p.curPattern); if (!q) return;
            auto& v = q->notes(p.curChannel);
            bool any = std::ranges::any_of(v, &Note::sel);
            for (auto& x : v) if (!any || x.sel) fn(x);
            edit(); }}; };
        m.push_back(each("Transpose +1 octave", [](Note& n) { n.key = std::min(127, n.key + 12); }));
        m.push_back(each("Transpose -1 octave", [](Note& n) { n.key = std::max(0, n.key - 12); }));
        m.push_back(each("Transpose +1 semitone", [](Note& n) { n.key = std::min(127, n.key + 1); }));
        m.push_back(each("Transpose -1 semitone", [](Note& n) { n.key = std::max(0, n.key - 1); }));
        m.push_back(each("Quantise starts to steps", [](Note& n) { n.start = (n.start + kStep / 2) / kStep * kStep; }));
        m.push_back(each("Quantise lengths to steps", [](Note& n) { n.len = std::max(1, (n.len + kStep / 2) / kStep) * kStep; }));
        ui.menu(r.x, r.y + 22, m);
    }
    if (ui.button({r.x + 18, r.y + 4, 17, 17}, "wrench", false, "Pattern options")) ui.menu(r.x + 18, r.y + 22, patternMenu());
    if (ui.button({r.x + 35, r.y + 4, 17, 17}, "magnet", snap != 5, "Snap")) ui.menu(r.x + 35, r.y + 22, snapMenu());
    float tx = tools(r.x + 59, r.y + 4, roll, false);
    if (ui.button({tx, r.y + 4, 17, 17}, "speaker", opt.audition, "Audition notes")) opt.audition = !opt.audition;
    tx += 23;
    float right = r.r() - 40;
    if (ui.button({r.r() - 37, r.y + 4, 17, 17}, "max", w.maximised, "Maximise")) { if (!w.maximised) w.restore = w.r; w.maximised = !w.maximised; }
    if (ui.button({r.r() - 19, r.y + 4, 17, 17}, "x", false, "Close (F7)")) w.open = false;
    std::string tt = g.fit(Font::Bold, 12, "Piano roll - " + (ch ? ch->name : std::string("no channel")), right - tx - 22);
    Rect tr{tx, r.y + 3, g.width(Font::Bold, 12, tt) + 24, 18};
    g.rect({tx, r.y + 5, 8, 15}, {0x838e93});
    g.tri(tx + 2, r.y + 9, tx + 2, r.y + 16, tx + 6, r.y + 12.5f, {0x3a4449});
    ui.titleText(tx + 12, r.y + 12, tt);
    ui.hint(tr, "Channel - click to choose");
    if (ui.press(tr)) {
        std::vector<MenuItem> m;
        for (auto& c : p.channels) m.push_back({c.name, [this, id = c.id] { selectChannel(id); }, c.id == p.curChannel});
        ui.menu(tr.x, tr.b(), m);
    }
    std::string pn = pat ? pat->name : "";
    if (float px = tr.r() + 8, pw = g.width(Font::Bold, 12, pn); px + pw < right) {
        ui.titleText(px, r.y + 12, pn, pink);
        Rect pr{px, r.y + 3, pw, 18};
        ui.hint(pr, "Pattern - click to choose");
        if (ui.press(pr)) ui.menu(px, pr.b(), patternMenu());
    }

    // --- layout ---
    constexpr float KW = 64, VH = 90, SBH = 19, RH = 20;
    float y = r.y + 25;
    g.rect({r.x, y - 1, r.w, 1}, line);
    Rect hs{r.x + 49, y, r.w - 49 - 19, SBH}, ruler{r.x + KW, y + SBH, r.w - KW - 19, RH};
    Rect lane{r.x + KW, r.b() - VH, r.w - KW - 19, VH - 1};
    Rect keys{r.x, ruler.b(), KW, lane.y - 8 - ruler.b()}, grid{r.x + KW, keys.y, lane.w, keys.h};
    Rect vs{r.r() - 18, y + SBH, 17, lane.b() - y - SBH};

    int patTicks = pat ? pat->ticks() : kBar;
    float total = float(patTicks + kBar * 2) * roll.ppt;

    // Note-colour swatch and quick settings
    g.rect({r.x, y, 15, SBH + RH}, line);
    g.vgrad({r.x + 1, y, 13, SBH + RH - 1}, light(note, .1f), note);
    if (ui.button({r.x + 15, y, 17, SBH}, "ghost", opt.ghosts, "Show other channels' notes")) opt.ghosts = !opt.ghosts;
    if (ui.button({r.x + 32, y, 17, SBH}, "scroll", opt.autoscroll, "Follow the playhead")) opt.autoscroll = !opt.autoscroll;
    if (ui.button({r.x + 15, y + SBH, KW - 15, RH}, "", opt.labels, "Note labels")) opt.labels = !opt.labels;
    g.text(Font::Italic, 12, r.x + 24, y + SBH + RH / 2, "Abc", Color(opt.labels ? 0xe8eef0 : 0x9aa6ab));

    // Bring the notes into view when another lane is opened.
    if (int seen = p.curPattern * 4096 + p.curChannel; seen != rollSeen && keys.h > 40) {
        rollSeen = seen;
        const auto* v = pat && ch ? pat->find(ch->id) : nullptr;
        int lo = 127, hi = 0;
        if (v) for (auto& n : *v) { lo = std::min(lo, n.key); hi = std::max(hi, n.key); }
        if (hi < lo) lo = hi = ch ? ch->root : 60;
        roll.y = (127.5f - float(lo + hi) / 2) * KH - keys.h / 2;
    }

    // Zoom / scroll
    auto zoom = [&](float k, float at) {
        float t = (roll.x + at) / roll.ppt;
        roll.ppt = std::clamp(roll.ppt * k, .05f, 6.f);
        roll.x = std::max(0.f, t * roll.ppt - at);
    };
    auto zoomKeys = [&](float k) { // around the key under the mouse
        float at = ui.in.y - grid.y, key = (roll.y + at) / KH;
        KH = std::clamp(std::round(KH * k + (k > 1 ? .5f : -.5f)), 5.f, 48.f);
        roll.y = key * KH - at;
    };
    if ((ui.over(grid) || ui.over(lane) || ui.over(ruler)) && ui.in.wheel != 0) {
        if (ui.in.alt() && ui.over(grid)) zoomKeys(ui.in.wheel > 0 ? 1.15f : 1 / 1.15f);
        else if (ui.in.ctrl()) zoom(ui.in.wheel > 0 ? 1.2f : 1 / 1.2f, ui.in.x - grid.x);
        else if (ui.in.shift() || !ui.over(grid)) roll.x -= ui.in.wheel * 60;
        else roll.y -= ui.in.wheel * KH * 2;
    }
    if (ui.over(keys) && ui.in.wheel != 0) {
        if (ui.in.ctrl() || ui.in.alt()) zoomKeys(ui.in.wheel > 0 ? 1.15f : 1 / 1.15f);
        else roll.y -= ui.in.wheel * KH * 2;
    }
    if (ui.drag(uid("rollpan"), grid, 2)) { roll.x -= ui.in.dx; roll.y -= ui.in.dy; }
    int64_t play = patternPos();
    if (eng.playing && opt.autoscroll && play >= 0 && !ui.in.down[0]) {
        float px = float(play) * roll.ppt - roll.x;
        if (px > grid.w || px < 0) roll.x = float(play) * roll.ppt;
    }
    total = float(patTicks + kBar * 2) * roll.ppt;
    ui.scrollH(uid("rollh"), hs, roll.x, grid.w, total);
    if (ui.button({r.r() - 18, y, 17, SBH}, "max", false, "Zoom to fit the pattern")) { roll.ppt = std::clamp(grid.w / float(patTicks), .05f, 6.f); roll.x = 0; }
    ui.scrollV(uid("rollv"), vs, roll.y, grid.h, 128 * KH);

    auto X = [&](float t) { return grid.x + t * roll.ppt - roll.x; };
    auto T = [&](float px) { return (px - grid.x + roll.x) / roll.ppt; };
    auto Y = [&](int k) { return grid.y + float(127 - k) * KH - roll.y; };
    auto K = [&](float py) { return std::clamp(127 - int(std::floor((py - grid.y + roll.y) / KH)), 0, 127); };

    // --- ruler ---
    g.push(ruler);
    g.rect(ruler, screen);
    int barStep = 1;
    while (float(barStep * kBar) * roll.ppt < 34) barStep *= 2;
    for (int b = std::max(0, int(T(ruler.x) / kBar)); X(float(b * kBar)) < ruler.r(); ++b) {
        if (b % barStep) continue;
        g.rect({X(float(b * kBar)), ruler.b() - 5, 1, 5}, {0x51626c});
        g.tech(X(float(b * kBar)) + 3, ruler.cy(), 9, std::to_string(b + 1), {0xb6c4c9}, 1.2f);
    }
    g.rect({X(float(patTicks)), ruler.y, 1, ruler.h}, {0xc07050});
    if (play >= 0) g.tri(X(float(play)) - 5, ruler.y + 2, X(float(play)) + 5, ruler.y + 2, X(float(play)), ruler.y + 8, amber);
    g.pop();
    ui.hint(ruler, "Click to move the playhead (switches to pattern mode)");
    if (ui.drag(uid("rollseek"), ruler)) { if (ui.first()) setSong(false); eng.songMode = false; eng.seek(std::clamp(T(ui.in.x), 0.f, float(patTicks - 1))); }

    // --- grid background ---
    auto lines = [&](Rect a) {
        for (int t = std::max(0, floorTo(T(a.x), kStep)); X(float(t)) < a.r(); t += kStep) {
            bool bar = t % kBar == 0, beat = t % kPPQ == 0;
            if (!bar && !beat && roll.ppt * kStep < 6) continue;
            if (!bar && roll.ppt * kPPQ < 6) continue;
            g.rect({X(float(t)), a.y, 1, a.h}, Color(0x101b23, bar ? .95f : beat ? .55f : .22f));
        }
        if (X(float(patTicks)) < a.r()) g.rect({X(float(patTicks)), a.y, a.w, a.h}, Color(0x0a1015, .35f));
    };
    g.push(grid);
    g.rect(grid, skin::grid);
    for (int k = K(grid.y); k >= 0 && Y(k) < grid.b(); --k) {
        if (isBlack(k)) g.rect({grid.x, Y(k), grid.w, KH}, Color(0x1a2a34, .28f));
        g.rect({grid.x, Y(k) + KH - 1, grid.w, 1}, Color(0x101b23, k % 12 == 0 ? .9f : .3f));
    }
    lines(grid);
    if (pat && opt.ghosts)
        for (auto& l : pat->lanes) {
            if (l.channel == p.curChannel) continue;
            for (auto& n : l.notes) g.round({X(float(n.start)), Y(n.key) + KH * .12f, std::max(3.f, float(n.len) * roll.ppt - 1), KH * .75f}, 2, Color(0x101c25, .85f));
        }

    // --- notes ---
    if (pat && ch) {
        auto& ns = pat->notes(ch->id);
        for (auto& n : ns) {
            Rect b{X(float(n.start)), Y(n.key) + 1, std::max(4.f, float(n.len) * roll.ppt), KH - 1.5f};
            if (b.r() < grid.x || b.x > grid.r() || b.b() < grid.y || b.y > grid.b()) continue;
            Color c = n.sel ? Color(0xe8a0a0) : note;
            bool on = eng.playing && play >= n.start && play < n.start + n.len;
            c = mix(dark(c, .45f), c, .35f + .65f * n.vel);
            if (on) c = light(c, .45f);
            g.round(b, 3, {0x14251b});
            g.round(b.in(1), 2.5f, light(c, .35f));
            g.round({b.x + 1.5f, b.y + 2, b.w - 3, b.h - 3.5f}, 2, light(c, .08f), dark(c, .06f));
            if (opt.labels && b.w > 20 && KH >= 11) { g.push(b); g.text(Font::Sans, 9.5f, b.x + 4, b.cy(), keyName(n.key), {0x3f7a52}); g.pop(); }
        }

        // --- editing ---
        int sn = snapTicks(roll.ppt);
        float mt = T(ui.in.x);
        int mk = K(ui.in.y);
        auto hitNote = [&] {
            for (int i = int(ns.size()) - 1; i >= 0; --i) {
                auto& n = ns[size_t(i)];
                if (n.key == mk && mt >= float(n.start) && mt < std::max(float(n.start + n.len), float(n.start) + 4 / roll.ppt)) return i;
            }
            return -1;
        };
        int under = ui.over(grid) ? hitNote() : -1;
        if (ui.over(grid)) ui.hintText = under >= 0 ? std::format("{} - velocity {:.0f}%", keyName(mk), ns[size_t(under)].vel * 100) : std::format("{} at {}:{:02}", keyName(mk), int(std::max(0.f, mt)) / kBar + 1, int(std::max(0.f, mt)) / kStep % 16 + 1);
        Id gid = uid("rollnote"), eid = uid("rollerase");
        auto erase = [&] { if (int i = hitNote(); i >= 0) { ns.erase(ns.begin() + i); edit(); } };

        if (roll.tool == Tool::Zoom && (ui.press(grid) || ui.press(grid, 1))) zoom(ui.in.pressed[0] ? 1.5f : 1 / 1.5f, ui.in.x - grid.x);
        else if (ui.drag(eid, grid, 1)) erase();
        else if (roll.tool == Tool::Delete) { if (ui.drag(gid, grid)) erase(); }
        else if (ui.drag(gid, grid)) {
            enum { None, Move, Resize, Marquee, Painting };
            if (ui.first()) {
                gesture = None;
                bool marquee = ui.in.ctrl() || roll.tool == Tool::Select;
                if (roll.tool == Tool::Slice && under >= 0) {
                    int at = floorTo(mt + float(sn) / 2, sn), rel = at - ns[size_t(under)].start;
                    if (rel > 0 && rel < ns[size_t(under)].len) {
                        Note b = ns[size_t(under)];
                        b.start = at; b.len -= rel;
                        ns[size_t(under)].len = rel;
                        ns.push_back(b);
                        edit();
                    }
                } else if (marquee && under < 0) {
                    gesture = Marquee;
                    marqueeX = mt; marqueeY = ui.in.y;
                    if (!ui.in.shift()) for (auto& n : ns) n.sel = false;
                } else if (roll.tool != Tool::Slice) {
                    if (under < 0) {
                        for (auto& n : ns) n.sel = false;
                        ns.push_back({.start = std::max(0, floorTo(mt, sn)), .len = noteLen, .key = mk, .vel = noteVel});
                        under = int(ns.size()) - 1;
                        gesture = roll.tool == Tool::Paint ? Painting : Move;
                        edit();
                    } else {
                        if (!ns[size_t(under)].sel) for (auto& n : ns) n.sel = false;
                        else if (ui.in.shift()) { // clone the selection and drag the copies
                            size_t c = ns.size();
                            for (size_t i = 0; i < c; ++i) if (ns[i].sel) { ns.push_back(ns[i]); ns[i].sel = false; }
                            under = hitNote();
                            edit();
                        }
                        float edge = X(float(ns[size_t(under)].start + ns[size_t(under)].len)) - ui.in.x;
                        gesture = edge < std::min(7.f, float(ns[size_t(under)].len) * roll.ppt * .35f) ? Resize : Move;
                    }
                    grabIndex = under;
                    grabTick = int(mt);
                    grabKey = mk;
                    noteGrab = ns;
                    noteLen = ns[size_t(under)].len;
                    noteVel = ns[size_t(under)].vel;
                    if (opt.audition && !eng.playing) playNote(ch->id, ns[size_t(under)].key, noteVel);
                }
            }
            if ((gesture == Move || gesture == Resize) && noteGrab.size() == ns.size() && size_t(grabIndex) < ns.size()) {
                auto& o = noteGrab[size_t(grabIndex)];
                auto snapd = [&](int v) { return ui.in.alt() ? v : int(std::lround(float(v) / float(sn))) * sn; };
                int dt = int(mt) - grabTick, dk = mk - grabKey;
                bool moved = false;
                if (gesture == Move) {
                    int d = snapd(dt), lo = o.start, kl = o.key, kh = o.key;
                    for (auto& n : noteGrab) if (n.sel) { lo = std::min(lo, n.start); kl = std::min(kl, n.key); kh = std::max(kh, n.key); }
                    d = std::max(d, -lo);
                    dk = std::clamp(dk, -kl, 127 - kh);
                    for (size_t i = 0; i < ns.size(); ++i)
                        if (int(i) == grabIndex || noteGrab[i].sel) {
                            int s = noteGrab[i].start + d, k = noteGrab[i].key + dk;
                            moved |= s != ns[i].start || k != ns[i].key;
                            if (int(i) == grabIndex && k != ns[i].key && opt.audition && !eng.playing) playNote(ch->id, k, noteVel);
                            ns[i].start = s; ns[i].key = k;
                        }
                } else {
                    int d = snapd(o.len + dt) - o.len;
                    for (size_t i = 0; i < ns.size(); ++i)
                        if (int(i) == grabIndex || noteGrab[i].sel) {
                            int l = std::max(std::min(sn, noteGrab[i].len), noteGrab[i].len + d);
                            moved |= l != ns[i].len;
                            ns[i].len = l;
                        }
                    noteLen = ns[size_t(grabIndex)].len;
                }
                if (moved) edit();
            } else if (gesture == Painting) {
                int cell = std::max(sn, noteLen), at = std::max(0, floorTo(mt, cell)), prev = ui.first() ? at : std::max(0, floorTo(T(ui.in.x - ui.in.dx), cell));
                for (int t = std::min(prev, at); t <= std::max(prev, at); t += cell)
                    if (std::ranges::none_of(ns, [&](auto& n) { return n.key == mk && n.start < t + noteLen && n.start + n.len > t; })) {
                        ns.push_back({.start = t, .len = noteLen, .key = mk, .vel = noteVel});
                        edit();
                    }
            } else if (gesture == Marquee) {
                float x0 = X(std::min(marqueeX, mt)), x1 = X(std::max(marqueeX, mt)), y0 = std::min(marqueeY, ui.in.y), y1 = std::max(marqueeY, ui.in.y);
                g.rect({x0, y0, x1 - x0, y1 - y0}, Color(0xe8a0a0, .15f));
                g.frame({x0, y0, x1 - x0, y1 - y0}, Color(0xf0b0b0, .8f));
                for (auto& n : ns) n.sel = X(float(n.start)) < x1 && X(float(n.start + n.len)) > x0 && Y(n.key) < y1 && Y(n.key) + KH > y0;
            }
        }
        if (play >= 0) g.rect({X(float(play)), grid.y, 1, grid.h}, Color(0xf0a840, .8f));
        g.pop();

        // --- velocity lane ---
        g.push(lane);
        g.rect(lane, skin::grid);
        for (int i = 1; i < 4; ++i) g.rect({lane.x, lane.y + lane.h * float(i) / 4, lane.w, 1}, Color(0x101b23, .3f));
        lines(lane);
        float lh = lane.h - 10;
        for (auto& n : ns) {
            float x = X(float(n.start)), vy = lane.b() - n.vel * lh;
            if (x < lane.x - 4 || x > lane.r()) continue;
            Color c = n.sel ? Color(0xf0a8a8) : Color(0xb4dcbc);
            g.rect({x, vy, std::max(6.f, float(n.len) * roll.ppt - 2), 1}, c.fade(.8f));
            g.rect({x - 1, vy, 3, lane.b() - vy}, c);
            g.circle(x + .5f, vy, 3.6f, c);
            g.circle(x + .5f, vy, 2.1f, {0x2f6a44});
        }
        if (play >= 0) g.rect({X(float(play)), lane.y, 1, lane.h}, Color(0xf0a840, .5f));
        g.pop();
        ui.hint(lane, "Velocity - drag across notes to shape it");
        if (ui.drag(uid("rollvel"), lane)) {
            float v = std::clamp((lane.b() - ui.in.y) / lh, .02f, 1.f), x0 = ui.in.x - (ui.first() ? 0 : ui.in.dx), a = std::min(x0, ui.in.x) - 5, b = std::max(x0, ui.in.x) + 5;
            bool any = std::ranges::any_of(ns, &Note::sel);
            for (auto& n : ns)
                if (float x = X(float(n.start)); x >= a && x <= b && (!any || n.sel) && n.vel != v) { n.vel = noteVel = v; edit(); }
        }
    } else { g.pop(); g.rect(lane, skin::grid); }

    // --- keyboard ---
    g.push(keys);
    for (int k = K(keys.y); k >= 0 && Y(k) < keys.b(); --k) {
        Rect b{keys.x, Y(k), KW - 7, KH};
        bool blk = isBlack(k), lit = heldKey == k && ch && heldChannel == ch->id;
        if (ch && pat && eng.playing && play >= 0) for (auto& n : pat->notes(ch->id)) lit |= n.key == k && play >= n.start && play < n.start + n.len;
        if (lit) g.hgrad(b, {0x7fc890}, {0xc8f0d0});
        else if (blk) g.hgrad(b, {0x30333a}, {0x54575e});
        else if (k % 12 == 0) g.hgrad(b, {0x9b9ea6}, {0xc4c7cf});
        else g.hgrad(b, {0xb9bcc5}, {0xeeeff4});
        if (!blk) g.rect({b.x, b.b() - 1, b.w, 1}, Color(0x6d717a, .45f));
        // Zoomed out, only the octaves are labelled.
        std::string nm = KH >= 11 || k % 12 == 0 ? keyName(k) : "";
        float fs = std::clamp(KH * .72f, 8.f, 11.5f);
        Font f = k % 12 == 0 ? Font::Bold : Font::Sans;
        g.text(f, fs, b.r() - 4 - g.width(f, fs, nm), b.cy(), nm, blk ? Color(0xc9ccd4) : Color(0x33363d));
        g.rect({b.r(), b.y, 7, KH}, {0x0d1114});
        g.rect({b.r() + 2, b.y + 2, 3, std::max(1.f, KH - 5)}, {0x49525a});
    }
    g.pop();
    ui.hint(keys, "Click to play, Ctrl+wheel to zoom vertically");
    if (ch && ui.drag(uid("rollkeys"), keys)) if (int k = K(ui.in.y); k != heldKey) playNote(ch->id, k, std::clamp((ui.in.x - keys.x) / KW, .2f, 1.f));

    // Divider and the control label
    g.rect({r.x, keys.b(), r.w - 18, 8}, line);
    g.vgrad({r.x, keys.b() + 1, r.w - 19, 6}, {0x7d878c}, {0x555f64});
    Rect cl{r.x, lane.y, KW - 1, VH - 1};
    g.vgrad(cl, {0x666f74}, {0x5d676c});
    g.rect({cl.r(), cl.y, 1, cl.h}, line);
    g.tech(cl.x + 8, cl.y + 12, 7, "VELOCITY", {0xc3cccf}, 1.1f);
    if (ui.knob(uid("defvel"), cl.x + 28, cl.y + 42, 10, noteVel, .8f, std::format("Velocity for new notes: {:.0f}%", noteVel * 100))) noteVel = std::max(.02f, noteVel);
}

// Clipboard and deletion for whichever editor has focus.
void App::editNotes(int key) {
    auto del = [](auto& v) { return std::erase_if(v, [](auto& e) { return e.sel; }) > 0; };
    // One implementation for notes and clips: both have start, len and sel.
    auto run = [&](auto& v, auto& board, int grain) {
        auto none = [&] { for (auto& e : v) e.sel = false; };
        auto copy = [&] { board.clear(); for (auto& e : v) if (e.sel) board.push_back(e); return !board.empty(); };
        auto paste = [&](int shift) { none(); for (auto e : board) { e.start += shift; e.sel = true; v.push_back(e); } edit(); };
        switch (key) {
        case 'a': for (auto& e : v) e.sel = true; break;
        case 'd': none(); break;
        case 'c': if (!copy()) ui.say("Nothing selected - Ctrl+drag to select"); break;
        case 'x': if (copy() && del(v)) edit(); break;
        case 'v':
        case 'b': {
            if (key == 'b' && !copy()) { ui.say("Nothing selected - Ctrl+drag to select"); break; }
            if (board.empty()) break;
            int lo = INT32_MAX, hi = 0;
            for (auto& e : board) { lo = std::min(lo, e.start); hi = std::max(hi, e.start + e.len); }
            lo = lo / grain * grain;
            int len = std::max(grain, (hi - lo + grain - 1) / grain * grain), shift = len;
            if (key == 'v') { // at the playhead, or after the originals when it sits on them
                int at = int(&v == static_cast<void*>(&p.clips) ? eng.position.load() : double(std::max<int64_t>(0, patternPos()))) / grain * grain;
                shift = at > 0 ? at - lo : len;
            }
            paste(shift);
            break;
        }
        default: if (del(v)) edit();
        }
    };
    if (ui.focused("playlist")) run(p.clips, clipClipboard, kBar);
    else if (auto* q = p.pattern(p.curPattern); q && ui.focused("piano")) run(q->notes(p.curChannel), noteClipboard, kPPQ);
    else ui.say("Click the piano roll or playlist first");
}
