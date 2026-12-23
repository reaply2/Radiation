#pragma once
// The few functions of glib that q3map2 uses.
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

using gchar = char;

struct GDir {
    std::filesystem::directory_iterator at;
    std::string name;
};

inline GDir* g_dir_open(const char* path, unsigned, void*) {
    std::error_code error;
    std::filesystem::directory_iterator at(std::filesystem::path(reinterpret_cast<const char8_t*>(path)), error);
    return error ? nullptr : new GDir{at, {}};
}

inline const char* g_dir_read_name(GDir* dir) {
    if (dir->at == std::filesystem::directory_iterator()) return nullptr;
    const std::u8string name = dir->at->path().filename().u8string();
    dir->name.assign(name.begin(), name.end());
    std::error_code error;
    dir->at.increment(error);
    return dir->name.c_str();
}

inline void g_dir_close(GDir* dir) { delete dir; }

// The program runs in UTF-8 already.
inline gchar* g_locale_to_utf8(const char* text, long, void*, void*, void*) { return strdup(text); }
inline void g_free(void* p) { std::free(p); }
