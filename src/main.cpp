#include "app.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cstring>
#include <fstream>
#include <print>
#include <sstream>

namespace {
struct Window {
    SDL_Window* win = nullptr;
    SDL_GLContext gl = nullptr;
    ~Window() { if (gl) SDL_GL_DestroyContext(gl); if (win) SDL_DestroyWindow(win); }
};

void SDLCALL feed(void* user, SDL_AudioStream* st, int need, int) {
    auto* e = static_cast<audio::Engine*>(user);
    float buf[1024];
    while (need > 0) {
        int frames = std::min(need / 8 + (need % 8 != 0), 512);
        e->render(buf, frames);
        SDL_PutAudioStreamData(st, buf, frames * 8);
        need -= frames * 8;
    }
}

int mods() {
    auto m = SDL_GetModState();
    return (m & SDL_KMOD_SHIFT ? kShift : 0) | (m & SDL_KMOD_CTRL ? kCtrl : 0) | (m & SDL_KMOD_ALT ? kAlt : 0);
}

void screenshot(Gfx& g, const std::string& file) {
    int w, h;
    auto px = g.grab(w, h);
    auto* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px.data(), w * 4);
    if (!s || !SDL_SaveBMP(s, file.c_str())) std::println(stderr, "screenshot: {}", SDL_GetError());
    SDL_DestroySurface(s);
}

// Scripted input for UI tests, one command per line; each runs in its own frame:
//   move x y | down b | up b | wheel d | key name [mods] | keyup name | mods n | text s | wait ms | shot file | quit
struct Script {
    std::vector<std::string> lines;
    size_t at = 0;
    double until = 0;
    int mod = 0;
    bool active = false;
};

void usage() {
    std::println("usage: enableaton [options] [song.eton]\n"
                 "  --scale N        interface zoom (default: display scale)\n"
                 "  --size WxH       initial window size\n"
                 "  --render F.wav   render the song without opening a window\n"
                 "  --list-plugins   print the VST3 classes found\n"
                 "  --script FILE    drive the UI from a script (testing)\n"
                 "  --new            start with an empty song instead of the demo");
}
} // namespace

int main(int argc, char** argv) {
    std::string file, render, script;
    float zoom = 0;
    int W = 1512, H = 942;
    bool empty = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 < argc) return argv[++i];
            std::println(stderr, "{} needs a value", a);
            std::exit(2);
        };
        if (a == "--scale") zoom = std::clamp(std::strtof(next().c_str(), nullptr), .5f, 4.f);
        else if (a == "--size") { if (std::sscanf(next().c_str(), "%dx%d", &W, &H) != 2) { usage(); return 2; } }
        else if (a == "--render") render = next();
        else if (a == "--script") script = next();
        else if (a == "--new") empty = true;
        else if (a == "--list-plugins") {
            for (auto& c : vst::scan()) std::println("{}  {:<20} {:<16} {}", c.uid, c.name, c.category, c.path);
            return 0;
        } else if (a == "--help" || a == "-h") { usage(); return 0; }
        else if (a.starts_with("-")) { usage(); return 2; }
        else file = a;
    }
    vst::init();

    if (!render.empty()) {
        try {
            auto p = file.empty() ? demoProject() : Project::load(file);
            auto fix = [](PluginRef& r) {
                if (r.uid.empty()) return;
                std::string err;
                r.inst = vst::Plugin::create(r.uid, 48000, err);
                if (r.inst) r.inst->loadState(r.state);
                else std::println(stderr, "warning: {}: {}", r.name, err);
            };
            for (auto& c : p.channels) fix(c.plugin);
            for (auto& m : p.mix) for (auto& s : m.slots) fix(s.plugin);
            audio::Engine e(48000);
            std::println("wrote {:.1f} s to {}", e.exportWav(p, render), render);
            return 0;
        } catch (const std::exception& e) { std::println(stderr, "render: {}", e.what()); return 1; }
    }

    // Plugin GUIs on Linux are X11 windows and can only be embedded in another one,
    // so prefer XWayland. SDL_VIDEODRIVER=wayland overrides this.
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1"); // Ctrl+C in the terminal still ends the program
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::println(stderr, "SDL: {}", SDL_GetError()); return 1; }
    SDL_SetAppMetadata("enableaton", "0.1.0", "org.enableaton.daw");
    int rc = 0;
    try {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        Window w;
        w.win = SDL_CreateWindow("enableaton", W, H, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!w.win) throw std::runtime_error(SDL_GetError());
        w.gl = SDL_GL_CreateContext(w.win);
        if (!w.gl) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetSwapInterval(1);

        // Audio is optional: without a device the editor still works.
        SDL_AudioSpec dev{}, spec{SDL_AUDIO_F32, 2, 48000};
        bool sound = SDL_InitSubSystem(SDL_INIT_AUDIO);
        if (sound && SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &dev, nullptr) && dev.freq >= 22050) spec.freq = dev.freq;

        Gfx gfx;
        App app(gfx, spec.freq);
        app.x11Window = static_cast<unsigned long>(SDL_GetNumberProperty(SDL_GetWindowProperties(w.win), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
        SDL_AudioStream* stream = nullptr;
        if (!file.empty()) app.open(file);
        if (app.p.mix.empty()) { if (empty || !file.empty()) app.newProject(); else app.adopt(demoProject(), ""); }
        if (sound) {
            SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
            stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, &app.eng);
        }
        if (stream) SDL_ResumeAudioStreamDevice(stream);
        else app.ui.say(std::format("No audio device: {}", SDL_GetError()), 10);
        app.pauseAudio = [stream](bool on) {
            if (!stream) return;
            if (on) { SDL_PauseAudioStreamDevice(stream); SDL_LockAudioStream(stream); } // wait out a running callback
            else { SDL_UnlockAudioStream(stream); SDL_ResumeAudioStreamDevice(stream); }
        };
        app.fileDialog = [&](bool save, const char* ext, std::function<void(std::string)> fn) {
            struct Req { App* app; std::function<void(std::string)> fn; };
            static const SDL_DialogFileFilter song[] = {{"enableaton song", "eton"}}, wav[] = {{"WAV audio", "wav"}};
            auto cb = [](void* u, const char* const* files, int) {
                std::unique_ptr<Req> r(static_cast<Req*>(u));
                if (!files) r->app->post([a = r->app, e = std::string(SDL_GetError())] { a->ui.say("File dialog: " + e, 8); });
                else if (*files) r->app->post([fn = r->fn, f = std::string(*files)] { fn(f); });
            };
            auto* rq = new Req{&app, std::move(fn)};
            auto* flt = !std::strcmp(ext, "wav") ? wav : song;
            if (save) SDL_ShowSaveFileDialog(cb, rq, w.win, flt, 1, nullptr);
            else SDL_ShowOpenFileDialog(cb, rq, w.win, flt, 1, nullptr, false);
        };

        Script sc;
        if (!script.empty()) {
            std::ifstream f(script);
            for (std::string l; std::getline(f, l);) if (!l.empty() && l[0] != '#') sc.lines.push_back(l);
            sc.active = true;
        }

        Input in;
        float scale = 1;
        std::string shot, title;
        SDL_StartTextInput(w.win);
        bool vsync = true;
        Uint64 lastFrame = 0;
        while (!app.quit) {
            int pw, ph, lw, lh;
            SDL_GetWindowSizeInPixels(w.win, &pw, &ph);
            SDL_GetWindowSize(w.win, &lw, &lh);
            float density = lw > 0 ? float(pw) / float(lw) : 1;
            scale = zoom > 0 ? zoom : std::max(1.f, SDL_GetWindowDisplayScale(w.win));

            for (int b = 0; b < 3; ++b) in.pressed[b] = in.released[b] = false;
            in.dbl = false;
            in.wheel = in.dx = in.dy = 0;
            float ox = in.x, oy = in.y;
            in.mods = sc.active ? sc.mod : mods();

            auto button = [&](int b, bool down, int clicks) {
                if (b < 0 || b > 2) return;
                in.down[b] = down;
                (down ? in.pressed : in.released)[b] = true;
                in.dbl = down && clicks >= 2 && clicks % 2 == 0;
            };
            if (sc.active && SDL_GetTicks() >= sc.until) {
                if (sc.at >= sc.lines.size()) break;
                std::istringstream s(sc.lines[sc.at++]);
                std::string cmd, a;
                s >> cmd;
                float x = 0, y = 0;
                static float px = -9, py = -9;
                static uint64_t when = 0;
                if (cmd == "move") { s >> x >> y; in.x = x; in.y = y; }
                else if (cmd == "down") {
                    int b = 0; s >> b;
                    bool dbl = std::hypot(in.x - px, in.y - py) < 3 && SDL_GetTicks() - when < 400;
                    button(b, true, dbl ? 2 : 1);
                    px = dbl ? -9 : in.x; py = in.y; when = SDL_GetTicks();
                } else if (cmd == "up") { int b = 0; s >> b; button(b, false, 1); }
                else if (cmd == "wheel") s >> in.wheel;
                else if (cmd == "mods") s >> sc.mod;
                else if (cmd == "key" || cmd == "keyup") { s >> a; app.key(int(SDL_GetKeyFromName(a.c_str())), sc.mod, cmd == "key", false); }
                else if (cmd == "text") { std::getline(s >> std::ws, a); app.ui.typed(a); }
                else if (cmd == "wait") { double ms = 0; s >> ms; sc.until = double(SDL_GetTicks()) + ms; }
                else if (cmd == "shot") s >> shot;
                else if (cmd == "save") { s >> a; app.save(a); }
                else if (cmd == "open") { s >> a; app.open(a); }
                else if (cmd == "native") { s >> a; app.openPlugin(a); std::string t, e; if (auto* r = app.pluginRef(a, t); r && r->inst && !r->inst->openEditor(e)) std::println("native: {}", e); else std::println("native: {}", r && r->inst ? "ok" : "no such plugin"); }
                else if (cmd == "state") {
                    std::println("clips={} patterns={} channels={} pattern={} pos={:.1f} playing={} poly={}", app.p.clips.size(), app.p.patterns.size(), app.p.channels.size(),
                                 app.p.pattern(app.p.curPattern)->name, app.eng.position.load(), app.eng.playing.load(), app.eng.voices.load());
                    for (auto& win : app.ui.wins) std::println("  win {} open={} {:.0f},{:.0f} {:.0f}x{:.0f}", win.id, win.open, win.r.x, win.r.y, win.r.w, win.r.h);
                    if (auto* n = app.p.pattern(app.p.curPattern)->find(app.p.curChannel)) for (auto& k : *n) std::println("  note {}+{} key {} vel {:.2f}", k.start, k.len, k.key, k.vel);
                } else if (cmd == "quit") app.quit = true;
            }

            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                bool cut = false; // clicks end the batch so press and release never share a frame
                switch (e.type) {
                case SDL_EVENT_QUIT: break; // follows CLOSE_REQUESTED, which asks first
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED: app.askQuit(); break;
                case SDL_EVENT_MOUSE_MOTION: if (!sc.active) { in.x = e.motion.x * density / scale; in.y = e.motion.y * density / scale; } break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: {
                    if (sc.active) break;
                    if (e.button.down && !(SDL_GetWindowFlags(w.win) & SDL_WINDOW_INPUT_FOCUS)) vst::focusHost();
                    in.x = e.button.x * density / scale; in.y = e.button.y * density / scale;
                    int b = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : e.button.button == SDL_BUTTON_MIDDLE ? 2 : -1;
                    button(b, e.button.down, e.button.clicks);
                    SDL_CaptureMouse(in.down[0] || in.down[1] || in.down[2]); // drags continue outside the window
                    cut = true;
                    break;
                }
                case SDL_EVENT_MOUSE_WHEEL: if (!sc.active) in.wheel += e.wheel.y; break;
                case SDL_EVENT_WINDOW_MOUSE_LEAVE: // also when entering an embedded plugin
                    if (!sc.active && !app.ui.busy()) in.x = in.y = ox = -1;
                    break;
                case SDL_EVENT_WINDOW_FOCUS_LOST: if (!sc.active) for (bool& d : in.down) d = false; break;
                case SDL_EVENT_TEXT_INPUT: if (!(mods() & (kCtrl | kAlt))) app.ui.typed(e.text.text); break;
                case SDL_EVENT_DROP_FILE: if (std::string f = e.drop.data; f.ends_with(".eton")) app.guard("Open", [&app, f] { app.open(f); }); break;
                case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: {
                    int k = int(e.key.key);
                    if (e.key.down && (mods() & kCtrl) && (k == SDLK_EQUALS || k == SDLK_PLUS || k == SDLK_KP_PLUS || k == SDLK_MINUS || k == SDLK_KP_MINUS || k == SDLK_0)) {
                        zoom = k == SDLK_0 ? 0 : std::clamp(scale * (k == SDLK_MINUS || k == SDLK_KP_MINUS ? 1 / 1.1f : 1.1f), .5f, 4.f);
                        break;
                    }
                    bool prompt = app.ui.typing();
                    app.key(k, mods(), e.key.down, e.key.repeat);
                    // The key that opened a prompt must not also be typed into it.
                    if (!prompt && app.ui.typing()) SDL_FlushEvent(SDL_EVENT_TEXT_INPUT);
                    break;
                }
                default: break;
                }
                if (cut) break;
            }
            if (ox >= 0) { in.dx = in.x - ox; in.dy = in.y - oy; }

            gfx.begin(pw, ph, scale);
            app.frame(in, {0, 0, float(pw) / scale, float(ph) / scale}, double(SDL_GetTicks()) / 1000);
            gfx.end();
            if (!shot.empty()) { screenshot(gfx, shot); shot.clear(); }
            // A plugin's child window over ours can make a vsynced swap block for
            // up to a second on XWayland, so pace frames by the clock meanwhile.
            if (bool v = !vst::editorEmbedded(); v != vsync) SDL_GL_SetSwapInterval((vsync = v) ? 1 : 0);
            SDL_GL_SwapWindow(w.win);
            vst::pumpEditors();
            Uint64 now = SDL_GetTicksNS();
            if (!vsync) {
                auto* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(w.win));
                Uint64 due = lastFrame + Uint64(1e9 / (mode && mode->refresh_rate >= 30 ? mode->refresh_rate : 60.f));
                if (now < due) { SDL_DelayPrecise(due - now); now = due; }
            }
            lastFrame = now;
            std::string t = std::format("{}{} - enableaton", app.p.title, app.unsaved() ? " *" : "");
            if (t != title) SDL_SetWindowTitle(w.win, (title = t).c_str());
            if (SDL_GetWindowFlags(w.win) & SDL_WINDOW_MINIMIZED) SDL_Delay(30);
        }
        if (stream) SDL_DestroyAudioStream(stream);
    } catch (const std::exception& e) {
        std::println(stderr, "enableaton: {}", e.what());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "enableaton", e.what(), nullptr);
        rc = 1;
    }
    vst::shutdown();
    SDL_Quit();
    return rc;
}
