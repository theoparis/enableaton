#include "core/project.h"
#include "vst/host.h"
#include <filesystem>
#include <fstream>
#include <sstream>

int Project::addPattern(std::string name) {
    int id = nextId++;
    if (name.empty()) name = std::format("Pattern {}", patterns.size() + 1);
    patterns.push_back({.id = id, .name = std::move(name)});
    return id;
}

int Project::clonePattern(int id) {
    auto* p = pattern(id);
    if (!p) return 0;
    Pattern c = *p;
    c.id = nextId++;
    // "Bass #2" -> "Bass #3", skipping names already taken
    std::string base = c.name.substr(0, c.name.rfind(" #"));
    for (int n = 2;; ++n) {
        c.name = std::format("{} #{}", base, n);
        if (std::ranges::none_of(patterns, [&](auto& q) { return q.name == c.name; })) break;
    }
    patterns.insert(patterns.begin() + (p - patterns.data()) + 1, c);
    return c.id;
}

void Project::removePattern(int id) {
    std::erase_if(patterns, [&](auto& p) { return p.id == id; });
    std::erase_if(clips, [&](auto& c) { return c.pattern == id; });
    if (patterns.empty()) addPattern("");
    if (!pattern(curPattern)) curPattern = patterns.front().id;
}

int Project::addChannel(std::string name, uint32_t color, std::string icon, int mixer) {
    if (channels.size() >= size_t(kMaxChannels)) return 0;
    int id = nextId++;
    channels.push_back({.id = id, .name = std::move(name), .color = color, .icon = std::move(icon), .mixer = mixer});
    return id;
}

void Project::removeChannel(int id) {
    std::erase_if(channels, [&](auto& c) { return c.id == id; });
    for (auto& p : patterns) std::erase_if(p.lanes, [&](auto& l) { return l.channel == id; });
    if (!channel(curChannel)) curChannel = channels.empty() ? 0 : channels.front().id;
}

void Project::normalise() {
    constexpr int kMaxTick = kBar * 10000;
    tempo = std::clamp(tempo, 20.f, 400.f);
    swing = std::clamp(swing, 0.f, 1.f);
    masterVol = std::clamp(masterVol, 0.f, 1.f);
    masterPitch = std::clamp(masterPitch, -12.f, 12.f);
    mix.resize(kMixTracks);
    for (int i = 0; i < kMixTracks; ++i) {
        auto& m = mix[size_t(i)];
        if (m.name.empty()) m.name = i == 0 ? "Master" : i < kFirstSend ? std::format("Insert {}", i) : std::format("Send {}", i - kFirstSend + 1);
        m.vol = std::clamp(m.vol, 0.f, 1.f);
        m.pan = std::clamp(m.pan, -1.f, 1.f);
        m.sep = std::clamp(m.sep, -1.f, 1.f);
        m.slots.resize(kSlots);
        for (auto& s : m.slots) s.mix = std::clamp(s.mix, 0.f, 1.f);
        m.sends.resize(kSends);
        for (auto& s : m.sends) s = std::clamp(s, 0.f, 1.f);
        // Inserts may feed the master or a send; nothing else, so there are no cycles.
        if (i == 0 || i >= kFirstSend || (m.route != 0 && (m.route < kFirstSend || m.route >= kMixTracks))) m.route = 0;
    }
    if (channels.size() > size_t(kMaxChannels)) channels.resize(kMaxChannels);
    int top = 0;
    for (auto& c : channels) {
        top = std::max(top, c.id);
        c.vol = std::clamp(c.vol, 0.f, 1.f);
        c.pan = std::clamp(c.pan, -1.f, 1.f);
        c.mixer = std::clamp(c.mixer, 0, kMixTracks - 1);
        c.root = std::clamp(c.root, 0, 127);
    }
    for (auto& p : patterns) {
        top = std::max(top, p.id);
        p.steps = std::clamp(p.steps, 1, 16 * 256);
        for (auto& l : p.lanes)
            for (auto& n : l.notes) {
                n.start = std::clamp(n.start, 0, kMaxTick);
                n.len = std::clamp(n.len, 1, kMaxTick);
                n.key = std::clamp(n.key, 0, 127);
                n.vel = std::clamp(n.vel, .01f, 1.f);
            }
    }
    nextId = std::max(nextId, top + 1);
    if (patterns.empty()) addPattern("");
    if (tracks.empty()) tracks.push_back({.name = "Track 1"});
    for (auto& c : clips) {
        c.track = std::clamp(c.track, 0, int(tracks.size()) - 1);
        c.start = std::clamp(c.start, 0, kMaxTick);
        c.len = std::clamp(c.len, 1, kMaxTick);
        c.offset = std::clamp(c.offset, 0, kMaxTick);
    }
    std::erase_if(clips, [&](auto& c) { return !pattern(c.pattern); });
    if (!pattern(curPattern)) curPattern = patterns.front().id;
    if (!channel(curChannel)) curChannel = channels.empty() ? 0 : channels.front().id;
    curMix = std::clamp(curMix, 0, kMixTracks - 1);
}

void Project::save(const std::string& path) {
    auto grab = [](PluginRef& r) { if (r.inst) r.state = r.inst->saveState(); };
    for (auto& c : channels) grab(c.plugin);
    for (auto& m : mix) for (auto& s : m.slots) grab(s.plugin);
    std::string out;
    json::write(out, *this);
    // Write beside the target then rename, so a crash can't truncate a song.
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << out << '\n';
        f.flush();
        if (!f) throw std::runtime_error("cannot write " + path);
    }
    std::filesystem::rename(tmp, path);
}

Project Project::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    std::string text = ss.str();
    Project p;
    json::Reader(text).read(p);
    p.normalise();
    return p;
}
