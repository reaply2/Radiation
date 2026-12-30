#pragma once
// The whole window: menus, panels, dialogs and the status bar.
#include "ui/actions.h"
#include "ui/asset_browser.h"
#include "ui/bot_panel.h"
#include "ui/game_setup.h"
#include "ui/inspector.h"
#include "ui/outliner.h"
#include "ui/guide.h"
#include "ui/lesson_panel.h"
#include "ui/play.h"
#include "ui/release_panel.h"
#include "ui/maker.h"
#include "ui/sky_panel.h"
#include "ui/script_panel.h"
#include "ui/viewport.h"
#include "ui/world_panel.h"

namespace spline {

class Workbench {
public:
    Workbench(Editor& editor, MapRenderer& renderer, Materials& materials, SDL_Window* window, const GpuInfo& gpu, const std::filesystem::path& program_folder);

    void draw(double seconds, float seconds_passed);
    void open_map(const std::filesystem::path& path); // asks about unsaved work first
    // Files that were dragged into the window. A map is opened, everything else is imported.
    void drop_files(const std::vector<std::filesystem::path>& files);
    void show_drop(bool on); // while they are held over the window
    void request_quit();
    bool quitting() const { return quit_; }
    bool needs_frames() const { return views_.moving() || release_.waits_for_view() || (show_script_ && script_.needs_frames()); }

    Viewports& views() { return views_; }
    AssetBrowser& browser() { return browser_; }
    GameSetup& setup() { return setup_; }
    Play& play() { return play_; }
    ScriptPanel& script() { return script_; }
    LessonPanel& learn() { return learn_; }
    void show_learn() { show_learn_ = focus_learn_ = true; }
    BotPanel& bots() { return bots_; }
    ReleasePanel& release() { return release_; }
    SkyPanel& sky() { return sky_; }
    Maker& maker() { return maker_; }
    WorldPanel& world() { return world_; }
    void show_world(); // the map of the Earth
    void show_bots() { show_bots_ = focus_bots_ = true; }
    void show_script() { show_script_ = focus_script_ = true; }
    void open_manual(std::string page = {}); // or the page about what is in hand
    std::function<void(const std::filesystem::path&)> open_page; // in the browser. Empty in a hidden run
    std::string tools_note; // about the connection for AI assistants, shown in the preferences
    bool tools_good = false;
    void start_play(Play::Mode mode, bool from_scratch = false); // saves first
    Actions& actions() { return actions_; }

private:
    bool bots_in_hand() const { return bots_.focused() || views_.tools().tool() == Tool::bots; } // undo and delete mean waypoints then
    void add_actions();
    void draw_menus();
    void draw_toolbar();
    void release_button();
    void draw_tools();
    void draw_start(ImVec2 low, ImVec2 high); // what to do with an empty map
    void draw_context_menu();
    void draw_objective();
    void draw_repeat();
    void draw_recovery();
    void draw_prefab_question();
    void picture_of_prefab(const std::string& name);
    void place_entity(const char* classname);
    void draw_status_bar();
    void draw_problems();
    void draw_messages();
    void draw_compile();
    void draw_play_options();
    void follow_leak(int step); // along the red line
    void draw_dialogs();
    void draw_preferences();
    void draw_about();
    void draw_format();
    void draw_error_toast();
    void default_layout(ImGuiID dock);
    void when_saved(std::function<void()> then); // offers to save first
    void save_as(std::function<void()> then = {});

    std::string manual_page_in_hand() const;

    std::filesystem::path manual_;
    Editor& editor_;
    SDL_Window* window_;
    const GpuInfo& gpu_;
    Actions actions_;
    SoundPlayer sounds_;
    Viewports views_;
    AssetBrowser browser_;
    GameSetup setup_;
    Inspector inspector_;
    Outliner outliner_;
    Play play_;
    ScriptPanel script_;
    LessonPanel learn_;
    Guide guide_;
    bool look_changed_ = false;
    BotPanel bots_;
    ReleasePanel release_;
    SkyPanel sky_;
    Maker maker_;
    WorldPanel world_;
    int objective_shapes_ = 0;  // 1 to use what is selected
    TemplateOptions objective_; // what the window for a new one shows
    bool ask_objective_ = false, ask_prefab_ = false;
    Repeat repeat_;
    std::vector<ObjectId> repeat_from_; // empty until the window is open
    bool show_repeat_ = false, repeat_changed_ = false;
    float tools_rest_ = 0; // height of the tools without the rows of buttons
    int tools_rows_ = 0;
    std::string prefab_text_, prefab_picture_;
    std::size_t leak_place_ = 0;
    std::filesystem::path compiled_for_; // the map whose compiled file is shown
    std::uint64_t compiled_runs_ = 0;
    std::uint64_t seen_log_ = 0;
    bool was_playing_ = false;

    bool quit_ = false, reset_layout_ = false;
    bool show_shortcuts_ = false, show_preferences_ = false, show_about_ = false, show_format_ = false;
    bool show_inspector_ = true, show_assets_ = true, show_problems_ = true, show_messages_ = true, show_compile_ = true, show_tools_ = true, show_outliner_ = true, show_history_ = true, show_script_ = true, focus_script_ = false, show_bots_ = true, focus_bots_ = false, show_learn_ = false, focus_learn_ = false, show_world_ = false, focus_world_ = false;
    bool map_focused_ = false, open_menu_ = false, offered_recovery_ = false, focus_map_ = true;
    std::function<void()> after_save_; // waiting for the unsaved-changes dialog
    bool ask_unsaved_ = false, ask_conflict_ = false;
    std::filesystem::path conflict_path_;
    std::function<void()> conflict_then_;
    std::uint64_t framed_document_ = UINT64_MAX;
    std::string toast_;
    std::uint64_t seen_notes_ = 0;
};

} // namespace spline
