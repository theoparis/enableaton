// X11 window hosting a plugin's own IPlugView: a child of the DAW window placed
// inside a sub-window, or a separate top-level window when that is impossible.
#pragma once
#include "pluginterfaces/gui/iplugview.h"
#include <memory>
#include "vst/host.h"
#include <string>
#include <vector>

namespace vst {
class EditorWindow {
public:
    static std::unique_ptr<EditorWindow> open(Steinberg::IPtr<Steinberg::IPlugView> view, const std::string& title, unsigned long parent, std::string& err);
    static void pump();
    ~EditorWindow();
    bool alive() const;
    void raise();
    // Embedded only. place() must be called every frame or the editor closes.
    bool place(int x, int y, PxRect visible, const std::vector<PxRect>& holes); // true if clicked while covered
    void size(int& w, int& h) const;
    bool resized();             // the plugin picked a new size since the last call
    bool resizable() const;
    void request(int w, int h); // the user resized the sub-window
    static bool embedded();     // any embedded editor open
    static void focusHost();
private:
    EditorWindow() = default;
    struct Impl;
    std::unique_ptr<Impl> d;
};
} // namespace vst
