#include "audio/engine.h"
#include <chrono>
#include <cstring>
#include <fstream>
#if defined(__SSE__)
#include <immintrin.h>
#endif

namespace audio {

Engine::Engine(double sampleRate) : sr(sampleRate) {}

Engine::~Engine() {
    collect();
    delete next.exchange(nullptr);
    delete cur;
}

void Engine::publish(const Project& p) {
    collect();
    // A snapshot the audio thread never saw comes straight back to us.
    delete next.exchange(new Project(p), std::memory_order_acq_rel);
}

void Engine::collect() {
    const Project* p;
    while (retired.pop(p)) delete p;
}

void Engine::render(float* out, int frames) {
#if defined(__SSE__)
    _mm_setcsr(_mm_getcsr() | 0x8040); // flush denormals
#endif
    auto t0 = std::chrono::steady_clock::now();
    for (int done = 0; done < frames;) {
        int n = std::min(frames - done, vst::kMaxBlock);
        block(out + done * 2, n);
        done += n;
    }
    double used = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    float now = float(used / (std::max(1, frames) / sr));
    load = load * .9f + now * .1f;
}

void Engine::start(const Project& p, int channel, int key, float vel, double frames, int offset) {
    int i = p.channelIndex(channel);
    if (i < 0 || p.channels[size_t(i)].mute) return;
    auto& e = ev[size_t(i)];
    // Keep room so every note-on can always get its note-off.
    if (e.size() + 64 > e.max_size() || active.size() == active.max_size()) return;
    int id = noteId = (noteId + 1) & 0xffffff;
    e.push_back({offset, true, key, vel, p.masterPitch * 100, id});
    active.push_back({channel, key, id, frames + offset});
    hit[size_t(i)] = true;
}

void Engine::release(const Project& p, int offset) {
    for (auto& a : active) {
        int i = p.channelIndex(a.channel);
        if (i >= 0) (void)ev[size_t(i)].try_push_back({offset, false, a.key, 0, 0, a.id});
    }
    active.clear();
}

// Emit notes of one pattern whose start lies in [p0, p1); `limit` cuts notes at the clip end.
void Engine::lane(const Project& p, const Pattern& pat, double p0, double p1, double limit, int at, double tpf) {
    for (auto& l : pat.lanes)
        for (auto& n : l.notes) {
            double s = n.start;
            if ((n.start / kStep) & 1) s += p.swing * kStep * .5;
            if (s < p0 || s >= p1) continue;
            double end = std::min(s + n.len, limit);
            start(p, l.channel, n.key, n.vel, std::max(1.0, (end - s) / tpf), at + int((s - p0) / tpf));
        }
}

void Engine::segment(const Project& p, double t0, int at, int n, double tpf, bool song) {
    double t1 = t0 + n * tpf;
    if (song) {
        for (auto& c : p.clips) {
            if (c.mute || c.start >= t1 || c.start + c.len <= t0) continue;
            if (size_t(c.track) < p.tracks.size() && p.tracks[size_t(c.track)].mute) continue;
            auto* pat = p.pattern(c.pattern);
            if (!pat) continue;
            double a = std::max(t0, double(c.start)), b = std::min(t1, double(c.start + c.len));
            double shift = c.offset - c.start;
            lane(p, *pat, a + shift, b + shift, c.offset + c.len, at + int((a - t0) / tpf), tpf);
        }
    } else if (auto* pat = p.pattern(p.curPattern)) lane(p, *pat, t0, t1, 1e12, at, tpf);

    if (metronome && metroPlug) {
        double beat = std::ceil(t0 / kPPQ - 1e-9);
        if (beat * kPPQ < t1) {
            bool bar = std::fmod(beat, 4) == 0;
            (void)metroEv.try_push_back({at + int(std::max(0.0, beat * kPPQ - t0) / tpf), true, bar ? 72 : 60, bar ? .9f : .55f, 0, 1});
        }
    }
}

void Engine::sequence(const Project& p, int n) {
    double sk = seekTo.exchange(-1);
    bool song = songMode, on = playing;
    if (sk >= 0) { release(p, 0); pos = sk; }
    if (song != wasSong) { release(p, 0); if (sk < 0) pos = 0; wasSong = song; }
    if (!on) {
        if (wasPlaying) release(p, 0);
        wasPlaying = false;
        position = pos;
        return;
    }
    wasPlaying = true;
    double tpf = p.tempo * kPPQ / 60 / sr;
    int end = song ? p.songTicks() : 0;
    if (!song) { auto* pat = p.pattern(p.curPattern); end = pat ? pat->ticks() : kBar; }
    for (int at = 0; at < n;) {
        if (pos >= end) {
            release(p, at);
            pos = 0;
            if (song && !loopSong) { playing = false; wasPlaying = false; break; }
        }
        int m = std::clamp(int(std::ceil((end - pos) / tpf)), 1, n - at);
        // Clamp so no note is picked up both here and after the wrap.
        segment(p, pos, at, m, tpf, song);
        pos += m * tpf;
        at += m;
    }
    // Note-offs that fall inside this block.
    std::erase_if(active, [&](Active& a) {
        if (a.left >= n) { a.left -= n; return false; }
        int i = p.channelIndex(a.channel);
        if (i >= 0) (void)ev[size_t(i)].try_push_back({int(a.left), false, a.key, 0, 0, a.id});
        return true;
    });
    position = pos;
}

void Engine::strip(const MixTrack& m, int idx, Buf& b, int n, const vst::Transport& t) {
    float *L = b[0].data(), *R = b[1].data();
    if (m.fx)
        for (auto& s : m.slots) {
            if (!s.on || !s.plugin.inst || s.plugin.inst->desc().instrument) continue;
            if (s.mix >= .999f) { s.plugin.inst->process(L, R, n, {}, t); continue; }
            std::copy_n(L, n, dry[0].data());
            std::copy_n(R, n, dry[1].data());
            s.plugin.inst->process(L, R, n, {}, t);
            for (int i = 0; i < n; ++i) {
                L[i] = dry[0][size_t(i)] * (1 - s.mix) + L[i] * s.mix;
                R[i] = dry[1][size_t(i)] * (1 - s.mix) + R[i] * s.mix;
            }
        }
    if (m.swap) std::swap_ranges(L, L + n, R);
    float g = m.mute ? 0 : faderGain(m.vol) * (m.invert ? -1.f : 1.f);
    float gl = g * std::min(1.f, 1 - m.pan), gr = g * std::min(1.f, 1 + m.pan);
    auto& sg = stripGain[size_t(idx)];
    float side = 1 + m.sep, dl = (gl - sg[0]) / float(n), dr = (gr - sg[1]) / float(n), pl = 0, pr = 0;
    for (int i = 0; i < n; ++i) {
        float mid = (L[i] + R[i]) * .5f, sd = (L[i] - R[i]) * .5f * side;
        sg[0] += dl; sg[1] += dr;
        L[i] = (mid + sd) * sg[0];
        R[i] = (mid - sd) * sg[1];
        if (!std::isfinite(L[i])) L[i] = 0; // one broken plugin must not poison the mix
        if (!std::isfinite(R[i])) R[i] = 0;
        pl = std::max(pl, std::fabs(L[i]));
        pr = std::max(pr, std::fabs(R[i]));
    }
    sg = {gl, gr};
    auto& pk = peak[size_t(idx)];
    if (pl > pk[0]) pk[0] = pl;
    if (pr > pk[1]) pk[1] = pr;
    if (tap) tap(idx, b, n);
}

void Engine::block(float* out, int n) {
    if (auto* p = next.exchange(nullptr, std::memory_order_acq_rel)) {
        if (cur && !retired.push(cur)) { /* UI stalled: leak rather than free here */ }
        cur = p;
    }
    if (!cur) { std::fill_n(out, n * 2, 0.f); return; }
    const Project& p = *cur;
    size_t nc = std::min(p.channels.size(), size_t(kMaxChannels));
    for (auto& e : ev) e.clear();
    metroEv.clear();

    Live lv;
    while (live.pop(lv)) {
        int i = p.channelIndex(lv.channel);
        if (i < 0) continue;
        // Live notes use ids above the sequencer's range.
        (void)ev[size_t(i)].try_push_back({0, lv.on, lv.key, lv.vel, p.masterPitch * 100, 0x1000000 + lv.key});
        if (lv.on) hit[size_t(i)] = true;
    }

    vst::Transport t{p.tempo, pos / kPPQ, std::floor(pos / kBar) * 4, samples, playing};
    sequence(p, n);
    samples += n;
    voices = int(active.size());

    for (auto& b : bus) for (auto& c : b) std::fill_n(c.data(), n, 0.f);

    for (size_t i = 0; i < nc; ++i) {
        auto& c = p.channels[i];
        if (!c.plugin.inst || !c.plugin.inst->desc().instrument) continue;
        std::ranges::stable_sort(ev[i], [](auto& a, auto& b) { return a.offset != b.offset ? a.offset < b.offset : a.on < b.on; });
        c.plugin.inst->process(tmp[0].data(), tmp[1].data(), n, ev[i], t);
        float g = c.mute ? 0 : faderGain(c.vol);
        std::array<float, 2> goal{g * std::min(1.f, 1 - c.pan), g * std::min(1.f, 1 + c.pan)};
        auto& dst = bus[size_t(std::clamp(c.mixer, 0, kMixTracks - 1))];
        for (size_t s = 0; s < 2; ++s) {
            float cg = chanGain[i][s], d = (goal[s] - cg) / float(n);
            for (int k = 0; k < n; ++k) { cg += d; dst[s][size_t(k)] += tmp[s][size_t(k)] * cg; }
            chanGain[i][s] = goal[s];
        }
    }

    // Inserts feed master or a send, sends feed master.
    for (int i = 1; i < kMixTracks && size_t(i) < p.mix.size(); ++i) {
        auto& m = p.mix[size_t(i)];
        auto& b = bus[size_t(i)];
        strip(m, i, b, n, t);
        auto add = [&](int to, float g) {
            for (size_t s = 0; s < 2; ++s)
                for (int k = 0; k < n; ++k) bus[size_t(to)][s][size_t(k)] += b[s][size_t(k)] * g;
        };
        add(m.route, 1);
        if (i < kFirstSend)
            for (int s = 0; s < kSends; ++s) if (m.sends[size_t(s)] > 0) add(kFirstSend + s, m.sends[size_t(s)]);
    }
    if (metroPlug && (metronome || !metroEv.empty())) {
        metroPlug->process(tmp[0].data(), tmp[1].data(), n, metroEv, t);
        for (size_t s = 0; s < 2; ++s) for (int k = 0; k < n; ++k) bus[0][s][size_t(k)] += tmp[s][size_t(k)] * .5f;
    }
    if (!p.mix.empty()) strip(p.mix[0], 0, bus[0], n, t);

    float mv = faderGain(p.masterVol);
    uint32_t sp = scopePos.load(std::memory_order_relaxed);
    for (int i = 0; i < n; ++i) {
        float l = bus[0][0][size_t(i)] * mv, r = bus[0][1][size_t(i)] * mv;
        out[i * 2] = std::clamp(l, -1.f, 1.f);
        out[i * 2 + 1] = std::clamp(r, -1.f, 1.f);
        scope[(sp + uint32_t(i)) & 1023].store((l + r) * .5f, std::memory_order_relaxed);
    }
    scopePos.store(sp + uint32_t(n), std::memory_order_release);
}

namespace {
// 32-bit float WAV.
class Wav {
public:
    Wav(const std::string& path, uint32_t rate) : f(path, std::ios::binary | std::ios::trunc), rate(rate) {
        if (!f) throw std::runtime_error("cannot write " + path);
        header();
    }
    void write(const float* s, size_t n) { f.write(reinterpret_cast<const char*>(s), std::streamsize(n * 4)); bytes += uint32_t(n * 4); }
    void finish() { f.seekp(0); header(); f.flush(); if (!f) throw std::runtime_error("disk full while exporting"); }
private:
    void header() {
        auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<char*>(&v), 4); };
        auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<char*>(&v), 2); };
        f.write("RIFF", 4); u32(36 + bytes); f.write("WAVEfmt ", 8); u32(16);
        u16(3); u16(2); u32(rate); u32(rate * 8); u16(8); u16(32);
        f.write("data", 4); u32(bytes);
    }
    std::ofstream f;
    uint32_t rate, bytes = 0;
};
} // namespace

double Engine::exportWav(const Project& p, const std::string& path) {
    auto cleanup = [&, a = playing.load(), b = songMode.load(), c = loopSong.load(), d = metronome.load(), at = pos] {
        tap = nullptr;
        songMode = b; loopSong = c; metronome = d; playing = a;
        seek(at);
    };
    struct Guard { decltype(cleanup)& f; ~Guard() { f(); } } guard{cleanup};

    uint32_t rate = uint32_t(sr);
    Wav out(path, rate);
    std::vector<std::pair<int, std::unique_ptr<Wav>>> stems;
    std::string base = path.ends_with(".wav") ? path.substr(0, path.size() - 4) : path;
    for (int i = 1; i < kMixTracks; ++i)
        if (p.mix[size_t(i)].arm) {
            std::string name = p.mix[size_t(i)].name;
            std::ranges::replace(name, '/', '_');
            stems.emplace_back(i, std::make_unique<Wav>(std::format("{} - {:02} {}.wav", base, i, name), rate));
        }
    std::vector<float> inter(size_t(vst::kMaxBlock) * 2);
    tap = [&](int idx, const Buf& b, int n) {
        for (auto& [i, w] : stems) {
            if (i != idx) continue;
            for (int k = 0; k < n; ++k) { inter[size_t(k) * 2] = b[0][size_t(k)]; inter[size_t(k) * 2 + 1] = b[1][size_t(k)]; }
            w->write(inter.data(), size_t(n) * 2);
        }
    };
    publish(p);
    metronome = false; loopSong = false; songMode = true;
    seek(0);
    play();
    int64_t body = int64_t(p.songTicks() / (p.tempo * kPPQ / 60 / sr)), tail = int64_t(sr * 3), total = 0;
    std::vector<float> buf(size_t(vst::kMaxBlock) * 2);
    while (total < body + tail) {
        render(buf.data(), vst::kMaxBlock);
        collect();
        out.write(buf.data(), buf.size());
        total += vst::kMaxBlock;
    }
    out.finish();
    for (auto& s : stems) s.second->finish();
    return double(total) / sr;
}

} // namespace audio
