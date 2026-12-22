// Eight-line feedback delay network reverb.
#include "common/plugin.h"
using namespace ep;

enum { Size, Decay, Damp, PreDelay, LowCut, Wet, Dry };
static const ParamDef kDefs[] = {
    {"Size", "", .3f, 1.5f, .9f}, {"Decay", "s", .2f, 12, 2.2f, ParamDef::Exp}, {"Damp", "Hz", 800, 16000, 5500, ParamDef::Exp},
    {"Pre-delay", "ms", 0, 120, 15}, {"Low Cut", "Hz", 20, 1000, 180, ParamDef::Exp}, {"Wet", "", 0, 1, .25f}, {"Dry", "", 0, 1, 1},
};

class Reverb final : public Plugin {
public:
    Reverb() : Plugin(kDefs, false) {}
    void prepare() override {
        for (auto& b : line) b.assign(size_t(sr * .12f), 0.f);
        pre.assign(size_t(sr * .13f), 0.f);
        lp = {}; hp = {}; pos = 0; ppos = 0;
    }
    uint32 PLUGIN_API getTailSamples() override { return uint32(sr * 12); }
    void render(float* L, float* R, int n) override {
        static constexpr float ms[8] = {31.7f, 37.1f, 41.9f, 47.3f, 53.9f, 59.3f, 67.1f, 73.7f};
        size_t N = line[0].size(); std::array<size_t, 8> len; std::array<float, 8> g;
        for (size_t j = 0; j < 8; ++j) {
            len[j] = std::min(N - 1, size_t(ms[j] * p(Size) * sr / 1000));
            g[j] = std::pow(10.f, -3 * float(len[j]) / (p(Decay) * sr));
        }
        float k = 1 - std::exp(-2 * kPi * p(Damp) / sr), h = 1 - std::exp(-2 * kPi * p(LowCut) / sr), wet = p(Wet), dry = p(Dry);
        size_t pd = std::min(pre.size() - 1, size_t(p(PreDelay) * sr / 1000));
        for (int i = 0; i < n; ++i) {
            pre[ppos] = (L[i] + R[i]) * .35f;
            float in = pre[(ppos + pre.size() - pd) % pre.size()];
            ppos = (ppos + 1) % pre.size();
            std::array<float, 8> o; float sum = 0;
            for (size_t j = 0; j < 8; ++j) {
                float x = line[j][(pos + N - len[j]) % N];
                lp[j] += (x - lp[j]) * k;
                sum += o[j] = lp[j] * g[j];
            }
            for (size_t j = 0; j < 8; ++j) line[j][pos] = (j & 1 ? -in : in) + o[j] - sum * .25f; // Householder
            pos = (pos + 1) % N;
            float w[2] = {o[0] + o[2] + o[4] + o[6], o[1] + o[3] + o[5] + o[7]};
            for (size_t c = 0; c < 2; ++c) { hp[c] += (w[c] - hp[c]) * h; w[c] -= hp[c]; }
            L[i] = L[i] * dry + w[0] * wet; R[i] = R[i] * dry + w[1] * wet;
        }
    }
private:
    std::array<std::vector<float>, 8> line;
    std::vector<float> pre;
    std::array<float, 8> lp{};
    std::array<float, 2> hp{};
    size_t pos = 0, ppos = 0;
};
EP_PLUGIN(Reverb, "Enable Reverb", "Fx|Reverb", 0xE1A10005, 0x454E4142, 0x4C450001, 0x52564252)
