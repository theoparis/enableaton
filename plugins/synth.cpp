// Two-oscillator subtractive polysynth.
#include "common/plugin.h"
using namespace ep;

static const char* const kWaves[] = {"Sine", "Triangle", "Saw", "Square"};
enum { OscA, OscB, Mix, Detune, OctB, Sub, NoiseAmt, Cutoff, Reso, EnvAmt, FDecay, Attack, Decay, Sustain, Release, Spread, Gain };
static const ParamDef kDefs[] = {
    {"Osc A", "", 0, 3, 2, ParamDef::List, kWaves},
    {"Osc B", "", 0, 3, 2, ParamDef::List, kWaves},
    {"Mix", "", 0, 1, .5f},
    {"Detune", "ct", 0, 50, 9},
    {"B Pitch", "st", -24, 24, 0},
    {"Sub", "", 0, 1, 0},
    {"Noise", "", 0, 1, 0},
    {"Cutoff", "Hz", 40, 18000, 4000, ParamDef::Exp},
    {"Reso", "", 0, 1, .15f},
    {"Env Amt", "oct", 0, 6, 1.5f},
    {"Flt Decay", "s", .01f, 5, .35f, ParamDef::Exp},
    {"Attack", "s", .001f, 5, .004f, ParamDef::Exp},
    {"Decay", "s", .01f, 8, .4f, ParamDef::Exp},
    {"Sustain", "", 0, 1, .6f},
    {"Release", "s", .005f, 8, .2f, ParamDef::Exp},
    {"Spread", "", 0, 1, .4f},
    {"Volume", "", 0, 1, .7f},
};

static float blep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1; }
    if (t > 1 - dt) { t = (t - 1) / dt; return t * t + t + t + 1; }
    return 0;
}
static float osc(int w, float t, float dt) {
    switch (w) {
    case 0: return std::sin(2 * kPi * t);
    case 1: return 4 * std::fabs(t - .5f) - 1;
    case 2: return 2 * t - 1 - blep(t, dt);
    default: {
        float u = t + .5f; u -= std::floor(u);
        return (t < .5f ? 1.f : -1.f) + blep(t, dt) - blep(u, dt);
    }
    }
}

struct Voice {
    int key = -1, id = -1;
    bool gate = false, on = false;
    uint64_t age = 0;
    float vel = 0, pitch = 0, env = 0, fenv = 0, pa = 0, pb = 0, ps = 0;
    int stage = 0;
    SVF fl, fr;
};

class Synth final : public Plugin {
public:
    Synth() : Plugin(kDefs, true) {}
    void prepare() override { voices = {}; }
    void noteOn(int key, float vel, float tune, int id) override {
        Voice* v = &voices[0];
        for (auto& c : voices) {
            if (!c.on) { v = &c; break; }
            if (c.age < v->age) v = &c;
        }
        float a = v->on ? v->env : 0; // steal without a click
        *v = Voice{.key = key, .id = id, .gate = true, .on = true, .age = ++clock, .vel = vel, .pitch = float(key) + tune, .env = a, .fenv = 1};
        v->pb = .37f;
    }
    void noteOff(int key, int id) override {
        for (auto& v : voices)
            if (v.on && v.gate && (id >= 0 ? v.id == id : v.key == key)) v.gate = false;
    }
    void render(float* L, float* R, int n) override {
        int wa = int(p(OscA)), wb = int(p(OscB));
        float mix = p(Mix), det = p(Detune) / 100, oct = std::round(p(OctB)), sub = p(Sub), nz = p(NoiseAmt);
        float cut = p(Cutoff), k = 2 - 1.9f * p(Reso), ea = p(EnvAmt), spread = p(Spread), gain = p(Gain) * .35f;
        float at = 1 / (p(Attack) * sr), dc = std::exp(-4 / (p(Decay) * sr)), rl = std::exp(-5 / (p(Release) * sr));
        float fd = std::exp(-4 / (p(FDecay) * sr)), sus = p(Sustain);
        for (auto& v : voices) {
            if (!v.on) continue;
            auto hz = [&](float key) { return 440 * std::exp2((key - 69) / 12) / sr; };
            float da = std::min(.45f, hz(v.pitch - det / 2)), db = std::min(.45f, hz(v.pitch + oct + det / 2)), ds = hz(v.pitch - 12);
            float g = 0;
            for (int i = 0; i < n; ++i) {
                if (!v.gate) { v.env *= rl; if (v.env < 1e-4f) { v.on = false; break; } }
                else if (v.stage == 0) { v.env += at; if (v.env >= 1) v.env = 1, v.stage = 1; }
                else v.env = sus + (v.env - sus) * dc;
                v.fenv *= fd;
                if ((i & 15) == 0) {
                    float f = std::min(cut * std::exp2(ea * v.fenv * v.vel), sr * .45f);
                    g = std::tan(kPi * f / sr);
                }
                float a = osc(wa, v.pa, da) * (1 - mix), b = osc(wb, v.pb, db) * mix;
                float c = sub * std::sin(2 * kPi * v.ps) + nz * noise();
                v.pa += da; v.pa -= std::floor(v.pa);
                v.pb += db; v.pb -= std::floor(v.pb);
                v.ps += ds; v.ps -= std::floor(v.ps);
                float w = spread * .5f, amp = v.env * v.vel * gain * 1.4f;
                v.fl.run(a * (1 + w) + b * (1 - w) + c, g, k);
                v.fr.run(a * (1 - w) + b * (1 + w) + c, g, k);
                L[i] += v.fl.lp * amp;
                R[i] += v.fr.lp * amp;
            }
        }
    }
private:
    std::array<Voice, 24> voices{};
    uint64_t clock = 0;
    Noise noise;
};
EP_PLUGIN(Synth, "Enable Synth", "Instrument|Synth", 0xE1A10001, 0x454E4142, 0x4C450001, 0x53594E54)
