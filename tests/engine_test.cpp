// Headless checks: plugins load, patterns sequence correctly, songs round-trip.
#include "audio/engine.h"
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

int main() {
    vst::init();
    for (auto* n : {"Enable Synth", "Enable Drum", "Enable EQ", "Enable Delay", "Enable Reverb", "Enable Limiter"}) {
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
