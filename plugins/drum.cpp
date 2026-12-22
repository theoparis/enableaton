// One-shot drum synthesiser with selectable models.
#include "common/plugin.h"
using namespace ep;

static const char* const kModels[] = {"Kick", "Snare", "Clap", "Closed Hat", "Open Hat", "Tom", "Crash"};
enum { Model, Tune, Decay, Tone, Snap, Drive, Gain };
static const ParamDef kDefs[] = {
    {"Model", "", 0, 6, 0, ParamDef::List, kModels},
    {"Tune", "st", -24, 24, 0},
    {"Decay", "x", .1f, 4, 1, ParamDef::Exp},
    {"Tone", "", 0, 1, .5f},
    {"Snap", "", 0, 1, .5f},
    {"Drive", "", 0, 1, .2f},
    {"Volume", "", 0, 1, .8f},
};

struct Hit {
    bool on = false;
    float vel = 0, semis = 0, t = 0, ph = 0, ph2 = 0;
    std::array<float, 6> m{};
    SVF f;
};

class Drum final : public Plugin {
public:
    Drum() : Plugin(kDefs, true) {}
    void prepare() override { hits = {}; }
    void noteOn(int key, float vel, float tune, int) override {
        if (int(p(Model)) == 3 || int(p(Model)) == 4) for (auto& h : hits) h.on = false; // choke
        auto& h = hits[next++ % hits.size()];
        h = Hit{.on = true, .vel = vel, .semis = float(key - 60) + tune};
    }
    void render(float* L, float* R, int n) override {
        int model = int(p(Model));
        float dec = p(Decay), tone = p(Tone), snap = p(Snap), drive = 1 + p(Drive) * 8, vol = p(Gain);
        float norm = 1 / std::tanh(drive);
        static constexpr float len[] = {.55f, .28f, .3f, .07f, .5f, .5f, 1.8f};
        for (auto& h : hits) {
            if (!h.on) continue;
            float ratio = std::exp2((h.semis + p(Tune)) / 12), T = len[model] * dec, dt = 1 / sr;
            auto g = [&](float hz) { return std::tan(kPi * std::min(hz, sr * .45f) / sr); };
            for (int i = 0; i < n; ++i) {
                float t = h.t, x = 0, e = std::exp(-5 * t / T);
                if (t > T * 1.6f) { h.on = false; break; }
                switch (model) {
                case 0: {
                    float f = 47 * ratio * (1 + (3 + 5 * snap) * std::exp(-t * 45) + 1.2f * std::exp(-t * 14));
                    h.ph += f * dt;
                    x = std::sin(2 * kPi * h.ph) * e + noise() * std::exp(-t * 400) * snap * .5f;
                    break;
                }
                case 1: {
                    h.ph += 185 * ratio * (1 + .6f * std::exp(-t * 60)) * dt;
                    h.ph2 += 330 * ratio * dt;
                    h.f.run(noise(), g(1800 + 5000 * tone), .9f);
                    x = (std::sin(2 * kPi * h.ph) + .5f * std::sin(2 * kPi * h.ph2)) * std::exp(-t * 22 / dec) * .7f +
                        (h.f.bp + h.f.hp * .5f) * e * (.4f + snap);
                    break;
                }
                case 2: {
                    float env = t < .03f ? std::exp(-std::fmod(t, .01f) * 260) : std::exp(-(t - .03f) * 5 / T);
                    h.f.run(noise(), g((900 + 1400 * tone) * ratio), .6f);
                    x = h.f.bp * env * 1.7f;
                    break;
                }
                case 5: {
                    h.ph += 95 * ratio * (1 + (.6f + snap) * std::exp(-t * 18)) * dt;
                    x = std::sin(2 * kPi * h.ph) * e;
                    break;
                }
                default: { // metallic: six inharmonic squares plus noise, high-passed
                    static constexpr float r[] = {205.3f, 304.4f, 369.6f, 522.7f, 540.f, 800.f};
                    float s = 0;
                    for (size_t j = 0; j < 6; ++j) {
                        h.m[j] += r[j] * 1.6f * ratio * dt;
                        h.m[j] -= std::floor(h.m[j]);
                        s += h.m[j] < .5f ? .17f : -.17f;
                    }
                    float nz = model == 6 ? .75f : .45f;
                    h.f.run(s * (1 - nz) + noise() * nz, g((model == 6 ? 3500 : 6500) + 4000 * tone), .8f);
                    x = h.f.hp * e * .8f;
                }
                }
                h.t += dt;
                x = std::tanh(x * drive) * norm * h.vel * vol * std::min(1.f, t * 2000);
                float w = model == 6 || model == 4 ? .12f * std::sin(t * 9) : 0;
                L[i] += x * (.7f + w);
                R[i] += x * (.7f - w);
            }
        }
    }
private:
    std::array<Hit, 8> hits{};
    size_t next = 0;
    Noise noise;
};
EP_PLUGIN(Drum, "Enable Drum", "Instrument|Drum", 0xE1A10002, 0x454E4142, 0x4C450001, 0x4452554D)
