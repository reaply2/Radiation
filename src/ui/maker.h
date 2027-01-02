#pragma once
// The windows that do a lot in one step: things that break, whole landscapes,
// the plan of a match, behaviours, scaling, find and replace, and what the map
// holds. Everything is shown in the map while its settings change.
#include "bots/balance.h"
#include "map/breakable.h"
#include "map/everyday.h"
#include "map/landform.h"
#include "script/mission.h"
#include "script/names.h"
#include "script/symmetry.h"
#include "ui/editor.h"
#include "ui/place_panel.h"

struct SDL_Window;
struct ImDrawList;

namespace spline {

class Viewports;
struct PaneInput;

class Maker {
public:
    Maker(Editor& editor, Viewports& views, SDL_Window* window);

    enum class Page { none, breaking, landscape, place, plan, behaviour, symmetry, scale, replace, rename, recipes, numbers, kinds, balance };
    void open(Page page);
    void close(); // takes back what was not kept
    Page page() const { return page_; }
    bool checking() const { return balance_job_ != nullptr; }
    const Result<Balance>* balance() const { return balance_.get(); }
    static const char* title(Page page);
    void draw();
    void fit_ground_to_selection();
    void save_height_picture();
    void load_height_picture(const std::filesystem::path& file); // in a job
    std::function<void(const std::string&, float)> draw_texture;

    // The settings, for tests and pictures too.
    BreakSpec breaking;
    bool objective = false;
    std::string objective_name = "Old Wall";
    bool allies_attack = true;
    LandSpec land;
    int theme = 0;
    PlacePanel place;
    std::function<void()> on_place; // a real place has arrived and is shown now
    MissionSpec plan;
    BehaviourSpec behaviour;
    ReplaceSpec replace;
    bool only_selection = false;
    std::string old_name, new_name; // rename everywhere
    std::string recipe = "alarm";
    std::vector<std::string> answers;
    std::function<std::string(const Entity&, const char*)> name_for; // a thing without a name
    std::function<void(NodeId)> on_node; // shows it in the script
    void rename(const std::string& name); // opens the window for this name
    bool rename_now();
    bool add_recipe_now();
    Vec3 factor{1, 1, 1};
    void change() { changed_ = begun_ = true; }
    void draw_middle(const PaneInput& pane, ImDrawList* list) const; // the line of the page Symmetry, in the map
    const std::optional<SymmetryResult>& mirrored() const { return made_half_; }
    SymmetrySpec half;
    bool keep(); // makes one undo step of what is shown

private:
    bool show(); // what the settings say, in the map
    void use_theme();
    void begin_plan();
    void draw_breaking(), draw_landscape(), draw_place(), draw_plan(), draw_behaviour(), draw_symmetry(), draw_scale(), draw_replace(), draw_rename(), draw_recipes(), draw_numbers(), draw_kinds(), draw_balance();
    void check_balance_now();
    bool slider(const char* name, double& value, double low, double high, const char* help, const char* format = "%.0f", bool curved = false);
    bool texture(const char* name, std::string& value);
    bool thing(const char* name, const char* help, std::string& value, ArgType type);
    std::string selected_name(const char* key); // gives it one when it has none
    Vec3 looked_at() const; // on the floor in front of the camera
    std::function<double(double, double, double)> floor() const;

    Editor& editor_;
    Viewports& views_;
    SDL_Window* window_;
    Page page_ = Page::none;
    bool changed_ = false, fresh_ = false, begun_ = false;
    bool look_ = false;          // moves the camera to a new place
    std::vector<ObjectId> from_; // what was selected when it opened
    Aabb size_;
    double seconds_ = 0;         // that the last preview took
    std::optional<LandResult> made_land_;
    std::optional<PlaceResult> made_place_;
    std::optional<SymmetryResult> made_half_;
    std::uint64_t half_map_ = UINT64_MAX; // the map that `half` is for
    ModelOf model_of() const;
    std::vector<ObjectId> made_;
    std::string note_;
    std::optional<std::array<Vec3, 2>> bases_; // of the last landscape
    Replaced found_;
    NameUses uses_;
    std::string name_key_, bad_name_;
    std::uint64_t found_state_ = UINT64_MAX;
    JobPtr balance_job_;
    std::shared_ptr<const Result<Balance>> balance_;
    std::pair<std::uint64_t, std::uint64_t> balance_state_{};
    std::vector<MapNumber> numbers_;
    std::uint64_t numbers_state_ = UINT64_MAX;
};

} // namespace spline
