# 4. vcpkg lives in `.vcpkg`, and builds with Visual Studio 2022

Date: 2026-12-23. Status: accepted.

## Decision

The build looks for vcpkg in `.vcpkg/` inside the repository folder first and in `VCPKG_ROOT` second. The folder is ignored by git. Versions come from the baseline in `vcpkg.json`.

On Windows we use our own triplet, `cmake/triplets/x64-windows-spline.cmake`: static libraries, the shared C++ runtime, and the v143 toolset. Without a fixed toolset vcpkg picks the newest Visual Studio it finds. On a machine that also has Visual Studio 2026 the libraries then did not link with our 2022 build.

## Consequences

- A build does not depend on a vcpkg that some other project changes.
- Moving to Visual Studio 2026 means changing the triplet and the generator in `CMakePresets.json` together.
