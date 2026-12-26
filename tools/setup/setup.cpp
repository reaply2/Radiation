// The Windows installer, and the program that takes the editor away again.
// It installs for one person, so it needs no administrator. One file does it all:
//   setup --make <folder> <version> <out.exe>   puts a folder into a copy of itself
//   out.exe [--silent] [--folder <folder>] [--files-only]
//   uninstall.exe [--silent]
// It uses only Windows, and the C++ runtime inside of it, because it must run
// before anything else is there.
#include <windows.h>
#include <commctrl.h>
#include <compressapi.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "cabinet.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fs = std::filesystem;
namespace {

constexpr wchar_t app[] = L"Radiation";
constexpr wchar_t uninstall_key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Radiation";
constexpr wchar_t old_key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SplineEditor"; // the old name of the editor
constexpr char end_mark[8] = {'S', 'P', 'L', 'S', 'E', 'T', 'U', 'P'};
constexpr char list_name[] = "installed.txt";
bool silent = false;

struct File {
    fs::path name;
    std::string data;
};

int say(const wchar_t* text, UINT kind = MB_ICONERROR) {
    if (silent) {
        fwprintf(stderr, L"%s\n", text);
        return kind & MB_YESNO ? IDYES : IDOK;
    }
    return MessageBoxW(nullptr, text, app, kind | MB_SETFOREGROUND);
}

std::string load(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

fs::path own_path() {
    std::wstring name(32768, L'\0');
    name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
    return name;
}

template <class T> void put(std::string& out, T value) { out.append(reinterpret_cast<const char*>(&value), sizeof value); }
template <class T> bool take(std::string_view& in, T& value) {
    if (in.size() < sizeof value) return false;
    std::memcpy(&value, in.data(), sizeof value);
    in.remove_prefix(sizeof value);
    return true;
}

fs::path from_utf8(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string to_utf8(const fs::path& p) {
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
}

// Nothing may be written or deleted outside the chosen folder.
bool stays_inside(const fs::path& name) {
    if (name.empty() || name.is_absolute() || name.has_root_name() || name.has_root_directory()) return false;
    for (const fs::path& part : name) {
        if (part == L"..") return false;
    }
    return true;
}

int make(const fs::path& folder, const std::string& version, const fs::path& out) {
    std::string plain;
    put(plain, static_cast<std::uint32_t>(version.size()));
    plain += version;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (!entry.is_regular_file()) continue;
        const std::string name = to_utf8(entry.path().lexically_relative(folder)), data = load(entry.path());
        put(plain, static_cast<std::uint32_t>(name.size()));
        put(plain, static_cast<std::uint64_t>(data.size()));
        plain += name;
        plain += data;
    }
    COMPRESSOR_HANDLE c = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &c)) return 1;
    SIZE_T room = 0, size = 0;
    Compress(c, plain.data(), plain.size(), nullptr, 0, &room);
    std::string packed(room, '\0');
    const BOOL good = Compress(c, plain.data(), plain.size(), packed.data(), packed.size(), &size);
    CloseCompressor(c);
    if (!good) return 1;
    packed.resize(size);
    std::string all = load(own_path());
    all += packed;
    put(all, static_cast<std::uint64_t>(packed.size()));
    all.append(end_mark, sizeof end_mark);
    std::ofstream file(out, std::ios::binary);
    file << all;
    file.close();
    return file ? 0 : 1;
}

struct Payload {
    std::wstring version;
    std::vector<File> files;
    std::string program; // the installer without the files
};
bool unpack(Payload& out) {
    const std::string all = load(own_path());
    constexpr std::size_t tail = 16;
    if (all.size() < tail || std::memcmp(all.data() + all.size() - 8, end_mark, 8) != 0) return false;
    std::uint64_t size = 0;
    std::memcpy(&size, all.data() + all.size() - tail, 8);
    if (size > all.size() - tail) return false;
    const char* packed = all.data() + all.size() - tail - size;
    out.program.assign(all.data(), packed);
    DECOMPRESSOR_HANDLE d = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &d)) return false;
    SIZE_T room = 0;
    Decompress(d, packed, size, nullptr, 0, &room);
    std::string plain(room, '\0');
    const BOOL good = Decompress(d, packed, size, plain.data(), plain.size(), &room);
    CloseDecompressor(d);
    if (!good) return false;
    std::string_view in(plain);
    std::uint32_t length = 0;
    if (!take(in, length) || length > in.size()) return false;
    out.version = from_utf8(in.substr(0, length)).wstring();
    in.remove_prefix(length);
    while (!in.empty()) {
        std::uint64_t bytes = 0;
        if (!take(in, length) || !take(in, bytes) || length > in.size() || bytes > in.size() - length) return false;
        File f{from_utf8(in.substr(0, length)), std::string(in.substr(length, bytes))};
        if (!stays_inside(f.name)) return false;
        in.remove_prefix(length + bytes);
        out.files.push_back(std::move(f));
    }
    return !out.files.empty();
}

fs::path known(const KNOWNFOLDERID& id) {
    PWSTR text = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &text))) out = text;
    CoTaskMemFree(text);
    return out;
}
fs::path menu_link() { return known(FOLDERID_Programs) / L"Radiation.lnk"; }
fs::path desktop_link() { return known(FOLDERID_Desktop) / L"Radiation.lnk"; }

void link(const fs::path& at, const fs::path& program) {
    IShellLinkW* shell = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell)))) return;
    shell->SetPath(program.c_str());
    shell->SetWorkingDirectory(program.parent_path().c_str());
    shell->SetDescription(L"Map editor for Wolfenstein: Enemy Territory");
    IPersistFile* file = nullptr;
    if (SUCCEEDED(shell->QueryInterface(IID_PPV_ARGS(&file)))) {
        file->Save(at.c_str(), TRUE);
        file->Release();
    }
    shell->Release();
}

bool in_use(const fs::path& file) {
    if (!fs::exists(file)) return false;
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return true;
    CloseHandle(h);
    return false;
}

bool write(const fs::path& path, const std::string& data) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << data;
    out.close();
    return static_cast<bool>(out);
}

// Deletes only what an installer wrote, by its list.
void remove_files(const fs::path& folder, const std::vector<File>* keep = nullptr) {
    // Read to the end first, because the list is itself one of the files.
    std::vector<std::string> lines;
    {
        std::ifstream list(folder / list_name);
        for (std::string line; std::getline(list, line);) lines.push_back(std::move(line));
    }
    std::vector<fs::path> folders;
    std::error_code ec;
    for (const std::string& line : lines) {
        const fs::path name = from_utf8(line);
        if (!stays_inside(name)) continue;
        bool wanted = false;
        if (keep) {
            for (const File& f : *keep) wanted |= f.name == name;
        }
        if (wanted) continue;
        fs::remove(folder / name, ec);
        for (fs::path up = name.parent_path(); !up.empty(); up = up.parent_path()) folders.push_back(up);
    }
    // Deepest first. A folder that still holds something stays.
    std::sort(folders.begin(), folders.end(), [](const fs::path& a, const fs::path& b) { return a.native().size() > b.native().size(); });
    for (const fs::path& f : folders) {
        if (fs::is_empty(folder / f, ec) && !ec) fs::remove(folder / f, ec);
    }
}

// Where the editor is under its old name, or nothing.
fs::path old_folder() {
    std::wstring text(32768, L'\0');
    auto bytes = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    if (RegGetValueW(HKEY_CURRENT_USER, old_key, L"InstallLocation", RRF_RT_REG_SZ, nullptr, text.data(), &bytes) != ERROR_SUCCESS) return {};
    text.resize(wcslen(text.c_str()));
    std::error_code ec;
    return fs::exists(fs::path(text) / list_name, ec) ? fs::path(text) : fs::path();
}

int install(fs::path folder, bool files_only) {
    Payload p;
    if (!unpack(p)) return say(L"This installer is damaged. Get it again."), 1;
    if (folder.empty()) folder = known(FOLDERID_LocalAppData) / L"Programs" / L"Radiation";
    bool desktop = true;
    if (!silent) {
        const std::wstring title = L"Install Radiation " + p.version + L"?", text = L"It goes to\n" + folder.wstring() + L"\n\nOnly your own account gets it, and your game is not changed. An older version is replaced. Your maps and settings stay.";
        const TASKDIALOG_BUTTON buttons[] = {{IDOK, L"Install"}};
        TASKDIALOGCONFIG c{};
        c.cbSize = sizeof c;
        c.dwCommonButtons = TDCBF_CANCEL_BUTTON;
        c.dwFlags = TDF_VERIFICATION_FLAG_CHECKED | TDF_ALLOW_DIALOG_CANCELLATION;
        c.pszWindowTitle = app;
        c.pszMainInstruction = title.c_str();
        c.pszContent = text.c_str();
        c.pButtons = buttons;
        c.cButtons = 1;
        c.nDefaultButton = IDOK;
        c.pszVerificationText = L"Also put it on the desktop";
        int pressed = 0;
        BOOL checked = TRUE;
        if (FAILED(TaskDialogIndirect(&c, &pressed, nullptr, &checked)) || pressed != IDOK) return 2;
        desktop = checked != FALSE;
    }
    const fs::path before = files_only ? fs::path() : old_folder();
    for (const fs::path& place : {folder, before}) {
        if (place.empty()) continue;
        for (const wchar_t* program : {L"Radiation.exe", L"SplineEditor.exe", L"spline-mcp.exe", L"q3map2.exe"}) {
            while (in_use(place / program)) {
                if (silent) return say((std::wstring(program) + L" is running. Close it first.").c_str()), 1;
                if (say((std::wstring(program) + L" is running. Close it and try again.").c_str(), MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY) return 2;
            }
        }
    }
    p.files.push_back({L"uninstall.exe", p.program});
    remove_files(folder, &p.files);
    std::string list = std::string(list_name) + "\n";
    std::uint64_t bytes = 0;
    for (const File& f : p.files) list += to_utf8(f.name) + "\n", bytes += f.data.size();
    // The list comes first, so that also a half installation can be taken away.
    bool good = write(folder / list_name, list);
    for (const File& f : p.files) good = good && write(folder / f.name, f.data);
    if (!good) return say((L"The files cannot be written to\n" + folder.wstring() + L"\nCheck that the disk is not full, and try again.").c_str()), 1;
    const fs::path program = folder / L"Radiation.exe";
    if (!files_only) {
        // The new one is complete, so the one with the old name can go.
        std::error_code ec;
        if (!before.empty()) {
            if (!fs::equivalent(before, folder, ec)) {
                remove_files(before);
                if (fs::is_empty(before, ec) && !ec) fs::remove(before, ec);
            }
            fs::remove(known(FOLDERID_Programs) / L"SplineEditor.lnk", ec);
            fs::remove(known(FOLDERID_Desktop) / L"SplineEditor.lnk", ec);
            RegDeleteKeyW(HKEY_CURRENT_USER, old_key);
        }
        link(menu_link(), program);
        if (desktop) link(desktop_link(), program);
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, uninstall_key, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
            const auto text = [&](const wchar_t* name, const std::wstring& value) { RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))); };
            const auto number = [&](const wchar_t* name, DWORD value) { RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof value); };
            const std::wstring remove = L"\"" + (folder / L"uninstall.exe").wstring() + L"\"";
            text(L"DisplayName", app), text(L"DisplayVersion", p.version), text(L"DisplayIcon", program.wstring()), text(L"InstallLocation", folder.wstring());
            text(L"UninstallString", remove), text(L"QuietUninstallString", remove + L" --silent");
            number(L"NoModify", 1), number(L"NoRepair", 1), number(L"EstimatedSize", static_cast<DWORD>(bytes / 1024));
            RegCloseKey(key);
        }
        if (!silent && say(L"Radiation is installed. You find it in the Start menu.\n\nStart it now?", MB_YESNO | MB_ICONINFORMATION) == IDYES) ShellExecuteW(nullptr, nullptr, program.c_str(), nullptr, folder.c_str(), SW_SHOWNORMAL);
    }
    return 0;
}

int uninstall(const fs::path& folder, bool files_only) {
    std::error_code ec;
    if (!fs::exists(folder / list_name, ec)) return say(L"There is no Radiation in this folder."), 1;
    if (in_use(folder / L"Radiation.exe")) return say(L"Radiation is running. Close it first."), 1;
    // The program that asked us to do this ends in a moment.
    for (int i = 0; i < 50 && in_use(folder / L"uninstall.exe"); ++i) Sleep(100);
    remove_files(folder);
    if (fs::is_empty(folder, ec) && !ec) fs::remove(folder, ec);
    if (!files_only) {
        fs::remove(menu_link(), ec);
        fs::remove(desktop_link(), ec);
        RegDeleteKeyW(HKEY_CURRENT_USER, uninstall_key);
        say(L"Radiation is gone. Your maps and settings are still there.", MB_ICONINFORMATION);
    }
    return 0;
}

} // namespace

int wmain(int count, wchar_t** args) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    fs::path folder, taken;
    bool files_only = false;
    for (int i = 1; i < count; ++i) {
        const std::wstring_view a = args[i];
        if (a == L"--make" && i + 3 < count) return make(args[i + 1], to_utf8(args[i + 2]), args[i + 3]);
        if (a == L"--silent") silent = true;
        else if (a == L"--files-only") files_only = true;
        else if (a == L"--folder" && i + 1 < count) folder = fs::absolute(args[++i]);
        else if (a == L"--remove" && i + 1 < count) taken = args[++i];
    }
    if (!taken.empty()) return uninstall(taken, files_only);
    if (_wcsicmp(own_path().filename().c_str(), L"uninstall.exe") != 0) return install(folder, files_only);

    if (!silent && say(L"Remove Radiation? Your maps and settings stay.", MB_YESNO | MB_ICONQUESTION) != IDYES) return 2;
    // A program cannot delete itself, so a copy in the temporary folder does it.
    std::error_code ec;
    const fs::path copy = fs::temp_directory_path() / L"Radiation-remove.exe";
    fs::copy_file(own_path(), copy, fs::copy_options::overwrite_existing, ec);
    if (ec) return say(L"The temporary folder cannot be written to."), 1;
    std::wstring line = L"\"" + copy.wstring() + L"\" --remove \"" + own_path().parent_path().wstring() + L"\"" + (silent ? L" --silent" : L"") + (files_only ? L" --files-only" : L"");
    STARTUPINFOW start{};
    start.cb = sizeof start;
    PROCESS_INFORMATION made{};
    if (!CreateProcessW(copy.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, fs::temp_directory_path().c_str(), &start, &made)) return say(L"The files cannot be removed."), 1;
    CloseHandle(made.hThread);
    CloseHandle(made.hProcess);
    return 0;
}
