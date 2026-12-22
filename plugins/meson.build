# Every sound the DAW makes comes from a VST3 module. These are the bundled ones;
# they are ordinary plugins and load in any other VST3 host too.
bundle_arch = host_machine.cpu_family() + '-linux'
bundle_script = find_program('../tools/bundle.sh')
bundle_targets = []

foreach p : [
  ['EnableSynth', 'synth.cpp'],
  ['EnableWave', 'wave.cpp'],
  ['EnableDrum', 'drum.cpp'],
  ['EnableEQ', 'eq.cpp'],
  ['EnableDelay', 'delay.cpp'],
  ['EnableReverb', 'reverb.cpp'],
  ['EnableLimiter', 'limiter.cpp'],
]
  so = shared_module(p[0], p[1], sdk_linuxmain,
    name_prefix: '',
    dependencies: sdk_plugin_dep,
    cpp_args: ['-ffast-math', '-fno-finite-math-only', '-Wno-unused-parameter'],
    gnu_symbol_visibility: 'hidden',
    install: true,
    install_dir: get_option('libdir') / 'vst3' / (p[0] + '.vst3') / 'Contents' / bundle_arch)
  # Lay the module out as a bundle in <build>/src/vst3, where the host looks first.
  bundle_targets += custom_target(p[0] + '-bundle',
    input: so,
    output: p[0] + '.stamp',
    command: [bundle_script, '@INPUT@', meson.project_build_root() / 'src/vst3', p[0], bundle_arch, '@OUTPUT@'],
    build_by_default: true)
endforeach
