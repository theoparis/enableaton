// Sequencer + mixer. The UI publishes immutable Project copies; the audio
// thread picks up the newest one at each block and never locks or frees.
#pragma once
#include "core/project.h"
#include "vst/host.h"
#include <array>
#include <atomic>
#include <functional>
#include <inplace_vector>
#include <map>
#include <memory>

namespace audio {

struct Live { int channel; bool on; int key; float vel; };

class Engine {
public:
    explicit Engine(double sampleRate);
    ~Engine();

    // --- UI thread ---
    void publish(const Project& p);
    void collect(); // free retired snapshots
    void play() { playing = true; }
    void stop() { playing = false; }
    void seek(double tick) { seekTo = tick; }
    void note(int channel, bool on, int key, float vel = .8f) { live.push({channel, on, key, vel}); }
    void setMetronome(std::shared_ptr<vst::Plugin> p) { metroPlug = std::move(p); } // before audio starts
    // Render the song faster than realtime. The device callback must be paused.
    // Writes out.wav plus one stem per armed mixer track. Returns seconds written.
    double exportWav(const Project& p, const std::string& path);

    // --- audio thread ---
    void render(float* out, int frames); // interleaved stereo

    const double sr;
    std::atomic<bool> playing{false}, songMode{true}, loopSong{true}, metronome{false};
    std::atomic<double> position{0}; // ticks, in the pattern or song depending on mode
    std::array<std::array<std::atomic<float>, 2>, kMixTracks> peak{}; // UI resets to 0 after reading
    std::array<std::atomic<bool>, kMaxChannels> hit{};                // channel received a note
    std::array<std::atomic<float>, 1024> scope{};
    std::atomic<uint32_t> scopePos{0};
    std::atomic<float> load{0};
    std::atomic<int> voices{0};

private:
    using Events = std::inplace_vector<vst::NoteEvent, 512>;
    struct Active { int channel, key, id; double left; };
    using Buf = std::array<std::array<float, vst::kMaxBlock>, 2>;

    void block(float* out, int n);
    void sequence(const Project& p, int n);
    void segment(const Project& p, double t0, int at, int n, double tpf, bool song);
    void lane(const Project& p, const Pattern& pat, double p0, double p1, double limit, int at, double tpf);
    void start(const Project& p, int channel, int key, float vel, double frames, int offset);
    void release(const Project& p, int offset); // end every sequenced note
    void strip(const MixTrack& m, int idx, Buf& b, int n, const vst::Transport& t);

    std::atomic<const Project*> next{nullptr};
    Spsc<const Project*, 256> retired;
    const Project* cur = nullptr;
    Spsc<Live, 256> live;
    std::atomic<double> seekTo{-1};
    std::shared_ptr<vst::Plugin> metroPlug;

    double pos = 0;
    int64_t samples = 0;
    bool wasPlaying = false, wasSong = true;
    int noteId = 0;
    std::inplace_vector<Active, 1024> active;
    std::array<Events, kMaxChannels> ev;
    Events metroEv;
    std::array<Buf, kMixTracks> bus{};
    Buf tmp{}, dry{};
    std::array<std::array<float, 2>, kMixTracks> stripGain{};
    std::array<std::array<float, 2>, kMaxChannels> chanGain{};
    std::function<void(int, const Buf&, int)> tap; // export only
};

} // namespace audio
