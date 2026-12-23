# Finds the vcpkg toolchain before project() runs. Order: a toolchain given on
# the command line, .vcpkg/ in this repository, then VCPKG_ROOT.
# The versions of every dependency come from the baseline in vcpkg.json.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    foreach(root "${CMAKE_CURRENT_SOURCE_DIR}/.vcpkg" "$ENV{VCPKG_ROOT}")
        if(root AND EXISTS "${root}/scripts/buildsystems/vcpkg.cmake")
            set(CMAKE_TOOLCHAIN_FILE "${root}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "")
            break()
        endif()
    endforeach()
endif()
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    message(FATAL_ERROR
        "vcpkg was not found. Run these commands in the repository folder, then configure again:\n"
        "  git clone https://github.com/microsoft/vcpkg.git .vcpkg\n"
        "  .vcpkg/bootstrap-vcpkg.sh -disableMetrics      (bootstrap-vcpkg.bat on Windows)\n"
        "Or set VCPKG_ROOT to an existing vcpkg folder.")
endif()
