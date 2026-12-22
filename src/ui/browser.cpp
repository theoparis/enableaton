#include "app.h"

// Tree on the left: installed plugins, patterns, channels and saved songs.
void App::browser(Rect r) {
    using namespace skin;
    g.rect(r, line);
    g.vgrad({r.x + 5, r.y, r.w - 10, r.h}, {0x4a555b}, {0x3a454b});
    g.rect({r.x + 1, r.y, 2, r.h}, {0x7f868a});
    g.rect({r.r() - 4, r.y, 3, r.h}, {0x5d666b});
    Rect hd{r.x + 6, r.y + 1, r.w - 12, 18};
    g.vgrad(hd, {0x6b757a}, {0x59636a});
    if (ui.button({hd.x + 1, hd.y + 2, 14, 14}, "menu", false, "Browser menu"))
        ui.menu(hd.x, hd.b(), {{"Collapse all", [this] { collapsed = {"Generators", "Effects", "Patterns", "Channels", "Songs"}; }}, {"Expand all", [this] { collapsed.clear(); }}});
    if (ui.button({hd.x + 16, hd.y + 2, 14, 14}, "up", false, "Scroll to top")) browserScroll = 0;
    if (ui.button({hd.x + 30, hd.y + 2, 14, 14}, "back", false, "Expand all")) collapsed.clear();
    ui.titleText(hd.x + 49, hd.cy(), "Browser");
    if (ui.button({hd.r() - 15, hd.y + 2, 14, 14}, "x", false, "Hide browser (F8)")) browserOpen = false;

    struct Row {
        std::string text, icon;
        int depth = 0;
        bool folder = false, sel = false;
        int thumb = 0; // seed for a drawn plugin thumbnail
        std::function<void()> click, alt;
        std::string hint;
        std::string key;
    };
    std::vector<Row> rows;
    auto folder = [&](const std::string& key, const std::string& name, int depth) {
        rows.push_back({.text = name, .icon = "piano", .depth = depth, .folder = true, .key = key});
        return !collapsed.contains(key);
    };
    auto plugins = [&](bool inst) {
        std::map<std::string, std::vector<const vst::ClassDesc*>> by;
        for (auto& c : vst::scan())
            if (c.instrument == inst) {
                size_t b = c.category.rfind('|');
                by[b == std::string::npos ? "Other" : c.category.substr(b + 1)].push_back(&c);
            }
        for (auto& [cat, list] : by) {
            if (!folder((inst ? "g:" : "e:") + cat, cat, 1)) continue;
            for (auto* c : list)
                rows.push_back({.text = c->name, .icon = "plug", .depth = 2, .thumb = int(uid(c->uid) % 1000) + 1,
                                .click = [this, c = *c] {
                                    if (c.instrument)
                                        ui.menu(ui.in.x, ui.in.y, {{"Add as new channel", [this, c] { if (int id = addInstrument(c)) openPlugin(std::format("plug:{}", id)); }}, {"Replace selected channel's instrument", [this, c] {
                                            PluginRef r;
                                            if (load(r, c.uid)) if (auto* t = p.channel(p.curChannel)) { t->plugin = std::move(r); edit(); }
                                        }}});
                                    else ui.menu(ui.in.x, ui.in.y, {{"Insert on mixer track: " + p.mix[size_t(p.curMix)].name, [this, c] { addEffect(p.curMix, -1, c); }}});
                                },
                                .hint = c->vendor + " - " + c->path});
        }
    };
    if (folder("Generators", "Generators", 0)) plugins(true);
    if (folder("Effects", "Effects", 0)) plugins(false);
    if (folder("Patterns", "Patterns", 0))
        for (auto& q : p.patterns)
            rows.push_back({.text = q.name, .icon = "pat", .depth = 1, .sel = q.id == p.curPattern, .click = [this, id = q.id] { selectPattern(id); },
                            .alt = [this, id = q.id] { selectPattern(id); ui.menu(ui.in.x, ui.in.y, patternMenu()); }, .hint = "Select this pattern - right-click for options"});
    if (folder("Channels", "Channels", 0))
        for (auto& c : p.channels)
            rows.push_back({.text = c.name, .icon = "clip", .depth = 1, .sel = c.id == p.curChannel, .click = [this, id = c.id] { selectChannel(id); if (opt.audition) playNote(id, p.channel(id)->root); },
                            .alt = [this, id = c.id] { selectChannel(id); ui.menu(ui.in.x, ui.in.y, channelMenu(id)); }, .hint = "Select and audition - right-click for options"});
    if (folder("Songs", "Songs", 0)) {
        // Listing the directory is slow enough to do only now and then.
        static double next = 0;
        static std::vector<std::filesystem::path> songs;
        if (now >= next) {
            next = now + 3;
            songs.clear();
            std::error_code ec;
            auto dir = path.empty() ? std::filesystem::current_path(ec) : std::filesystem::path(path).parent_path();
            if (dir.empty()) dir = ".";
            for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
                if (it->path().extension() == ".eton") songs.push_back(it->path());
            std::ranges::sort(songs);
        }
        for (auto& s : songs) rows.push_back({.text = s.stem().string(), .icon = "note", .depth = 1, .sel = s == path, .click = [this, s] {
            guard("Open", [this, s] { open(s.string()); }); }, .hint = s.string()});
        if (songs.empty()) rows.push_back({.text = "(none in this folder)", .icon = "", .depth = 1});
    }

    Rect body{r.x + 18, hd.b() + 1, r.w - 24, r.b() - hd.b() - 4};
    float total = 0;
    auto height = [](const Row& w) { return w.folder ? 22.f : w.thumb ? 74.f : 20.f; };
    for (auto& w : rows) total += height(w);
    if (ui.over(body)) browserScroll -= ui.in.wheel * 48;
    ui.scrollV(uid("browser"), {r.x + 5, body.y, 12, body.h}, browserScroll, body.h, total);
    g.push(body);
    g.rect(body, {0x141c21});
    float y = body.y - browserScroll;
    for (auto& w : rows) {
        float h = height(w);
        Rect q{body.x, y, body.w, h};
        y += h;
        if (q.b() < body.y || q.y > body.b()) continue;
        bool hot = ui.over(q);
        float x = q.x + 12 + float(w.depth) * 14;
        if (w.folder) {
            bool open = !collapsed.contains(w.key);
            g.rect(q, line);
            g.vgrad({q.x + 11, q.y + 1, q.w - 12, h - 2}, Color(hot ? 0x3f545f : 0x0c1418), Color(hot ? 0x587380 : 0x1a262b));
            g.frame({q.x + 11, q.y + 1, q.w - 12, h - 2}, Color(0x4a565b, .7f));
            g.vgrad({q.x + 1, q.y + 1, 9, h - 2}, {0x36434a}, {0x222d32});
            float cy = q.cy();
            if (open) g.tri(q.x + 3, cy - 1, q.x + 9, cy - 1, q.x + 6, cy + 2, {0x0a0f12});
            else g.tri(q.x + 4, cy - 3, q.x + 4, cy + 3, q.x + 7, cy, {0x0a0f12});
            for (int d = 0; d < w.depth; ++d) g.rect({q.x + 20 + float(d) * 14, q.y, 1, h}, {0x35434a});
            g.rect({x - 5, cy, 5, 1}, {0x4a585e});
            for (float k : {0.f, 4.f, 8.f}) g.rect({x + 4 + k, cy - 4, 2, 7}, {0x9fb0b6});
            g.rect({x + 4, cy + 3, 10, 1.5f}, {0x9fb0b6});
            g.text(Font::Bold, 11.5f, x + 19, cy, w.text, w.depth ? Color(0xb98a98) : pink);
            if (hot) { ui.hintText = open ? "Collapse" : "Expand"; if (ui.press(q)) { if (open) collapsed.insert(w.key); else collapsed.erase(w.key); } }
            continue;
        }
        g.rect(q, Color(w.sel ? 0x3f4d58 : hot ? 0x3a3b46 : 0x2e2d38));
        g.rect({q.x, q.b() - 1, q.w, 1}, {0x14141a});
        g.rect({q.x, q.y, q.w, 1}, Color(0xffffff, .05f));
        float cy = q.y + 10;
        if (w.icon == "plug") { g.rect({x + 4, cy - 4, 4, 8}, {0x8d999d}); g.rect({x + 8, cy - 1, 4, 5}, {0xd6dede}); g.round({x, cy, 7, 5}, 1, {0x52b060}); }
        else if (w.icon == "pat") { g.round({x + 1, cy - 4, 11, 8}, 1.5f, {0x7fb38a}); g.rect({x + 3, cy - 2, 4, 1.5f}, {0x1f3a26}); g.rect({x + 6, cy + 1, 4, 1.5f}, {0x1f3a26}); }
        else if (!w.icon.empty()) { g.round({x + 1, cy - 4, 11, 8}, 1.5f, {0xd98a50}); g.icon("speaker", x + 6.5f, cy, 8, {0x3a1c08}, 1); }
        g.text(Font::Sans, 11.5f, x + 17, cy, g.fit(Font::Sans, 11.5f, w.text, q.r() - x - 20), Color(w.sel ? 0xe8efe8 : 0xb9bcc6));
        if (w.thumb) { // miniature front panel, varied by plugin id
            Rect t{x + 17, q.y + 21, 84, 48};
            Color c0 = mix(Color(0x6b7680), Color(w.thumb % 3 == 0 ? 0x6a5a48 : w.thumb % 3 == 1 ? 0x40586a : 0x55695c), .7f);
            g.rect(t, line);
            g.vgrad(t.in(1), light(c0, .15f), dark(c0, .35f));
            g.rect({t.x + 3, t.y + 3, t.w - 6, 7}, {0x1c262b});
            g.rect({t.x + 5, t.y + 5, 18.f + float(w.thumb % 20), 2}, {0x9fc0b0});
            for (int k = 0; k < 10; ++k) {
                float kx = t.x + 10 + float(k % 5) * 16, ky = t.y + 19 + float(k / 5) * 14, a = float((w.thumb * (k + 3)) % 47) / 10 - 2.35f;
                g.circle(kx, ky, 4.4f, {0x12181b}); g.circle(kx, ky, 3.4f, {0x59646a});
                g.line(kx, ky, kx + std::sin(a) * 3, ky - std::cos(a) * 3, 1, {0xe8eef0});
            }
        }
        if (hot) {
            ui.hintText = w.hint.empty() ? w.text : w.hint;
            if (w.click && ui.press(q)) w.click();
            else if (w.alt && ui.press(q, 1)) w.alt();
        }
    }
    g.pop();
}
