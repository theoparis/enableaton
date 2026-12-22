project('enableaton', 'cpp',
  version: '0.1.0',
  license: 'GPL-3.0-only',
  license_files: 'LICENSE',
  meson_version: '>=1.4.0',
  default_options: ['cpp_std=c++26', 'buildtype=debugoptimized', 'warning_level=2', 'b_ndebug=if-release'])

cpp = meson.get_compiler('cpp')
fs = import('fs')

# Project (de)serialisation is generated with C++26 static reflection (P2996).
if not cpp.has_multi_arguments('-std=c++26', '-freflection')
  error('enableaton needs a compiler with C++26 reflection (GCC >= 16)')
endif

add_project_arguments('-Wno-missing-field-initializers', language: 'cpp')

sdl = dependency('sdl3', version: '>=3.2')
gles = dependency('glesv2')
freetype = dependency('freetype2')
fontconfig = dependency('fontconfig')
x11 = [dependency('x11'), dependency('xext')]
threads = dependency('threads')
dl = cpp.find_library('dl', required: false)

subdir('vst3sdk')
subdir('plugins')
subdir('src')

test('engine', engine_test, depends: bundle_targets, workdir: meson.project_build_root(), timeout: 60)
