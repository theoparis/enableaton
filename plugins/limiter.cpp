// Look-ahead peak limiter.
#include "common/plugin.h"
using namespace ep;

enum { Drive, Ceiling, Release };
static const ParamDef kDefs[] = {
    {"Gain", "dB", -12, 24, 0}, {"Ceiling", "dB", -24, 0, -.3f}, {"Release", "ms", 5, 1000, 120, ParamDef::Exp},
};
static constexpr int kMaxLook = 512;

class Limiter final : public Plugin {
public:
    Limiter() : Plugin(kDefs, false) {}
    void prepare() override { look = std::clamp(int(sr * .002f), 1, kMaxLook); buf = {}; need.fill(1); pos = 0; gain = 1; }
    uint32 PLUGIN_API getLatencySamples() override {
        return uint32(std::clamp(int((processSetup.sampleRate > 0 ? processSetup.sampleRate : 48000) * .002), 1, kMaxLook));
    }
    void render(float* L, float* R, int n) override {
        float dr = std::pow(10.f, p(Drive) / 20), ceil = std::pow(10.f, p(Ceiling) / 20);
        float rel = 1 - std::exp(-1 / (p(Release) * .001f * sr)), att = 1 - std::exp(-5.f / float(look));
        for (int i = 0; i < n; ++i) {
            float l = L[i] * dr, r = R[i] * dr, pk = std::max(std::fabs(l), std::fabs(r));
            size_t w = size_t(pos % look);
            float ol = buf[0][w], orr = buf[1][w];
            buf[0][w] = l; buf[1][w] = r; need[w] = pk > ceil ? ceil / pk : 1;
            ++pos;
            float t = *std::min_element(need.begin(), need.begin() + look);
            gain += (t - gain) * (t < gain ? att : rel);
            L[i] = std::clamp(ol * gain, -ceil, ceil); R[i] = std::clamp(orr * gain, -ceil, ceil);
        }
    }
private:
    std::array<std::array<float, kMaxLook>, 2> buf{};
    std::array<float, kMaxLook> need{};
    int look = 96;
    uint32_t pos = 0;
    float gain = 1;
};
EP_PLUGIN(Limiter, "Enable Limiter", "Fx|Dynamics", 0xE1A10006, 0x454E4142, 0x4C450001, 0x4C494D54)
