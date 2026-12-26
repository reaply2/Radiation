#pragma once
// The values of what is selected, and the textures of its sides.
#include "ui/asset_browser.h"
#include "ui/editor.h"
#include "ui/tools.h"

#include <imgui.h>

namespace spline {

class Inspector {
public:
    Inspector(Editor& editor, Materials& materials, AssetBrowser& browser) : editor_(editor), materials_(materials), browser_(browser) {}

    void draw();
    // Classes made from brushes, or those for a point. True when one was chosen.
    bool class_list(bool brushes, std::string& chosen);
    std::function<void()> show_models; // in the asset browser
    std::function<void(const BuildingSite&, Tools::Site)> on_site; // the next click changes it
    std::function<void(const Vehicle&, Tool)> on_vehicle_add; // a roadblock, or gold to steal
    std::function<void(const Vehicle&)> on_vehicle; // its way is changed with the mouse

private:
    int strength_ = 1000; // of the vehicle, while somebody types
    void draw_map();
    // Of a brush, a patch or an unknown block. Null when it is gone.
    const Primitive* primitive(ObjectId id) const;
    void draw_placement();
    void draw_stairs(const FoundStairs& found);
    void draw_fence(const FoundFence& found);
    void draw_post(const FoundPost& found);
    void draw_base(const FoundBase& found);
    std::string post_name_, base_name_; // while they are typed
    void draw_entity(ObjectId id);
    void draw_key(const EntityClass* known, const std::string& key, const std::string& value);
    void draw_surfaces();
    void draw_uv(float side);
    // A field that shows its effect at once and makes one undo step.
    bool live_field(const char* name, double& value, float speed, const char* format = "%.6g");

    Editor& editor_;
    Materials& materials_;
    AssetBrowser& browser_;
    char class_text_[64] = {}, new_key_[128] = {};
    Vec3 base_;                    // when a field became active
    double change_[4] = {0, 0, 0, 100}; // shift x y, turn, scale in percent
    double repeat_[2] = {1, 1};
    bool shifting_ = false;
    ImVec2 drag_start_;
    std::string opened_key_;

    // What the panel says about the selection. Looking at every side of a
    // large selection takes too long to do it for each picture.
    struct Summary {
        std::uint64_t selection = UINT64_MAX, document = UINT64_MAX, state = UINT64_MAX, script = UINT64_MAX;
        std::vector<ObjectId> entities;
        std::vector<ShaderId> shaders;
        std::vector<FaceRef> faces; // the first two are enough
        ObjectId first = 0;         // brush or patch
        bool patches = false;
        MapStats stats;
        std::size_t blockers = 0;       // invisible blocks in the selection
        std::optional<Blocks> stops;    // the same for all of them
        std::optional<BuildingSite> site;
        std::optional<FoundStairs> stairs; // when only these are selected
        std::optional<FoundFence> fence;
        std::optional<FoundPost> post;  // that the first one belongs to
        std::optional<FoundBase> base;
        std::optional<Vehicle> vehicle; // that the first one belongs to
        std::optional<VehicleSettings> settings;
    };
    void summarize();
    Summary now_;
};

} // namespace spline
