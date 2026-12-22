// The whole song as plain values. Copying a Project is how undo and the
// audio-thread snapshot work, so nothing in here may be shared mutable state
// except plugin instances, which are reference counted.
#pragma once
#include "core/json.h"
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vst { class Plugin; }

inline constexpr int kPPQ = 96;            // ticks per quarter note
inline constexpr int kStep = kPPQ / 4;     // one step-sequencer step
inline constexpr int kBar = kPPQ * 4;
inline constexpr int kInserts = 16;
inline constexpr int kSends = 2;
inline constexpr int kMixTracks = 1 + kInserts + kSends; // 0 = master, then inserts, then sends
inline constexpr int kFirstSend = 1 + kInserts;
inline constexpr int kSlots = 8;
inline constexpr int kMaxChannels = 64;
inline constexpr float kUnity = .8f;       // fader position for 0 dB

inline float faderGain(float v) { return std::pow(v / kUnity, 2.5f); }

struct PluginRef {
    std::string uid;   // VST3 class id, empty = none
    std::string name;
    std::string state; // base64, refreshed when saving
    [[=json::skip]] std::shared_ptr<vst::Plugin> inst;
};

struct Note {
    int start = 0, len = kStep, key = 60;
    float vel = .8f;
    [[=json::skip]] bool sel = false;
};

struct Lane { int channel = 0; std::vector<Note> notes; };

struct Pattern {
    int id = 0;
    std::string name;
    int steps = 16; // minimum length; grows with content
    std::vector<Lane> lanes;

    const std::vector<Note>* find(int channel) const {
        for (auto& l : lanes) if (l.channel == channel) return &l.notes;
        return nullptr;
    }
    std::vector<Note>& notes(int channel) {
        for (auto& l : lanes) if (l.channel == channel) return l.notes;
        lanes.push_back({channel, {}});
        return lanes.back().notes;
    }
    int ticks() const {
        int end = std::max(1, steps) * kStep;
        for (auto& l : lanes)
            for (auto& n : l.notes) end = std::max(end, (n.start / kBar + 1) * kBar);
        return end;
    }
    bool empty() const { return std::ranges::all_of(lanes, [](auto& l) { return l.notes.empty(); }); }
};

struct Channel {
    int id = 0;
    std::string name;
    uint32_t color = 0x5c696c;
    std::string icon = "wave";
    PluginRef plugin;
    float vol = kUnity, pan = 0;
    bool mute = false;
    int mixer = 0;
    int root = 60;
};

struct Track { std::string name; uint32_t color = 0x4a6070; std::string icon; bool mute = false; };

struct Clip {
    int pattern = 0, track = 0;
    int start = 0, len = kBar, offset = 0;
    bool mute = false;
    [[=json::skip]] bool sel = false;
};

struct Marker { int tick = 0; std::string name; };

struct Slot { PluginRef plugin; bool on = true; float mix = 1; };

struct MixTrack {
    std::string name;
    float vol = kUnity, pan = 0, sep = 0;
    bool mute = false, invert = false, swap = false, fx = true, arm = false;
    std::vector<Slot> slots = std::vector<Slot>(kSlots);
    std::vector<float> sends = std::vector<float>(kSends, 0.f);
    int route = 0;
};

struct Project {
    std::string title = "Untitled";
    float tempo = 128, swing = 0, masterVol = kUnity, masterPitch = 0;
    int nextId = 1;
    int curPattern = 0, curChannel = 0; // ids
    int curMix = 0;
    std::vector<Pattern> patterns;
    std::vector<Channel> channels;
    std::vector<Track> tracks;
    std::vector<Clip> clips;
    std::vector<Marker> markers;
    std::vector<MixTrack> mix;

    template <class V> static auto byId(V& v, int id) -> decltype(v.data()) {
        for (auto& e : v) if (e.id == id) return &e;
        return nullptr;
    }
    Pattern* pattern(int id) { return byId(patterns, id); }
    const Pattern* pattern(int id) const { return byId(patterns, id); }
    Channel* channel(int id) { return byId(channels, id); }
    const Channel* channel(int id) const { return byId(channels, id); }
    int channelIndex(int id) const {
        for (size_t i = 0; i < channels.size(); ++i) if (channels[i].id == id) return int(i);
        return -1;
    }
    int songTicks() const {
        int e = 0;
        for (auto& c : clips) e = std::max(e, c.start + c.len);
        return std::max(kBar, (e + kBar - 1) / kBar * kBar);
    }

    int addPattern(std::string name);
    int clonePattern(int id);
    void removePattern(int id);
    int addChannel(std::string name, uint32_t color, std::string icon, int mixer);
    void removeChannel(int id);
    void normalise(); // clamp everything a hand-edited file could get wrong

    void save(const std::string& path);
    static Project load(const std::string& path); // throws; plugins not yet instantiated
};

// Sound-free skeleton: mixer tracks, playlist tracks and one empty pattern.
Project blankProject();
// The start-up song. Needs the bundled plugins to be audible.
Project demoProject();
