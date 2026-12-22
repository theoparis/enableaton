// VST3 hosting: module scan, plugin instances and native editors.
#pragma once
#include "core/spsc.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace vst {

struct ClassDesc {
    std::string uid, name, vendor, category, path;
    bool instrument = false;
};

struct NoteEvent { int offset; bool on; int key; float vel; float cents; int id; };

struct Transport { double tempo = 120, ppq = 0, barPpq = 0; int64_t samples = 0; bool playing = false; };

struct PxRect { int x, y, w, h; bool operator==(const PxRect&) const = default; }; // device pixels

struct Param { uint32_t id; std::string name, units; int steps; double def; };

inline constexpr int kMaxBlock = 512;

void init();                                   // host context
void shutdown();
const std::vector<ClassDesc>& scan();          // cached after the first call
const ClassDesc* find(const std::string& uid);
const ClassDesc* findByName(const std::string& name);

class EditorWindow;

class Plugin {
public:
    // nullptr on failure, with the reason in err.
    static std::shared_ptr<Plugin> create(const std::string& uid, double sampleRate, std::string& err);
    ~Plugin();

    // Audio thread. In place; instruments overwrite L/R.
    void process(float* L, float* R, int n, std::span<const NoteEvent> ev, const Transport& t);

    // UI thread.
    double get(uint32_t id) const;
    void set(uint32_t id, double v);
    void setByName(const std::string& name, double plain);
    double plain(uint32_t id, double norm) const;
    double normal(uint32_t id, double plain) const;
    std::string display(uint32_t id) const;
    std::string saveState() const;
    void loadState(const std::string& base64);
    // Native GUI: inside X11 window `parent`, or in its own window when parent is 0.
    bool openEditor(std::string& err, unsigned long parent = 0);
    EditorWindow* editor() const;        // nullptr unless open
    void closeEditor();
    bool hasEditor() const;

    const std::vector<Param>& params() const { return params_; }
    const ClassDesc& desc() const { return desc_; }
    int latency() const { return latency_; }

private:
    Plugin() = default;
    struct Impl;
    std::unique_ptr<Impl> d;
    ClassDesc desc_;
    std::vector<Param> params_;
    int latency_ = 0;
    friend struct Handler;
};

void pumpEditors(); // run native editors' event handlers and timers
bool editorEmbedded(); // a plugin GUI is open inside our window
void focusHost();   // take keyboard focus back from an embedded editor

} // namespace vst
