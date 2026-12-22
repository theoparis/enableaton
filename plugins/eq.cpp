// Three-band equaliser. The mixer's track EQ panel drives an instance of this.
#include "common/plugin.h"
using namespace ep;

static const ParamDef kDefs[] = {
    {"Low Gain", "dB", -18, 18, 0},  {"Low Freq", "Hz", 20, 1000, 110, ParamDef::Exp},     {"Low Q", "", .3f, 4, .7f, ParamDef::Exp},
    {"Mid Gain", "dB", -18, 18, 0},  {"Mid Freq", "Hz", 100, 10000, 1000, ParamDef::Exp},  {"Mid Q", "", .3f, 8, .9f, ParamDef::Exp},
    {"High Gain", "dB", -18, 18, 0}, {"High Freq", "Hz", 1000, 20000, 6000, ParamDef::Exp}, {"High Q", "", .3f, 4, .7f, ParamDef::Exp},
};

class EQ final : public Plugin {
public:
    EQ() : Plugin(kDefs, false) {}
    void prepare() override { f = {}; last.clear(); }
    void update() override {
        if (vals == last) return;
        last = vals; // same size after the first block, so no allocation
        for (int b = 0; b < 3; ++b) {
            float A = std::pow(10.f, p(size_t(b * 3)) / 40), w = 2 * kPi * std::min(p(size_t(b * 3 + 1)), sr * .45f) / sr;
            float c = std::cos(w), al = std::sin(w) / (2 * p(size_t(b * 3 + 2))), s = 2 * std::sqrt(A) * al;
            if (b == 0) f[0].set(A * ((A + 1) - (A - 1) * c + s), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - s),
                                 (A + 1) + (A - 1) * c + s, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - s);
            if (b == 1) f[1].set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
            if (b == 2) f[2].set(A * ((A + 1) + (A - 1) * c + s), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - s),
                                 (A + 1) - (A - 1) * c + s, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - s);
        }
    }
    void render(float* L, float* R, int n) override {
        for (auto& q : f)
            for (int i = 0; i < n; ++i) { L[i] = q.run(L[i], 0); R[i] = q.run(R[i], 1); }
    }
private:
    std::array<Biquad, 3> f{};
    std::vector<float> last;
};
EP_PLUGIN(EQ, "Enable EQ", "Fx|EQ", 0xE1A10003, 0x454E4142, 0x4C450001, 0x45513033)
