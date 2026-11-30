# CMake Windows build dependencies module

include_guard(GLOBAL)

include(buildspec_common)

# The libobs SDK version in buildspec.json (obs-studio, 31.1.1) is the oldest OBS the plugin runs in, so keep it at
# 31.1.x: OBS 32+ refuses to load a module compiled against a newer libobs major.minor than its own (the module's
# obs_module_ver), so raising it would drop OBS 31.1-32 users. Every libobs symbol the plugin imports exists in OBS
# 31.1.2-33.0.1; newer fields (e.g. source icons in OBS 33) are detected at run time (src/card-source.cpp).

# _check_dependencies_windows: Set up Windows slice for _check_dependencies
function(_check_dependencies_windows)
  # obs-deps and buildspec.json name architectures in lower case (x64, arm64); the VS platform is x64 or ARM64.
  string(TOLOWER "${CMAKE_VS_PLATFORM_NAME}" arch)
  set(platform windows-${arch})

  set(dependencies_dir "${CMAKE_CURRENT_SOURCE_DIR}/.deps")
  set(prebuilt_filename "windows-deps-VERSION-ARCH-REVISION.zip")
  set(prebuilt_destination "obs-deps-VERSION-ARCH")
  set(qt6_filename "windows-deps-qt6-VERSION-ARCH-REVISION.zip")
  set(qt6_destination "obs-deps-qt6-VERSION-ARCH")
  set(obs-studio_filename "VERSION.zip")
  set(obs-studio_destination "obs-studio-VERSION")
  set(dependencies_list prebuilt qt6 obs-studio)
  # The plugin doesn't use Qt (ENABLE_QT is off): skip the 235 MB Qt download for the ARM64 build.
  if(arch STREQUAL arm64 AND NOT ENABLE_QT)
    set(dependencies_list prebuilt obs-studio)
  endif()

  _check_dependencies()
endfunction()

_check_dependencies_windows()
