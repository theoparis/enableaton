# enableaton

An experimental open-source DAW in C++26: channel rack, piano roll, playlist and
mixer as draggable sub-windows, rendered with SDL3 + OpenGL ES 2. The host makes
no sound itself. Every instrument and effect is a VST3 plugin, including the
bundled ones and the metronome.

## Build

Needs GCC 16+ (C++26 reflection), Meson, SDL3, GLESv2, FreeType, fontconfig, X11
and the VST3 SDK sources (Arch: `pacman -S vst3sdk`; elsewhere pass
`-Dvst3sdk_path=/path/to/sdk`). Linux only for now.

    meson setup build
    ninja -C build
    ./build/src/enableaton
    meson test -C build

Plugins are searched in `$ENABLEATON_VST3_PATH`, `~/.vst3`, `/usr/lib/vst3`,
`/usr/local/lib/vst3` and `vst3/` next to the binary.

Plugin interfaces open inside the DAW. On Linux those are X11 windows, so the DAW
runs through XWayland on Wayland desktops. With `SDL_VIDEODRIVER=wayland` it runs
natively and plugin interfaces open in separate windows instead.

## Patterns

A pattern holds notes for every channel. The channel rack and the piano roll edit
the current one, and playlist clips only refer to it, so one edit changes every clip
that uses it. "Make unique" on a clip (Alt+right-click) gives it its own copy.

## Controls

| | |
|---|---|
| Space / Tab | play or stop / switch pattern and song mode |
| F4, `[` `]`, F2 | next empty pattern, previous/next pattern, rename |
| F5 F6 F7 F8 F9 | playlist, rack, piano roll, browser, mixer |
| Z-M, Q-P | play the selected channel (records when armed) |
| Left / right button | draw / erase, in every editor |
| Shift+drag, Ctrl+drag, Alt+drag | clone, box select, ignore snap |
| Ctrl+A C X V B, Del | selection in the focused editor |
| Wheel, Shift+wheel, Ctrl+wheel | scroll, scroll sideways, zoom |
| Alt+wheel (piano roll) | zoom vertically; Ctrl+wheel over the keyboard does too |
| Double-click a control | reset it; double-click a title bar to maximise |
| Ctrl + / - / 0 | interface zoom |
| Ctrl+S O N R Z Y | save, open, new, export WAV, undo, redo |

## Layout

    plugins/     bundled VST3 plugins (synth, drum, EQ, delay, reverb, limiter)
    src/core/    song model; JSON via static reflection
    src/audio/   sequencer and mixer engine
    src/vst/     VST3 hosting, native plugin windows
    src/gfx/     GLES2 renderer (no bitmap assets)
    src/ui/      toolkit and panels

## License

GPL-3.0-only, see `LICENSE`.
