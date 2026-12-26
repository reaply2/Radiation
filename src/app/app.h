#pragma once
// The window, the OpenGL context and the main loop.
#include "ui/workbench.h"

#include <memory>
#include <string>

struct SDL_Window;
struct SDL_GLContextState;
union SDL_Event;

namespace spline {

struct AppOptions {
    std::filesystem::path data_folder; // settings and thumbnails. Empty keeps nothing.
    std::filesystem::path map;
    std::filesystem::path game; // use this folder instead of the saved ones
    bool hidden = false;        // draws into memory, for screenshots and benchmarks
    int width = 1600, height = 960;
    std::string tools_name; // listen for spline-mcp under this name, whatever the settings say
};

class Attach;

class App {
public:
    static Result<std::unique_ptr<App>> create(const AppOptions& options);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    void run(); // until the user quits
    // Handles events and draws when needed. Sleeps while nothing happens.
    void step();
    void draw_frame(double seconds, float seconds_passed);
    // Draws until all files, textures and thumbnails are there, or time is up.
    bool settle(double seconds);
    Image picture() const; // of a hidden window
    // Draws the window once more into a picture, also when it is on the screen.
    Image shoot();
    std::vector<double> measure_frames(int count); // milliseconds, without waiting for the screen

    Editor& editor() { return *editor_; }
    Workbench& workbench() { return *workbench_; }
    MapRenderer& renderer() { return *renderer_; }
    Materials& materials() { return *materials_; }
    const GpuInfo& gpu() const { return gpu_; }
    void stop() { stop_ = true; }
    std::uint32_t window_id() const;
    double pixel_scale() const; // pixels of the picture for each unit of the interface

private:
    App() = default;
    Status start(const AppOptions& options);
    void handle(const SDL_Event& event);
    void remember_window(bool last); // last: the program closes

    SDL_Window* window_ = nullptr;
    SDL_GLContextState* context_ = nullptr;
    GpuInfo gpu_;
    bool hidden_ = false, stop_ = false, ui_ready_ = false;
    int width_ = 0, height_ = 0;
    GLuint canvas_ = 0, canvas_color_ = 0;
    void make_canvas(int width, int height);
    void drop_canvas();
    bool present_ = true; // show finished frames
    std::unique_ptr<JobSystem> jobs_;
    std::unique_ptr<Editor> editor_;
    std::unique_ptr<MapRenderer> renderer_;
    std::unique_ptr<Materials> materials_;
    std::unique_ptr<Workbench> workbench_;
    std::unique_ptr<Attach> attach_;
    std::string tools_name_;
    void update_tools(); // opens or closes the connection for AI assistants
    bool tools_wanted_ = false;
    std::uint64_t document_version_ = UINT64_MAX;
    int redraws_ = 3;       // frames still to draw
    std::vector<std::filesystem::path> dropped_; // files, until all of them are here
    bool settling_ = true;  // one more look soon, for tooltips that appear after a rest
    std::uint64_t last_time_ = 0;
    std::string title_;
    std::uint64_t moved_at_ = 0; // the window, and nobody wrote it down yet
};

// The benchmarks that need a window.
int run_window_benchmarks(App& app, const std::filesystem::path& program, const std::filesystem::path& game, const std::string& json_file, int samples, bool check);

} // namespace spline
