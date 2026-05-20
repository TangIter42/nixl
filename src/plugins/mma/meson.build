# MMA Plugin for NIXL
# Requires: libmma_client.so (MMA Daemon client library)

cc = meson.get_compiler('cpp')
mma_client_dep = cc.find_library('mma_client', required: false)

if not mma_client_dep.found()
    message('MMA plugin will be disabled: libmma_client not found')
    message('  Install MMA and ensure libmma_client.so is in the library path')
    subdir_done()
endif

mma_sources = [
    'mma_nixl_engine.h',
    'mma_nixl_engine.cpp',
    'mma_nixl_plugin.cpp',
]

plugin_deps = [nixl_infra, nixl_common_dep, mma_client_dep, cuda_dep]

if 'MMA' in static_plugins
    mma_backend_lib = static_library('MMA',
        mma_sources,
        dependencies: plugin_deps,
        cpp_args: compile_flags,
        include_directories: [nixl_inc_dirs, utils_inc_dirs],
        install: false,
        name_prefix: 'libplugin_')
else
    mma_backend_lib = shared_library('MMA',
        mma_sources,
        dependencies: plugin_deps,
        cpp_args: ['-fPIC'],
        include_directories: [nixl_inc_dirs, utils_inc_dirs],
        install: true,
        name_prefix: 'libplugin_',
        install_dir: plugin_install_dir,
        install_rpath: '$ORIGIN/..')
    if get_option('buildtype') == 'debug'
        run_command('sh', '-c',
            'echo "MMA=' + mma_backend_lib.full_path() + '" >> ' + plugin_build_dir + '/pluginlist',
            check: true
        )
    endif
endif

mma_backend_interface = declare_dependency(link_with: mma_backend_lib)
