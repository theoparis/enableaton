// Application state shared by every panel.
#pragma once
#include "audio/engine.h"
#include "core/project.h"
#include "gfx/gfx.h"
#include "ui/ui.h"
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>

enum class Tool { Draw, Paint, Delete, Mute, Slip, Slice, Select, Zoom };

struct App {
    App(Gfx& g, double sampleRate);

    // --- project lifecycle ---
    void open(const std::string& path);
    void save(const std::string& path);
    void newProject();
    void guard(const char* verb, std::function<void()> then); // offer to save before losing changes
    void askQuit() { guard("Quit", [this] { quit = true; }); }
    void touched() { ++rev; } // plugin parameters live outside the undo history
    void adopt(Project next, std::string path); // replaces the song and instantiates its plugins
    bool load(PluginRef& ref, const std::string& uid);
    void exportWav(const std::string& path);
    std::function<void(bool save, const char* ext, std::function<void(std::string)>)> fileDialog; // set by main
    std::function<void(bool)> pauseAudio;
    std::atomic<bool> quit{false};

    // --- edits ---
    // edit(): undoable change. sync(): playback-only change such as the current selection.
    void edit() { dirty = changed = true; }
    void sync() { changed = true; }
    void commit(); // once per frame
    void undo();
    void redo();
    bool unsaved() const { return rev != savedRev; }

    // --- actions ---
    void selectPattern(int id);
    void selectChannel(int id) { if (p.curChannel != id) { p.curChannel = id; sync(); } }
    void nextEmptyPattern();
    int addInstrument(const vst::ClassDesc& c);
    void addEffect(int track, int slot, const vst::ClassDesc& c);
    vst::Plugin* trackEq(int track, bool create); // the EQ plugin behind the mixer's EQ panel
    void openPlugin(const std::string& windowId);
    void playNote(int channel, int key, float vel = .8f);
    void stopNote();
    void togglePlay();
    void stop();
    void setSong(bool song);
    void setTempo(float t) { p.tempo = std::clamp(t, 20.f, 400.f); edit(); }
    int snapTicks(float pxPerTick) const;
    int64_t patternPos() const;

    // --- panels ---
    void frame(Input in, Rect screen, double now);
    bool key(int sdlKey, int mods, bool down, bool repeat); // true if used
    void toolbar(Rect r);
    void browser(Rect r);
    void rack(SubWindow& w, Rect r);
    void mixer(SubWindow& w, Rect r);
    void pianoRoll(SubWindow& w, Rect r);
    void playlist(SubWindow& w, Rect r);
    void pluginWindow(SubWindow& w, Rect r, const std::string& id);
    void wavePanel(Rect body, const std::string& id, const std::shared_ptr<vst::Plugin>& plug); // Enable Wave's front panel
    static bool hasPanel(const vst::Plugin& p); // drawn by us rather than by the plugin
    void panelSize(SubWindow& w);
    std::vector<MenuItem> patternMenu();
    std::vector<MenuItem> channelMenu(int id);
    std::vector<MenuItem> snapMenu();
    std::vector<MenuItem> insertMenu(int track, int slot);
    void rename(const std::string& what, const std::string& now, std::function<void(std::string)> set);
    void editNotes(int key); // delete/copy/paste in the focused editor
    void clipLane(Rect r, const Pattern& pat, int offset, int len, Color c); // note preview
    void nativeView(SubWindow& w, Rect body, vst::Plugin& plug, const std::string& id);
    bool hasNative(const PluginRef& r);      // plugin ships its own GUI
    void placeEditors();                     // after all windows are drawn
    static void knobSize(SubWindow& w, size_t params);
    unsigned long x11Window = 0;             // host window for embedded editors, 0 if not on X11
    PluginRef* pluginRef(const std::string& windowId, std::string& title);

    Gfx& g;
    Ui ui;
    Project p;
    audio::Engine eng;
    std::string path;

    struct Options {
        bool keyboard = true, metronome = false, autoscroll = true, overdub = true, quantise = true;
        bool labels = true, ghosts = true, link = true, loop = true, audition = true;
    } opt;
    int snap = 0; // 0 line, 1 step, 2 half step, 3 beat, 4 bar, 5 none
    bool recording = false, browserOpen = true;
    double now = 0;
    std::string lastHint; // hint left by the windows drawn after the toolbar

    struct View { float x = 0, y = 0, ppt = .4f, keyH = 16; Tool tool = Tool::Draw; };
    View roll, list;
    int rollSeen = -1; // pattern/channel the piano roll last centred on
    int noteLen = kStep;
    float noteVel = .8f;

    std::array<std::array<float, 2>, kMixTracks> meter{}, hold{};
    std::array<float, kMaxChannels> flash{};

    // Native dialogs answer on another thread.
    std::mutex dlgMtx;
    std::vector<std::function<void()>> dlgQueue;
    void post(std::function<void()> f) { std::lock_guard l(dlgMtx); dlgQueue.push_back(std::move(f)); }

private:
    void record(int key, float vel, bool down);
    void shortcutsTitle(SubWindow& w, Rect r, const char* name);
    float tools(float x, float y, View& v, bool slip);
    Project saved; // last committed state
    std::deque<Project> undoStack, redoStack;
    bool dirty = false, changed = false;
    uint64_t rev = 0, savedRev = 0;
    int heldChannel = 0, heldKey = -1;
    std::set<int> typed; // physical keys sounding from the typing keyboard
    std::map<int, int> typedKey;
    struct Rec { int channel, key; int64_t start; float vel; };
    std::vector<Rec> recs;
    // editor gesture state
    std::vector<Note> noteGrab, noteClipboard;
    std::vector<Clip> clipGrab, clipClipboard;
    int grabIndex = -1, grabTick = 0, grabKey = 0, gesture = 0;
    float marqueeX = 0, marqueeY = 0;
    bool stepPaint = true;
    float mixScroll = 0, browserScroll = 0;
    std::set<std::string> collapsed, knobView; // knobView: plugin windows switched to generic knobs
    struct Placement { std::string id; std::shared_ptr<vst::Plugin> plug; Rect body; };
    std::vector<Placement> placements;
    int octave = 5;
};
