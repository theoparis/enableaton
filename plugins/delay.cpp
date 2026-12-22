// Tempo-synced ping-pong delay.
#include "common/plugin.h"
using namespace ep;

static const char* const kTimes[] = {"1/16", "1/8T", "1/8", "1/8D", "1/4", "1/4D", "1/2"};
static constexpr float kBeats[] = {.25f, 1 / 3.f, .5f, .75f, 1, 1.5f, 2};
enum { Time, Feedback, Damp, Width, Wet, Dry };
static const ParamDef kDefs[] = {
    {"Time", "", 0, 6, 3, ParamDef::List, kTimes}, {"Feedback", "", 0, .95f, .4f}, {"Damp", "Hz", 400, 16000, 4500, ParamDef::Exp},
    {"Ping-pong", "", 0, 1, .8f}, {"Wet", "", 0, 1, .3f}, {"Dry", "", 0, 1, 1},
};

class Delay final : public Plugin {
public:
    Delay() : Plugin(kDefs, false) {}
    void prepare() override { for (auto& b : buf) b.assign(size_t(sr * 6), 0.f); pos = 0; cur = 0; lp = {}; }
    uint32 PLUGIN_API getTailSamples() override { return uint32(sr * 8); }
    void render(float* L, float* R, int n) override {
        size_t N = buf[0].size();
        float target = std::min(kBeats[size_t(p(Time))] * 60 / bpm * sr, float(N - 4));
        if (cur == 0) cur = target;
        float fb = p(Feedback), k = 1 - std::exp(-2 * kPi * p(Damp) / sr), w = p(Width), wet = p(Wet), dry = p(Dry);
        for (int i = 0; i < n; ++i) {
            cur += (target - cur) * .0005f;
            float rp = float(pos) - cur; if (rp < 0) rp += float(N);
            size_t a = size_t(rp) % N, b = (a + 1) % N; float fr = rp - std::floor(rp), o[2];
            for (size_t c = 0; c < 2; ++c) {
                float x = buf[c][a] + (buf[c][b] - buf[c][a]) * fr;
                o[c] = lp[c] += (x - lp[c]) * k;
            }
            float m = (L[i] + R[i]) * .5f;
            buf[0][pos] = L[i] * (1 - w) + m * w + fb * (o[0] * (1 - w) + o[1] * w);
            buf[1][pos] = R[i] * (1 - w) + fb * (o[1] * (1 - w) + o[0] * w);
            pos = (pos + 1) % N;
            L[i] = L[i] * dry + o[0] * wet; R[i] = R[i] * dry + o[1] * wet;
        }
    }
private:
    std::array<std::vector<float>, 2> buf;
    std::array<float, 2> lp{};
    size_t pos = 0;
    float cur = 0;
};
EP_PLUGIN(Delay, "Enable Delay", "Fx|Delay", 0xE1A10004, 0x454E4142, 0x4C450001, 0x444C4159)
