// Top-level X11 window (XWayland on Wayland) hosting a plugin's own IPlugView.
#pragma once
#include "pluginterfaces/gui/iplugview.h"
#include <memory>
#include <string>

namespace vst {
class EditorWindow {
public:
    static std::unique_ptr<EditorWindow> open(Steinberg::IPtr<Steinberg::IPlugView> view, const std::string& title, std::string& err);
    static void pump();
    ~EditorWindow();
    bool alive() const;
    void raise();
private:
    EditorWindow() = default;
    struct Impl;
    std::unique_ptr<Impl> d;
};
} // namespace vst
