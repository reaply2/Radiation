#include "vfs/profiles.h"

#include "core/file_io.h"
#include "core/platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>

#if defined(_WIN32)
#include <windows.h>
#include <shlobj.h>
#endif

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace spline {
namespace {

bool is_file(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

#if defined(_WIN32)
fs::path known_folder(const KNOWNFOLDERID& id) {
    PWSTR text = nullptr;
    fs::path path;
    if (SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &text) == S_OK) path = text;
    CoTaskMemFree(text);
    return path;
}

std::wstring registry_text(HKEY key, const wchar_t* name) {
    wchar_t text[1024];
    DWORD bytes = sizeof text;
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, text, &bytes) != ERROR_SUCCESS) return {};
    return text;
}

// Programs that registered an uninstaller and have a fitting name.
void from_registry(std::vector<std::pair<fs::path, std::string>>& out) {
    for (const auto& [root, view] : {std::pair(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY), std::pair(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY), std::pair(HKEY_CURRENT_USER, 0)}) {
        HKEY list = nullptr;
        if (RegOpenKeyExW(root, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0, KEY_READ | static_cast<REGSAM>(view), &list) != ERROR_SUCCESS) continue;
        wchar_t name[256];
        for (DWORD i = 0, length = 256; RegEnumKeyExW(list, i, name, &length, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, length = 256) {
            HKEY program = nullptr;
            if (RegOpenKeyExW(list, name, 0, KEY_READ | static_cast<REGSAM>(view), &program) != ERROR_SUCCESS) continue;
            const std::wstring title = registry_text(program, L"DisplayName");
            if (title.find(L"Enemy Territory") != std::wstring::npos || title.find(L"ET: Legacy") != std::wstring::npos || title.find(L"ET Legacy") != std::wstring::npos) {
                fs::path folder = registry_text(program, L"InstallLocation");
                if (folder.empty()) {
                    std::wstring uninstall = registry_text(program, L"UninstallString");
                    std::erase(uninstall, L'"');
                    folder = fs::path(uninstall).parent_path();
                }
                if (!folder.empty()) out.emplace_back(folder, "the list of installed programs");
            }
            RegCloseKey(program);
        }
        RegCloseKey(list);
    }
}
#else
fs::path home_folder() {
    const char* home = std::getenv("HOME");
    return home ? fs::path(home) : fs::path();
}
#endif

} // namespace

Result<std::vector<GameProfile>> parse_profiles(std::string_view text, const std::string& where) {
    const auto problem = [&](std::string message) { return Error{ErrorCode::invalid_argument, "in the configuration, " + std::move(message), where, "Compare it with the example in docs/mcp.md."}; };
    const json config = json::parse(text, nullptr, false, true);
    if (config.is_discarded()) return Error{ErrorCode::corrupt, "the configuration is not valid JSON.", where, "Compare it with the example in docs/mcp.md."};
    if (!config.is_object() || !config.contains("profiles") || !config["profiles"].is_array()) return problem("\"profiles\" must be a list.");
    std::vector<GameProfile> profiles;
    for (const json& entry : config["profiles"]) {
        const std::string at = "profiles[" + std::to_string(profiles.size()) + "]";
        if (!entry.is_object()) return problem(at + " must be an object.");
        static constexpr std::string_view texts[] = {"name", "game", "base_path", "home_path", "mod", "executable", "compiler", "omnibot_path"};
        for (const auto& [key, value] : entry.items()) {
            if (key == "extra_folders") {
                if (!value.is_array() || !std::all_of(value.begin(), value.end(), [](const json& v) { return v.is_string(); })) return problem(at + ".extra_folders must be a list of texts.");
            } else if (std::find(std::begin(texts), std::end(texts), key) == std::end(texts)) {
                return problem(at + " has an unknown key \"" + key + "\".");
            } else if (!value.is_string()) {
                return problem(at + "." + key + " must be a text.");
            }
        }
        for (const char* key : {"name", "game", "base_path"}) {
            if (!entry.contains(key)) return problem(at + " needs \"" + key + "\".");
        }
        const auto kind = game_kind_from_string(entry["game"].get<std::string>());
        if (!kind) return problem(at + ".game: " + kind.error().message);
        const auto path = [&](const char* key) { return path_from_utf8(entry.value(key, "")); };
        GameProfile profile;
        profile.name = entry["name"];
        profile.kind = *kind;
        profile.base_path = path("base_path");
        profile.home_path = path("home_path");
        profile.mod = entry.value("mod", "");
        profile.executable = path("executable");
        profile.compiler = path("compiler");
        profile.omnibot_path = path("omnibot_path");
        for (const json& folder : entry.value("extra_folders", json::array())) profile.extra_folders.push_back(path_from_utf8(folder.get<std::string>()));
        profiles.push_back(std::move(profile));
    }
    return profiles;
}

Result<std::vector<GameProfile>> read_profiles(const fs::path& file) {
    const auto contents = read_file(file, 1 << 20);
    if (!contents) return contents.error();
    return parse_profiles(*contents, path_to_utf8(file));
}

std::string write_profiles(const std::vector<GameProfile>& profiles) {
    json list = json::array();
    for (const GameProfile& p : profiles) {
        json entry{{"name", p.name}, {"game", to_string(p.kind)}, {"base_path", path_to_utf8(p.base_path)}};
        const auto add = [&](const char* key, const std::string& value) {
            if (!value.empty()) entry[key] = value;
        };
        add("home_path", path_to_utf8(p.home_path));
        add("mod", p.mod);
        add("executable", path_to_utf8(p.executable));
        add("compiler", path_to_utf8(p.compiler));
        add("omnibot_path", path_to_utf8(p.omnibot_path));
        if (!p.extra_folders.empty()) {
            json extra = json::array();
            for (const fs::path& folder : p.extra_folders) extra.push_back(path_to_utf8(folder));
            entry["extra_folders"] = std::move(extra);
        }
        list.push_back(std::move(entry));
    }
    return json{{"profiles", std::move(list)}}.dump(2) + "\n";
}

fs::path usual_home_folder(GameKind kind) {
    // Sys_DefaultHomePath in both sources: ET: Legacy uses Documents\ETLegacy or
    // ~/.etlegacy. The original uses its own folder on Windows, and ~/.etwolf.
#if defined(_WIN32)
    return kind == GameKind::etlegacy ? known_folder(FOLDERID_Documents) / "ETLegacy" : fs::path();
#else
    return home_folder().empty() ? fs::path() : home_folder() / (kind == GameKind::etlegacy ? ".etlegacy" : ".etwolf");
#endif
}

GameProfile profile_from_folder(const fs::path& folder) {
    GameProfile p;
    p.base_path = folder;
    std::error_code ec;
    // People often choose etmain, or the program, instead of the folder above.
    if (iequals(path_to_utf8(folder.filename()), "etmain") || fs::is_regular_file(folder, ec)) p.base_path = folder.parent_path();
    const fs::path& base = p.base_path;
    for (const char* name : {"etl.exe", "etl", "etl.x86_64", "etl.i386"}) {
        if (is_file(base / name)) p.executable = base / name;
    }
    const bool legacy = !p.executable.empty() || fs::is_directory(base / "legacy", ec);
    p.kind = legacy ? GameKind::etlegacy : GameKind::et260b;
    p.name = legacy ? "ET: Legacy" : "Enemy Territory 2.60b";
    if (legacy) p.mod = "legacy";
    if (p.executable.empty()) {
        for (const char* name : {"ET.exe", "et.x86", "et"}) {
            if (is_file(base / name)) p.executable = base / name;
        }
    }
    p.home_path = usual_home_folder(p.kind);
    if (!fs::is_directory(p.home_path, ec)) p.home_path.clear();
    return p;
}

std::vector<FoundGame> find_installed_games() {
    std::vector<std::pair<fs::path, std::string>> places;
#if defined(_WIN32)
    from_registry(places);
    const wchar_t* const names[] = {L"ETLegacy", L"ETLegacy32", L"ETLegacy64", L"ET Legacy", L"ET", L"Wolfenstein - Enemy Territory", L"Wolfenstein Enemy Territory", L"Enemy Territory",
                                    L"Steam\\steamapps\\common\\Wolfenstein Enemy Territory", L"GOG Galaxy\\Games\\Wolfenstein Enemy Territory"};
    std::vector<fs::path> roots = {known_folder(FOLDERID_ProgramFilesX86), known_folder(FOLDERID_ProgramFilesX64), known_folder(FOLDERID_LocalAppData) / "Programs", known_folder(FOLDERID_Documents)};
    const DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        const fs::path drive = std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":\\";
        // Fixed disks only. Asking an empty reader or a network drive can take long.
        if ((drives >> i & 1) && GetDriveTypeW(drive.c_str()) == DRIVE_FIXED) {
            for (const wchar_t* folder : {L"", L"Games", L"SteamLibrary\\steamapps\\common"}) roots.push_back(drive / folder);
        }
    }
    for (const fs::path& root : roots) {
        for (const wchar_t* name : names) places.emplace_back(root / name, "the usual folders");
    }
#else
    const fs::path home = home_folder();
    for (const char* name : {"/usr/local/games/enemy-territory", "/usr/games/enemy-territory", "/opt/enemy-territory", "/opt/etlegacy", "/usr/share/etlegacy", "/usr/lib/etlegacy", "/usr/local/share/etlegacy"}) places.emplace_back(name, "the usual folders");
    for (const char* name : {"etlegacy", "enemy-territory", "Games/etlegacy", "Games/enemy-territory", ".local/share/Steam/steamapps/common/Wolfenstein Enemy Territory", ".steam/steam/steamapps/common/Wolfenstein Enemy Territory"}) {
        if (!home.empty()) places.emplace_back(home / name, "the usual folders");
    }
#endif
    std::vector<FoundGame> found;
    for (auto& [folder, reason] : places) {
        std::error_code ec;
        if (!fs::is_directory(folder / "etmain", ec)) continue;
        const fs::path real = fs::canonical(folder, ec);
        if (ec || std::any_of(found.begin(), found.end(), [&](const FoundGame& g) { return g.profile.base_path == real; })) continue;
        FoundGame game{profile_from_folder(real), reason, {}};
        game.status = check_game_folder(game.profile);
        found.push_back(std::move(game));
    }
    std::stable_partition(found.begin(), found.end(), [](const FoundGame& g) { return static_cast<bool>(g.status); });
    return found;
}

} // namespace spline
