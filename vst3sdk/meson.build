# The system SDK package ships as source, so build just the parts we need.
vst3 = dependency('vst3sdk', version: '>=3.7')
sdk = get_option('vst3sdk_path')
if sdk == ''
  sdk = '/usr/src/vst3sdk'
endif
if not fs.is_dir(sdk)
  error('VST3 SDK sources not found in ' + sdk + ' (set -Dvst3sdk_path=...)')
endif

sdk_inc = include_directories(sdk, is_system: true)
sdk_args = ['-DRELEASE=1', '-DNDEBUG=1']
sdk_defaults = {
  'include_directories': sdk_inc,
  'cpp_args': sdk_args + ['-w'],
  'override_options': ['cpp_std=c++20', 'warning_level=0', 'b_lto=false'],
  'pic': true,
}

sdk_base = static_library('sdk_base',
  sdk / 'base/source/baseiids.cpp',
  sdk / 'base/source/fbuffer.cpp',
  sdk / 'base/source/fdebug.cpp',
  sdk / 'base/source/fdynlib.cpp',
  sdk / 'base/source/fobject.cpp',
  sdk / 'base/source/fstreamer.cpp',
  sdk / 'base/source/fstring.cpp',
  sdk / 'base/source/timer.cpp',
  sdk / 'base/source/updatehandler.cpp',
  sdk / 'base/thread/source/fcondition.cpp',
  sdk / 'base/thread/source/flock.cpp',
  sdk / 'pluginterfaces/base/conststringtable.cpp',
  sdk / 'pluginterfaces/base/coreiids.cpp',
  sdk / 'pluginterfaces/base/funknown.cpp',
  sdk / 'pluginterfaces/base/ustring.cpp',
  sdk / 'public.sdk/source/common/commoniids.cpp',
  sdk / 'public.sdk/source/common/commonstringconvert.cpp',
  sdk / 'public.sdk/source/common/memorystream.cpp',
  sdk / 'public.sdk/source/common/pluginview.cpp',
  sdk / 'public.sdk/source/common/threadchecker_linux.cpp',
  sdk / 'public.sdk/source/vst/vstinitiids.cpp',
  sdk / 'public.sdk/source/vst/utility/stringconvert.cpp',
  kwargs: sdk_defaults)

sdk_plugin = static_library('sdk_plugin',
  sdk / 'public.sdk/source/main/pluginfactory.cpp',
  sdk / 'public.sdk/source/main/moduleinit.cpp',
  sdk / 'public.sdk/source/vst/vstbus.cpp',
  sdk / 'public.sdk/source/vst/vstcomponentbase.cpp',
  sdk / 'public.sdk/source/vst/vstparameters.cpp',
  sdk / 'public.sdk/source/vst/vstsinglecomponenteffect.cpp',
  kwargs: sdk_defaults)

sdk_hosting = static_library('sdk_hosting',
  sdk / 'public.sdk/source/vst/hosting/connectionproxy.cpp',
  sdk / 'public.sdk/source/vst/hosting/eventlist.cpp',
  sdk / 'public.sdk/source/vst/hosting/hostclasses.cpp',
  sdk / 'public.sdk/source/vst/hosting/module.cpp',
  sdk / 'public.sdk/source/vst/hosting/module_linux.cpp',
  sdk / 'public.sdk/source/vst/hosting/parameterchanges.cpp',
  sdk / 'public.sdk/source/vst/hosting/pluginterfacesupport.cpp',
  sdk / 'public.sdk/source/vst/hosting/plugprovider.cpp',
  sdk / 'public.sdk/source/vst/hosting/processdata.cpp',
  kwargs: sdk_defaults)

sdk_plugin_dep = declare_dependency(include_directories: sdk_inc, compile_args: sdk_args,
  link_with: [sdk_plugin, sdk_base], dependencies: [vst3, threads])
sdk_host_dep = declare_dependency(include_directories: sdk_inc, compile_args: sdk_args,
  link_with: [sdk_hosting, sdk_base], dependencies: [vst3, threads, dl])
sdk_linuxmain = files(sdk / 'public.sdk/source/main/linuxmain.cpp')
