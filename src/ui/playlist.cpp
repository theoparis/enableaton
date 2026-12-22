#include "app.h"

namespace { constexpr float HW = 107, TH = 76; int floorTo(float t, int s) { return int(std::floor(t / float(s))) * s; } }

void App::playlist(SubWindow& w, Rect r) {
    using namespace skin;
    auto* cur = p.pattern(p.curPattern);

    // --- title bar ---
    if (ui.button({r.x + 1, r.y + 4, 17, 17}, "menu", false, "Playlist menu"))
        ui.menu(r.x, r.y + 22, {{"Add track", [this] { p.tracks.push_back({.name = std::format("Track {}", p.tracks.size() + 1)}); edit(); }},
                                {"Select all    Ctrl+A", [this] { ui.raise("playlist"); editNotes('a'); }}, {"Duplicate selection    Ctrl+B", [this] { ui.raise("playlist"); editNotes('b'); }},
                                {"Delete selection    Del", [this] { ui.raise("playlist"); editNotes(0); }}, separator(),
                                {"Remove all markers", [this] { p.markers.clear(); edit(); }}, {"Clear playlist", [this] { p.clips.clear(); edit(); }}});
    if (ui.button({r.x + 18, r.y + 4, 17, 17}, "magnet", snap != 5, "Snap")) ui.menu(r.x + 18, r.y + 22, snapMenu());
    float tx = tools(r.x + 42, r.y + 4, list, true) + 6;
    bool song = eng.songMode;
    Rect pl{tx, r.y + 4, 10, 17};
    g.rect(pl, Color(song ? 0x9ad070 : 0x838e93));
    g.tri(tx + 3, r.y + 9, tx + 3, r.y + 16, tx + 7, r.y + 12.5f, Color(song ? 0x2a5a18 : 0x3a4449));
    ui.hint(pl, "Song mode - play the playlist");
    if (ui.press(pl)) setSong(!song);
    std::string tt = g.fit(Font::Bold, 12, "Playlist - " + (cur ? cur->name : ""), r.r() - 60 - tx);
    Rect tr{tx + 12, r.y + 3, g.width(Font::Bold, 12, tt) + 18, 18};
    ui.titleText(tx + 14, r.y + 12, tt, {0xc6cfd1});
    g.tri(tr.r() - 6, r.y + 11, tr.r() + 1, r.y + 11, tr.r() - 2.5f, r.y + 15, {0x7d898e});
    ui.hint(tr, "Pattern to place - click to choose, clone or create");
    if (ui.press(tr) || ui.press(tr, 1)) ui.menu(tr.x, tr.b(), patternMenu());
    if (ui.button({r.r() - 37, r.y + 4, 17, 17}, "max", w.maximised, "Maximise")) { if (!w.maximised) w.restore = w.r; w.maximised = !w.maximised; }
    if (ui.button({r.r() - 19, r.y + 4, 17, 17}, "x", false, "Close (F5)")) w.open = false;

    // --- layout ---
    float y = r.y + 25;
    constexpr float SBH = 20, RH = 36;
    g.rect({r.x, y - 1, r.w, 1}, line);
    Rect hs{r.x + HW + 1, y, r.w - HW - 20, SBH}, ruler{r.x + HW + 1, y + SBH, r.w - HW - 20, RH};
    Rect heads{r.x, ruler.b(), HW, r.b() - ruler.b()}, grid{ruler.x, ruler.b(), ruler.w, heads.h}, vs{r.r() - 18, y + SBH, 17, r.b() - y - SBH};

    // Corner: pattern step / new / clone in place of the clip-type tabs
    Rect corner{r.x, y, HW, SBH + RH};
    g.vgrad(corner, {0x68727a}, {0x5a6469});
    g.rect({corner.r(), corner.y, 1, corner.h}, line);
    if (ui.button({r.x, y, 35, SBH}, "plus", false, "New pattern (F4)")) nextEmptyPattern();
    if (ui.button({r.x + 35, y, 36, SBH}, "swap", false, "Clone the current pattern")) if (int n = p.clonePattern(p.curPattern)) { p.curPattern = n; edit(); }
    if (ui.button({r.x + 71, y, 36, SBH}, "note", false, "Pattern list")) ui.menu(r.x + 71, y + SBH, patternMenu());
    g.tech(r.x + 7, y + SBH + 10, 5.5f, "PATTERN", {0xd2dada}, 1);
    g.push({r.x, y + SBH, HW - 4, RH});
    g.text(Font::Bold, 11, r.x + 6, y + SBH + 24, g.fit(Font::Bold, 11, cur ? cur->name : "", HW - 14), pink);
    g.pop();

    // --- scroll / zoom ---
    int songT = p.songTicks();
    auto zoom = [&](float k, float at) {
        float t = (list.x + at) / list.ppt;
        list.ppt = std::clamp(list.ppt * k, .002f, 1.f);
        list.x = std::max(0.f, t * list.ppt - at);
    };
    if ((ui.over(grid) || ui.over(ruler)) && ui.in.wheel != 0) {
        if (ui.in.ctrl()) zoom(ui.in.wheel > 0 ? 1.2f : 1 / 1.2f, ui.in.x - grid.x);
        else if (ui.in.shift() || ui.over(ruler)) list.x -= ui.in.wheel * 60;
        else list.y -= ui.in.wheel * 38;
    }
    if (ui.over(heads)) list.y -= ui.in.wheel * 38;
    if (ui.drag(uid("listpan"), grid, 2)) { list.x -= ui.in.dx; list.y -= ui.in.dy; }
    float pos = float(eng.position.load());
    if (song && eng.playing && opt.autoscroll && !ui.in.down[0]) if (float px = pos * list.ppt - list.x; px > grid.w || px < 0) list.x = pos * list.ppt;
    ui.scrollH(uid("listh"), hs, list.x, grid.w, std::max(grid.w, float(songT + kBar * 32) * list.ppt));
    if (ui.button({r.r() - 18, y, 17, SBH}, "max", false, "Zoom to fit the song")) { list.ppt = std::clamp(grid.w / float(songT), .002f, 1.f); list.x = 0; }
    ui.scrollV(uid("listv"), vs, list.y, grid.h, float(p.tracks.size()) * TH);

    auto X = [&](float t) { return grid.x + t * list.ppt - list.x; };
    auto T = [&](float px) { return (px - grid.x + list.x) / list.ppt; };
    auto Y = [&](int t) { return grid.y + float(t) * TH - list.y; };
    int sn = snapTicks(list.ppt);

    // --- ruler and markers ---
    g.push(ruler);
    g.rect(ruler, screen);
    int every = 1;
    while (float(every * kBar) * list.ppt < 24) every *= 2;
    for (int b = std::max(0, int(T(ruler.x) / kBar)); X(float(b * kBar)) < ruler.r(); ++b)
        if (b % every == 0) g.tech(X(float(b * kBar)) + 2, ruler.y + 9, 8, std::to_string(b + 1), {0xb6c4c9}, 1.1f);
    int marker = -1;
    for (size_t i = 0; i < p.markers.size(); ++i) {
        auto& m = p.markers[i];
        float mx = X(float(m.tick)), mw = g.width(Font::Bold, 11.5f, m.name) + 14;
        Rect b{mx, ruler.b() - 15, mw, 15};
        g.round({b.x, b.y, b.w, b.h + 8}, 6, {0x5c6d78}, {0x42525c});
        g.rect({b.x, b.y, 6, b.h}, {0x586974});
        for (float k = 0; k < 14; k += 2) g.rect({b.x, b.y + k, 1, 1}, {0xb0bec5});
        g.text(Font::Bold, 11.5f, b.x + 4, b.cy(), m.name, {0xb4c6d0});
        if (ui.over(b)) { marker = int(i); ui.hintText = "Marker - click to jump, right-click for options"; }
    }
    if (float px = X(pos); song) g.tri(px - 6, ruler.y + 1, px + 6, ruler.y + 1, px, ruler.y + 9, amber);
    g.pop();
    if (marker < 0) ui.hint(ruler, "Click to move the playhead, right-click to add a marker");
    if (ui.press(ruler, 1)) {
        int at = std::max(0, floorTo(T(ui.in.x), kBar));
        if (marker >= 0) ui.menu(ui.in.x, ui.in.y, {{"Rename...", [this, marker] { rename("Marker", p.markers[size_t(marker)].name, [this, marker](std::string s) { if (size_t(marker) < p.markers.size()) p.markers[size_t(marker)].name = std::move(s); }); }},
                                                    {"Delete", [this, marker] { p.markers.erase(p.markers.begin() + marker); edit(); }}});
        else rename(std::format("New marker at bar {}", at / kBar + 1), "Section", [this, at](std::string s) { p.markers.push_back({at, std::move(s)}); });
    } else if (ui.drag(uid("listseek"), ruler)) {
        if (ui.first()) grabTick = marker >= 0 ? p.markers[size_t(marker)].tick : -1;
        eng.songMode = true;
        eng.seek(ui.first() && grabTick >= 0 ? double(grabTick) : grabTick >= 0 && std::fabs(T(ui.in.x) - float(grabTick)) * list.ppt < 60 ? double(grabTick) : std::max(0.0, double(floorTo(T(ui.in.x), kPPQ))));
    }

    // --- grid ---
    g.push(grid);
    g.rect(grid, {0x31424c});
    int gl = kBar;
    while (float(gl) * list.ppt < 5) gl *= 2;
    if (list.ppt * kPPQ >= 9) gl = kPPQ;
    for (int t = std::max(0, floorTo(T(grid.x), gl)); X(float(t)) < grid.r(); t += gl) {
        if (t / (kBar * 4) % 2) g.rect({X(float(t)), grid.y, float(gl) * list.ppt, grid.h}, Color(0x000000, .07f));
        g.rect({X(float(t)), grid.y, 1, grid.h}, Color(0x101b23, t % (kBar * 4) == 0 ? .5f : t % kBar == 0 ? .25f : .12f));
    }
    for (size_t i = 0; i <= p.tracks.size(); ++i) g.rect({grid.x, Y(int(i)) - 1, grid.w, 1}, {0x0b1419});
    if (float end = Y(int(p.tracks.size())); end < grid.b()) g.rect({grid.x, end, grid.w, grid.b() - end}, Color(0x000000, .25f));

    // --- clips ---
    auto clipRect = [&](const Clip& c) { return Rect{X(float(c.start)), Y(c.track), float(c.len) * list.ppt, TH - 1}; };
    for (auto& c : p.clips) {
        Rect b = clipRect(c);
        if (b.r() < grid.x || b.x > grid.r() || b.b() < grid.y || b.y > grid.b()) continue;
        auto* pt = p.pattern(c.pattern);
        if (!pt || size_t(c.track) >= p.tracks.size()) continue;
        auto& tk = p.tracks[size_t(c.track)];
        Color col = c.sel ? Color(0x8a3f46) : Color(tk.color);
        if (c.mute || tk.mute) col = mix(col, Color(0x3a4448), .75f);
        bool same = c.pattern == p.curPattern;
        g.rect(b, dark(col, .55f));
        g.vgrad({b.x + 1, b.y + 14, b.w - 1, b.h - 14}, dark(col, .38f), dark(col, .5f));
        g.vgrad({b.x, b.y, b.w - 1, 14}, light(col, same ? .16f : .04f), dark(col, .08f));
        g.frame({b.x, b.y, b.w, 14}, light(col, same ? .55f : .28f).fade(.75f));
        g.rect({b.x, b.y, 1, b.h}, light(col, .3f).fade(.6f));
        Color ink = light(col, .72f);
        g.push(b);
        if (b.w > 12) { g.rect({b.x + 3, b.y + 3, 1.5f, 8}, ink); g.rect({b.x + 3, b.y + 10, 5, 1.5f}, ink); g.rect({b.x + 7, b.y + 3, 1.5f, 8}, ink); g.rect({b.x + 5, b.y + 3, 1, 4}, ink); }
        if (b.w > 34) g.text(Font::Narrow, 9.5f, b.x + 12, b.y + 7, g.fit(Font::Narrow, 9.5f, pt->name, b.w - 13), light(col, .85f));
        g.pop();
        // Content past the pattern's end stays empty, as it does when playing.
        clipLane({b.x + 1, b.y + 19, b.w - 1, b.h - 24}, *pt, c.offset, c.len, c.mute || tk.mute ? ink.fade(.4f) : ink);
    }

    // --- editing ---
    float mt = T(ui.in.x);
    int mr = int(std::floor((ui.in.y - grid.y + list.y) / TH));
    auto hit = [&] {
        for (int i = int(p.clips.size()) - 1; i >= 0; --i) if (clipRect(p.clips[size_t(i)]).has(ui.in.x, ui.in.y)) return i;
        return -1;
    };
    int under = ui.over(grid) ? hit() : -1;
    if (ui.over(grid)) {
        if (under >= 0) { auto& c = p.clips[size_t(under)]; ui.hintText = std::format("{} - bars {}-{} - right-click deletes, Alt+right-click for options", p.pattern(c.pattern)->name, c.start / kBar + 1, (c.start + c.len - 1) / kBar + 1); }
        else ui.hintText = std::format("Bar {} - click to place \"{}\"", int(std::max(0.f, mt)) / kBar + 1, cur ? cur->name : "");
    }
    auto occupied = [&](int track, int a, int b) { return std::ranges::any_of(p.clips, [&](auto& c) { return c.track == track && c.start < b && c.start + c.len > a; }); };
    auto place = [&](int at, int track) {
        p.clips.push_back({.pattern = p.curPattern, .track = track, .start = at, .len = cur->ticks()});
        edit();
    };
    auto unique = [this](size_t i) { // give this clip its own copy of the pattern
        if (int n = p.clonePattern(p.clips[i].pattern)) { p.clips[i].pattern = n; p.curPattern = n; edit(); }
    };
    bool rowOk = mr >= 0 && size_t(mr) < p.tracks.size();
    Id cid = uid("listclip"), eid = uid("listerase");
    if (list.tool == Tool::Zoom && (ui.press(grid) || ui.press(grid, 1))) zoom(ui.in.pressed[0] ? 1.5f : 1 / 1.5f, ui.in.x - grid.x);
    else if (ui.in.alt() && under >= 0 && ui.press(grid, 1)) {
        auto i = size_t(under);
        ui.menu(ui.in.x, ui.in.y, {{"Edit in piano roll", [this, i] { selectPattern(p.clips[i].pattern); ui.raise("piano"); }}, {"Make unique (clone pattern)", [unique, i] { unique(i); }},
                                   {"Select all clips of this pattern", [this, i] { int id = p.clips[i].pattern; for (auto& c : p.clips) c.sel = c.pattern == id; }},
                                   {p.clips[i].mute ? "Unmute" : "Mute", [this, i] { p.clips[i].mute = !p.clips[i].mute; edit(); }}});
    } else if (ui.drag(eid, grid, 1) || (list.tool == Tool::Delete && ui.drag(cid, grid))) {
        if (int i = hit(); i >= 0) { p.clips.erase(p.clips.begin() + i); edit(); }
    } else if (ui.drag(cid, grid)) {
        enum { None, Move, Resize, Marquee, Painting, Slip, ResizeL };
        if (ui.first()) {
            gesture = None;
            grabIndex = under;
            if (under >= 0 && opt.link) selectPattern(p.clips[size_t(under)].pattern);
            if (under >= 0 && ui.in.dbl) { ui.raise("piano"); }
            else if (list.tool == Tool::Mute) { if (under >= 0) { p.clips[size_t(under)].mute = !p.clips[size_t(under)].mute; edit(); } }
            else if (list.tool == Tool::Slice) {
                if (under >= 0) {
                    int at = floorTo(mt + float(sn) / 2, sn);
                    Clip b = p.clips[size_t(under)];
                    int rel = at - b.start;
                    if (rel > 0 && rel < b.len) { p.clips[size_t(under)].len = rel; b.start = at; b.len -= rel; b.offset += rel; p.clips.push_back(b); edit(); }
                }
            } else if (under < 0 && (ui.in.ctrl() || list.tool == Tool::Select)) {
                gesture = Marquee;
                marqueeX = mt; marqueeY = ui.in.y + list.y;
                if (!ui.in.shift()) for (auto& c : p.clips) c.sel = false;
            } else if (under < 0) {
                for (auto& c : p.clips) c.sel = false;
                if (rowOk && cur && mt >= 0) {
                    place(std::max(0, floorTo(mt, sn)), mr);
                    grabIndex = int(p.clips.size()) - 1;
                    gesture = list.tool == Tool::Paint ? Painting : Move;
                }
            } else {
                if (!p.clips[size_t(under)].sel) for (auto& c : p.clips) c.sel = false;
                if (list.tool == Tool::Slip) gesture = Slip;
                else {
                    Rect b = clipRect(p.clips[size_t(under)]);
                    float e = std::min(6.f, b.w * .25f);
                    gesture = b.r() - ui.in.x < e ? Resize : ui.in.x - b.x < e * .6f ? ResizeL : Move;
                    if (gesture == Move && ui.in.shift()) { // Shift+drag: another instance of the same pattern
                        size_t n = p.clips.size();
                        bool sel = p.clips[size_t(under)].sel;
                        for (size_t i = 0; i < n; ++i)
                            if (int(i) == under || (sel && p.clips[i].sel)) { p.clips.push_back(p.clips[i]); p.clips[i].sel = false; if (int(i) == under) grabIndex = int(p.clips.size()) - 1; }
                        edit();
                    }
                }
            }
            grabTick = int(mt);
            grabKey = mr;
            clipGrab = p.clips;
        }
        auto snapd = [&](int v) { return ui.in.alt() ? v : int(std::lround(float(v) / float(sn))) * sn; };
        bool ok = grabIndex >= 0 && clipGrab.size() == p.clips.size() && size_t(grabIndex) < p.clips.size();
        if (ok && gesture != Marquee && gesture != Painting && gesture != None) {
            bool moved = false;
            int d = snapd(int(mt) - grabTick), dr = mr - grabKey, lo = clipGrab[size_t(grabIndex)].start, rl = clipGrab[size_t(grabIndex)].track, rh = rl;
            for (auto& c : clipGrab) if (c.sel) { lo = std::min(lo, c.start); rl = std::min(rl, c.track); rh = std::max(rh, c.track); }
            dr = std::clamp(dr, -rl, int(p.tracks.size()) - 1 - rh);
            for (size_t i = 0; i < p.clips.size(); ++i) {
                if (int(i) != grabIndex && !clipGrab[i].sel) continue;
                auto o = clipGrab[i], n = o;
                if (gesture == Move) { n.start = o.start + std::max(d, -lo); n.track = o.track + dr; }
                if (gesture == Resize) n.len = std::max(std::min(sn, o.len), o.len + d);
                if (gesture == ResizeL) { int k = std::clamp(d, std::max(-o.offset, -o.start), std::max(0, o.len - std::min(sn, o.len))); n.start += k; n.offset += k; n.len -= k; }
                if (gesture == Slip) n.offset = std::max(0, o.offset - d);
                auto& c = p.clips[i];
                if (c.start != n.start || c.track != n.track || c.len != n.len || c.offset != n.offset) { c = n; moved = true; }
            }
            if (moved) edit();
        } else if (gesture == Painting && rowOk && cur && ok) {
            // Repeat the pattern end to end from the first painted clip.
            int len = cur->ticks(), org = p.clips[size_t(grabIndex)].start, prev = ui.first() ? org : org + floorTo(T(ui.in.x - ui.in.dx) - float(org), len), at = org + floorTo(mt - float(org), len);
            for (int t = std::min(prev, at); t <= std::max(prev, at); t += len)
                if (t >= 0 && !occupied(mr, t, t + len)) { place(t, mr); clipGrab = p.clips; }
        } else if (gesture == Marquee) {
            float x0 = X(std::min(marqueeX, mt)), x1 = X(std::max(marqueeX, mt)), y0 = std::min(marqueeY - list.y, ui.in.y), y1 = std::max(marqueeY - list.y, ui.in.y);
            g.rect({x0, y0, x1 - x0, y1 - y0}, Color(0xe8a0a0, .15f));
            g.frame({x0, y0, x1 - x0, y1 - y0}, Color(0xf0b0b0, .8f));
            for (auto& c : p.clips) { Rect b = clipRect(c); c.sel = b.x < x1 && b.r() > x0 && b.y < y1 && b.b() > y0; }
        }
    }
    if (song) g.rect({X(pos), grid.y, 1, grid.h}, Color(0xf0c060, .85f));
    g.pop();

    // --- track headers ---
    g.push(heads);
    g.rect(heads, {0x3a454b});
    for (size_t i = 0; i < p.tracks.size(); ++i) {
        auto& t = p.tracks[i];
        Rect b{heads.x, Y(int(i)), HW - 1, TH - 1};
        if (b.b() < heads.y || b.y > heads.b()) continue;
        Color col = t.mute ? mix(Color(t.color), Color(0x59636a), .75f) : Color(t.color);
        g.quad({b.x, b.y, b.w - 5, b.h}, light(col, .03f), light(col, .2f), light(col, .06f), dark(col, .06f));
        g.rect({b.x, b.y + b.h * .6f, b.w - 5, b.h * .4f}, Color(0x000000, .08f));
        g.rect({b.x, b.y, b.w - 5, 1}, light(col, .35f));
        g.rect({b.r() - 5, b.y, 5, b.h}, line);
        g.rect({b.r() - 4, b.y, 2.5f, b.h}, light(col, t.mute ? .2f : .6f));
        g.rect({b.x, b.b(), b.w, 1}, line);
        g.push(b);
        std::string nm = g.fit(Font::Bold, 12, t.name, HW - 18);
        g.text(Font::Bold, 12, b.x + 4, b.y + 10, nm, Color(0x000000, .4f));
        g.text(Font::Bold, 12, b.x + 3, b.y + 9, nm, light(col, .68f));
        g.pop();
        if (!t.icon.empty()) { g.round({b.x + 71, b.b() - 17, 15, 14}, 3, light(col, .6f).fade(.5f), light(col, .6f).fade(.5f), 1); g.icon(t.icon, b.x + 78.5f, b.b() - 10, 12, light(col, .7f), 1.2f); }
        if (ui.led(b.r() - 11, b.b() - 9, !t.mute, t.mute ? "Unmute track" : "Mute track (right-click to solo)")) { t.mute = !t.mute; edit(); }
        else if (ui.press({b.r() - 18, b.b() - 16, 14, 14}, 1)) {
            bool solo = !t.mute;
            for (size_t k = 0; k < p.tracks.size(); ++k) solo &= k == i || p.tracks[k].mute;
            for (size_t k = 0; k < p.tracks.size(); ++k) p.tracks[k].mute = !solo && k != i;
            edit();
        } else if (ui.over(b)) {
            if (ui.hintText.empty()) ui.hintText = t.name + " - double-click to rename, right-click for colour";
            if (ui.in.dbl && ui.press(b)) rename("Rename track", t.name, [this, i](std::string s) { if (i < p.tracks.size()) p.tracks[i].name = std::move(s); });
            else if (ui.press(b, 1)) {
                std::vector<MenuItem> m{{"Rename...", [this, i] { rename("Rename track", p.tracks[i].name, [this, i](std::string s) { if (i < p.tracks.size()) p.tracks[i].name = std::move(s); }); }}, separator(), {"Colour", {}}};
                for (auto [n, c] : {std::pair{"Olive", 0x526935u}, {"Green", 0x386a37u}, {"Teal", 0x356855u}, {"Blue", 0x356067u}, {"Purple", 0x463569u}, {"Rose", 0x6d3f50u}, {"Amber", 0x7a6030u}, {"Slate", 0x465360u}})
                    m.push_back({n, [this, i, c] { p.tracks[i].color = c; edit(); }, t.color == c});
                m.push_back(separator());
                m.push_back({"Delete track and its clips", [this, i] {
                    if (p.tracks.size() < 2) return;
                    std::erase_if(p.clips, [&](auto& c) { return c.track == int(i); });
                    for (auto& c : p.clips) if (c.track > int(i)) --c.track;
                    p.tracks.erase(p.tracks.begin() + int(i));
                    edit();
                }});
                ui.menu(ui.in.x, ui.in.y, m);
            }
        }
    }
    g.pop();
}
