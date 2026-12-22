#include "vst/host.h"
#include "vst/editor_x11.h"

#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/hosting/processdata.h"
#include "public.sdk/source/vst/utility/stringconvert.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <print>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace vst {
namespace {

std::unique_ptr<HostApplication> gHost; // the SDK class ignores reference counting
std::vector<ClassDesc> gClasses;
bool gScanned = false;
std::map<std::string, std::weak_ptr<VST3::Hosting::Module>> gModules;

std::shared_ptr<VST3::Hosting::Module> openModule(const std::string& path, std::string& err) {
    auto& w = gModules[path];
    if (auto m = w.lock()) return m;
    auto m = VST3::Hosting::Module::create(path, err);
    if (m) m->getFactory().setHostContext(gHost.get());
    w = m;
    return m;
}

constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string encode(const uint8_t* p, size_t n) {
    std::string o;
    o.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = uint32_t(p[i]) << 16 | (i + 1 < n ? uint32_t(p[i + 1]) << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        o += kB64[v >> 18 & 63];
        o += kB64[v >> 12 & 63];
        o += i + 1 < n ? kB64[v >> 6 & 63] : '=';
        o += i + 2 < n ? kB64[v & 63] : '=';
    }
    return o;
}

std::vector<uint8_t> decode(const std::string& s) {
    std::vector<uint8_t> o;
    uint32_t v = 0;
    int bits = 0;
    for (char c : s) {
        const char* q = c ? std::strchr(kB64, c) : nullptr;
        if (!q) break;
        v = v << 6 | uint32_t(q - kB64);
        if ((bits += 6) >= 8) { bits -= 8; o.push_back(uint8_t(v >> bits)); }
    }
    return o;
}

// State blob: u32 component size, component state, controller state.
std::vector<uint8_t> bytes(MemoryStream& m) {
    auto* p = reinterpret_cast<const uint8_t*>(m.getData());
    return {p, p + m.getSize()};
}
} // namespace

struct Handler final : IComponentHandler {
    Plugin* owner = nullptr;
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue v) override;
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32 flags) override;
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
        QUERY_INTERFACE(iid, obj, FUnknown::iid, IComponentHandler)
        QUERY_INTERFACE(iid, obj, IComponentHandler::iid, IComponentHandler)
        *obj = nullptr;
        return kNoInterface;
    }
    // Owned by Plugin::Impl, which detaches it from the controller first.
    uint32 PLUGIN_API addRef() override { return 1000; }
    uint32 PLUGIN_API release() override { return 1000; }
};

struct Plugin::Impl {
    std::shared_ptr<VST3::Hosting::Module> module;
    IPtr<PlugProvider> provider;
    IPtr<IComponent> comp;
    IPtr<IEditController> ctl;
    IPtr<IAudioProcessor> proc;
    Handler handler;
    HostProcessData data;
    EventList events{512};
    ParameterChanges inParams{256}, outParams{256};
    ProcessContext ctx{};
    double sr = 48000;
    struct Edit { uint32_t id; double v; };
    Spsc<Edit, 2048> edits;
    std::mutex mtx; // held by the UI only while it swaps state
    std::unique_ptr<EditorWindow> editor;
};

tresult PLUGIN_API Handler::performEdit(ParamID id, ParamValue v) { return owner->d->edits.push({id, v}) ? kResultOk : kResultFalse; }
tresult PLUGIN_API Handler::restartComponent(int32 flags) {
    if ((flags & kLatencyChanged) && owner->d->proc) owner->latency_ = int(owner->d->proc->getLatencySamples());
    return kResultOk;
}

void init() {
    if (gHost) return;
    gHost = std::make_unique<HostApplication>();
    PluginContextFactory::instance().setPluginContext(gHost.get());
}

void shutdown() {
    gModules.clear();
    PluginContextFactory::instance().setPluginContext(nullptr);
    gHost.reset();
}

const std::vector<ClassDesc>& scan() {
    if (gScanned) return gClasses;
    gScanned = true;
    init();
    auto paths = VST3::Hosting::Module::getModulePaths();
    std::vector<std::string> own;
    if (const char* extra = std::getenv("ENABLEATON_VST3_PATH")) {
        std::error_code ec;
        for (auto& e : std::filesystem::directory_iterator(extra, ec))
            if (e.path().extension() == ".vst3") own.push_back(e.path().string());
    }
    // Later entries never shadow earlier ones, so the override path wins.
    paths.insert(paths.begin(), own.begin(), own.end());
    for (auto& path : paths) {
        std::string err;
        auto mod = openModule(path, err);
        if (!mod) { std::println(stderr, "vst3: skipping {}: {}", path, err); continue; }
        for (auto& ci : mod->getFactory().classInfos()) {
            if (ci.category() != kVstAudioEffectClass) continue;
            ClassDesc c{ci.ID().toString(), ci.name(), ci.vendor(), ci.subCategoriesString(), path, false};
            if (c.vendor.empty()) c.vendor = mod->getFactory().info().vendor();
            c.instrument = c.category.contains("Instrument");
            if (std::ranges::none_of(gClasses, [&](auto& o) { return o.uid == c.uid; })) gClasses.push_back(std::move(c));
        }
    }
    std::ranges::sort(gClasses, {}, &ClassDesc::name);
    return gClasses;
}

const ClassDesc* find(const std::string& uid) {
    for (auto& c : scan()) if (c.uid == uid) return &c;
    return nullptr;
}
const ClassDesc* findByName(const std::string& name) {
    for (auto& c : scan()) if (c.name == name) return &c;
    return nullptr;
}

std::shared_ptr<Plugin> Plugin::create(const std::string& uid, double sr, std::string& err) {
    auto* desc = find(uid);
    if (!desc) { err = "plugin not installed"; return nullptr; }
    std::shared_ptr<Plugin> p(new Plugin);
    p->desc_ = *desc;
    p->d = std::make_unique<Impl>();
    auto& d = *p->d;
    d.sr = sr;
    d.handler.owner = p.get();
    d.module = openModule(desc->path, err);
    if (!d.module) return nullptr;

    for (auto& ci : d.module->getFactory().classInfos())
        if (ci.ID().toString() == uid) d.provider = owned(new PlugProvider(d.module->getFactory(), ci, true));
    if (!d.provider || !d.provider->initialize()) { err = desc->name + " failed to initialise"; return nullptr; }
    d.comp = owned(d.provider->getComponent());
    d.ctl = owned(d.provider->getController());
    if (d.comp) d.proc = FUnknownPtr<IAudioProcessor>(d.comp);
    if (!d.proc) { err = desc->name + " has no audio processor"; return nullptr; }

    if (d.ctl) {
        d.ctl->setComponentHandler(&d.handler);
        MemoryStream s;
        if (d.comp->getState(&s) == kResultOk) { s.seek(0, IBStream::kIBSeekSet, nullptr); d.ctl->setComponentState(&s); }
        for (int32 i = 0; i < d.ctl->getParameterCount(); ++i) {
            ParameterInfo pi{};
            if (d.ctl->getParameterInfo(i, pi) != kResultOk) continue;
            if (pi.flags & (ParameterInfo::kIsReadOnly | ParameterInfo::kIsHidden)) continue;
            p->params_.push_back({pi.id, StringConvert::convert(pi.title), StringConvert::convert(pi.units), pi.stepCount, pi.defaultNormalizedValue});
        }
    }

    int ins = d.comp->getBusCount(kAudio, kInput), outs = d.comp->getBusCount(kAudio, kOutput);
    std::vector<SpeakerArrangement> ai(size_t(std::max(0, ins)), SpeakerArr::kStereo), ao(size_t(std::max(0, outs)), SpeakerArr::kStereo);
    d.proc->setBusArrangements(ai.data(), ins, ao.data(), outs); // a refusal keeps the plugin's own layout
    ProcessSetup setup{kRealtime, kSample32, kMaxBlock, sr};
    if (d.proc->setupProcessing(setup) != kResultOk) { err = desc->name + " rejected the audio setup"; return nullptr; }
    for (int i = 0; i < ins; ++i) d.comp->activateBus(kAudio, kInput, i, i == 0);
    for (int i = 0; i < outs; ++i) d.comp->activateBus(kAudio, kOutput, i, i == 0);
    if (d.comp->getBusCount(kEvent, kInput) > 0) d.comp->activateBus(kEvent, kInput, 0, true);
    if (!d.data.prepare(*d.comp, kMaxBlock, kSample32)) { err = desc->name + ": no buffers"; return nullptr; }
    d.data.inputEvents = &d.events;
    d.data.inputParameterChanges = &d.inParams;
    d.data.outputParameterChanges = &d.outParams;
    d.data.processContext = &d.ctx;
    d.data.processMode = kRealtime;
    if (d.comp->setActive(true) != kResultOk) { err = desc->name + " would not activate"; return nullptr; }
    d.proc->setProcessing(true);
    p->latency_ = int(d.proc->getLatencySamples());
    return p;
}

Plugin::~Plugin() {
    if (!d) return;
    d->editor.reset();
    if (d->proc) d->proc->setProcessing(false);
    if (d->comp) d->comp->setActive(false);
    if (d->ctl) d->ctl->setComponentHandler(nullptr);
    d->data.unprepare();
    d->proc = nullptr;
    d->comp = nullptr;
    d->ctl = nullptr;
    d->provider = nullptr;
}

void Plugin::process(float* L, float* R, int n, std::span<const NoteEvent> ev, const Transport& t) {
    std::unique_lock lk(d->mtx, std::try_to_lock);
    if (!lk) { // state is being swapped
        if (desc_.instrument) { std::fill_n(L, n, 0.f); std::fill_n(R, n, 0.f); }
        return;
    }
    d->events.clear();
    for (auto& e : ev) {
        Event v{};
        v.busIndex = 0;
        v.sampleOffset = std::clamp(e.offset, 0, n - 1);
        v.ppqPosition = t.ppq;
        if (e.on) {
            v.type = Event::kNoteOnEvent;
            v.noteOn = {.channel = 0, .pitch = int16(e.key), .tuning = e.cents, .velocity = e.vel, .length = 0, .noteId = e.id};
        } else {
            v.type = Event::kNoteOffEvent;
            v.noteOff = {.channel = 0, .pitch = int16(e.key), .velocity = 0, .noteId = e.id, .tuning = 0};
        }
        d->events.addEvent(v);
    }
    d->inParams.clearQueue();
    d->outParams.clearQueue();
    Impl::Edit e;
    for (int i = 0; i < 256 && d->edits.pop(e); ++i) {
        int32 qi, pi;
        if (auto* q = d->inParams.addParameterData(e.id, qi)) q->addPoint(0, e.v, pi);
    }
    auto& c = d->ctx;
    c.state = (t.playing ? uint32(ProcessContext::kPlaying) : 0u) | ProcessContext::kTempoValid | ProcessContext::kTimeSigValid |
              ProcessContext::kProjectTimeMusicValid | ProcessContext::kBarPositionValid;
    c.sampleRate = d->sr;
    c.tempo = t.tempo;
    c.timeSigNumerator = c.timeSigDenominator = 4;
    c.projectTimeMusic = t.ppq;
    c.barPositionMusic = t.barPpq;
    c.projectTimeSamples = t.samples;

    auto& pd = d->data;
    pd.numSamples = n;
    for (int32 b = 0; b < pd.numInputs; ++b) {
        pd.inputs[b].silenceFlags = 0;
        for (int32 ch = 0; ch < pd.inputs[b].numChannels; ++ch) {
            float* dst = pd.inputs[b].channelBuffers32[ch];
            if (b == 0 && !desc_.instrument) std::copy_n(ch == 0 ? L : R, n, dst);
            else std::fill_n(dst, n, 0.f);
        }
    }
    for (int32 b = 0; b < pd.numOutputs; ++b) pd.outputs[b].silenceFlags = 0;
    bool ok = d->proc->process(pd) == kResultOk && pd.numOutputs > 0 && pd.outputs[0].numChannels > 0;
    if (!ok) {
        if (desc_.instrument) { std::fill_n(L, n, 0.f); std::fill_n(R, n, 0.f); }
        return;
    }
    auto** o = pd.outputs[0].channelBuffers32;
    std::copy_n(o[0], n, L);
    std::copy_n(o[pd.outputs[0].numChannels > 1 ? 1 : 0], n, R);
}

double Plugin::get(uint32_t id) const { return d->ctl ? d->ctl->getParamNormalized(id) : 0; }
void Plugin::set(uint32_t id, double v) {
    v = std::clamp(v, 0.0, 1.0);
    if (d->ctl) d->ctl->setParamNormalized(id, v);
    d->edits.push({id, v});
}
void Plugin::setByName(const std::string& name, double plainValue) {
    for (auto& p : params_) if (p.name == name) { set(p.id, normal(p.id, plainValue)); return; }
}
double Plugin::plain(uint32_t id, double n) const { return d->ctl ? d->ctl->normalizedParamToPlain(id, n) : n; }
double Plugin::normal(uint32_t id, double p) const { return d->ctl ? d->ctl->plainParamToNormalized(id, p) : p; }

std::string Plugin::display(uint32_t id) const {
    String128 s{};
    if (!d->ctl || d->ctl->getParamStringByValue(id, get(id), s) != kResultOk) return std::format("{:.2f}", get(id));
    return StringConvert::convert(s);
}

std::string Plugin::saveState() const {
    MemoryStream a, b;
    d->comp->getState(&a);
    if (d->ctl) d->ctl->getState(&b);
    auto ca = bytes(a), cb = bytes(b);
    uint32_t n = uint32_t(ca.size());
    std::vector<uint8_t> all(4);
    std::memcpy(all.data(), &n, 4);
    all.append_range(ca);
    all.append_range(cb);
    return encode(all.data(), all.size());
}

void Plugin::loadState(const std::string& s) {
    auto all = decode(s);
    uint32_t n = 0;
    if (all.size() < 4) return;
    std::memcpy(&n, all.data(), 4);
    if (n > all.size() - 4) return;
    std::lock_guard lk(d->mtx);
    MemoryStream a(all.data() + 4, n), b(all.data() + 4 + n, TSize(all.size() - 4 - n));
    d->comp->setState(&a);
    if (d->ctl) {
        a.seek(0, IBStream::kIBSeekSet, nullptr);
        d->ctl->setComponentState(&a);
        if (all.size() - 4 - n > 0) d->ctl->setState(&b);
    }
}

bool Plugin::hasEditor() const {
    if (!d->ctl) return false;
    // Only third-party plugins ship a GUI; probing creates a view, so do it on demand.
    auto v = owned(d->ctl->createView(ViewType::kEditor));
    return v && v->isPlatformTypeSupported(kPlatformTypeX11EmbedWindowID) == kResultTrue;
}

bool Plugin::openEditor(std::string& err, unsigned long parent) {
    if (d->editor && d->editor->alive()) { d->editor->raise(); return true; }
    d->editor.reset();
    if (!d->ctl) { err = "plugin has no controller"; return false; }
    auto view = owned(d->ctl->createView(ViewType::kEditor));
    if (!view) { err = desc_.name + " has no native editor"; return false; }
    d->editor = EditorWindow::open(view, desc_.name, parent, err);
    return bool(d->editor);
}
void Plugin::closeEditor() { d->editor.reset(); }

EditorWindow* Plugin::editor() const { return d->editor && d->editor->alive() ? d->editor.get() : nullptr; }
bool editorEmbedded() { return EditorWindow::embedded(); }
void focusHost() { EditorWindow::focusHost(); }
void pumpEditors() { EditorWindow::pump(); }

} // namespace vst
