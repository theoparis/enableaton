# enableaton

An experimental open-source DAW in C++26: channel rack, piano roll, playlist and
mixer as draggable sub-windows, rendered with SDL3 + OpenGL ES 2. The host makes
no sound itself. Every instrument and effect is a VST3 plugin, including the
bundled ones and the metronome.

## Build

Needs a C++26 compiler, Meson, SDL3, GLESv2, FreeType, fontconfig, X11 and the
VST3 SDK sources (Arch: `pacman -S vst3sdk`; elsewhere pass
`-Dvst3sdk_path=/path/to/sdk`). Serialization uses explicit field tables, not
compiler reflection extensions. Linux only for now.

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

## Enable Wave

A wavetable synth: two oscillators with 12 morphing tables, unison and phase warps
(sync, bend, squeeze, crush, fold, FM), sub, noise, a filter, two envelopes, two LFOs,
four macros and an eight-slot modulation matrix. Add it from the browser under
Generators > Synth.

- Drag up or down in a wavetable display to move through the table.
- Drag an ENV, LFO or macro tab onto a knob to modulate it, or right-click the knob.
  The coloured arc shows the reach; set the amount in the matrix.
- Drag the points in the envelope display, or anywhere in the filter curve.
- KNOBS in the title bar shows every parameter.

The panel is drawn by the DAW. In other hosts the plugin works with the host's
generic parameter view.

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

    plugins/     bundled VST3 plugins (synth, wavetable synth, drum, EQ, delay, reverb, limiter)
    src/core/    song model; JSON via explicit field tables
    src/audio/   sequencer and mixer engine
    src/vst/     VST3 hosting, native plugin windows
    src/gfx/     GLES2 renderer (no bitmap assets)
    src/ui/      toolkit and panels

## License

GPL-3.0-only, see `LICENSE`.
