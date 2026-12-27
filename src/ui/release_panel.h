#pragma once
// The Release window: texts for the menus, the two pictures, and the pk3.
#include "build/objdata.h"
#include "build/package.h"
#include "map/sky_flight.h"
#include "ui/play.h"
#include "ui/viewport.h"

struct SDL_Window;

namespace spline {

class ReleasePanel {
public:
    ReleasePanel(Editor& editor, Play& play, Viewports& views, SDL_Window* window) : editor_(editor), play_(play), views_(views), window_(window) {}
    ~ReleasePanel();
    ReleasePanel(const ReleasePanel&) = delete;
    ReleasePanel& operator=(const ReleasePanel&) = delete;

    void open() { open_ = true, loaded_ = UINT64_MAX; }
    void draw();
    void update(); // once per frame, also while the window is closed
    // Both show the compiled map, so they compile first when something changed.
    void make_loading_picture(); // from the 3D view
    void import_loading_picture(const std::filesystem::path& file); // as settings.picture_fit says
    void make_command_map();     // from above, and it tells the map which area it shows
    void make_radar();           // the styled one, drawn as in Counter-Strike 2. It needs no compiled map
    bool waits_for_view() const { return want_package_ || (shooting_ && !play_.busy()); }
    void make_package();         // compiles first
    bool busy() const { return waiting_ || shooting_ || pictures_ > 0 || job_ != nullptr || want_package_ || saving_texts_; }
    const PackageResult* result() const { return result_ ? &*result_ : nullptr; }
    std::function<void()> compile; // saves and compiles the map

private:
    struct TextChange {
        std::filesystem::path file;
        ObjectiveField field;
        std::string text;
    };
    void draw_objectives();
    void set_objective(ObjectiveField field, std::string text);
    void save_objectives(); // what is waiting, one after the other
    void load();
    void shoot(); // compiles, and takes the wanted pictures when the view is ready
    void take_loading_picture();
    void take_command_map();
    void set_map_area(const MapArea& area);
    void show_map(const Image& image, bool styled);
    void save_arena();
    void save_picture(const std::string& file, Image image, std::string shader, bool transparent = false);
    std::string name() const { return map_name(editor_.path()); }

    Editor& editor_;
    Play& play_;
    Viewports& views_;
    SDL_Window* window_;
    std::filesystem::path imported_; // to fit it in another way
    bool open_ = false, waiting_ = false, compiled_ = false, has_loading_ = false, has_map_ = false;
    std::uint64_t loaded_ = UINT64_MAX;
    bool shooting_ = false, started_ = false, want_loading_ = false, want_map_ = false;
    std::uint64_t runs_ = 0;
    int pictures_ = 0; // being written
    GLuint shown_ = 0; // the last command map, to look at
    std::uint64_t shown_of_ = 0; // and its map
    bool shown_styled_ = false;
    int calm_ = 0; // frames without anything left to load
    std::optional<View> from_;
    ArenaInfo arena_;
    ObjectiveTexts objectives_;
    std::string objectives_wrong_; // why the file cannot be changed
    std::vector<TextChange> waiting_texts_;
    bool saving_texts_ = false, want_package_ = false;
    JobPtr job_;
    std::optional<PackageResult> result_;
    std::filesystem::path made_;
};

} // namespace spline
