inc = include_directories('.', '../plugins') # plugins/common/wave.h is shared with its panel

core = static_library('core',
  'core/project.cpp', 'core/demo.cpp', 'audio/engine.cpp', 'vst/host.cpp', 'vst/editor_x11.cpp',
  include_directories: inc,
  cpp_args: ['-freflection'],
  dependencies: [sdk_host_dep, x11, threads])
core_dep = declare_dependency(link_with: core, include_directories: inc,
  compile_args: ['-freflection'], dependencies: [sdk_host_dep, x11, threads])

executable('enableaton',
  'main.cpp', 'app.cpp', 'gfx/gfx.cpp', 'ui/ui.cpp', 'ui/toolbar.cpp', 'ui/browser.cpp',
  'ui/rack.cpp', 'ui/mixer.cpp', 'ui/pianoroll.cpp', 'ui/playlist.cpp', 'ui/pluginwin.cpp',
  'ui/wavepanel.cpp',
  dependencies: [core_dep, sdl, gles, freetype, fontconfig],
  install: true)

engine_test = executable('engine_test', '../tests/engine_test.cpp', dependencies: core_dep)
