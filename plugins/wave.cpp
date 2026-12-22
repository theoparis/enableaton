// Wavetable polysynth: two morphing oscillators, sub, noise, filter and a modulation matrix.
#include "common/plugin.h"
#include "common/wave.h"
#include <complex>
using namespace ep;
namespace w = wave;

#define OSC(N, ON, LVL)                                                                                  \
    {N " On", "", 0, 1, ON, ParamDef::List, w::kOnOff}, {N " Table", "", 0, 11, 0, ParamDef::List, w::kTables}, \
    {N " Octave", "oct", -4, 4, 0, ParamDef::Step}, {N " Semi", "st", -12, 12, 0, ParamDef::Step},       \
    {N " Fine", "ct", -100, 100, 0}, {N " Position", "%", 0, 100, 0},                                    \
    {N " Unison", "voices", 1, 8, 1, ParamDef::Step}, {N " Detune", "ct", 0, 100, 15},                   \
    {N " Blend", "%", 0, 100, 75}, {N " Width", "%", 0, 100, 80},                                        \
    {N " Warp Mode", "", 0, 6, 0, ParamDef::List, w::kWarps}, {N " Warp", "%", 0, 100, 0},               \
    {N " Phase", "deg", 0, 360, 0}, {N " Phase Rand", "%", 0, 100, 100},                                 \
    {N " Pan", "%", -100, 100, 0}, {N " Level", "%", 0, 100, LVL},                                       \
    {N " To Filter", "", 0, 1, 1, ParamDef::List, w::kOnOff}
#define ENV(N, A, D, S, R)                                                                               \
    {N " Attack", "s", .001f, 10, A, ParamDef::Exp}, {N " Hold", "s", 0, 2, 0},                          \
    {N " Decay", "s", .01f, 10, D, ParamDef::Exp}, {N " Sustain", "%", 0, 100, S},                       \
    {N " Release", "s", .005f, 10, R, ParamDef::Exp}
#define LFO(N, HZ)                                                                                       \
    {N " Shape", "", 0, 6, 0, ParamDef::List, w::kLfoShapes}, {N " Sync", "", 0, 11, 0, ParamDef::List, w::kSyncs}, \
    {N " Rate", "Hz", .02f, 30, HZ, ParamDef::Exp}, {N " Trigger", "", 0, 2, 0, ParamDef::List, w::kTrigs}, \
    {N " Rise", "s", 0, 4, 0}
#define MOD(N)                                                                                           \
    {"Mod " N " Source", "", 0, 0, 0, ParamDef::List, w::kSourceNames}, {"Mod " N " Target", "", 0, 0, 0, ParamDef::List, kDestNames}, \
    {"Mod " N " Amount", "%", -100, 100, 0}

static constexpr auto kDestNames = [] {
    std::array<const char*, std::size(w::kDests)> a{};
    for (size_t i = 0; i < a.size(); ++i) a[i] = w::kDests[i].name;
    return a;
}();

static const ParamDef kDefs[] = {
    OSC("A", 1, 75), OSC("B", 0, 75),
    {"Sub On", "", 0, 1, 0, ParamDef::List, w::kOnOff}, {"Sub Shape", "", 0, 3, 0, ParamDef::List, w::kSubShapes},
    {"Sub Octave", "oct", -4, 0, -1, ParamDef::Step}, {"Sub Level", "%", 0, 100, 60}, {"Sub To Filter", "", 0, 1, 1, ParamDef::List, w::kOnOff},
    {"Noise On", "", 0, 1, 0, ParamDef::List, w::kOnOff}, {"Noise Color", "%", 0, 100, 100}, {"Noise Level", "%", 0, 100, 25}, {"Noise To Filter", "", 0, 1, 1, ParamDef::List, w::kOnOff},
    {"Filter On", "", 0, 1, 1, ParamDef::List, w::kOnOff}, {"Filter Type", "", 0, 5, 0, ParamDef::List, w::kFilters},
    {"Cutoff", "Hz", 20, 20000, 20000, ParamDef::Exp}, {"Resonance", "%", 0, 100, 10}, {"Drive", "%", 0, 100, 0}, {"Key Track", "%", 0, 100, 0},
    {"Filter Env", "oct", -8, 8, 0}, {"Filter Mix", "%", 0, 100, 100},
    ENV("Env 1", .003f, .5f, 80, .15f), ENV("Env 2", .001f, .4f, 0, .2f),
    LFO("LFO 1", 2), LFO("LFO 2", .5f),
    MOD("1"), MOD("2"), MOD("3"), MOD("4"), MOD("5"), MOD("6"), MOD("7"), MOD("8"),
    {"Macro 1", "%", 0, 100, 0}, {"Macro 2", "%", 0, 100, 0}, {"Macro 3", "%", 0, 100, 0}, {"Macro 4", "%", 0, 100, 0},
    {"Voice Mode", "", 0, 2, 0, ParamDef::List, w::kModes}, {"Glide", "s", 0, 1, 0}, {"Master", "%", 0, 100, 70},
};
static_assert(std::size(kDefs) == w::kParams && std::size(w::kTables) == 12 && std::size(w::kWarps) == 7);

// Every frame at ten bandwidths, one octave apart, so high notes do not alias.
inline constexpr int kSize = 2048, kLevels = 10, kTop = 512; // samples, bandwidths, harmonics at level 0
constexpr int levelSize(int level) { return level < 3 ? kSize : std::max(256, kSize >> (level - 2)); }

class Tables {
public:
    static const Tables& get() { static const Tables t; return t; }
    const float* data(int table, int level, int frame) const {
        return mem.data() + size_t(table * w::kFrames + frame) * kStride + start[size_t(level)];
    }
private:
    static constexpr size_t kStride = [] { size_t n = 0; for (int l = 0; l < kLevels; ++l) n += size_t(levelSize(l)) + 1; return n; }();
    using C = std::complex<float>;
    static void fft(std::span<C> a, bool inverse) {
        size_t n = a.size();
        for (size_t i = 1, j = 0; i < n; ++i) {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            if (i < (j ^= bit)) std::swap(a[i], a[j]);
        }
        for (size_t len = 2; len <= n; len <<= 1) {
            std::complex<double> step = std::polar(1., (inverse ? 2 : -2) * std::numbers::pi / double(len)), r = 1;
            for (size_t k = 0; k < len / 2; ++k, r *= step)
                for (size_t i = k; i < n; i += len) {
                    C u = a[i], v = a[i + len / 2] * C(r);
                    a[i] = u + v;
                    a[i + len / 2] = u - v;
                }
        }
    }
    Tables() : mem(std::size(w::kTables) * w::kFrames * kStride) {
        size_t at = 0;
        for (int l = 0; l < kLevels; ++l) { start[size_t(l)] = at; at += size_t(levelSize(l)) + 1; }
        std::vector<float> raw(kSize);
        std::vector<C> spec(kSize), tmp(kSize);
        for (int t = 0; t < int(std::size(w::kTables)); ++t)
            for (int f = 0; f < w::kFrames; ++f) {
                w::frame(t, float(f) / (w::kFrames - 1), raw);
                std::copy(raw.begin(), raw.end(), spec.begin());
                fft(spec, false);
                for (int l = 0; l < kLevels; ++l) {
                    size_t n = size_t(levelSize(l));
                    std::span<C> x(tmp.data(), n);
                    std::ranges::fill(x, C{});
                    for (size_t h = 1; h <= size_t(kTop >> l); ++h) { x[h] = spec[h]; x[n - h] = std::conj(spec[h]); }
                    fft(x, true);
                    float* out = const_cast<float*>(data(t, l, f));
                    for (size_t i = 0; i < n; ++i) out[i] = x[i].real() / kSize;
                    out[n] = out[0];
                }
            }
    }
    std::vector<float> mem;
    std::array<size_t, kLevels> start{};
};

struct EnvRates { float attack, hold, decay, sustain, release; };
struct Envelope {
    float v = 0, held = 0;
    int stage = 0; // attack, hold, decay
    void step(const EnvRates& r, bool gate) {
        if (!gate) { v *= r.release; return; }
        switch (stage) {
        case 0: if ((v += r.attack) >= 1) { v = 1; stage = 1; held = 0; } break;
        case 1: if ((held += 1) >= r.hold) stage = 2; break;
        default: v = r.sustain + (v - r.sustain) * r.decay;
        }
    }
};

// Moves to its target over one control block.
struct Ramp {
    float v = 0, d = 0;
    void to(float target, int n, bool snap) { if (snap) v = target; d = (target - v) / float(n); }
    float next() { return v += d; }
};

inline constexpr int kUnison = 8, kChunk = 16;

struct OscState {
    std::array<float, kUnison> ph{}, dt{};
    std::array<Ramp, kUnison> l{}, r{};
    Ramp pos, warp;
    float last = 0; // previous sample, for FM
    // fixed over a control block
    bool on = false, filtered = true;
    int count = 1, table = 0, mode = 0, level = 0;
};

struct Voice {
    int key = -1, id = -1;
    bool on = false, gate = false, fresh = true;
    uint64_t age = 0;
    float vel = 0, pitch = 0, target = 0, rnd = 0;
    Envelope amp, mod;
    std::array<float, 2> lph{}, lt{};
    std::array<uint32_t, 2> cycle{};
    std::array<OscState, 2> osc{};
    float sub = 0, nz[2]{};
    Ramp subG, noiseG, cut, drive, fmix;
    SVF flt[2][2]{}; // channel, stage
};

class Wave final : public Plugin {
public:
    Wave() : Plugin(kDefs, true) {}

    tresult PLUGIN_API initialize(FUnknown* ctx) override {
        Tables::get(); // built here, never on the audio thread
        return Plugin::initialize(ctx);
    }
    void prepare() override {
        voices = {};
        heldCount = 0;
        lastPitch = -1;
        smooth = vals;
        tables = &Tables::get();
    }

    void noteOn(int key, float vel, float tune, int id) override {
        int mode = list(w::Mode);
        float target = float(key) + tune;
        if (mode != 0) {
            if (heldCount == held.size()) { std::shift_left(held.begin(), held.end(), 1); --heldCount; }
            held[heldCount++] = {key, id, target};
            auto& v = voices[0];
            if (mode == 2 && v.on && v.gate) { v.key = key; v.id = id; v.target = lastPitch = target; return; }
            start(v, key, vel, target, id, v.on);
            return;
        }
        // A free voice, else the oldest released one, else the oldest.
        Voice* v = nullptr;
        for (auto& c : voices) {
            if (!c.on) { v = &c; break; }
            if (!v || std::pair(c.gate, c.age) < std::pair(v->gate, v->age)) v = &c;
        }
        start(*v, key, vel, target, id, false);
    }
    void noteOff(int key, int id) override {
        for (size_t i = 0; i < heldCount; ++i)
            if (id >= 0 ? held[i].id == id : held[i].key == key) {
                std::shift_left(held.begin() + long(i), held.begin() + long(heldCount), 1);
                --heldCount;
                break;
            }
        for (auto& v : voices) {
            if (!v.on || !v.gate || !(id >= 0 ? v.id == id : v.key == key)) continue;
            if (&v == &voices[0] && list(w::Mode) != 0 && heldCount) { // fall back to the note still held
                auto& h = held[heldCount - 1];
                v.key = h.key; v.id = h.id; v.target = lastPitch = h.pitch;
            } else v.gate = false;
        }
    }

    void render(float* L, float* R, int n) override {
        for (int at = 0; at < n; at += kChunk) chunk(L + at, R + at, std::min(kChunk, n - at));
    }

private:
    int list(int id) const { return int(p(size_t(id))); }

    void start(Voice& v, int key, float vel, float target, int id, bool keepPitch) {
        bool stolen = v.on; // carries on from its current level and phase, so there is no click
        float from = keepPitch ? v.pitch : p(w::Glide) > 0 && lastPitch >= 0 ? lastPitch : target;
        if (!stolen) {
            v = Voice{};
            for (size_t o = 0; o < 2; ++o) {
                size_t base = o ? w::OscB : w::OscA;
                for (float& ph : v.osc[o].ph) ph = w::frac(vals[base + w::Phase] + vals[base + w::Rand] * (noise() * .5f + .5f));
            }
        }
        v.key = key; v.id = id; v.vel = vel; v.target = lastPitch = target; v.pitch = from;
        v.on = v.gate = true;
        v.age = ++clock;
        v.rnd = noise();
        v.amp.stage = v.mod.stage = 0;
        v.lph = {}; v.lt = {};
        v.cycle = {uint32_t(clock) * 977, uint32_t(clock) * 1511};
    }

    float lfoHz(int base) const {
        int s = list(base + w::Sync);
        return s ? bpm / 60 / w::kSyncBeats[s] : p(size_t(base + w::Rate));
    }

    void chunk(float* L, float* R, int n) {
        float glideTo = 1 - std::exp(-float(n) / (.005f * sr));
        for (size_t i = 0; i < smooth.size(); ++i) smooth[i] += (vals[i] - smooth[i]) * glideTo;
        for (size_t i = 0; i < 2; ++i) {
            freePh[i] += lfoHz(i ? w::Lfo2 : w::Lfo1) * float(n) / sr;
            freeCycle[i] += uint32_t(freePh[i]);
            freePh[i] = w::frac(freePh[i]);
        }
        auto rates = [&](size_t b) {
            return EnvRates{1 / (p(b + w::Attack) * sr), p(b + w::Hold) * sr, std::exp(-4 / (p(b + w::Decay) * sr)), vals[b + w::Sustain], std::exp(-5 / (p(b + w::Release) * sr))};
        };
        env[0] = rates(w::Env1);
        env[1] = rates(w::Env2);
        for (auto& v : voices) if (v.on) voice(v, L, R, n);
    }

    void voice(Voice& v, float* L, float* R, int n) {
        // --- control rate: modulation sources, then every target it reaches ---
        for (int i = 0; i < n; ++i) v.mod.step(env[1], v.gate);
        float gl = p(w::Glide);
        v.pitch += (v.target - v.pitch) * (gl > .001f ? 1 - std::exp(-4 * float(n) / (gl * sr)) : 1);

        std::array<float, w::kSources> src{};
        src[w::SrcEnv1] = v.amp.v;
        src[w::SrcEnv2] = v.mod.v;
        for (size_t i = 0; i < 2; ++i) {
            int b = i ? w::Lfo2 : w::Lfo1, trig = list(b + w::Trig);
            float ph = v.lph[i];
            uint32_t cyc = v.cycle[i];
            if (trig == 1) { ph = freePh[i]; cyc = freeCycle[i]; }
            else {
                v.lph[i] += lfoHz(b) * float(n) / sr;
                if (trig == 2) v.lph[i] = std::min(v.lph[i], .9999f);
                else if (v.lph[i] >= 1) { v.cycle[i] += uint32_t(v.lph[i]); v.lph[i] = w::frac(v.lph[i]); }
            }
            float rise = p(size_t(b + w::Rise));
            v.lt[i] += float(n) / sr;
            src[size_t(w::SrcLfo1) + i] = w::lfo(list(b + w::Shape), ph, cyc) * (rise > 0 ? std::min(1.f, v.lt[i] / rise) : 1);
        }
        src[w::SrcVelocity] = v.vel;
        src[w::SrcNote] = (v.pitch - 60) / 60;
        src[w::SrcRandom] = v.rnd;
        for (size_t i = 0; i < size_t(w::kMacros); ++i) src[size_t(w::SrcMacro1) + i] = smooth[w::Macro1 + i];

        std::array<float, w::kParams> mod{};
        float bend = 0;
        for (size_t i = 0; i < size_t(w::kMods); ++i) {
            size_t b = w::Mod1 + i * w::kModParams;
            int s = list(int(b) + w::Source), d = w::kDests[list(int(b) + w::Dest)].param;
            if (s == w::SrcNone || d == w::kDestNone) continue;
            float a = src[size_t(s)] * (smooth[b + w::Amount] * 2 - 1);
            if (d == w::kDestPitch) bend += a * w::kPitchRange;
            else mod[size_t(d)] += a;
        }
        auto norm = [&](size_t i) { return std::clamp(smooth[i] + mod[i], 0.f, 1.f); };
        auto plain = [&](size_t i) { return defs[i].toPlain(norm(i)); };
        auto cycles = [&](float key) { return std::min(.45f, 440 * std::exp2((key - 69) / 12) / sr); };
        bool snap = v.fresh;
        v.fresh = false;

        for (size_t oi = 0; oi < 2; ++oi) {
            auto& o = v.osc[oi];
            size_t b = oi ? w::OscB : w::OscA;
            bool was = o.on;
            o.on = list(int(b) + w::On);
            if (!o.on) { o.last = 0; continue; }
            bool jump = snap || !was;
            int count = list(int(b) + w::Unison);
            o.table = list(int(b) + w::Table);
            o.mode = list(int(b) + w::Warp);
            o.filtered = list(int(b) + w::Route);
            float key = v.pitch + bend + p(b + w::Oct) * 12 + p(b + w::Semi) + plain(b + w::Fine) / 100;
            float det = plain(b + w::Detune) / 100, blend = norm(b + w::Blend), width = norm(b + w::Width);
            float pan = norm(b + w::Pan) * 2 - 1, level = norm(b + w::Level), warp = norm(b + w::WarpAmt);
            std::array<float, kUnison> amp{};
            float power = 0, fastest = 0;
            for (int u = 0; u < count; ++u) {
                float x = count == 1 ? 0 : 2 * float(u) / float(count - 1) - 1;
                float a = amp[size_t(u)] = 1 - (1 - blend) * .92f * std::fabs(x);
                power += a * a;
                fastest = std::max(fastest, o.dt[size_t(u)] = cycles(key + x * det));
            }
            for (int u = 0; u < count; ++u) {
                float x = count == 1 ? 0 : 2 * float(u) / float(count - 1) - 1;
                if (u & 1) x = -x; // keep both sides equally sharp and flat
                float a = (std::clamp(pan + x * width, -1.f, 1.f) + 1) * kPi / 4, g = level * amp[size_t(u)] / std::sqrt(power) * std::numbers::sqrt2_v<float>;
                bool fresh = jump || u >= o.count;
                o.l[size_t(u)].to(g * std::cos(a), n, fresh);
                o.r[size_t(u)].to(g * std::sin(a), n, fresh);
            }
            o.count = count;
            o.pos.to(norm(b + w::Pos) * (w::kFrames - 1), n, jump);
            o.warp.to(warp, n, jump);
            // Lets the top harmonics fold down as far as ~16 kHz rather than dulling the octave below.
            float need = float(kTop) * fastest * w::warpSlope(o.mode, warp) / .66f;
            o.level = std::clamp(int(std::ceil(std::log2(std::max(need, 1e-3f)))), 0, kLevels - 1);
        }

        bool subOn = list(w::SubOn), subF = list(w::SubRoute), nzOn = list(w::NoiseOn), nzF = list(w::NoiseRoute);
        float subDt = cycles(v.pitch + bend + 12 * p(w::SubOct));
        v.subG.to(subOn ? norm(w::SubLevel) : 0, n, snap);
        v.noiseG.to(nzOn ? norm(w::NoiseLevel) : 0, n, snap);
        int subLevel = std::clamp(int(std::ceil(std::log2(std::max(1e-3f, float(kTop) * subDt / .66f)))), 0, kLevels - 1), subN = levelSize(subLevel);
        const float* subT = tables->data(0, subLevel, list(w::SubShape) * 10);
        float color = norm(w::NoiseColor), nzK = .01f + .99f * color * color * color;

        bool fltOn = list(w::FltOn);
        int type = list(w::FltType);
        bool steep = type == 1 || type == 3;
        float hz = plain(w::Cutoff) * std::exp2(p(w::FltEnv) * v.mod.v + vals[w::KeyTrack] * (v.pitch - 60) / 12);
        v.cut.to(std::tan(kPi * std::clamp(hz, 16.f, sr * .45f) / sr), n, snap);
        v.drive.to(norm(w::Drive), n, snap);
        v.fmix.to(fltOn ? norm(w::FltMix) : 0, n, snap);
        float res = norm(w::Reso), k = 2 - 1.95f * res, trim = 1 / (1 + .6f * res);
        float gain = v.vel * smooth[w::Master] * .4f;
        auto pick = [&](const SVF& f) { return type < 2 ? f.lp : type < 4 ? f.hp : type == 4 ? f.bp : f.lp + f.hp; };

        // --- audio rate ---
        for (int i = 0; i < n; ++i) {
            v.amp.step(env[0], v.gate);
            if (!v.gate && v.amp.v < 1e-4f) { v.on = false; return; }
            float wet[2]{}, dry[2]{}, prev[2] = {v.osc[1].last, v.osc[0].last};
            for (size_t oi = 0; oi < 2; ++oi) {
                auto& o = v.osc[oi];
                if (!o.on) continue;
                float pos = std::clamp(o.pos.next(), 0.f, float(w::kFrames - 1)), wa = std::clamp(o.warp.next(), 0.f, 1.f), l = 0, r = 0, sum = 0;
                int f = std::min(int(pos), w::kFrames - 2), size = levelSize(o.level);
                float mix = pos - float(f);
                const float *a = tables->data(o.table, o.level, f), *b = tables->data(o.table, o.level, f + 1);
                float fm = o.mode == w::WarpFM ? prev[oi] * wa * wa * 2 : 0;
                for (size_t u = 0; u < size_t(o.count); ++u) {
                    float t = o.ph[u];
                    o.ph[u] = t + o.dt[u] < 1 ? t + o.dt[u] : t + o.dt[u] - 1;
                    if (o.mode == w::WarpFM) t = w::frac(t + fm);
                    else if (o.mode != w::WarpOff) t = w::warpPhase(o.mode, t, wa);
                    float x = t * float(size);
                    int j = std::min(int(x), size - 1);
                    float q = x - float(j), y0 = a[j] + (a[j + 1] - a[j]) * q, y1 = b[j] + (b[j + 1] - b[j]) * q, y = y0 + (y1 - y0) * mix;
                    if (o.mode == w::WarpFold) y = w::fold(y, wa);
                    sum += y;
                    l += y * o.l[u].next();
                    r += y * o.r[u].next();
                }
                o.last = sum / float(o.count);
                float* bus = o.filtered ? wet : dry;
                bus[0] += l;
                bus[1] += r;
            }
            if (float g = v.subG.next(); g > 1e-5f) {
                float x = v.sub * float(subN);
                int j = std::min(int(x), subN - 1);
                float y = (subT[j] + (subT[j + 1] - subT[j]) * (x - float(j))) * g;
                float* bus = subF ? wet : dry;
                bus[0] += y;
                bus[1] += y;
            }
            v.sub = w::frac(v.sub + subDt);
            if (float g = v.noiseG.next(); g > 1e-5f)
                for (int c = 0; c < 2; ++c) {
                    v.nz[c] += (noise() - v.nz[c]) * nzK;
                    (nzF ? wet : dry)[c] += v.nz[c] * g / std::sqrt(nzK);
                }
            float g = v.cut.next(), dr = v.drive.next(), fm = v.fmix.next();
            if (fm > 1e-5f) {
                float push = 1 + 11 * dr * dr, blend = std::min(1.f, dr * 8), down = 1 / std::sqrt(push);
                for (int c = 0; c < 2; ++c) {
                    float x = wet[c];
                    if (dr > 1e-5f) x += (std::tanh(x * push) * down - x) * blend;
                    auto& s = v.flt[c];
                    s[0].run(x, g, steep ? 1.85f : k);
                    float y = pick(s[0]);
                    if (steep) { s[1].run(y, g, k); y = pick(s[1]); }
                    wet[c] += (y * trim - wet[c]) * fm;
                }
            }
            L[i] += (wet[0] + dry[0]) * v.amp.v * gain;
            R[i] += (wet[1] + dry[1]) * v.amp.v * gain;
        }
    }

    struct Held { int key, id; float pitch; };
    const Tables* tables = nullptr;
    std::array<Voice, 16> voices{};
    std::array<Held, 32> held{}; // mono modes, oldest first
    size_t heldCount = 0;
    std::vector<float> smooth;
    std::array<EnvRates, 2> env{};
    std::array<float, 2> freePh{};
    std::array<uint32_t, 2> freeCycle{};
    float lastPitch = -1;
    uint64_t clock = 0;
    Noise noise;
};
EP_PLUGIN(Wave, "Enable Wave", "Instrument|Synth", 0xE1A10007, 0x454E4142, 0x4C450007, 0x57415645)
