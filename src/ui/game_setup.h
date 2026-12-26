#pragma once
// The first screen, and later the window for all game folders.
#include "ui/editor.h"

#include <functional>

struct SDL_Window;

namespace spline {

// Asks with the dialog of the system. The answer arrives on the main thread,
// and not at all when the user cancels.
using PathAnswer = std::function<void(std::filesystem::path)>;
void ask_folder(SDL_Window* window, JobSystem& jobs, const std::filesystem::path& start, PathAnswer answer);
void ask_map_to_open(SDL_Window* window, JobSystem& jobs, const std::filesystem::path& start, PathAnswer answer);
void ask_map_to_save(SDL_Window* window, JobSystem& jobs, const std::filesystem::path& start, PathAnswer answer);
void ask_program(SDL_Window* window, JobSystem& jobs, const std::filesystem::path& start, PathAnswer answer);
void ask_picture_to_open(SDL_Window* window, JobSystem& jobs, const std::filesystem::path& start, PathAnswer answer);
void ask_places_to_open(SDL_Window* window, JobSystem& jobs, const std::filesystem::path& start, std::function<void(std::vector<std::filesystem::path>)> answer); // several files
void ask_assets_to_import(SDL_Window* window, JobSystem& jobs, const std::filesystem::path& start, std::function<void(std::vector<std::filesystem::path>)> answer); // several files
void ask_picture_to_save(SDL_Window* window, JobSystem& jobs, const std::filesystem::path& start, PathAnswer answer);

class GameSetup {
public:
    GameSetup(Editor& editor, SDL_Window* window) : editor_(editor), window_(window) {}
    void open();
    bool is_open() const { return open_; }
    std::function<std::vector<FoundGame>()> find = find_installed_games; // pictures for the manual show nobody's folders
    void draw();

private:
    void look();
    void choose(GameProfile profile);
    void draw_found();
    void draw_profile(GameProfile& profile);
    void apply();

    Editor& editor_;
    SDL_Window* window_;
    bool open_ = false, looking_ = false, looked_ = false, changed_ = false;
    std::vector<FoundGame> found_;
    std::vector<GameProfile> profiles_; // being edited
    std::vector<std::string> status_;   // one per profile, empty when it is fine
    std::vector<std::vector<StandardPak>> paks_; // the same
    std::vector<std::vector<std::string>> mods_;
    std::size_t current_ = 0;
    std::uint64_t request_ = 0;
};

} // namespace spline
