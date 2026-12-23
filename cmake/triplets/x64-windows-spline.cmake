# Static libraries with the shared C++ runtime, always built with Visual Studio
# 2022. Without the toolset vcpkg picks the newest Visual Studio on the machine,
# and the result does not link with a 2022 build.
set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_PLATFORM_TOOLSET v143)
