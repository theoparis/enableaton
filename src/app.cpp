#include "app.h"
#include <SDL3/SDL_keycode.h>
#include <print>

App::App(Gfx& gfx, double sr) : g(gfx), ui(gfx), eng(sr) {
    auto add = [&](const char* id, Rect r, float mw, float mh, float th, auto fn) {
        SubWindow w{.id = id, .r = r, .minW = mw, .minH = mh};
        w.titleH = th;
        w.draw = [this, fn](SubWindow& s, Rect c) { (this->*fn)(s, c); };
        ui.wins.push_back(std::move(w));
    };
    // Same arrangement as the reference screenshot, minus the plugin windows.
    add("playlist", {670, 494, 834, 442}, 380, 200, 24, &App::playlist);
    add("piano", {214, 494, 440, 442}, 320, 220, 24, &App::pianoRoll);
    add("mixer", {674, 103, 830, 382}, 560, 382, 23, &App::mixer);
    add("rack", {214, 103, 436, 383}, 436, 140, 24, &App::rack);
    list.ppt = 7.03f / kBar;
    list.tool = Tool::Paint;
    roll.ppt = 175.f / kBar;
    roll.y = (127 - 84) * 16;
    if (auto* c = vst::findByName("Enable Drum")) {
        std::string err;
        if (auto m = vst::Plugin::create(c->uid, sr, err)) {
            m->setByName("Model", 3);
            m->setByName("Tune", -5);
            eng.setMetronome(m);
        }
    }
}

// ---------------------------------------------------------------- project

bool App::load(PluginRef& ref, const std::string& uid) {
    std::string err;
    auto inst = vst::Plugin::create(uid, eng.sr, err);
    if (!inst) {
        ui.say(std::format("Could not load {}: {}", ref.name.empty() ? uid : ref.name, err), 8);
        std::println(stderr, "vst3: {}: {}", ref.name, err);
        return false;
    }
    if (ref.uid == uid && !ref.state.empty()) inst->loadState(ref.state);
    ref.uid = uid;
    ref.name = inst->desc().name;
    ref.inst = std::move(inst);
    return true;
}

void App::adopt(Project next, std::string file) {
    eng.stop();
    std::erase_if(ui.wins, [](auto& w) { return w.id.starts_with("plug:") || w.id.starts_with("fx:"); });
    // A missing plugin keeps its uid and state, so saving never loses it.
    auto fix = [&](PluginRef& r) { if (!r.inst && !r.uid.empty()) load(r, r.uid); };
    for (auto& c : next.channels) fix(c.plugin);
    for (auto& m : next.mix) for (auto& s : m.slots) fix(s.plugin);
    p = std::move(next);
    path = std::move(file);
    saved = p;
    undoStack.clear();
    redoStack.clear();
    rev = savedRev = 0;
    dirty = false;
    grabIndex = -1;
    gesture = 0;
    eng.publish(p);
    eng.seek(0);
}

void App::open(const std::string& file) {
    try {
        adopt(Project::load(file), file);
        ui.say("Opened " + file);
    } catch (const std::exception& e) { ui.say(std::format("Cannot open {}: {}", file, e.what()), 8); }
}

void App::save(const std::string& file) {
    std::string f = file.ends_with(".eton") ? file : file + ".eton";
    try {
        if (p.title == "Untitled" || path.empty()) p.title = std::filesystem::path(f).stem().string();
        p.save(f);
        path = f;
        savedRev = rev;
        saved.title = p.title;
        ui.say("Saved " + f);
    } catch (const std::exception& e) { ui.say(std::format("Save failed: {}", e.what()), 8); }
}

void App::newProject() {
    auto np = blankProject();
    if (auto* c = vst::findByName("Enable Drum"))
        for (auto [name, model, col] : {std::tuple{"Kick", 0, 0x5c696cu}, {"Clap", 2, 0x7ca24eu}, {"Hat", 3, 0x865c68u}, {"Snare", 1, 0x86595cu}}) {
            int id = np.addChannel(name, col, "drum", 0);
            auto& r = np.channel(id)->plugin;
            if (load(r, c->uid)) r.inst->setByName("Model", model);
        }
    np.normalise();
    adopt(std::move(np), "");
}

void App::guard(const char* verb, std::function<void()> then) {
    if (!unsaved()) { then(); return; }
    ui.menu(ui.screen.cx() - 100, ui.screen.cy() - 50, {
        {"This song has unsaved changes", {}},
        {std::format("Save, then {}", verb), [this, then] {
            auto go = [this, then](const std::string& f) { save(f); if (!unsaved()) then(); };
            if (!path.empty()) go(path);
            else if (fileDialog) fileDialog(true, "eton", go);
        }},
        {std::format("{} without saving", verb), then},
        {"Cancel", [] {}}});
}

void App::exportWav(const std::string& file) {
    std::string f = file.ends_with(".wav") ? file : file + ".wav";
    pauseAudio(true);
    try {
        double s = eng.exportWav(p, f);
        ui.say(std::format("Exported {:.1f} s to {}", s, f), 8);
    } catch (const std::exception& e) { ui.say(std::format("Export failed: {}", e.what()), 8); }
    pauseAudio(false);
}

// Edits are grouped: everything between two moments with no button held is one undo step.
void App::commit() {
    if (dirty && !ui.busy()) {
        undoStack.push_back(std::move(saved));
        if (undoStack.size() > 200) undoStack.pop_front();
        redoStack.clear();
        saved = p;
        ++rev;
        dirty = false;
    }
    if (changed) { eng.publish(p); changed = false; }
    eng.collect();
}
void App::undo() {
    if (undoStack.empty() || dirty) return;
    redoStack.push_back(std::move(p));
    p = std::move(undoStack.back());
    undoStack.pop_back();
    saved = p;
    ++rev;
    sync();
    ui.say("Undo");
}
void App::redo() {
    if (redoStack.empty() || dirty) return;
    undoStack.push_back(std::move(p));
    p = std::move(redoStack.back());
    redoStack.pop_back();
    saved = p;
    ++rev;
    sync();
    ui.say("Redo");
}

// ---------------------------------------------------------------- actions

void App::selectPattern(int id) {
    if (id == p.curPattern || !p.pattern(id)) return;
    p.curPattern = id;
    sync();
}

void App::nextEmptyPattern() {
    for (auto& q : p.patterns)
        if (q.empty() && std::ranges::none_of(p.clips, [&](auto& c) { return c.pattern == q.id; })) { selectPattern(q.id); return; }
    p.curPattern = p.addPattern("");
    edit();
}

int App::addInstrument(const vst::ClassDesc& c) {
    static constexpr uint32_t cols[] = {0x5c696c, 0x804d6e, 0x7ca24e, 0x8e7e5c, 0x865c68, 0x56407a, 0x46707e};
    PluginRef r;
    if (!load(r, c.uid)) return 0;
    std::string name = c.name.starts_with("Enable ") ? c.name.substr(7) : c.name;
    int id = p.addChannel(name, cols[p.channels.size() % std::size(cols)], c.category.contains("Drum") ? "drum" : "keys", p.curMix);
    if (!id) { ui.say(std::format("Channel limit ({}) reached", kMaxChannels)); return 0; }
    p.channel(id)->plugin = std::move(r);
    p.curChannel = id;
    edit();
    return id;
}

void App::addEffect(int track, int slot, const vst::ClassDesc& c) {
    auto& slots = p.mix[size_t(track)].slots;
    if (slot < 0) {
        auto it = std::ranges::find_if(slots, [](auto& s) { return s.plugin.uid.empty(); });
        if (it == slots.end()) { ui.say("All effect slots on this track are in use"); return; }
        slot = int(it - slots.begin());
    }
    PluginRef r;
    if (!load(r, c.uid)) return;
    slots[size_t(slot)] = Slot{.plugin = std::move(r)};
    edit();
}

vst::Plugin* App::trackEq(int track, bool create) {
    auto* c = vst::findByName("Enable EQ");
    if (!c) return nullptr;
    auto& m = p.mix[size_t(track)];
    for (auto& s : m.slots) if (s.plugin.uid == c->uid && s.plugin.inst) return s.plugin.inst.get();
    if (!create) return nullptr;
    addEffect(track, -1, *c);
    return trackEq(track, false);
}

void App::openPlugin(const std::string& id) {
    std::string title;
    auto* r = pluginRef(id, title);
    if (!r || !r->inst) { ui.say(r && !r->uid.empty() ? r->name + " is not installed" : "No plugin here"); return; }
    if (!ui.findWindow(id)) {
        float off = float(ui.wins.size() % 6) * 22;
        SubWindow s{.id = id, .r = {520 + off, 240 + off, 0, 0}};
        if (hasPanel(*r->inst)) panelSize(s);
        else knobSize(s, r->inst->params().size());
        s.draw = [this, id](SubWindow& sw, Rect c) { pluginWindow(sw, c, id); };
        ui.wins.push_back(std::move(s));
    }
    ui.raise(id);
    // Not on X11: nothing to embed into, so a GUI-only plugin opens its own window right away.
    if (std::string err; !x11Window && r->inst->params().empty() && hasNative(*r) && !r->inst->openEditor(err)) ui.say(err);
}

void App::knobSize(SubWindow& w, size_t params) {
    int n = int(std::clamp<size_t>(params, 4, 40)), cols = std::clamp((n + 1) / 2, 4, 9);
    w.r.w = float(cols) * 62 + 34;
    w.r.h = std::min(std::ceil(float(n) / float(cols)) * 66 + 66, 420.f);
    w.minW = 272;
    w.minH = 130;
    w.resizable = true;
}

void App::playNote(int channel, int key, float vel) {
    stopNote();
    eng.note(channel, true, key, vel);
    heldChannel = channel;
    heldKey = key;
}
void App::stopNote() {
    if (heldKey >= 0) eng.note(heldChannel, false, heldKey);
    heldKey = -1;
}

void App::togglePlay() { eng.playing ? eng.stop() : eng.play(); }
void App::stop() { eng.stop(); eng.seek(0); recording = false; }
void App::setSong(bool s) { eng.songMode = s; }

int App::snapTicks(float ppt) const {
    switch (snap) {
    case 1: return kStep;
    case 2: return kStep / 2;
    case 3: return kPPQ;
    case 4: return kBar;
    case 5: return 1;
    default: // Line: the finest grid line that is visible at this zoom
        if (ppt * kStep >= 20) return kStep / 2;
        for (int t : {kStep, kPPQ, kBar, kBar * 4}) if (float(t) * ppt >= 5) return t;
        return kBar * 8;
    }
}

int64_t App::patternPos() const {
    double pos = eng.position;
    if (!eng.songMode) return int64_t(pos);
    for (auto& c : p.clips)
        if (c.pattern == p.curPattern && pos >= c.start && pos < c.start + c.len) return int64_t(pos) - c.start + c.offset;
    return -1;
}

// Notes played while recording land in the current pattern of the selected channel.
void App::record(int key, float vel, bool down) {
    if (!recording || !eng.playing || !p.channel(p.curChannel)) return;
    int64_t at = patternPos();
    if (down) { if (at >= 0) recs.push_back({p.curChannel, key, at, vel}); return; }
    auto it = std::ranges::find_if(recs, [&](auto& r) { return r.key == key; });
    if (it == recs.end()) return;
    Rec r = *it;
    recs.erase(it);
    auto* pat = p.pattern(p.curPattern);
    if (!pat) return;
    int len = int(at - r.start), start = int(r.start);
    if (len <= 0) len += pat->ticks(); // wrapped round the loop
    if (opt.quantise) { start = (start + kStep / 2) / kStep * kStep; len = std::max(1, (len + kStep / 2) / kStep) * kStep; }
    start %= std::max(1, pat->ticks());
    auto& ns = pat->notes(r.channel);
    if (!opt.overdub) std::erase_if(ns, [&](auto& n) { return n.start < start + len && n.start + n.len > start; });
    ns.push_back({.start = start, .len = std::max(1, len), .key = key, .vel = vel});
    edit();
}

void App::rename(const std::string& what, const std::string& value, std::function<void(std::string)> set) {
    ui.prompt(what, value, [this, set](std::string s) { set(std::move(s)); edit(); });
}

// ---------------------------------------------------------------- menus

std::vector<MenuItem> App::patternMenu() {
    std::vector<MenuItem> m;
    int id = p.curPattern;
    m.push_back({"New pattern (F4)", [this] { p.curPattern = p.addPattern(""); edit(); }});
    m.push_back({"Clone pattern", [this, id] { if (int n = p.clonePattern(id)) { p.curPattern = n; edit(); } }});
    m.push_back({"Rename... (F2)", [this, id] {
        if (auto* q = p.pattern(id)) rename("Rename pattern", q->name, [this, id](std::string s) { if (auto* t = p.pattern(id)) t->name = std::move(s); });
    }});
    for (int bars : {1, 2, 4, 8}) {
        auto* q = p.pattern(id);
        m.push_back({std::format("Length: {} bar{}", bars, bars > 1 ? "s" : ""), [this, id, bars] { if (auto* t = p.pattern(id)) { t->steps = bars * 16; edit(); } },
                     q && q->steps == bars * 16});
    }
    m.push_back({"Delete pattern and its clips", [this, id] { p.removePattern(id); edit(); }});
    m.push_back(separator());
    for (auto& q : p.patterns) {
        int uses = int(std::ranges::count(p.clips, q.id, &Clip::pattern));
        m.push_back({uses ? std::format("{}  ({}x)", q.name, uses) : q.name, [this, i = q.id] { selectPattern(i); }, q.id == id});
    }
    return m;
}

std::vector<MenuItem> App::channelMenu(int id) {
    std::vector<MenuItem> m;
    auto* c = p.channel(id);
    if (!c) return m;
    m.push_back({c->plugin.name.empty() ? "(no instrument)" : c->plugin.name, {}});
    m.push_back({"Plugin window", [this, id] { openPlugin(std::format("plug:{}", id)); }});
    m.push_back({"Piano roll", [this, id] { selectChannel(id); ui.raise("piano"); }});
    m.push_back({"Rename...", [this, id] {
        if (auto* q = p.channel(id)) rename("Rename channel", q->name, [this, id](std::string s) { if (auto* t = p.channel(id)) t->name = std::move(s); });
    }});
    m.push_back(separator());
    for (int step : {2, 4, 8})
        m.push_back({std::format("Fill every {} steps", step), [this, id, step] {
            auto *pat = p.pattern(p.curPattern); auto* ch = p.channel(id);
            if (!pat || !ch) return;
            int end = pat->ticks();
            auto& n = pat->notes(id);
            n.clear();
            for (int t = 0; t < end; t += step * kStep) n.push_back({.start = t, .key = ch->root});
            edit();
        }});
    m.push_back({"Clear in this pattern", [this, id] { if (auto* q = p.pattern(p.curPattern)) { q->notes(id).clear(); edit(); } }});
    m.push_back(separator());
    m.push_back({"Move up", [this, id] { int i = p.channelIndex(id); if (i > 0) { std::swap(p.channels[size_t(i)], p.channels[size_t(i - 1)]); edit(); } }});
    m.push_back({"Move down", [this, id] { int i = p.channelIndex(id); if (i >= 0 && size_t(i) + 1 < p.channels.size()) { std::swap(p.channels[size_t(i)], p.channels[size_t(i + 1)]); edit(); } }});
    m.push_back({"Delete channel", [this, id] { p.removeChannel(id); edit(); }});
    m.push_back(separator());
    m.push_back({"Replace instrument with", {}});
    for (auto& d : vst::scan())
        if (d.instrument) m.push_back({d.name, [this, id, d] {
            PluginRef r;
            if (load(r, d.uid)) if (auto* t = p.channel(id)) { t->plugin = std::move(r); edit(); }
        }, d.uid == c->plugin.uid});
    m.push_back(separator());
    m.push_back({"Route to mixer track", {}});
    for (int i = 0; i < kMixTracks; ++i)
        m.push_back({p.mix[size_t(i)].name, [this, id, i] { if (auto* t = p.channel(id)) { t->mixer = i; edit(); } }, c->mixer == i});
    return m;
}

std::vector<MenuItem> App::snapMenu() {
    std::vector<MenuItem> m;
    const char* n[] = {"Line", "Step", "1/2 step", "Beat", "Bar", "None"};
    for (int i = 0; i < 6; ++i) m.push_back({n[i], [this, i] { snap = i; }, snap == i});
    return m;
}

std::vector<MenuItem> App::insertMenu(int track, int slot) {
    std::vector<MenuItem> m;
    auto& s = p.mix[size_t(track)].slots[size_t(slot)];
    if (!s.plugin.uid.empty()) {
        m.push_back({"Open " + s.plugin.name, [this, track, slot] { openPlugin(std::format("fx:{}:{}", track, slot)); }});
        m.push_back({"Remove", [this, track, slot] { p.mix[size_t(track)].slots[size_t(slot)] = {}; edit(); }});
        auto move = [this, track, slot](int d) {
            auto& v = p.mix[size_t(track)].slots;
            if (slot + d < 0 || slot + d >= kSlots) return;
            std::swap(v[size_t(slot)], v[size_t(slot + d)]);
            edit();
        };
        m.push_back({"Move up", [move] { move(-1); }});
        m.push_back({"Move down", [move] { move(1); }});
        m.push_back(separator());
    }
    m.push_back({"Insert VST3 effect", {}});
    for (auto& d : vst::scan()) if (!d.instrument) m.push_back({d.name, [this, track, slot, d] { addEffect(track, slot, d); }, d.uid == s.plugin.uid});
    return m;
}

PluginRef* App::pluginRef(const std::string& id, std::string& title) {
    if (id.starts_with("plug:")) {
        auto* c = p.channel(std::atoi(id.c_str() + 5));
        if (!c) return nullptr;
        title = std::format("{} ({})", c->plugin.name, c->name);
        return &c->plugin;
    }
    int t = 0, s = 0;
    if (std::sscanf(id.c_str(), "fx:%d:%d", &t, &s) != 2 || t < 0 || t >= kMixTracks || s < 0 || s >= kSlots) return nullptr;
    auto& r = p.mix[size_t(t)].slots[size_t(s)].plugin;
    title = std::format("{} ({})", r.name, p.mix[size_t(t)].name);
    return &r;
}

// ---------------------------------------------------------------- keyboard

bool App::key(int k, int mods, bool down, bool repeat) {
    if (ui.typing() || ui.menuOpen()) { if (down) ui.key(k); return true; }
    // Typing keyboard: two rows, like a tracker.
    static const std::map<int, int> piano = {
        {'z', 0}, {'s', 1}, {'x', 2}, {'d', 3}, {'c', 4}, {'v', 5}, {'g', 6}, {'b', 7}, {'h', 8}, {'n', 9}, {'j', 10}, {'m', 11}, {',', 12}, {'l', 13}, {'.', 14},
        {'q', 12}, {'2', 13}, {'w', 14}, {'3', 15}, {'e', 16}, {'r', 17}, {'5', 18}, {'t', 19}, {'6', 20}, {'y', 21}, {'7', 22}, {'u', 23}, {'i', 24}, {'9', 25}, {'o', 26}, {'0', 27}, {'p', 28}};
    if (!down) {
        if (auto it = typedKey.find(k); it != typedKey.end()) {
            eng.note(heldChannel ? heldChannel : p.curChannel, false, it->second);
            record(it->second, .8f, false);
            typedKey.erase(it);
            return true;
        }
        return false;
    }
    if (mods & kCtrl) {
        auto ask = [&](bool s, const char* ext, auto fn) { if (fileDialog) fileDialog(s, ext, fn); };
        switch (k) {
        case 'z': (mods & kShift) ? redo() : undo(); return true;
        case 'y': redo(); return true;
        case 's': if (path.empty() || (mods & kShift)) ask(true, "eton", [this](std::string f) { save(f); }); else save(path); return true;
        case 'o': ask(false, "eton", [this](std::string f) { guard("Open", [this, f] { open(f); }); }); return true;
        case 'r': ask(true, "wav", [this](std::string f) { exportWav(f); }); return true;
        case 'n': guard("New song", [this] { newProject(); }); return true;
        case 'a': case 'c': case 'v': case 'x': case 'b': case 'd': editNotes(k); return true;
        default: return false;
        }
    }
    switch (k) {
    case SDLK_SPACE: if (!repeat) { if (eng.playing) { stop(); } else togglePlay(); } return true;
    case SDLK_DELETE: editNotes(k); return true;
    case SDLK_F2: if (auto* q = p.pattern(p.curPattern)) rename("Rename pattern", q->name, [this, id = q->id](std::string s) { if (auto* t = p.pattern(id)) t->name = std::move(s); }); return true;
    case SDLK_F4: nextEmptyPattern(); return true;
    case SDLK_F5: ui.toggle("playlist"); return true;
    case SDLK_F6: ui.toggle("rack"); return true;
    case SDLK_F7: ui.toggle("piano"); return true;
    case SDLK_F8: browserOpen = !browserOpen; return true;
    case SDLK_F9: ui.toggle("mixer"); return true;
    case SDLK_KP_PLUS: case SDLK_KP_MINUS: case SDLK_RIGHTBRACKET: case SDLK_LEFTBRACKET: {
        int d = k == SDLK_KP_PLUS || k == SDLK_RIGHTBRACKET ? 1 : -1;
        for (size_t i = 0; i < p.patterns.size(); ++i)
            if (p.patterns[i].id == p.curPattern) { size_t j = i + size_t(d); if (j < p.patterns.size()) selectPattern(p.patterns[j].id); break; }
        return true;
    }
    case SDLK_TAB: setSong(!eng.songMode); return true;
    default: break;
    }
    if (opt.keyboard && !repeat && !(mods & kAlt))
        if (auto it = piano.find(k); it != piano.end() && p.curChannel) {
            int note = std::clamp(it->second + octave * 12 - 12, 0, 127);
            heldChannel = p.curChannel;
            eng.note(heldChannel, true, note, .8f);
            typedKey[k] = note;
            record(note, .8f, true);
            return true;
        }
    return false;
}

// ---------------------------------------------------------------- frame

void App::frame(Input in, Rect screen, double t) {
    double dt = std::clamp(t - now, 0.0, .1);
    now = ui.time = t;
    std::vector<std::function<void()>> todo;
    { std::lock_guard l(dlgMtx); todo.swap(dlgQueue); }
    for (auto& f : todo) f();

    eng.metronome = opt.metronome;
    eng.loopSong = opt.loop;
    for (size_t i = 0; i < size_t(kMixTracks); ++i)
        for (size_t c = 0; c < 2; ++c) {
            float v = eng.peak[i][c].exchange(0);
            meter[i][c] = std::max(v, meter[i][c] * std::exp(-float(dt) * 7));
            hold[i][c] = std::max(v, hold[i][c] * std::exp(-float(dt) * 1.1f));
        }
    for (size_t i = 0; i < p.channels.size() && i < flash.size(); ++i) {
        if (eng.hit[i].exchange(false)) flash[i] = 1;
        flash[i] *= std::exp(-float(dt) * 9);
    }

    ui.begin(in, screen);
    if (heldKey >= 0 && !in.down[0] && !in.down[1]) stopNote();

    // Desktop: faint grid and watermark.
    g.rect(screen, skin::desk);
    for (float x = 40; x < screen.w; x += 48) g.rect({x, 85, 1, screen.h}, Color(0x000000, .1f));
    for (float y = 109; y < screen.h; y += 48) g.rect({0, y, screen.w, 1}, Color(0x000000, .1f));
    for (float y = 160; y < screen.h; y += 400)
        for (float x = 260; x < screen.w; x += 640) g.text(Font::Italic, 54, x + (std::fmod(y, 800) > 400 ? 300.f : 0.f), y + 160, "enableaton", Color(0x000000, .13f));

    toolbar({0, 0, screen.w, 85});
    ui.hintText.clear();
    float left = 0;
    if (browserOpen) { browser({0, 85, 200, screen.h - 85}); left = 200; }
    ui.windows({left, 85, screen.w - left, screen.h - 85});
    lastHint = ui.hintText;
    ui.end();
    placeEditors();
    commit();
}
