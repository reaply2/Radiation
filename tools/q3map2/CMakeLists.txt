# Builds q3map2, the program that turns a .map into a .bsp, from the source of
# NetRadiant-custom. It is a program of its own and never part of the editor.
#
#   cmake -S tools/q3map2 -B build/q3map2 -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DNETRADIANT=<its source folder> -DSTB=<folder with stb_image.h>
#   cmake --build build/q3map2 -j 8
#
# The usual build of NetRadiant needs glib, libxml2, libpng and libjpeg. q3map2
# uses a handful of their functions. The files in shim/ stand in for those, so
# nothing else has to be installed. The source folder is not changed.
cmake_minimum_required(VERSION 3.25)
project(q3map2 LANGUAGES C CXX)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR OR MSVC)
    message(FATAL_ERROR "Use GCC or Clang, and a build folder. The source of q3map2 does not build with MSVC.")
endif()

set(NETRADIANT "" CACHE PATH "The source folder of NetRadiant-custom")
set(STB "" CACHE PATH "The folder with stb_image.h")
if(NOT EXISTS ${NETRADIANT}/tools/quake3/q3map2/main.cpp)
    message(FATAL_ERROR "Set NETRADIANT to the source folder of NetRadiant-custom.")
endif()
if(NOT EXISTS ${STB}/stb_image.h)
    message(FATAL_ERROR "Set STB to the folder with stb_image.h.")
endif()

set(CMAKE_CXX_STANDARD 20)
add_compile_options(-w -fno-strict-aliasing)
add_compile_definitions(NDEBUG)
if(WIN32)
    add_compile_definitions(WIN32 _WIN32 _inline=inline)
    add_link_options(-static -s -Wl,--stack,4194304)
    set(system_libraries ws2_32 user32 gdi32 ole32)
else()
    add_compile_definitions(POSIX XWINDOWS)
    find_package(Threads REQUIRED)
    set(system_libraries Threads::Threads)
endif()

# The lists of files come from its own Makefile, so that they follow its source.
file(READ ${NETRADIANT}/Makefile makefile)
string(REGEX REPLACE "[][\\\\;]" "" lines "${makefile}")
string(REPLACE "\n" ";" lines "${lines}")
set(target "")
foreach(line IN LISTS lines)
    if(line MATCHES "^[^\t# ].*:")
        if(line MATCHES "/q3map2\\.")
            set(target q3map2)
        elseif(line MATCHES "libassimp_\\.")
            set(target assimp)
        elseif(line MATCHES "^lib(crnlib|ddslib|etclib|filematch|l_net|webplib)\\.")
            set(target q3map2)
        else()
            set(target "")
        endif()
    elseif(target AND line MATCHES "^\t((tools|libs)/[^ ]*)\\.(o|cc) ")
        foreach(ending cpp c cc)
            if(EXISTS ${NETRADIANT}/${CMAKE_MATCH_1}.${ending})
                list(APPEND ${target}_files ${NETRADIANT}/${CMAKE_MATCH_1}.${ending})
                break()
            endif()
        endforeach()
    endif()
endforeach()
if(NOT WIN32)
    list(FILTER q3map2_files EXCLUDE REGEX "l_net_wins")
    if(EXISTS ${NETRADIANT}/libs/l_net/l_net_berkley.c)
        list(APPEND q3map2_files ${NETRADIANT}/libs/l_net/l_net_berkley.c)
    endif()
endif()
list(FILTER q3map2_files EXCLUDE REGEX "common/jpeg\\.cpp$") # shim/images.cpp

# assimp brings its own zlib.
set(zlib ${NETRADIANT}/libs/assimp/contrib/zlib)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/zlib)
file(COPY_FILE ${zlib}/zconf.h.included ${CMAKE_BINARY_DIR}/zlib/zconf.h ONLY_IF_DIFFERENT)
file(COPY_FILE ${zlib}/zlib.h ${CMAKE_BINARY_DIR}/zlib/zlib.h ONLY_IF_DIFFERENT)
file(GLOB zlib_files ${zlib}/*.c)
add_library(zlib STATIC ${zlib_files})
target_include_directories(zlib PUBLIC ${CMAKE_BINARY_DIR}/zlib PRIVATE ${zlib})

set(assimp ${NETRADIANT}/libs/assimp)
add_library(assimp STATIC ${assimp_files})
target_include_directories(assimp PUBLIC ${assimp}/include PRIVATE ${assimp} ${assimp}/code ${assimp}/contrib
    ${assimp}/contrib/pugixml/src ${assimp}/contrib/unzip ${assimp}/contrib/openddlparser/include ${assimp}/contrib/rapidjson/include)
target_compile_definitions(assimp PRIVATE ASSIMP_BUILD_NO_C4D_IMPORTER ASSIMP_BUILD_NO_EXPORT ASSIMP_BUILD_NO_IFC_IMPORTER
    ASSIMP_BUILD_NO_OWN_ZLIB ASSIMP_IMPORTER_GLTF_USE_OPEN3DGC=1 MINIZ_USE_UNALIGNED_LOADS_AND_STORES=0 OPENDDLPARSER_BUILD
    RAPIDJSON_HAS_STDSTRING=1 WIN32_LEAN_AND_MEAN RAPIDJSON_NOMEMBERITERATORCLASS)
target_link_libraries(assimp PRIVATE zlib)

# One repair, in a copy: with -onlyents it looks at the shaders in the old .bsp
# before it has read any shader file, so it finds no picture for all of them.
file(READ ${NETRADIANT}/tools/quake3/q3map2/bsp.cpp source)
set(loads "\tconst auto out = StringStream( source, \".bsp\" );\n\tLoadBSPFile( out );\n")
string(FIND "${source}" "${loads}" at)
if(at EQUAL -1)
    message(FATAL_ERROR "OnlyEnts in bsp.cpp is not as expected. See if it still needs the repair here.")
endif()
string(REPLACE "${loads}" "\tLoadShaderInfo(); // moved up by SplineEditor\n${loads}" source "${source}")
string(REPLACE "\tentities.clear();\n\n\tLoadShaderInfo();\n" "\tentities.clear();\n\n" source "${source}")
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/repaired/bsp.cpp CONTENT "${source}" @ONLY)
list(FILTER q3map2_files EXCLUDE REGEX "q3map2/bsp\\.cpp$")

string(REGEX MATCH "Q3MAP_VERSION = ([^\r\n]*)" _ "${makefile}")
add_executable(q3map2 ${q3map2_files} ${CMAKE_BINARY_DIR}/repaired/bsp.cpp shim/images.cpp shim/start.cpp)
if(WIN32)
    target_sources(q3map2 PRIVATE shim/utf8.rc) # file names with any letters
endif()
target_include_directories(q3map2 PRIVATE shim ${NETRADIANT}/tools/quake3/q3map2 ${NETRADIANT}/tools/quake3/common ${NETRADIANT}/libs ${NETRADIANT}/include ${STB})
target_compile_definitions(q3map2 PRIVATE "Q3MAP_VERSION=\"${CMAKE_MATCH_1}-spline\"" "RADIANT_VERSION=\"1.6.0\"" "RADIANT_MAJOR_VERSION=\"6\"" "RADIANT_MINOR_VERSION=\"0\"" "RADIANT_ABOUTMSG=\"\"" "RADIANT_EXECUTABLE=\"radiant\"")
target_compile_options(q3map2 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>
    -include ${CMAKE_CURRENT_SOURCE_DIR}/shim/first.h)
target_link_libraries(q3map2 PRIVATE assimp zlib ${system_libraries})
