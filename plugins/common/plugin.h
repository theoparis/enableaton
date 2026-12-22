// Tiny framework for the bundled plugins: a parameter table plus a render callback.
#pragma once
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <span>
#include <vector>

namespace ep {
using namespace Steinberg;
using namespace Steinberg::Vst;

inline constexpr float kPi = std::numbers::pi_v<float>;

struct ParamDef {
    const char* name;
    const char* unit;
    float min, max, def;
    enum Curve { Lin, Exp, List, Step } curve = Lin; // Step: whole numbers from min to max
    std::span<const char* const> items = {}; // for List

    float toPlain(double n) const {
        n = std::clamp(n, 0.0, 1.0);
        if (curve == List) return std::min(float(items.size() - 1), std::floor(float(n) * float(items.size())));
        if (curve == Step) return min + std::min(max - min, std::floor(float(n) * (max - min + 1)));
        if (curve == Exp) return min * std::pow(max / min, float(n));
        return min + (max - min) * float(n);
    }
    double toNorm(float v) const {
        if (curve == List) return items.size() < 2 ? 0 : v / double(items.size() - 1);
        if (curve == Exp) return std::log(v / min) / std::log(max / min);
        return (v - min) / (max - min);
    }
};

class TableParam : public Parameter {
public:
    TableParam(const ParamDef& d, ParamID id) : def(d) {
        UString(info.title, 128).fromAscii(d.name);
        UString(info.units, 128).fromAscii(d.unit);
        info.id = id;
        info.stepCount = d.curve == ParamDef::List ? int32(d.items.size()) - 1 : d.curve == ParamDef::Step ? int32(d.max - d.min) : 0;
        info.defaultNormalizedValue = valueNormalized = d.toNorm(d.def);
        info.flags = ParameterInfo::kCanAutomate | (d.curve == ParamDef::List ? ParameterInfo::kIsList : 0);
    }
    void toString(ParamValue n, String128 out) const override {
        char b[64];
        float v = def.toPlain(n);
        if (def.curve == ParamDef::List) std::snprintf(b, sizeof b, "%s", def.items[size_t(v)]);
        else if (def.curve == ParamDef::Step) std::snprintf(b, sizeof b, def.min < 0 ? "%+d" : "%d", int(v));
        else std::snprintf(b, sizeof b, std::fabs(v) >= 100 ? "%.0f" : std::fabs(v) >= 10 ? "%.1f" : "%.2f", v);
        UString(out, 128).fromAscii(b);
    }
    ParamValue toPlain(ParamValue n) const override { return def.toPlain(n); }
    ParamValue toNormalized(ParamValue v) const override { return def.toNorm(float(v)); }
private:
    const ParamDef& def;
};

class Plugin : public SingleComponentEffect {
public:
    Plugin(std::span<const ParamDef> defs, bool instrument) : defs(defs), instrument(instrument), vals(defs.size()) {
        for (size_t i = 0; i < defs.size(); ++i) vals[i] = float(defs[i].toNorm(defs[i].def));
    }

    tresult PLUGIN_API initialize(FUnknown* ctx) override {
        if (auto r = SingleComponentEffect::initialize(ctx); r != kResultOk) return r;
        if (instrument) addEventInput(STR16("Notes"), 1);
        else addAudioInput(STR16("In"), SpeakerArr::kStereo);
        addAudioOutput(STR16("Out"), SpeakerArr::kStereo);
        for (size_t i = 0; i < defs.size(); ++i) parameters.addParameter(new TableParam(defs[i], ParamID(i)));
        return kResultOk;
    }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement* in, int32 ni, SpeakerArrangement* out, int32 no) override {
        if (ni != (instrument ? 0 : 1) || no != 1 || out[0] != SpeakerArr::kStereo) return kResultFalse;
        if (ni && in[0] != SpeakerArr::kStereo) return kResultFalse;
        return kResultTrue;
    }
    tresult PLUGIN_API setActive(TBool on) override {
        if (on) { sr = float(processSetup.sampleRate > 0 ? processSetup.sampleRate : 48000); prepare(); }
        return kResultOk;
    }
    // Same object is processor and controller, so a UI edit reaches both.
    tresult PLUGIN_API setState(IBStream* s) override {
        if (!s) return kInvalidArgument;
        for (size_t i = 0; i < defs.size(); ++i) {
            float v; int32 got = 0;
            if (s->read(&v, sizeof v, &got) != kResultOk || got != int32(sizeof v)) break;
            vals[i] = v = std::isfinite(v) ? std::clamp(v, 0.f, 1.f) : 0.f;
            setParamNormalized(ParamID(i), v);
        }
        return kResultOk;
    }
    tresult PLUGIN_API getState(IBStream* s) override {
        if (!s) return kInvalidArgument;
        for (size_t i = 0; i < defs.size(); ++i) {
            float v = float(getParamNormalized(ParamID(i)));
            if (s->write(&v, sizeof v) != kResultOk) return kResultFalse;
        }
        return kResultOk;
    }
    tresult PLUGIN_API setComponentState(IBStream*) override { return kResultOk; }

    tresult PLUGIN_API process(ProcessData& d) override {
        if (d.inputParameterChanges)
            for (int32 q = 0, n = d.inputParameterChanges->getParameterCount(); q < n; ++q)
                if (auto* pq = d.inputParameterChanges->getParameterData(q)) {
                    int32 off; ParamValue v;
                    if (pq->getPointCount() > 0 && pq->getParameterId() < vals.size() &&
                        pq->getPoint(pq->getPointCount() - 1, off, v) == kResultTrue)
                        vals[pq->getParameterId()] = float(v);
                }
        if (d.processContext && (d.processContext->state & ProcessContext::kTempoValid)) bpm = float(d.processContext->tempo);
        if (d.numSamples <= 0 || d.numOutputs < 1 || d.outputs[0].numChannels < 2) return kResultOk;
        float* L = d.outputs[0].channelBuffers32[0];
        float* R = d.outputs[0].channelBuffers32[1];
        d.outputs[0].silenceFlags = 0;
        update();
        if (!instrument) {
            if (d.numInputs < 1 || d.inputs[0].numChannels < 2) return kResultOk;
            float *il = d.inputs[0].channelBuffers32[0], *ir = d.inputs[0].channelBuffers32[1];
            if (il != L) std::copy_n(il, d.numSamples, L);
            if (ir != R) std::copy_n(ir, d.numSamples, R);
            render(L, R, d.numSamples);
            return kResultOk;
        }
        std::fill_n(L, d.numSamples, 0.f);
        std::fill_n(R, d.numSamples, 0.f);
        // Render in slices between events for sample-accurate timing.
        int32 pos = 0, ne = d.inputEvents ? d.inputEvents->getEventCount() : 0;
        for (int32 i = 0; i < ne; ++i) {
            Event e{};
            if (d.inputEvents->getEvent(i, e) != kResultOk) continue;
            int32 at = std::clamp(e.sampleOffset, pos, d.numSamples);
            if (at > pos) render(L + pos, R + pos, at - pos);
            pos = at;
            if (e.type == Event::kNoteOnEvent && e.noteOn.velocity > 0)
                noteOn(e.noteOn.pitch, e.noteOn.velocity, e.noteOn.tuning / 100.f, e.noteOn.noteId);
            else if (e.type == Event::kNoteOnEvent) noteOff(e.noteOn.pitch, e.noteOn.noteId);
            else if (e.type == Event::kNoteOffEvent) noteOff(e.noteOff.pitch, e.noteOff.noteId);
        }
        if (pos < d.numSamples) render(L + pos, R + pos, d.numSamples - pos);
        return kResultOk;
    }

protected:
    float p(size_t i) const { return defs[i].toPlain(vals[i]); }
    virtual void prepare() {}
    virtual void update() {}
    virtual void render(float* L, float* R, int n) = 0;
    virtual void noteOn(int key, float vel, float tuneSemis, int id) {}
    virtual void noteOff(int key, int id) {}

    std::span<const ParamDef> defs;
    bool instrument;
    std::vector<float> vals;
    float sr = 48000, bpm = 120;
};

// RBJ biquad, transposed direct form II, stereo.
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z[2][2]{};
    float run(float x, int c) {
        float y = b0 * x + z[c][0];
        z[c][0] = b1 * x - a1 * y + z[c][1];
        z[c][1] = b2 * x - a2 * y;
        return y;
    }
    void set(float B0, float B1, float B2, float A0, float A1, float A2) {
        b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0;
    }
};

// Topology-preserving state variable filter.
struct SVF {
    float s1 = 0, s2 = 0, lp = 0, bp = 0, hp = 0;
    void run(float x, float g, float k) {
        float a = 1.f / (1.f + g * (g + k));
        float v3 = x - s2, v1 = a * s1 + g * a * v3, v2 = s2 + g * a * s1 + g * g * a * v3;
        s1 = 2 * v1 - s1; s2 = 2 * v2 - s2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
};

struct Noise {
    uint32_t s = 0x1234567;
    float operator()() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return float(int32_t(s)) / 2147483648.f; }
};
} // namespace ep

#define EP_PLUGIN(Class, NAME, CATEGORY, u1, u2, u3, u4)                                                     \
    static Steinberg::FUnknown* create##Class(void*) {                                                       \
        return static_cast<Steinberg::Vst::IAudioProcessor*>(new Class);                                     \
    }                                                                                                        \
    BEGIN_FACTORY_DEF("enableaton", "", "")                                                                  \
    DEF_CLASS2(INLINE_UID(u1, u2, u3, u4), PClassInfo::kManyInstances, kVstAudioEffectClass, NAME, 0,        \
               CATEGORY, "0.1.0", kVstVersionString, create##Class)                                          \
    END_FACTORY
