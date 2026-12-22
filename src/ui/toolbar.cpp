#include "app.h"

namespace {
void ridges(Gfx& g, Rect r) { // horizontal brushed-metal strips behind the panels
    static constexpr uint32_t row[6] = {0x000107, 0x74797d, 0x3e454b, 0x5a6167, 0x717880, 0x2b3336};
    for (float y = r.y; y < r.b(); ++y) g.rect({r.x, y, r.w, 1}, {row[size_t(y) % 6]});
}
void panel(Gfx& g, Rect r) {
    g.rect(r, skin::line);
    g.vgrad(r.in(1), {0x687277}, {0x5a6368});
    g.bevel(r.in(1), {0x8d969a}, {0x3e454b});
    for (float y = r.y + 6; y < r.b() - 6; y += 3) // grip
        for (float x = 0; x < 2; ++x) g.rect({r.x + 4 + x * 2, y + x, 1, 1}, {0x3c464b});
}
} // namespace

void App::toolbar(Rect r) {
    ridges(g, r);
    g.rect({r.x, r.b() - 1, r.w, 1}, skin::line);
    using namespace skin;

    // --- title, menus, hint bar, master faders ---
    panel(g, {5, 5, 377, 80});
    // Own mark: a play triangle inside a rounded tile.
    g.round({15, 11, 16, 18}, 4, {0xf6b13c}, {0xd0502a});
    g.round({16, 12, 14, 8}, 3, Color(0xffffff, .35f), Color(0xffffff, .05f));
    g.tri(20, 15, 20, 25, 27, 20, {0x2a1408});
    g.tech(35, 20, 11, "ENABLEATON", {0x1b2226}, 2.6f, .14f);
    g.tech(35, 20, 11, "ENABLEATON", {0xf3d9b8}, 1.4f, .14f);
    Rect tr{99, 12, 160, 18};
    ui.inset(tr, {0x18252a});
    g.push(tr.in(2));
    g.text(Font::Bold, 12, tr.x + 8, tr.cy(), g.fit(Font::Bold, 12, p.title + (unsaved() ? " *" : ""), tr.w - 14), {0xc5d6d4});
    g.pop();
    if (ui.over(tr)) { ui.hintText = "Song title - click to rename"; if (ui.press(tr)) rename("Song title", p.title, [this](std::string s) { p.title = std::move(s); }); }
    if (ui.metal({262, 12, 14, 13}, "plus", "New project (Ctrl+N)")) guard("New song", [this] { newProject(); });
    if (ui.metal({276, 12, 14, 13}, "max", "Reset window layout")) {
        for (auto& w : ui.wins) w.maximised = false;
        auto at = [&](const char* id, Rect q) { ui.window(id).r = q; ui.raise(id); };
        at("playlist", {670, 494, r.w - 676, std::max(300.f, ui.screen.h - 500)});
        at("piano", {214, 494, 440, std::max(300.f, ui.screen.h - 500)});
        at("mixer", {674, 103, 830, 382});
        at("rack", {214, 103, 436, 383});
    }
    if (ui.metal({290, 12, 14, 13}, "x", "Quit")) askQuit();

    Rect mb{16, 36, 289, 20};
    g.rect(mb, line);
    g.vgrad(mb.in(1), {0x5d6d6e}, {0x74827f});
    g.bevel(mb.in(1), {0x8c9997}, {0x55625f});
    float mx = 24;
    auto top = [&](const char* name, std::function<std::vector<MenuItem>()> items) {
        float w = Gfx::techW(12, name);
        Rect b{mx - 5, 37, w + 8, 18};
        if (ui.over(b)) { g.rect(b, Color(0xffffff, .16f)); if (ui.press(b)) ui.menu(b.x, 56, items()); }
        g.tech(mx + 1, 47, 12, name, Color(0x26302f, .8f), 1.5f);
        g.tech(mx, 46, 12, name, {0xf0f6f4}, 1.5f);
        mx += w + 11.5f;
    };
    auto ask = [this](bool s, const char* ext, auto fn) { if (fileDialog) fileDialog(s, ext, fn); };
    top("FILE", [=, this] { return std::vector<MenuItem>{
        {"New", [this] { guard("New song", [this] { newProject(); }); }}, {"Open...", [=, this] { ask(false, "eton", [this](std::string f) { guard("Open", [this, f] { open(f); }); }); }},
        {"Save", [=, this] { if (path.empty()) ask(true, "eton", [this](std::string f) { save(f); }); else save(path); }},
        {"Save as...", [=, this] { ask(true, "eton", [this](std::string f) { save(f); }); }},
        {"Load demo song", [this] { guard("Load demo", [this] { adopt(demoProject(), ""); }); }}, separator(),
        {"Export WAV + armed stems...", [=, this] { ask(true, "wav", [this](std::string f) { exportWav(f); }); }}, separator(),
        {"Quit", [this] { askQuit(); }}}; });
    top("EDIT", [this] { return std::vector<MenuItem>{
        {"Undo    Ctrl+Z", [this] { undo(); }}, {"Redo    Ctrl+Y", [this] { redo(); }}, separator(),
        {"Cut    Ctrl+X", [this] { editNotes('x'); }}, {"Copy    Ctrl+C", [this] { editNotes('c'); }}, {"Paste    Ctrl+V", [this] { editNotes('v'); }},
        {"Duplicate    Ctrl+B", [this] { editNotes('b'); }}, {"Select all    Ctrl+A", [this] { editNotes('a'); }}}; });
    top("CHANNELS", [this] {
        std::vector<MenuItem> m{{"Add instrument", {}}};
        for (auto& d : vst::scan()) if (d.instrument) m.push_back({d.name, [this, d] { addInstrument(d); }});
        m.push_back(separator());
        for (auto& i : channelMenu(p.curChannel)) m.push_back(i);
        return m;
    });
    top("VIEW", [this] {
        auto item = [this](const char* n, const char* id) { auto* w = ui.findWindow(id); return MenuItem{n, [this, id] { ui.toggle(id); }, w && w->open}; };
        return std::vector<MenuItem>{item("Playlist    F5", "playlist"), item("Channel rack    F6", "rack"), item("Piano roll    F7", "piano"),
                                     {"Browser    F8", [this] { browserOpen = !browserOpen; }, browserOpen}, item("Mixer    F9", "mixer")};
    });
    top("OPTIONS", [this] {
        auto t = [](const char* n, bool& b) { return MenuItem{n, [&b] { b = !b; }, b}; };
        return std::vector<MenuItem>{t("Typing keyboard to piano", opt.keyboard), t("Metronome", opt.metronome), t("Auto-scroll", opt.autoscroll), t("Overdub recording", opt.overdub),
                                     t("Quantise recording", opt.quantise), t("Note labels", opt.labels), t("Ghost channels", opt.ghosts), t("Clip click selects pattern", opt.link),
                                     t("Loop song", opt.loop), t("Audition notes", opt.audition)};
    });
    top("TOOLS", [this] { return patternMenu(); });
    top("HELP", [this] { return std::vector<MenuItem>{
        {"Space: play / stop    Tab: pattern / song", {}}, {"F4: next empty pattern    [ ]: previous / next", {}},
        {"Z-M, Q-P: play the selected channel", {}}, {"Left draws, right erases in every editor", {}},
        {"Shift+drag clones, Ctrl+drag selects", {}}, {"Wheel scrolls, Ctrl+wheel zooms", {}}, {"Piano roll: Alt+wheel zooms vertically", {}}, {"Double-click a control: reset", {}}, {"Ctrl +/-: interface zoom", {}}}; });

    Rect hb{16, 61, 289, 20};
    ui.inset(hb, field);

    if (float v = p.masterVol; ui.fader(uid("mvol"), {341, 13, 12, 64}, v, kUnity, std::format("Master volume: {:.0f}%", faderGain(p.masterVol) * 100), false)) { p.masterVol = v; edit(); }
    if (float v = p.masterPitch / 24 + .5f; ui.fader(uid("mpitch"), {360, 13, 12, 64}, v, .5f, std::format("Master pitch: {:+.1f} semitones (new notes)", p.masterPitch), false)) { p.masterPitch = std::round((v - .5f) * 240) / 10; edit(); }
    for (float x : {347.f, 366.f}) for (float y = 16; y < 75; y += 4) { g.rect({x - 8, y, 4, 1}, Color(0x3b454a, .8f)); g.rect({x + 5, y, 4, 1}, Color(0x3b454a, .8f)); }
    for (auto [x, v] : {std::pair{347.f, p.masterVol}, {366.f, p.masterPitch / 24 + .5f}}) g.rect({x - 4.5f, 17 + (1 - v) * 55, 9, 1.5f}, {0xe05a4a});
    g.tri(343, 81, 350, 81, 350, 76, {0xaab4b8});
    for (float k : {0.f, 3.f, 6.f}) g.rect({363 + k, 77, 1.5f, 4}, {0xaab4b8});
    if (ui.button({310, 61, 16, 9}, "keys", opt.keyboard, "Typing keyboard to piano")) opt.keyboard = !opt.keyboard;
    if (ui.button({310, 72, 16, 9}, "browser", browserOpen, "Browser (F8)")) browserOpen = !browserOpen;

    // --- clock ---
    panel(g, {381, 5, 182, 42});
    Rect lcd{391, 11, 164, 31};
    ui.inset(lcd, {0x617375});
    double pos = eng.position;
    int tick = int(pos);
    std::string clk = std::format("{}:{:02}:{:03}", tick / kBar + 1, tick / kStep % 16 + 1, int(std::fmod(pos, kStep) * 1000 / kStep) / 10 * 10);
    float cw = Gfx::lcdW(20, clk);
    g.tech(396, 21, 5, "B", {0x9fb0b0}, 1); g.tech(396, 32, 5, "S", {0x9fb0b0}, 1);
    g.lcd(lcd.r() - cw - 4, lcd.cy(), 20, clk, {0xd9e6e6}, Color(0x000000, .05f));
    ui.hint(lcd, "Song position - bar : step : fraction");

    // --- scope ---
    panel(g, {562, 5, 173, 42});
    Rect sc{572, 11, 156, 31};
    ui.inset(sc, {0x1c282e});
    g.vgrad({573, 12, 75, 29}, {0x33424a}, {0x17232a});
    g.push(sc.in(1));
    uint32_t sp = eng.scopePos.load();
    float px = 0, py = 0;
    for (int i = 0; i < 154; ++i) {
        float s = eng.scope[(sp - 924 + uint32_t(i) * 6) & 1023].load(std::memory_order_relaxed);
        float x = sc.x + 1 + float(i), y = 24 - std::clamp(s, -1.f, 1.f) * 12;
        if (i) g.line(px, py, x, y, 1, {0xbfe0dc});
        px = x; py = y;
    }
    g.pop();
    g.tech(700, 37, 5, "MONITOR", {0x8b9a9d}, 1);

    // --- CPU ---
    panel(g, {734, 5, 167, 42});
    Rect cp{744, 11, 150, 31};
    ui.inset(cp, {0x141f24});
    float load = std::min(1.f, eng.load.load());
    g.rect({747, 14, 6 + load * 58, 8}, {0xc7d3d3});
    std::string pct = std::format("{:3}", int(load * 100));
    g.lcd(829 - Gfx::lcdW(10, pct), 18, 9, pct, {0xe4eeee}, Color(0xffffff, .06f));
    g.tech(836, 37, 5, "CPU", {0x8b9a9d}, 1); g.tech(854, 37, 5, "POLY", {0x8b9a9d}, 1);
    std::string poly = std::format("{:3}", eng.voices.load()), nch = std::format("{:3}", p.channels.size());
    g.lcd(892 - Gfx::lcdW(9, poly), 36, 8, poly, {0xe4eeee}, Color(0xffffff, .06f));
    g.lcd(892 - Gfx::lcdW(9, nch), 18, 9, nch, {0xe4eeee}, Color(0xffffff, .06f));
    g.tech(836, 18, 5, "CHAN", {0x8b9a9d}, 1);
    for (int i = 0; i < 80; i += 2) g.rect({747 + float(i), 40 - load * 14, 1, 1}, {0x88a09c});
    ui.hint(cp, std::format("Audio load {:.1f}% - {} notes sounding - {} channels", load * 100, eng.voices.load(), p.channels.size()));

    // --- window and shortcut buttons ---
    panel(g, {900, 5, 162, 42});
    struct W { const char *id, *icon, *name; };
    float bx = 916;
    for (auto [id, icon, name] : {W{"playlist", "playlist", "Playlist (F5)"}, {"rack", "rack", "Channel rack (F6)"}, {"piano", "piano", "Piano roll (F7)"}, {"", "browser", "Browser (F8)"}, {"mixer", "mixer", "Mixer (F9)"}}) {
        auto* w = ui.findWindow(id);
        if (ui.pill({bx, 12, 27, 27}, icon, *id ? w && w->open : browserOpen, name)) { if (*id) ui.toggle(id); else browserOpen = !browserOpen; }
        bx += 29.2f;
    }
    panel(g, {1061, 5, 225, 42});
    bx = 1077;
    struct B { const char *icon, *name; std::function<void()> fn; };
    for (auto& [icon, name, fn] : {
             B{"undo", "Undo (Ctrl+Z)", [this] { undo(); }},
             B{"save", "Save (Ctrl+S)", [=, this] { if (path.empty()) ask(true, "eton", [this](std::string f) { save(f); }); else save(path); }},
             B{"wave", "Export to WAV (Ctrl+R)", [=, this] { ask(true, "wav", [this](std::string f) { exportWav(f); }); }},
             B{"cut", "Cut selection (Ctrl+X)", [this] { editNotes('x'); }},
             B{"mic", "Arm note recording", [this] { recording = !recording; }},
             B{"note", "Rename song", [this] { rename("Song title", p.title, [this](std::string s) { p.title = std::move(s); }); }},
             B{"help", "Shortcuts", [this] { ui.say("Space play - Tab pattern/song - F4 new pattern - F5..F9 windows - right-click erases or opens menus", 10); }}}) {
        if (ui.pill({bx, 12, 27, 27}, icon, icon[0] == 'm' && recording, name)) fn();
        bx += 29.2f;
    }

    // --- transport ---
    panel(g, {381, 46, 241, 39});
    bool song = eng.songMode;
    g.tech(395, 56, 6, "PAT", {0xdfe6e6}, 1.1f); g.tech(390, 66, 6, "SONG", {0xdfe6e6}, 1.1f);
    if (ui.led(415, 56, !song, "Play the current pattern")) setSong(false);
    if (ui.led(415, 66, song, "Play the playlist")) setSong(true);
    bool playing = eng.playing;
    Rect pb{421, 51, 28, 20};
    if (ui.metal(pb, "", playing ? "Pause" : "Play (Space)")) togglePlay();
    Color ink = playing ? Color(0x1c7a24) : Color(0x07090a);
    g.tri(432, 56, 432, 66, 439, 61, ink);
    if (ui.metal({449, 51, 28, 20}, "", "Stop")) stop();
    g.rect({459, 57, 8, 8}, {0x07090a});
    Rect rb{477, 51, 28, 20};
    if (ui.press(rb)) recording = !recording;
    ui.hint(rb, "Arm recording: play the typing keyboard while the song runs");
    g.rect(rb, line);
    g.vgrad(rb.in(1), {0x6b8f88}, {0x23403d});
    g.circle(491, 61, 7, Color(recording ? 0xff6a50 : 0xb8d8d0, .35f));
    g.circle(491, 61, 4, recording ? Color(0xe03020) : Color(0x0a1212));
    int total = eng.songMode ? p.songTicks() : (p.pattern(p.curPattern) ? p.pattern(p.curPattern)->ticks() : kBar);
    if (float v = float(std::clamp(pos / total, 0., 1.)); ui.hfader(uid("songpos"), {393, 74, 110, 10}, v, 0, "Position")) eng.seek(double(v) * total);

    Rect tb{512, 51, 58, 22};
    ui.inset(tb, {0x8a9a98});
    std::string tp = std::format("{:.3f}", p.tempo);
    size_t dot = tp.find('.');
    float tw = Gfx::lcdW(14, tp.substr(0, dot)) + Gfx::lcdW(10, tp.substr(dot));
    float tx = g.lcd(tb.r() - tw - 5, 62, 14, tp.substr(0, dot), {0x11191a}, Color(0x000000, .06f));
    g.lcd(tb.r() - tw - 5 + tx, 64, 10, tp.substr(dot), {0x11191a}, Color(0x000000, .06f));
    g.tech(549, 78, 6, "TEMPO", {0xd2dada}, 1.1f);
    ui.hint(tb, std::format("Tempo {:.1f} BPM - drag, wheel, or right-click to type", p.tempo));
    if (ui.press(tb, 1)) ui.prompt("Tempo (BPM)", std::format("{:g}", p.tempo), [this](std::string s) { if (float t = std::strtof(s.c_str(), nullptr); t > 0) setTempo(t); });
    if (ui.drag(uid("tempo"), tb) && !ui.first() && ui.in.dy != 0) setTempo(std::round((p.tempo - ui.in.dy * (ui.in.ctrl() ? .1f : .5f)) * 10) / 10);
    if (ui.over(tb) && ui.in.wheel != 0) setTempo(p.tempo + ui.in.wheel);

    Rect pt{578, 51, 36, 22};
    ui.inset(pt, {0x8a9a98});
    int idx = 1;
    for (size_t i = 0; i < p.patterns.size(); ++i) if (p.patterns[i].id == p.curPattern) idx = int(i) + 1;
    std::string ps = std::format("{:3}", idx);
    g.lcd(pt.r() - Gfx::lcdW(14, ps) - 3, 62, 14, ps, {0x11191a}, Color(0x000000, .07f));
    g.tech(598, 78, 6, "PAT", {0xd2dada}, 1.1f);
    ui.hint(pt, "Pattern: " + (p.pattern(p.curPattern) ? p.pattern(p.curPattern)->name : "") + " - click for list, wheel to change");
    if (ui.press(pt) || ui.press(pt, 1)) ui.menu(pt.x, pt.b(), patternMenu());
    if (ui.over(pt) && ui.in.wheel != 0) { int j = idx - 1 - (ui.in.wheel > 0 ? 1 : -1); if (j >= 0 && size_t(j) < p.patterns.size()) selectPattern(p.patterns[size_t(j)].id); }

    // --- option LEDs ---
    panel(g, {621, 46, 273, 39});
    struct O { bool* v; const char *icon, *name; };
    O os[10] = {{&opt.keyboard, "kbd", "Typing keyboard to piano"}, {&opt.audition, "speaker", "Audition notes while editing"}, {&opt.metronome, "metro", "Metronome"}, {&opt.quantise, "quant", "Quantise recorded notes"},
                {&opt.overdub, "blend", "Overdub: blend recorded notes"}, {&opt.labels, "labels", "Show note labels"}, {&opt.loop, "loop", "Loop song"}, {&opt.autoscroll, "scroll", "Auto-scroll while playing"},
                {&opt.link, "link", "Clicking a clip selects its pattern"}, {&opt.ghosts, "ghost", "Show other channels in the piano roll"}};
    for (int i = 0; i < 10; ++i) {
        float x = 632 + float(i / 2) * 40.5f, y = i % 2 ? 67.f : 52.f;
        if (ui.square(x, y, *os[i].v, os[i].name)) *os[i].v = !*os[i].v;
        g.icon(os[i].icon, x + 24, y + 7, 17, Color(0x1a2024, .6f), 1.5f);
        g.icon(os[i].icon, x + 23, y + 6, 17, {0xdfe5e6}, 1.4f);
    }
    static const char* snaps[] = {"Line", "Step", "1/2 step", "Beat", "Bar", "None"};
    ui.combo({832, 51, 58, 17}, snaps[snap], "Grid snap for the playlist and piano roll", [this] { return snapMenu(); });
    g.icon("magnet", 862, 76, 11, {0xc8d0d2}, 1.2f); g.tech(870, 76, 5.5f, "SNAP", {0xc8d0d2}, 1);

    // --- info panel ---
    panel(g, {893, 46, 240, 39});
    Rect nb{904, 51, 222, 30};
    ui.inset(nb, {0x5b6e6e});
    g.vgrad({905, 52, 220, 14}, Color(0xffffff, .14f), Color(0xffffff, .02f));
    g.circle(919, 66, 9, {0xc6d0d0}, {0x5f7072});
    g.text(Font::Sans, 11, 933, 60, std::format("enableaton 0.1 - {} VST3 plugins", vst::scan().size()), {0xd8e4e2});
    g.text(Font::Sans, 11, 933, 73, g.fit(Font::Sans, 11, path.empty() ? "not saved yet" : std::filesystem::path(path).filename().string(), 185), {0xa9bab8});

    // Hint bar last, once every toolbar widget has had its say. Window hints arrive next frame.
    std::string t = now < ui.statusUntil ? ui.status : !ui.hintText.empty() ? ui.hintText : lastHint.empty() ? std::format("{:03}:{:02}:{:03}", tick / kBar + 1, tick / kStep % 16 + 1, tick % kStep) : lastHint;
    g.push(hb.in(2));
    g.text(Font::Bold, 11, 21, hb.cy(), g.fit(Font::Bold, 11, t, hb.w - 10), {0xb9cfc6});
    g.pop();
}
