#include "ui/game_setup.h"

#include "core/platform.h"
#include "ui/theme.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>

namespace fs = std::filesystem;

namespace spline {
namespace {

struct Question {
    JobSystem& jobs;
    PathAnswer answer;
    std::string start;
};

// SDL may call this from another thread.
void SDLCALL answered(void* data, const char* const* files, int) {
    const std::unique_ptr<Question> question(static_cast<Question*>(data));
    if (!files || !files[0]) return;
    question->jobs.post_to_main([answer = question->answer, path = path_from_utf8(files[0])] { answer(path); });
}

constexpr SDL_DialogFileFilter map_filter[] = {{"Map files", "map"}, {"All files", "*"}};
constexpr SDL_DialogFileFilter picture_filter[] = {{"Pictures", "png;tga;jpg;jpeg"}, {"All files", "*"}};
constexpr SDL_DialogFileFilter png_filter[] = {{"PNG picture", "png"}};
#if defined(_WIN32)
constexpr SDL_DialogFileFilter program_filter[] = {{"Programs", "exe"}, {"All files", "*"}};
#else
constexpr SDL_DialogFileFilter program_filter[] = {{"All files", "*"}};
#endif

Question* ask(JobSystem& jobs, const fs::path& start, PathAnswer answer) { return new Question{jobs, std::move(answer), path_to_utf8(start)}; }

} // namespace

void ask_folder(SDL_Window* window, JobSystem& jobs, const fs::path& start, PathAnswer answer) {
    Question* q = ask(jobs, start, std::move(answer));
    SDL_ShowOpenFolderDialog(answered, q, window, q->start.empty() ? nullptr : q->start.c_str(), false);
}
void ask_map_to_open(SDL_Window* window, JobSystem& jobs, const fs::path& start, PathAnswer answer) {
    Question* q = ask(jobs, start, std::move(answer));
    SDL_ShowOpenFileDialog(answered, q, window, map_filter, 2, q->start.empty() ? nullptr : q->start.c_str(), false);
}
void ask_map_to_save(SDL_Window* window, JobSystem& jobs, const fs::path& start, PathAnswer answer) {
    Question* q = ask(jobs, start, [answer = std::move(answer)](fs::path path) {
        if (path.extension().empty()) path += ".map";
        answer(std::move(path));
    });
    SDL_ShowSaveFileDialog(answered, q, window, map_filter, 2, q->start.empty() ? nullptr : q->start.c_str());
}
void ask_program(SDL_Window* window, JobSystem& jobs, const fs::path& start, PathAnswer answer) {
    Question* q = ask(jobs, start, std::move(answer));
    SDL_ShowOpenFileDialog(answered, q, window, program_filter, static_cast<int>(std::size(program_filter)), q->start.empty() ? nullptr : q->start.c_str(), false);
}

void ask_picture_to_open(SDL_Window* window, JobSystem& jobs, const fs::path& start, PathAnswer answer) {
    Question* q = ask(jobs, start, std::move(answer));
    SDL_ShowOpenFileDialog(answered, q, window, picture_filter, 2, q->start.empty() ? nullptr : q->start.c_str(), false);
}
namespace {
void ask_files(SDL_Window* window, JobSystem& jobs, const fs::path& start, std::function<void(std::vector<fs::path>)> answer, const SDL_DialogFileFilter* filter, int filters) {
    struct Questions { JobSystem& jobs; std::function<void(std::vector<fs::path>)> answer; std::string start; };
    auto* q = new Questions{jobs, std::move(answer), path_to_utf8(start)};
    SDL_ShowOpenFileDialog([](void* data, const char* const* files, int) {
        const std::unique_ptr<Questions> question(static_cast<Questions*>(data));
        std::vector<fs::path> paths;
        for (; files && *files; ++files) paths.push_back(path_from_utf8(*files));
        if (!paths.empty()) question->jobs.post_to_main([answer = question->answer, paths] { answer(paths); });
    }, q, window, filter, filters, q->start.empty() ? nullptr : q->start.c_str(), true);
}
} // namespace
void ask_places_to_open(SDL_Window* window, JobSystem& jobs, const fs::path& start, std::function<void(std::vector<fs::path>)> answer) {
    static constexpr SDL_DialogFileFilter filter[] = {{"Map data", "geojson;json;tif;tiff;asc"}, {"All files", "*"}};
    ask_files(window, jobs, start, std::move(answer), filter, 2);
}
void ask_assets_to_import(SDL_Window* window, JobSystem& jobs, const fs::path& start, std::function<void(std::vector<fs::path>)> answer) {
    static constexpr SDL_DialogFileFilter filter[] = {{"Textures, shaders, models and sounds", "tga;jpg;jpeg;png;shader;md3;mdc;obj;mtl;skin;wav;ogg;mp3;flac"}, {"All files", "*"}};
    ask_files(window, jobs, start, std::move(answer), filter, 2);
}
void ask_picture_to_save(SDL_Window* window, JobSystem& jobs, const fs::path& start, PathAnswer answer) {
    Question* q = ask(jobs, start, [answer = std::move(answer)](fs::path path) {
        if (path.extension().empty()) path += ".png";
        answer(std::move(path));
    });
    SDL_ShowSaveFileDialog(answered, q, window, png_filter, 1, q->start.empty() ? nullptr : q->start.c_str());
}

void GameSetup::open() {
    open_ = true;
    changed_ = false;
    profiles_ = editor_.settings.profiles;
    current_ = 0;
    for (std::size_t i = 0; i < profiles_.size(); ++i) {
        if (profiles_[i].name == editor_.settings.profile) current_ = i;
    }
    look();
}

// Asks the disk in a job: which games are installed, and whether each profile works.
void GameSetup::look() {
    looking_ = true;
    editor_.jobs.submit("Look for games", [this, profiles = profiles_, request = ++request_, again = !looked_, &jobs = editor_.jobs](Job&) {
        auto found = std::make_shared<std::vector<FoundGame>>();
        if (again) *found = find();
        std::vector<std::string> status;
        std::vector<std::vector<std::string>> mods;
        std::vector<std::vector<StandardPak>> paks;
        for (const GameProfile& p : profiles) {
            paks.push_back(find_standard_paks(p));
            const Status s = check_game_folder(p);
            status.push_back(s ? std::string() : s.error().text());
            std::vector<std::string>& list = mods.emplace_back();
            for (const fs::path& root : {p.base_path, p.home_path}) {
                std::error_code ec;
                if (root.empty()) continue;
                for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
                    std::error_code ignored;
                    const std::string name = path_to_utf8(it->path().filename());
                    // A mod folder holds pk3 files.
                    if (!it->is_directory(ignored) || iequals(name, "etmain") || std::find(list.begin(), list.end(), name) != list.end()) continue;
                    for (fs::directory_iterator file(it->path(), ignored), last; !ignored && file != last; file.increment(ignored)) {
                        if (iequals(path_to_utf8(file->path().extension()), ".pk3")) {
                            list.push_back(name);
                            break;
                        }
                    }
                }
            }
            std::sort(list.begin(), list.end());
        }
        jobs.post_to_main([this, found, status, mods, paks, request, again] {
            if (request != request_) return;
            looking_ = false;
            if (again) found_ = *found;
            looked_ = true;
            status_ = status;
            mods_ = mods;
            paks_ = paks;
        });
    });
}

void GameSetup::choose(GameProfile profile) {
    const std::string base = profile.name;
    for (int i = 2; std::any_of(profiles_.begin(), profiles_.end(), [&](const GameProfile& p) { return p.name == profile.name; }); ++i) profile.name = base + " " + std::to_string(i);
    profiles_.push_back(std::move(profile));
    current_ = profiles_.size() - 1;
    changed_ = true;
    look();
}

void GameSetup::apply() {
    editor_.settings.profiles = profiles_;
    editor_.settings.profile = profiles_.empty() ? "" : profiles_[current_].name;
    editor_.save_settings_soon();
    editor_.mount();
    changed_ = false;
    open_ = false;
}

void GameSetup::draw_found() {
    for (const FoundGame& game : found_) {
        const std::string path = path_to_utf8(game.profile.base_path);
        if (std::any_of(profiles_.begin(), profiles_.end(), [&](const GameProfile& p) { return p.base_path == game.profile.base_path; })) continue;
        ImGui::PushID(path.c_str());
        ImGui::BeginDisabled(!game.status);
        const bool first = editor_.settings.profiles.empty() && profiles_.empty();
        if (ImGui::Button(first ? "Use" : "Add")) {
            choose(game.profile);
            if (first) apply();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text("%s", game.profile.name.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s", path.c_str());
        if (!game.status) ImGui::TextColored(colors::warning, "    %s", game.status.error().text().c_str());
        ImGui::PopID();
        if (profiles_.size() != status_.size()) return; // one was added just now
    }
}

void GameSetup::draw_profile(GameProfile& p) {
    const float label = ImGui::GetFontSize() * 9;
    const auto row = [&](const char* name, const char* help) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        if (help[0]) tooltip(help);
        ImGui::SameLine(label);
    };
    enum class Ask { folder, program };
    const auto path_row = [&](const char* name, const char* help, fs::path GameProfile::*member, Ask kind) {
        ImGui::PushID(name);
        row(name, help);
        std::string text = path_to_utf8(p.*member);
        const float button = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2;
        ImGui::SetNextItemWidth(-button - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::InputText("##path", &text)) p.*member = path_from_utf8(text);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            changed_ = true;
            look();
        }
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) {
            // The list may change while the dialog is open, so look the profile up again.
            const auto answer = [this, member, profile = p.name](fs::path path) {
                for (GameProfile& target : profiles_) {
                    if (target.name == profile) target.*member = std::move(path);
                }
                changed_ = true;
                look();
            };
            if (kind == Ask::folder) ask_folder(window_, editor_.jobs, p.*member, answer);
            else ask_program(window_, editor_.jobs, p.*member, answer);
        }
        ImGui::PopID();
    };
    row("Name", "");
    ImGui::SetNextItemWidth(-1);
    std::string name = p.name;
    if (ImGui::InputText("##name", &name, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit()) {
        const bool taken = std::any_of(profiles_.begin(), profiles_.end(), [&](const GameProfile& other) { return &other != &p && other.name == name; });
        if (!name.empty() && !taken) {
            p.name = name;
            changed_ = true;
        }
    }
    row("Game", "Decides the order in which files are searched, and which image types count.");
    int kind = p.kind == GameKind::et260b ? 0 : 1;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::Combo("##kind", &kind, "Enemy Territory 2.60b\0ET: Legacy\0")) {
        p.kind = kind == 0 ? GameKind::et260b : GameKind::etlegacy;
        changed_ = true;
    }
    path_row("Game folder", "The folder that contains etmain. It is only read, never changed.", &GameProfile::base_path, Ask::folder);
    const std::size_t index = static_cast<std::size_t>(&p - profiles_.data());
    if (index < status_.size()) {
        ImGui::SetCursorPosX(label);
        ImGui::PushTextWrapPos(0);
        if (looking_) ImGui::TextDisabled("Checking...");
        else if (status_[index].empty()) {
            std::string there, missing;
            if (index < paks_.size()) for (const StandardPak& pak : paks_[index]) {
                std::string& list = pak.path.empty() ? missing : there;
                list += (list.empty() ? "" : ", ") + pak.name;
            }
            ImGui::TextColored(colors::good, "This folder works. Found in etmain: %s. All other pk3 files there are read too.", there.c_str());
            if (!missing.empty()) {
                ImGui::SetCursorPosX(label);
                ImGui::TextColored(colors::warning, "Missing: %s. They come with the patches of the game. Copy them from an install of version 2.60b.", missing.c_str());
            }
        }
        else ImGui::TextColored(colors::bad, "%s", status_[index].c_str());
        ImGui::PopTextWrapPos();
    }
    path_row("Home folder", "Where the game keeps your own files. Play puts the finished map there, in etmain/maps. When empty, it is the folder that the game uses by itself.", &GameProfile::home_path, Ask::folder);
    row("Mod", "The mod whose files are used on top of etmain.");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##mod", p.mod.empty() ? "none" : p.mod.c_str())) {
        if (ImGui::Selectable("none", p.mod.empty())) p.mod.clear(), changed_ = true;
        if (index < mods_.size()) {
            for (const std::string& mod : mods_[index]) {
                if (ImGui::Selectable(mod.c_str(), mod == p.mod)) p.mod = mod, changed_ = true;
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::TreeNode("Programs and more folders")) {
        path_row("Game program", "Play starts your map with it.", &GameProfile::executable, Ask::program);
        path_row("Compiler", "q3map2, which turns your map into one for the game. When empty, the editor uses its own.", &GameProfile::compiler, Ask::program);
        path_row("Omni-bot", "Its folder, with omnibot_et in it. Leave it empty to use a copy of the one in the game.", &GameProfile::omnibot_path, Ask::folder);
        ImGui::TextUnformatted("More asset folders");
        tooltip("Only the editor reads these, after all game folders.");
        for (std::size_t i = 0; i < p.extra_folders.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            const bool remove = ImGui::SmallButton("Remove");
            ImGui::SameLine();
            ImGui::TextUnformatted(path_to_utf8(p.extra_folders[i]).c_str());
            ImGui::PopID();
            if (remove) {
                p.extra_folders.erase(p.extra_folders.begin() + static_cast<std::ptrdiff_t>(i));
                changed_ = true;
                break;
            }
        }
        if (ImGui::SmallButton("Add a folder...")) {
            ask_folder(window_, editor_.jobs, {}, [this, profile = p.name](fs::path path) {
                for (GameProfile& target : profiles_) {
                    if (target.name == profile) target.extra_folders.push_back(std::move(path));
                }
                changed_ = true;
            });
        }
        ImGui::TreePop();
    }
}

void GameSetup::draw() {
    if (!open_) return;
    const ImGuiViewport* screen = ImGui::GetMainViewport();
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(screen->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(unit * 48, screen->Size.x * 0.95f), std::min(unit * 36, screen->Size.y * 0.9f)}, ImGuiCond_Appearing);
    const bool first = editor_.settings.profiles.empty();
    if (ImGui::Begin(first ? "Welcome to SplineEditor###Game folders" : "Game folders###Game folders", &open_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        ImGui::PushTextWrapPos(0);
        if (first) ImGui::TextUnformatted("Choose where Enemy Territory is installed, so that textures, models and sounds can be shown. Your game files are only read and never changed.");
        ImGui::PopTextWrapPos();
        ImGui::SeparatorText("Found on this computer");
        if (looking_ && !looked_) ImGui::TextDisabled("Looking...");
        else draw_found();
        const bool all_added = std::all_of(found_.begin(), found_.end(), [&](const FoundGame& g) { return std::any_of(profiles_.begin(), profiles_.end(), [&](const GameProfile& p) { return p.base_path == g.profile.base_path; }); });
        if (looked_ && found_.empty()) ImGui::TextDisabled("No game was found in the usual places. Choose its folder yourself.");
        else if (looked_ && all_added) ImGui::TextDisabled("Everything found is in your list.");
        if (ImGui::Button("Choose another folder...")) ask_folder(window_, editor_.jobs, {}, [this](fs::path path) { choose(profile_from_folder(path)); });

        if (!profiles_.empty()) {
            ImGui::SeparatorText("Your games");
            current_ = std::min(current_, profiles_.size() - 1);
            for (std::size_t i = 0; i < profiles_.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::RadioButton(profiles_[i].name.c_str(), current_ == i)) {
                    current_ = i;
                    changed_ = true;
                }
                ImGui::PopID();
                ImGui::SameLine();
            }
            const bool remove = ImGui::SmallButton("Remove");
            tooltip("Takes the chosen game out of this list. Nothing on the disk changes.");
            ImGui::Spacing();
            const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2;
            if (ImGui::BeginChild("##profile", {0, -footer})) draw_profile(profiles_[current_]);
            ImGui::EndChild();
            if (remove) {
                profiles_.erase(profiles_.begin() + static_cast<std::ptrdiff_t>(current_));
                current_ = 0;
                changed_ = true;
                look();
            }
        } else {
            ImGui::Dummy({0, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() - ImGui::GetStyle().ItemSpacing.y * 3});
        }
        ImGui::Separator();
        const bool good = !profiles_.empty() && current_ < status_.size() && status_[current_].empty();
        ImGui::BeginDisabled(!changed_ || looking_ || (!good && !profiles_.empty()));
        if (ImGui::Button("Use this game")) apply();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(first ? "Continue without a game" : "Cancel")) open_ = false;
        if (first) tooltip("Maps can be opened and saved, but textures and models are not shown. The window is in the File menu.");
    }
    ImGui::End();
}

} // namespace spline
