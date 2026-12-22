// Everything Enable Wave's processor and its panel in the DAW must agree on:
// parameter ids, wavetable shapes, warps, LFO shapes and presets. No SDK headers.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace wave {

// --- parameters; the order is the saved state's layout, so only ever append ---
enum OscParam { On, Table, Oct, Semi, Fine, Pos, Unison, Detune, Blend, Width, Warp, WarpAmt, Phase, Rand, Pan, Level, Route, kOscParams };
enum EnvParam { Attack, Hold, Decay, Sustain, Release, kEnvParams };
enum LfoParam { Shape, Sync, Rate, Trig, Rise, kLfoParams };
enum ModParam { Source, Dest, Amount, kModParams };
inline constexpr int kMods = 8, kMacros = 4;
enum Param {
    OscA = 0, OscB = OscA + kOscParams,
    SubOn = OscB + kOscParams, SubShape, SubOct, SubLevel, SubRoute,
    NoiseOn, NoiseColor, NoiseLevel, NoiseRoute,
    FltOn, FltType, Cutoff, Reso, Drive, KeyTrack, FltEnv, FltMix,
    Env1, Env2 = Env1 + kEnvParams,
    Lfo1 = Env2 + kEnvParams, Lfo2 = Lfo1 + kLfoParams,
    Mod1 = Lfo2 + kLfoParams,
    Macro1 = Mod1 + kMods * kModParams,
    Mode = Macro1 + kMacros, Glide, Master,
    kParams
};

inline constexpr const char* kOnOff[] = {"Off", "On"};
inline constexpr const char* kTables[] = {"Basic Shapes", "Pulse Width", "Sync Sweep", "Harmonic Scan", "Vowels", "FM Bell",
                                          "FM Growl", "Bit Steps", "Drawbars", "Sine Folder", "Hollow Comb", "Glass Shards"};
inline constexpr const char* kWarps[] = {"Off", "Sync", "Bend", "Squeeze", "Crush", "Fold", "FM"};
enum { WarpOff, WarpSync, WarpBend, WarpSqueeze, WarpCrush, WarpFold, WarpFM };
inline constexpr const char* kSubShapes[] = {"Sine", "Triangle", "Saw", "Square"};
inline constexpr const char* kFilters[] = {"Low 12", "Low 24", "High 12", "High 24", "Band", "Notch"};
inline constexpr const char* kLfoShapes[] = {"Sine", "Triangle", "Saw up", "Saw down", "Square", "Random", "Drift"};
inline constexpr const char* kSyncs[] = {"Hz", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/4 T", "1/8", "1/8 T", "1/16", "1/16 T", "1/32"};
inline constexpr float kSyncBeats[] = {0, 16, 8, 4, 2, 1, 2.f / 3, .5f, 1.f / 3, .25f, 1.f / 6, .125f};
inline constexpr const char* kTrigs[] = {"Retrigger", "Free", "One shot"};
inline constexpr const char* kModes[] = {"Poly", "Mono", "Legato"};

enum Src { SrcNone, SrcEnv1, SrcEnv2, SrcLfo1, SrcLfo2, SrcMacro1, SrcMacro2, SrcMacro3, SrcMacro4, SrcVelocity, SrcNote, SrcRandom, kSources };
inline constexpr const char* kSourceNames[] = {"-", "Env 1", "Env 2", "LFO 1", "LFO 2", "Macro 1", "Macro 2", "Macro 3", "Macro 4", "Velocity", "Note", "Random"};
static_assert(std::size(kSourceNames) == kSources);
inline constexpr bool bipolar(int src) { return src == SrcLfo1 || src == SrcLfo2 || src == SrcNote || src == SrcRandom; }

// Modulation is added to a parameter's 0..1 value; pitch has no knob of its own.
inline constexpr int kDestNone = -1, kDestPitch = -2;
inline constexpr float kPitchRange = 24; // semitones at full amount
struct DestInfo { const char* name; int param; };
inline constexpr DestInfo kDests[] = {
    {"-", kDestNone}, {"Pitch", kDestPitch},
    {"A Position", int(OscA) + Pos}, {"A Warp", int(OscA) + WarpAmt}, {"A Fine", int(OscA) + Fine}, {"A Detune", int(OscA) + Detune}, {"A Blend", int(OscA) + Blend}, {"A Width", int(OscA) + Width}, {"A Pan", int(OscA) + Pan}, {"A Level", int(OscA) + Level},
    {"B Position", int(OscB) + Pos}, {"B Warp", int(OscB) + WarpAmt}, {"B Fine", int(OscB) + Fine}, {"B Detune", int(OscB) + Detune}, {"B Blend", int(OscB) + Blend}, {"B Width", int(OscB) + Width}, {"B Pan", int(OscB) + Pan}, {"B Level", int(OscB) + Level},
    {"Sub Level", SubLevel}, {"Noise Color", NoiseColor}, {"Noise Level", NoiseLevel},
    {"Cutoff", Cutoff}, {"Resonance", Reso}, {"Drive", Drive}, {"Filter Mix", FltMix},
};
inline int destOf(int param) {
    for (int i = 1; i < int(std::size(kDests)); ++i) if (kDests[i].param == param) return i;
    return 0;
}

// --- shapes ---
inline constexpr int kFrames = 31; // 30 steps, so Basic Shapes hits its corners exactly
inline constexpr float kTau = 2 * std::numbers::pi_v<float>;

inline float hash(uint32_t n) { // 0..1
    n = (n ^ 61) ^ (n >> 16); n *= 9; n ^= n >> 4; n *= 0x27d4eb2d; n ^= n >> 15;
    return float(n & 0xffffff) / 16777215.f;
}
inline float frac(float x) { return x - std::floor(x); }

inline float basic(int s, float t) {
    switch (s) {
    case 0: return std::sin(kTau * t);
    case 1: return 1 - 4 * std::fabs(frac(t + .25f) - .5f);
    case 2: return 2 * frac(t + .5f) - 1;
    default: return t < .5f ? 1.f : -1.f;
    }
}

// One frame of a table at position p (0..1): DC-free, peak 1.
inline void frame(int table, float p, std::span<float> out) {
    float amp[65]{}; // additive tables fill this instead of writing samples
    int top = 0;
    auto shape = [&](auto fn) { for (size_t i = 0; i < out.size(); ++i) out[i] = fn(float(i) / float(out.size())); };
    auto partials = [&](int n, auto fn) { top = n; for (int h = 1; h <= n; ++h) amp[h] = fn(h); };
    switch (table) {
    case 0: {
        int s = std::min(2, int(p * 3));
        float f = p * 3 - float(s);
        shape([&](float t) { return basic(s, t) * (1 - f) + basic(s + 1, t) * f; });
        break;
    }
    case 1: shape([&](float t) { return t < .5f - .46f * p ? 1.f : -1.f; }); break;
    case 2: shape([&](float t) { return 2 * frac(t * (1 + 5 * p)) - 1; }); break;
    case 3: partials(40, [&](int h) { float d = (float(h) - 1 - p * 30) / 1.7f; return std::exp(-d * d) + (h == 1 ? .35f : 0); }); break;
    case 4: {
        static constexpr float F[5][3] = {{730, 1090, 2440}, {530, 1840, 2480}, {270, 2290, 3010}, {570, 840, 2410}, {300, 870, 2240}}; // a e i o u
        int s = std::min(3, int(p * 4));
        float f = p * 4 - float(s);
        partials(40, [&](int h) {
            float a = .12f / float(h);
            for (int k = 0; k < 3; ++k) {
                float d = (float(h) * 110 - (F[s][k] * (1 - f) + F[s + 1][k] * f)) / (110 + 40 * float(k));
                a += std::exp(-d * d) / float(1 + k);
            }
            return a;
        });
        break;
    }
    case 5: shape([&](float t) { return std::sin(kTau * t + p * 5 * std::sin(kTau * 3 * t)); }); break;
    case 6: shape([&](float t) { return std::sin(kTau * t + p * 7 * std::sin(kTau * t)) + p * .5f * std::sin(kTau * 2 * t + p * 5 * std::sin(kTau * 4 * t)); }); break;
    case 7: {
        float q = 24 * std::pow(1.f / 16, p), n = std::floor(96 * std::pow(1.f / 16, p));
        shape([&](float t) { return std::round(std::sin(kTau * (std::floor(t * n) + .5f) / n) * q) / q; });
        break;
    }
    case 8: {
        static constexpr int bars[] = {1, 2, 3, 4, 6, 8, 10, 12, 16};
        partials(16, [](int) { return 0.f; });
        for (int i = 0; i < 9; ++i) amp[bars[i]] = std::clamp(p * 9 - float(i) + 1, 0.f, 1.f) / (1 + .25f * float(i));
        break;
    }
    case 9: shape([&](float t) { return std::sin(kTau / 4 * (1 + 7 * p) * std::sin(kTau * t)); }); break;
    case 10: partials(64, [&](int h) { return std::fabs(std::cos(kTau / 2 * float(h - 1) * (.04f + .46f * p))) / float(h); }); break;
    default: {
        int s = std::min(4, int(p * 5));
        float f = p * 5 - float(s);
        partials(48, [&](int h) {
            auto key = [&](int k) { float a = hash(uint32_t(k * 131 + h * 7 + 5)); return a * a * a * a * (hash(uint32_t(k * 57 + h * 13)) < .5f ? -1.f : 1.f); };
            return (key(s) * (1 - f) + key(s + 1) * f) / std::sqrt(float(h)) + (h == 1 ? .4f : 0);
        });
    }
    }
    if (top) // sin(hx) by recurrence, in double so the error stays inaudible
        shape([&](float t) {
            double c = 2 * std::cos(double(kTau) * t), a = 0, b = std::sin(double(kTau) * t), y = 0;
            for (int h = 1; h <= top; ++h) { y += amp[h] * b; double n = c * b - a; a = b; b = n; }
            return float(y);
        });
    float dc = 0, pk = 1e-6f;
    for (float x : out) dc += x;
    dc /= float(out.size());
    for (float& x : out) { x -= dc; pk = std::max(pk, std::fabs(x)); }
    for (float& x : out) x /= pk;
}

// Warps move the read position (0..1); Fold bends the output instead and FM is
// applied by the caller, which knows the other oscillator.
inline float warpPhase(int mode, float t, float a) {
    switch (mode) {
    case WarpSync: return frac(t * (1 + 7 * a));
    case WarpBend: { float k = 1 - .94f * a; return t / (t + (1 - t) * k); }
    case WarpSqueeze: { float x = t / (1 - .95f * a); return x < 1 ? x : 0; }
    case WarpCrush: { if (a <= 0) return t; float n = std::exp2(8 - 6.4f * a); return std::min(.9999f, std::floor(t * n) / n); }
    default: return t;
    }
}
inline float warpSlope(int mode, float a) { // how much faster the table is read, for choosing its bandwidth
    return mode == WarpSync ? 1 + 7 * a : mode == WarpBend ? 1 / std::sqrt(1 - .94f * a) : mode == WarpSqueeze ? 1 / (1 - .95f * a) : 1;
}
inline float fold(float y, float a) { // reflects at +-1
    float z = y * (1 + 5 * a) + 1;
    z -= 4 * std::floor(z / 4);
    return 1 - std::fabs(z - 2);
}

inline float lfo(int shape, float ph, uint32_t cycle) { // -1..1
    switch (shape) {
    case 0: return std::sin(kTau * ph);
    case 1: return basic(1, ph);
    case 2: return 2 * ph - 1;
    case 3: return 1 - 2 * ph;
    case 4: return ph < .5f ? 1.f : -1.f;
    case 5: return 2 * hash(cycle) - 1;
    default: { float a = hash(cycle), b = hash(cycle + 1), s = ph * ph * (3 - 2 * ph); return 2 * (a + (b - a) * s) - 1; }
    }
}

// --- presets: plain values, everything else at its default ---
struct Preset { const char* name; std::vector<std::pair<int, float>> set; };
inline const std::vector<Preset>& presets() {
    constexpr int A = OscA, B = OscB, E1 = Env1, E2 = Env2, L1 = Lfo1, L2 = Lfo2;
    auto mod = [](int i, int src, int param, float amt) {
        return std::vector<std::pair<int, float>>{{Mod1 + i * kModParams + Source, float(src)}, {Mod1 + i * kModParams + Dest, float(param == kDestPitch ? 1 : destOf(param))}, {Mod1 + i * kModParams + Amount, amt}};
    };
    auto join = [](std::vector<std::pair<int, float>> v, std::initializer_list<std::vector<std::pair<int, float>>> more) {
        for (auto& m : more) v.insert(v.end(), m.begin(), m.end());
        return v;
    };
    static const std::vector<Preset> list = {
        {"Init", {}},
        {"Bass - Growler", join({{A + Table, 6}, {A + Pos, 30}, {A + Oct, -1}, {A + Unison, 2}, {A + Detune, 8}, {A + Width, 30}, {SubOn, 1}, {SubLevel, 60}, {SubRoute, 0}, {FltType, 1}, {Cutoff, 700}, {Reso, 35}, {Drive, 45}, {FltEnv, 1.5f},
            {E2 + Decay, .3f}, {E2 + Sustain, 30}, {E1 + Release, .08f}, {L1 + Sync, 7}, {Mode, 2}, {Glide, .06f}},
            {mod(0, SrcLfo1, A + Pos, 35), mod(1, SrcLfo1, Cutoff, 20), mod(2, SrcMacro1, A + Pos, 60), mod(3, SrcMacro2, Drive, 55)})},
        {"Bass - Round Sub", join({{A + Table, 0}, {A + Pos, 20}, {A + Oct, -1}, {A + Rand, 0}, {A + Level, 55}, {SubOn, 1}, {SubLevel, 85}, {SubRoute, 0}, {FltType, 1}, {Cutoff, 260}, {Reso, 15}, {FltEnv, 2.5f}, {E2 + Decay, .18f}, {E2 + Sustain, 0},
            {E1 + Release, .06f}, {Mode, 1}}, {mod(0, SrcMacro1, Cutoff, 50)})},
        {"Bass - Wobble", join({{A + Table, 2}, {A + Pos, 40}, {A + Oct, -1}, {A + Unison, 4}, {A + Detune, 14}, {B + On, 1}, {B + Table, 0}, {B + Pos, 66.667f}, {B + Oct, -1}, {B + Level, 55}, {SubOn, 1}, {SubLevel, 65}, {SubRoute, 0}, {FltType, 1}, {Cutoff, 520}, {Reso, 45}, {Drive, 35},
            {L1 + Sync, 6}, {E1 + Release, .08f}, {Mode, 2}, {Glide, .05f}}, {mod(0, SrcLfo1, Cutoff, 38), mod(1, SrcLfo1, A + Pos, 25), mod(2, SrcMacro1, Reso, 45)})},
        {"Lead - Super Saw", join({{A + Pos, 66.667f}, {A + Unison, 7}, {A + Detune, 24}, {A + Blend, 80}, {B + On, 1}, {B + Pos, 66.667f}, {B + Oct, 1}, {B + Unison, 5}, {B + Detune, 18}, {B + Level, 45}, {Cutoff, 9000}, {FltEnv, 1}, {E2 + Decay, .5f}, {E1 + Release, .35f}},
            {mod(0, SrcMacro1, Cutoff, -60), mod(1, SrcMacro2, A + Detune, 40)})},
        {"Lead - Sync Bite", join({{A + Pos, 66.667f}, {A + Warp, WarpSync}, {A + WarpAmt, 20}, {A + Unison, 2}, {A + Detune, 7}, {Cutoff, 7000}, {FltEnv, 1}, {E2 + Attack, .01f}, {E2 + Decay, .9f}, {E2 + Sustain, 15}, {E1 + Release, .2f}, {L1 + Rate, 5.5f}, {L1 + Rise, .6f}, {Mode, 2}, {Glide, .08f}},
            {mod(0, SrcEnv2, A + WarpAmt, 45), mod(1, SrcLfo1, kDestPitch, 1), mod(2, SrcMacro1, A + WarpAmt, 50)})},
        {"Lead - Hollow Whistle", join({{A + Table, 10}, {A + Pos, 70}, {A + Oct, 1}, {NoiseOn, 1}, {NoiseLevel, 12}, {NoiseColor, 45}, {Cutoff, 3500}, {Reso, 25}, {E1 + Attack, .05f}, {E1 + Release, .3f}, {L1 + Rate, 5}, {L1 + Rise, .4f}, {Mode, 2}, {Glide, .1f}},
            {mod(0, SrcLfo1, kDestPitch, 1), mod(1, SrcLfo1, A + Level, 12), mod(2, SrcMacro1, A + Pos, -60)})},
        {"Keys - FM Bell", join({{A + Table, 5}, {A + Pos, 5}, {A + Rand, 0}, {B + On, 1}, {B + Table, 5}, {B + Oct, 1}, {B + Fine, 6}, {B + Level, 35}, {FltOn, 0}, {E1 + Decay, 1.8f}, {E1 + Sustain, 0}, {E1 + Release, 1.2f}, {E2 + Decay, .7f}, {E2 + Sustain, 0}},
            {mod(0, SrcEnv2, A + Pos, 40), mod(1, SrcVelocity, A + Pos, 20), mod(2, SrcMacro1, A + Pos, 50)})},
        {"Keys - Drawbar Organ", join({{A + Table, 8}, {A + Pos, 55}, {A + Rand, 0}, {B + On, 1}, {B + Table, 8}, {B + Pos, 30}, {B + Fine, 8}, {B + Level, 45}, {FltOn, 0}, {E1 + Attack, .003f}, {E1 + Sustain, 100}, {E1 + Release, .05f}, {L1 + Rate, 6.2f}},
            {mod(0, SrcMacro1, A + Pos, 45), mod(1, SrcLfo1, A + Pan, 25), mod(2, SrcLfo1, B + Pan, -25)})},
        {"Pluck - Glass", join({{A + Table, 11}, {A + Pos, 20}, {A + Unison, 3}, {A + Detune, 10}, {B + On, 1}, {B + Table, 5}, {B + Pos, 15}, {B + Oct, 1}, {B + Level, 40}, {Cutoff, 1200}, {FltEnv, 4}, {E2 + Decay, .25f}, {E2 + Sustain, 0}, {E1 + Decay, .7f}, {E1 + Sustain, 0}, {E1 + Release, .6f}},
            {mod(0, SrcRandom, A + Pos, 20), mod(1, SrcVelocity, Cutoff, 20), mod(2, SrcMacro1, Cutoff, 40)})},
        {"Pluck - Folded", join({{A + Table, 9}, {A + Pos, 12}, {A + Unison, 2}, {A + Detune, 9}, {Cutoff, 6000}, {E2 + Decay, .22f}, {E2 + Sustain, 0}, {E1 + Decay, .5f}, {E1 + Sustain, 0}, {E1 + Release, .3f}},
            {mod(0, SrcEnv2, A + Pos, 55), mod(1, SrcMacro1, A + Pos, 40)})},
        {"Pad - Vowel Choir", join({{A + Table, 4}, {A + Pos, 10}, {A + Unison, 6}, {A + Detune, 16}, {A + Blend, 85}, {B + On, 1}, {B + Table, 4}, {B + Pos, 60}, {B + Oct, 1}, {B + Unison, 4}, {B + Detune, 12}, {B + Level, 30}, {Cutoff, 6500}, {E1 + Attack, .6f}, {E1 + Sustain, 90}, {E1 + Release, 1.6f}, {L1 + Shape, 1}, {L1 + Rate, .12f}, {L1 + Trig, 1}},
            {mod(0, SrcLfo1, A + Pos, 45), mod(1, SrcLfo1, B + Pos, -30), mod(2, SrcMacro1, Cutoff, -50)})},
        {"Pad - Slow Drift", join({{A + Table, 3}, {A + Pos, 25}, {A + Unison, 5}, {A + Detune, 18}, {B + On, 1}, {B + Table, 1}, {B + Pos, 30}, {B + Oct, -1}, {B + Unison, 4}, {B + Detune, 14}, {B + Level, 50}, {FltType, 1}, {Cutoff, 1400}, {Reso, 20}, {E1 + Attack, 1.1f}, {E1 + Sustain, 85}, {E1 + Release, 2.4f},
            {L1 + Shape, 6}, {L1 + Rate, .3f}, {L1 + Trig, 1}, {L2 + Rate, .09f}, {L2 + Trig, 1}}, {mod(0, SrcLfo1, A + Pos, 30), mod(1, SrcLfo2, B + Pos, 35), mod(2, SrcLfo2, Cutoff, 12), mod(3, SrcMacro1, Cutoff, 40)})},
        {"FX - Riser", join({{A + Pos, 66.667f}, {A + Unison, 8}, {A + Detune, 45}, {A + Blend, 100}, {NoiseOn, 1}, {NoiseLevel, 40}, {Cutoff, 400}, {Reso, 40}, {E1 + Attack, 2}, {E1 + Sustain, 100}, {L1 + Shape, 2}, {L1 + Sync, 1}, {L1 + Trig, 2}},
            {mod(0, SrcLfo1, kDestPitch, 50), mod(1, SrcLfo1, Cutoff, 45)})},
        {"FX - Random Bits", join({{A + Table, 7}, {A + Pos, 50}, {A + Warp, WarpCrush}, {A + WarpAmt, 30}, {Cutoff, 5000}, {Reso, 45}, {L1 + Shape, 5}, {L1 + Sync, 9}, {L2 + Shape, 5}, {L2 + Sync, 7}},
            {mod(0, SrcLfo1, kDestPitch, 50), mod(1, SrcLfo2, Cutoff, 25), mod(2, SrcLfo1, A + Pan, 60), mod(3, SrcMacro1, A + WarpAmt, 60)})},
    };
    return list;
}

} // namespace wave
