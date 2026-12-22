// The start-up song: patterns reused across the playlist, arranged like the
// reference screenshot (verse / chorus / verse / chorus / breakdown).
#include "core/project.h"
#include "vst/host.h"
#include <initializer_list>
#include <utility>

Project blankProject() {
    Project p;
    p.normalise();
    p.tracks.clear();
    static constexpr uint32_t cols[] = {0x526935, 0x386a37, 0x356855, 0x356067, 0x463569, 0x63404f, 0x6a5a35, 0x465360};
    for (int i = 0; i < 12; ++i) p.tracks.push_back({.name = std::format("Track {}", i + 1), .color = cols[size_t(i) % std::size(cols)], .icon = "wave"});
    return p;
}

Project demoProject() {
    Project p = blankProject();
    p.title = "First Light";
    p.tempo = 124;
    p.patterns.clear();

    // --- mixer ---
    const char* names[] = {"Drums", "Bass", "Pad", "Vocoder", "Lead", "Guitar", "Hats", "Crash"};
    const float vols[] = {.8f, .74f, .62f, .66f, .66f, .62f, .66f, .6f};
    for (size_t i = 0; i < std::size(names); ++i) { p.mix[i + 1].name = names[i]; p.mix[i + 1].vol = vols[i]; }
    auto put = [](PluginRef& r, const char* plugin, std::initializer_list<std::pair<const char*, double>> params) {
        auto* c = vst::findByName(plugin);
        if (!c) return;
        std::string err;
        r.uid = c->uid;
        r.name = c->name;
        r.inst = vst::Plugin::create(c->uid, 48000, err);
        if (!r.inst) return;
        for (auto& [n, v] : params) r.inst->setByName(n, v);
        r.state = r.inst->saveState();
        r.inst = nullptr; // the app instantiates at the device rate
    };
    put(p.mix[0].slots[0].plugin, "Enable EQ", {{"Low Gain", 1.5}, {"High Gain", 1.5}});
    put(p.mix[0].slots[1].plugin, "Enable Limiter", {{"Gain", 2}});
    put(p.mix[2].slots[0].plugin, "Enable EQ", {{"Mid Gain", -2}, {"Mid Freq", 400}});
    put(p.mix[size_t(kFirstSend)].slots[0].plugin, "Enable Reverb", {{"Wet", 1}, {"Dry", 0}, {"Decay", 3}});
    put(p.mix[size_t(kFirstSend) + 1].slots[0].plugin, "Enable Delay", {{"Wet", 1}, {"Dry", 0}, {"Feedback", .45}});
    p.mix[size_t(kFirstSend)].name = "Reverb";
    p.mix[size_t(kFirstSend) + 1].name = "Delay";
    p.mix[3].sends = {.35f, 0};
    p.mix[4].sends = {.3f, .25f};
    p.mix[5].sends = {.25f, .35f};
    p.mix[6].sends = {.2f, .3f};
    p.mix[8].sends = {.4f, 0};
    p.mix[6].pan = -.2f;
    p.mix[7].pan = .15f;

    // --- channels ---
    auto ch = [&](const char* name, uint32_t col, const char* icon, int mix, const char* plug, std::initializer_list<std::pair<const char*, double>> params) {
        int id = p.addChannel(name, col, icon, mix);
        put(p.channel(id)->plugin, plug, params);
        return id;
    };
    int voc = ch("Vocoder", 0x8e7e5c, "robot", 4, "Enable Synth", {{"Osc A", 3}, {"Osc B", 2}, {"Detune", 14}, {"Cutoff", 1500}, {"Reso", .45}, {"Env Amt", 1.8}, {"Flt Decay", .25}, {"Decay", .3}, {"Sustain", .35}, {"Release", .12}});
    int bass = ch("Bass", 0x804d6e, "guitar", 2, "Enable Synth", {{"Osc A", 2}, {"Osc B", 3}, {"Mix", .35}, {"Sub", .7}, {"Cutoff", 380}, {"Reso", .3}, {"Env Amt", 2.6}, {"Flt Decay", .16}, {"Sustain", .7}, {"Release", .06}, {"Spread", 0}});
    int gtr = ch("Guitar", 0x7ca24e, "guitar", 6, "Enable Synth", {{"Osc A", 2}, {"Osc B", 1}, {"Detune", 5}, {"Cutoff", 900}, {"Env Amt", 3.4}, {"Flt Decay", .12}, {"Decay", .35}, {"Sustain", 0}, {"Release", .25}});
    int kick = ch("Kick", 0x5c696c, "drum", 1, "Enable Drum", {{"Model", 0}, {"Drive", .3}});
    int clap = ch("Clap", 0x7ca24e, "drum", 1, "Enable Drum", {{"Model", 2}, {"Volume", .7}});
    int hat = ch("Hats", 0x865c68, "clip", 7, "Enable Drum", {{"Model", 3}, {"Volume", .6}});
    int ohat = ch("Open Hat", 0x86595c, "clip", 7, "Enable Drum", {{"Model", 4}, {"Decay", .5}, {"Volume", .5}});
    int pad = ch("Pad", 0x804d6e, "keys", 3, "Enable Synth", {{"Osc A", 2}, {"Osc B", 2}, {"Detune", 18}, {"Cutoff", 1100}, {"Env Amt", .6}, {"Attack", .35}, {"Sustain", .85}, {"Release", 1.4}, {"Spread", .9}});
    int lead = ch("Lead", 0x804d6e, "wave", 5, "Enable Synth", {{"Osc A", 3}, {"Osc B", 2}, {"B Pitch", 12}, {"Mix", .3}, {"Cutoff", 2600}, {"Env Amt", 1.4}, {"Decay", .6}, {"Sustain", .5}, {"Release", .3}});
    int crash = ch("Crashes", 0x56407a, "stand", 8, "Enable Drum", {{"Model", 6}, {"Volume", .6}});

    // --- patterns ---
    static constexpr int kRoots[4] = {45, 41, 48, 43}; // A F C G
    static constexpr int kChords[4][3] = {{57, 60, 64}, {57, 60, 65}, {55, 60, 64}, {55, 59, 62}};
    auto pat = [&](const char* name, int bars) { int id = p.addPattern(name); p.pattern(id)->steps = bars * 16; return id; };
    auto n = [&](int id, int c, int bar, double step, double len, int key, float v = .8f) {
        p.pattern(id)->notes(c).push_back({.start = bar * kBar + int(step * kStep), .len = int(len * kStep), .key = key, .vel = v});
    };

    int pPad = pat("Pads", 4);
    for (int b = 0; b < 4; ++b) for (int k : kChords[b]) { n(pPad, pad, b, 0, 15.5, k, .6f); n(pPad, pad, b, 0, 15.5, k + 12, .35f); }

    int pVoc = pat("Vocoder", 8), pVoc2 = pat("Vocoder #2", 8);
    static constexpr double sA[] = {2.3, 6, 7.6, 9.3, 11.5}, lA[] = {3.8, 1.6, 2, 2.6, 4};
    for (int b = 0; b < 8; ++b)
        for (int i = 0; i < 5; ++i) {
            static constexpr int kA[4][5] = {{74, 72, 71, 69, 67}, {72, 69, 67, 65, 64}, {76, 74, 72, 71, 67}, {74, 71, 69, 67, 62}};
            int k = kA[b % 4][i];
            n(pVoc, voc, b, std::round(sA[i]), lA[i], k, .7f);
            if (i > 0 && i < 4) n(pVoc, voc, b, std::round(sA[i]), lA[i], k - 12, .5f);
        }
    for (int b = 0; b < 8; ++b)
        for (int s = 0; s < 16; s += 2) {
            int c = kChords[b % 4][(s / 2 * 2 + b) % 3];
            if ((s * 5 + b * 3) % 7 < 5) n(pVoc2, voc, b, s, s % 8 == 6 ? 2 : 1.2, c + 12 + (s % 6 == 4 ? 12 : 0), .55f + .2f * float(s % 4 == 0));
        }
    for (int b = 0; b < 8; b += 2) n(pVoc2, voc, b, 8, 6, kChords[b % 4][2] + 24, .6f);

    int pLead = pat("Lead", 8);
    static constexpr int mel[8][4] = {{76, 74, 72, 74}, {72, 69, 72, 76}, {79, 76, 74, 72}, {74, 71, 67, 71}, {76, 79, 81, 79}, {77, 76, 72, 69}, {72, 76, 79, 84}, {83, 79, 74, 71}};
    static constexpr double at[] = {0, 3, 6, 10}, ln[] = {2.5, 2.5, 3.5, 5};
    for (int b = 0; b < 8; ++b) for (int i = 0; i < 4; ++i) n(pLead, lead, b, at[i], ln[i], mel[b][i], .7f);

    int d1 = pat("Drums", 8), d2 = pat("Drums #2", 8), d3 = pat("Drums #3", 8);
    for (int b = 0; b < 8; ++b) {
        for (int s = 0; s < 16; s += 4) for (int d : {d1, d2, d3}) n(d, kick, b, s, 1, 60, .95f);
        for (int s : {4, 12}) for (int d : {d2, d3}) n(d, clap, b, s, 1, 60, .8f);
        for (int s = 2; s < 16; s += 4) { n(d1, hat, b, s, 1, 60, .6f); n(d2, ohat, b, s, 1, 60, .6f); n(d3, ohat, b, s, 1, 60, .7f); }
        for (int s = 0; s < 16; ++s) n(d3, hat, b, s, 1, 60, s % 4 == 0 ? .7f : s % 2 ? .3f : .5f);
        for (int s = 0; s < 16; s += 2) n(d2, hat, b, s, 1, 60, .5f);
    }
    n(d3, clap, 7, 15, 1, 60, .5f);
    n(d2, crash, 0, 0, 1, 60, .7f);
    n(d3, crash, 0, 0, 1, 60, .8f);

    int b1 = pat("Bass", 4), b2 = pat("Bass #2", 8), b3 = pat("Bass #3", 8);
    for (int b = 0; b < 8; ++b) {
        int r = kRoots[b % 4] - 12;
        if (b < 4) for (int s = 2; s < 16; s += 4) n(b1, bass, b, s, 1.8, r, .8f);
        for (int s = 0; s < 16; ++s) if (s % 4) n(b2, bass, b, s, .9, r + (s % 8 == 7 ? 12 : 0), s % 4 == 2 ? .9f : .65f);
        for (auto [s, l, k] : {std::tuple{0., 3., 0}, {3., 2.5, 0}, {6., 3., 12}, {10., 2., 7}, {13., 2.5, 10}}) n(b3, bass, b, s, l, r + k, .8f);
    }

    int pG = pat("Guitar", 8);
    for (int b = 0; b < 8; ++b) for (int s = 0; s < 16; s += 1) if (s % 3 != 2) n(pG, gtr, b, s, 1, kChords[b % 4][(s * 2) % 3] + 12, s % 4 ? .5f : .7f);

    // Bass written on the step grid so the rack opens on editable steps.
    int side = pat("Sidechain", 1);
    for (int s : {0, 2, 4, 6, 8, 10, 12, 14}) n(side, bass, 0, s, 1, 60);
    p.channel(bass)->root = 33;
    for (auto& x : p.pattern(side)->notes(bass)) x.key = 33;
    for (int s : {0, 4, 8, 12}) n(side, ohat, 0, s, 1, 60);
    for (auto [s, l, k] : {std::tuple{0, 2, 65}, {2, 2, 63}, {5, 2, 60}, {8, 2, 69}, {11, 2, 67}, {12, 2, 61}, {14, 2, 65}}) n(side, lead, 0, s, l, k);

    // --- arrangement ---
    const char* tn[] = {"Lead", "Vocoder", "Drums", "Bass", "Pads", "Guitar"};
    const char* ti[] = {"clip", "robot", "drum", "wave", "keys", "guitar"};
    for (size_t i = 0; i < std::size(tn); ++i) { p.tracks[i].name = tn[i]; p.tracks[i].icon = ti[i]; }
    auto fill = [&](int track, int id, int from, int to) {
        int len = p.pattern(id)->ticks();
        for (int t = from * kBar; t < to * kBar; t += len) p.clips.push_back({.pattern = id, .track = track, .start = t, .len = std::min(len, to * kBar - t)});
    };
    fill(4, pPad, 0, 84);
    fill(1, pVoc, 0, 16);  fill(1, pVoc2, 16, 32);
    fill(2, d1, 8, 16);    fill(2, d2, 16, 32);
    fill(3, b1, 8, 16);    fill(3, b2, 16, 32);
    fill(0, pLead, 16, 32); fill(5, pG, 8, 32);
    fill(1, pVoc, 36, 52); fill(1, pVoc2, 52, 68);
    fill(2, d1, 36, 44);   fill(2, d2, 44, 52);   fill(2, d3, 52, 68);
    fill(3, b1, 36, 52);   fill(3, b2, 52, 68);
    fill(0, pLead, 36, 68); fill(5, pG, 44, 68);
    fill(2, d1, 70, 84);   fill(3, b3, 70, 84);   fill(1, pVoc, 70, 84);
    p.markers = {{0, "Verse 1"}, {16 * kBar, "Chorus"}, {36 * kBar, "Verse 2"}, {52 * kBar, "Chorus"}, {70 * kBar, "Breakdown"}};

    p.curPattern = side;
    p.curChannel = lead;
    p.normalise();
    return p;
}
