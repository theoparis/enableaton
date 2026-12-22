// Headless checks: plugins load, patterns sequence correctly, songs round-trip.
#include "audio/engine.h"
#include "common/wave.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <print>
#include <random>
#include <thread>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::println("FAIL {}:{}: {}", __FILE__, __LINE__, #c); ++fails; } } while (0)

static void instantiate(Project& p) {
    auto fix = [](PluginRef& r) {
        if (r.uid.empty() || r.inst) return;
        std::string err;
        r.inst = vst::Plugin::create(r.uid, 48000, err);
        if (!r.inst) std::println("  {}: {}", r.name, err);
        else if (!r.state.empty()) r.inst->loadState(r.state);
    };
    for (auto& c : p.channels) fix(c.plugin);
    for (auto& m : p.mix) for (auto& s : m.slots) fix(s.plugin);
}

// Peak level of each `win`-frame window.
static std::vector<float> run(audio::Engine& e, int frames, int win) {
    std::vector<float> out, buf(256 * 2);
    float pk = 0;
    int n = 0;
    for (int f = 0; f < frames; f += 256) {
        e.render(buf.data(), 256);
        for (int i = 0; i < 256; ++i) {
            CHECK(std::isfinite(buf[size_t(i) * 2]));
            pk = std::max(pk, std::fabs(buf[size_t(i) * 2]));
            if (++n == win) { out.push_back(pk); pk = 0; n = 0; }
        }
    }
    return out;
}

// Play notes straight into a plugin: {seconds, on, key}. Returns the left channel.
struct Hit { double at; bool on; int key; };
static std::vector<float> play(vst::Plugin& p, double secs, std::vector<Hit> hits, std::vector<float>* right = nullptr) {
    std::vector<float> out;
    vst::Transport t;
    float L[256], R[256];
    for (int f = 0; f < int(secs * 48000); f += 256) {
        std::vector<vst::NoteEvent> ev;
        for (auto& h : hits) if (int at = int(h.at * 48000); at >= f && at < f + 256) ev.push_back({at - f, h.on, h.key, .8f, 0, h.key});
        p.process(L, R, 256, ev, t);
        out.insert(out.end(), L, L + 256);
        if (right) right->insert(right->end(), R, R + 256);
    }
    return out;
}
static float peak(const std::vector<float>& v, double from, double to) {
    float m = 0;
    for (size_t i = size_t(from * 48000); i < std::min(v.size(), size_t(to * 48000)); ++i) m = std::isfinite(v[i]) ? std::max(m, std::fabs(v[i])) : INFINITY;
    return m;
}
// Level of one frequency, Hann-windowed.
static double tone(const std::vector<float>& v, double from, double secs, double hz) {
    double re = 0, im = 0;
    size_t a = size_t(from * 48000), n = size_t(secs * 48000);
    for (size_t i = 0; i < n; ++i) {
        double w = .5 - .5 * std::cos(6.283185307 * double(i) / double(n)), x = 6.283185307 * hz * double(i) / 48000;
        re += w * double(v[a + i]) * std::cos(x);
        im += w * double(v[a + i]) * std::sin(x);
    }
    return 4 * std::hypot(re, im) / double(n);
}

static void waveTests() {
    auto* c = vst::findByName("Enable Wave");
    if (!c) return;
    std::string err;
    auto fresh = [&] { return vst::Plugin::create(c->uid, 48000, err); };
    auto ref = fresh();
    auto& ps = ref->params();
    CHECK(ps.size() == size_t(wave::kParams));
    for (size_t i = 0; i < ps.size(); ++i) CHECK(ps[i].id == i); // the panel addresses parameters by index
    auto set = [](vst::Plugin& p, int id, double v) { p.set(uint32_t(id), p.normal(uint32_t(id), v)); };

    for (auto& pr : wave::presets()) { // audible, bounded, and silent again after release
        auto p = fresh();
        for (auto [id, v] : pr.set) {
            set(*p, id, v);
            CHECK(std::fabs(p->plain(uint32_t(id), p->get(uint32_t(id))) - double(v)) <= 1e-3 * (1 + std::fabs(double(v))));
        }
        auto o = play(*p, 16, {{0, true, 48}, {0, true, 55}, {0, true, 60}, {3, false, 48}, {3, false, 55}, {3, false, 60}});
        float on = peak(o, 0, 3), off = peak(o, 15.5, 16);
        if (!(on > .03f && on < 1.6f && off < 1e-3f)) { std::println("FAIL preset {}: playing {:.3f}, released {:.5f}", pr.name, on, off); ++fails; }
    }
    for (int table = 0; table < int(std::size(wave::kTables)); ++table)
        for (int warp = 0; warp < int(std::size(wave::kWarps)); ++warp) {
            auto p = fresh();
            for (int o : {int(wave::OscA), int(wave::OscB)}) {
                set(*p, o + wave::On, 1); set(*p, o + wave::Table, table); set(*p, o + wave::Pos, 70); set(*p, o + wave::Unison, 8);
                set(*p, o + wave::Warp, warp); set(*p, o + wave::WarpAmt, 100);
            }
            for (int key : {0, 60, 127}) {
                float m = peak(play(*p, .2, {{0, true, key}, {.19, false, key}}), 0, .2);
                if (!(m < 4 && (key != 60 || m > .02f))) { std::println("FAIL table {} warp {} key {}: {}", wave::kTables[table], wave::kWarps[warp], key, m); ++fails; }
            }
        }
    { // tuning, and aliasing of a high saw
        auto p = fresh();
        set(*p, int(wave::OscA) + wave::Pos, 66.667);
        set(*p, wave::FltOn, 0);
        auto o = play(*p, 1.5, {{0, true, 93}}); // A6, 1760 Hz
        double f = tone(o, .5, .5, 1760);
        CHECK(f > .05);
        CHECK(std::fabs(tone(o, .5, .5, 3520) / f - .5) < .02); // saw: second harmonic at half level
        double alias = 0;
        for (double hz = 200; hz < 15000; hz += 40) if (double d = std::fabs(hz / 1760 - std::round(hz / 1760)); d > .02) alias = std::max(alias, tone(o, .5, .5, hz));
        std::println("  wave: worst alias below 15 kHz {:.0f} dB", 20 * std::log10(alias / f));
        CHECK(alias / f < 1e-3);
    }
    { // mono falls back to the held note; a matrix route changes the pitch
        auto p = fresh();
        set(*p, wave::Mode, 1);
        auto o = play(*p, 2, {{0, true, 57}, {.4, true, 69}, {.8, false, 69}, {1.4, false, 57}});
        CHECK(tone(o, .5, .25, 440) > 10 * tone(o, .5, .25, 220));
        CHECK(tone(o, 1, .3, 220) > 10 * tone(o, 1, .3, 440));
        CHECK(peak(o, 1.9, 2) < 1e-3f);
        auto q = fresh();
        set(*q, int(wave::Mod1) + wave::Source, wave::SrcMacro1);
        set(*q, int(wave::Mod1) + wave::Dest, 1);
        set(*q, int(wave::Mod1) + wave::Amount, 50);
        set(*q, wave::Macro1, 100);
        o = play(*q, 1, {{0, true, 57}});
        CHECK(tone(o, .5, .4, 440) > 10 * tone(o, .5, .4, 220));
    }
    { // centred sound stays centred
        auto p = fresh();
        std::vector<float> r;
        auto l = play(*p, .5, {{0, true, 60}}, &r);
        CHECK(std::fabs(peak(l, .1, .5) - peak(r, .1, .5)) < 1e-3f);
    }
}

int main() {
    vst::init();
    for (auto* n : {"Enable Synth", "Enable Wave", "Enable Drum", "Enable EQ", "Enable Delay", "Enable Reverb", "Enable Limiter"}) {
        auto* c = vst::findByName(n);
        CHECK(c);
        if (!c) { std::println("bundled plugins missing"); return 1; }
        std::string err;
        auto p = vst::Plugin::create(c->uid, 48000, err);
        CHECK(p);
        if (!p) continue;
        CHECK(!p->params().empty());
        // state round trip
        auto id = p->params()[0].id;
        p->set(id, .5);
        double v = p->get(id);
        auto s = p->saveState();
        p->set(id, 0);
        p->loadState(s);
        CHECK(std::fabs(p->get(id) - v) < 1e-6);
    }

    waveTests();

    { // four-on-the-floor closed hats: energy at beats, silence between
        Project p = blankProject();
        p.tempo = 120; // 24000 frames per beat
        int c = p.addChannel("Hat", 0, "", 1);
        auto* d = vst::findByName("Enable Drum");
        p.channel(c)->plugin.uid = d->uid;
        instantiate(p);
        p.channel(c)->plugin.inst->setByName("Model", 3);
        p.curPattern = p.patterns[0].id;
        for (int b = 0; b < 4; ++b) p.pattern(p.curPattern)->notes(c).push_back({.start = b * kPPQ});

        audio::Engine e(48000);
        e.publish(p);
        e.songMode = false;
        e.play();
        auto w = run(e, 24000 * 8, 12000); // two loops, half-beat windows
        for (size_t i = 0; i + 1 < w.size(); i += 2) { CHECK(w[i] > .05f); CHECK(w[i + 1] < .02f); }

        // The same pattern used twice in the playlist, with a gap; second clip muted later.
        int id = p.curPattern;
        p.clips = {{.pattern = id, .start = 0, .len = kBar}, {.pattern = id, .start = 2 * kBar, .len = kBar}};
        e.stop();
        run(e, 48000, 48000);
        e.publish(p);
        e.songMode = true;
        e.seek(0);
        e.play();
        w = run(e, 96000 * 3, 96000);
        CHECK(w[0] > .05f); CHECK(w[1] < .02f); CHECK(w[2] > .05f);

        // Editing the pattern changes every clip that uses it.
        p.pattern(id)->notes(c).clear();
        e.publish(p);
        e.seek(0);
        w = run(e, 96000 * 3, 96000);
        CHECK(w[0] < .02f); CHECK(w[2] < .02f);

        // Clip offset: only the second half of the pattern.
        p.pattern(id)->notes(c) = {{.start = 0}, {.start = 2 * kPPQ}};
        p.clips = {{.pattern = id, .start = 0, .len = kBar / 2, .offset = kBar / 2}};
        e.publish(p);
        e.seek(0);
        w = run(e, 96000, 24000);
        CHECK(w[0] > .05f); CHECK(w[2] < .02f);

        e.stop();
        run(e, 48000, 48000);
        CHECK(e.voices == 0);
    }

    { // sustained synth note must end, and never hang after stop
        Project p = blankProject();
        int c = p.addChannel("S", 0, "", 0);
        p.channel(c)->plugin.uid = vst::findByName("Enable Synth")->uid;
        instantiate(p);
        p.curPattern = p.patterns[0].id;
        p.pattern(p.curPattern)->notes(c).push_back({.start = 0, .len = kBar * 4});
        audio::Engine e(48000);
        e.publish(p);
        e.songMode = false;
        e.play();
        CHECK(run(e, 24000, 24000)[0] > .05f);
        e.stop();
        auto w = run(e, 96000, 48000);
        CHECK(w[1] < 1e-3f);
    }

    { // song file round trip
        Project p = demoProject();
        instantiate(p);
        p.title = "quote \" slash \\ newline \n tab \t";
        auto f = std::filesystem::temp_directory_path() / std::format("enableaton-test-{}.eton", std::random_device{}());
        p.save(f.string());
        Project q = Project::load(f.string());
        CHECK(q.title == p.title);
        CHECK(q.clips.size() == p.clips.size());
        CHECK(q.patterns.size() == p.patterns.size());
        std::string a, b;
        json::write(a, p);
        json::write(b, q);
        CHECK(a == b);
        std::filesystem::remove(f);

        // Damaged input throws instead of crashing.
        for (size_t cut = 0; cut < a.size(); cut += a.size() / 97 + 1) {
            Project r;
            bool threw = false;
            try { json::Reader(std::string_view(a).substr(0, cut)).read(r); } catch (const std::exception&) { threw = true; }
            CHECK(threw);
        }
        Project r;
        json::Reader(R"({"future":{"x":[1,{"y":"z"}]},"tempo":99,"clips":[{"pattern":7777,"start":-5}],"mix":[{"route":3}]})").read(r);
        r.normalise();
        CHECK(r.tempo == 99);
        CHECK(r.clips.empty());
        CHECK(r.mix.size() == size_t(kMixTracks) && r.mix[0].route == 0);
    }
    { // the UI edits, seeks and tweaks while the audio thread renders
        Project p = demoProject();
        instantiate(p);
        audio::Engine e(48000);
        e.publish(p);
        e.seek(16 * kBar);
        e.play();
        std::atomic<bool> done{false};
        std::thread rt([&] { std::vector<float> b(1024); while (!done) e.render(b.data(), 512); });
        for (int i = 0; i < 300; ++i) {
            p.mix[1].vol = float(i % 10) / 10;
            p.clips[size_t(i) % p.clips.size()].mute ^= true;
            if (i % 50 == 25) p.removeChannel(p.channels.back().id); // the last reference must die on this thread
            p.channels[0].plugin.inst->set(p.channels[0].plugin.inst->params()[7].id, float(i % 7) / 7);
            e.publish(p);
            e.note(p.channels[0].id, i & 1, 60);
            if (i % 40 == 0) e.seek((i % 80) * kBar);
            if (i % 60 == 0) e.songMode = !e.songMode;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        done = true;
        rt.join();
        CHECK(e.playing);
    }
    vst::shutdown();
    std::println("{}", fails ? "FAILED" : "all engine tests passed");
    return fails != 0;
}
