#pragma once
// The state of the editor and everything it can do, without a window. All slow
// work runs in jobs, and results arrive on the main thread.
#include "core/jobs.h"
#include "map/asset_check.h"
#include "map/building.h"
#include "map/check.h"
#include "map/edit.h"
#include "map/everyday.h"
#include "map/io.h"
#include "map/group.h"
#include "map/prefab.h"
#include "map/scene.h"
#include "render/materials.h"
#include "script/lesson.h"
#include "script/templates.h"
#include "script/vehicle.h"
#include "ui/bot_session.h"
#include "ui/script_session.h"
#include "ui/settings.h"
#include "vfs/map_sets.h"
#include "vfs/watch.h"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <unordered_set>

namespace spline {

constexpr const char* objective_step = "Objective: "; // begins the undo steps that change the map and the script

enum class AssetKind { texture, shader, model, sound, prefab };
struct AssetItem {
    std::string name; // what the game calls it
    std::string file; // image, script, model or sound
    AssetKind kind = AssetKind::texture;
    // Some shaders of the game name pictures that it does not have.
    enum class Picture : std::uint8_t { found, tool, lost } picture = Picture::found;
    std::uint8_t group = 0; // of texture_groups() and so on. See vfs/asset_groups.h
    bool imported = false;  // a file of the user, see vfs/import.h
};
using AssetList = std::vector<AssetItem>;
// What a drag from the asset browser carries.
struct AssetDrag {
    static constexpr const char* type = "ASSET";
    char name[256];
    AssetKind kind;
};

struct Problem {
    Severity severity = Severity::warning;
    std::string text, hint;
    ObjectId object = 0; // 0 when there is nothing to jump to
    Fix fix = Fix::none; // what one click can do about it
};

struct FaceRef {
    ObjectId brush = 0;
    int side = 0;
    friend bool operator==(const FaceRef&, const FaceRef&) = default;
};

class Editor {
public:
    Editor(JobSystem& jobs, std::filesystem::path data_folder, Settings loaded);
    ~Editor();

    JobSystem& jobs;
    const std::filesystem::path data_folder;

    // Files of the user that all maps can use. See vfs/import.h.
    std::filesystem::path library; // the data folder, also when the settings are not kept there
    std::filesystem::path imported_folder() const { return library.empty() ? std::filesystem::path() : library / "imported"; }
    GameProfile with_imported(GameProfile profile) const; // so that the compiler, the game and a release get them
    void import_assets(std::vector<std::filesystem::path> files); // also whole folders
    void remove_imported_asset(const std::string& file, const std::string& name); // moves its files to the folder "removed"
    bool importing() const { return import_job_ != nullptr; }
    std::function<void(const std::string&)> on_imported; // with the name of the first one
    Settings settings;
    void save_settings_soon(); // in a job
    void save_settings_now();  // when the program closes, because no new job runs then
    std::shared_ptr<const Catalogue> catalogue = std::make_shared<Catalogue>();
    void set_catalogue(Catalogue loaded);
    GameKind game() const { return settings.active() ? settings.active()->kind : GameKind::etlegacy; }

    // ---- Game files
    AssetsPtr assets;                        // null until the first folder is ready
    std::shared_ptr<const std::vector<MapSet>> map_sets = std::make_shared<std::vector<MapSet>>(); // comes a little later than the list
    std::shared_ptr<const AssetList> asset_list = std::make_shared<AssetList>();
    std::uint64_t assets_version = 0;
    bool mounting() const { return mount_job_ != nullptr; }
    void mount(); // reads the active profile again
    std::function<void()> on_assets; // new files are ready

    // ---- The open map
    const MapDocument& document() const { return *document_; }
    MapDocument& document() { return *document_; }
    const Scene& scene() const { return scene_; }
    const std::filesystem::path& path() const { return path_; }
    std::string title() const;
    // The map, its script or its bot files. What a lesson does in the practice map does not count.
    bool modified() const { return !(practicing() && path_.empty() && document_->history().state() == practice_state_) && (document_->history().modified() || script.modified() || bots.modified()); }
    // The small map that the lessons use, with an empty script.
    std::shared_ptr<const Lessons> lessons;
    bool open_practice();
    bool practicing() const { return practice_version_ == document_version && document_version != 0; }
    ScriptSession script{*this};
    BotSession bots{*this};
    void script_changed(); // for the copies after a crash
    bool loading() const { return load_job_ != nullptr; }
    bool saving() const { return save_job_ != nullptr; }
    const std::optional<FileStamp>& stamp() const { return stamp_; }
    // For a change or a save of the document that somebody else made.
    void changed_outside() { sync(); }
    void saved_outside(const std::filesystem::path& path, const FileStamp& stamp, std::uint64_t state);
    // Bumped when another map is open. The renderer starts over then.
    std::uint64_t document_version = 0;

    void new_map();
    FaceFormat new_format() const; // of the brushes in a new map
    std::unique_ptr<MapDocument> empty_document() const;
    void open(const std::filesystem::path& path);
    // An empty path means the current one. Without replace it stops when the
    // file changed on disk, and calls on_conflict.
    void save(std::filesystem::path path = {}, bool replace = false, std::function<void()> then = {});
    std::function<void(std::filesystem::path, std::function<void()>)> on_conflict;

    // Runs an edit as one undo step and reports a failure.
    bool edit(const char* label, const std::function<Status(MapEdit&)>& change);
    // A change that follows the mouse. Each call takes the last one back first,
    // and finish_live makes one undo step of it. A failure shows nothing and
    // is kept in live_error.
    bool live(const char* label, const std::function<Status(MapEdit&)>& change);
    bool finish_live(); // false when there was nothing to keep
    void cancel_live();
    bool live_active() const { return live_ != nullptr; }
    const std::string& live_error() const { return live_error_; }
    // One step that changed the map and the script together goes back in both.
    void undo();
    void redo();
    void undo_script();
    void redo_script();
    void go_to_step(std::size_t position); // in the undo history
    std::function<void(const Scene::Changes&)> on_scene; // after every change of the scene

    // ---- Selection
    const std::vector<ObjectId>& selection() const { return selection_; }
    std::uint64_t selection_version = 0;
    void select(std::vector<ObjectId> objects);
    void toggle(ObjectId object); // with all that belongs to it
    bool selected(ObjectId object) const;
    // Single sides of brushes, for textures. Selecting objects forgets them.
    const std::vector<FaceRef>& faces() const { return faces_; }
    void select_face(FaceRef face, bool add);
    void select_faces(std::vector<FaceRef> faces);
    void select_all();
    void select_inverse();
    void select_same_texture();
    void select_alike();    // all of the same kind
    void select_in_box(bool touching); // what is inside the box around the selection, or touches it
    std::vector<ObjectId> inside(const std::function<bool(const Aabb&)>& test) const; // whole objects, groups as one
    // The entity when it is a brush entity such as a group or a door, or the object itself.
    ObjectId whole(ObjectId object) const;
    Aabb selection_bounds() const;
    // What a click on this ray picks. Another click on the same place goes one deeper.
    // A click on a part of a group picks the group first.
    std::optional<ObjectId> pick(const Ray& ray, bool deeper, bool smallest = false);
    // What can be seen on this ray, nearest first. It respects the view options.
    std::vector<Hit> visible_hits(const Ray& ray) const;
    std::vector<ObjectId> touching(const Aabb& box) const; // brushes and patches
    std::function<void(ObjectId)> on_show; // look at this object

    // A ready-made objective: things in the map and nodes in the script.
    Extent extent() const; // how large loaded models are
    bool add_objective(TemplateOptions options);
    bool can_drive_on(const SceneObject& object) const; // ground, floors and streets, but no models and no areas
    Floor road_floor() const; // the height of such things just below a place
    // Changes the map and the script as one undo step.
    // Of a vehicle, its roadblocks or its load: the map and the script in one step.
    bool edit_vehicle(const std::string& what, const std::function<Status(const VehicleWork&)>& change);
    bool edit_both(const std::string& what, const std::function<Status(MapEdit&, Graph&)>& change);

    // ---- Changes to the selection, each one undo step
    void delete_selection();
    void duplicate(Vec3 offset);
    std::string copy() const; // as map text, which other map editors understand
    void paste(const std::string& text, std::optional<Vec3> center);
    void nudge(Vec3 offset);
    void turn(Vec3 axis, double degrees);
    void flip(int axis);
    void drop_to_ground(); // each thing on its own, groups as one
    void hollow();
    void carve();
    void join();
    void group();
    void ungroup();
    void ungroup(const std::string& name);
    void make_entity(std::string_view classname);
    void set_detail(bool detail);
    void hide_covered(); // sides that nobody can see get caulk
    void import_map(const std::filesystem::path& path); // everything of another map, in a job
    void connect_selection();
    void ready_room();
    void snap_to_grid();
    void set_key(const std::string& key, const std::string& value); // on all selected entities. Empty removes it
    void set_flag(int bit, bool on); // one check mark of spawnflags on all selected entities. The others of each stay
    std::vector<ObjectId> selected_entities() const;
    bool has_brushes() const;

    // ---- Textures
    // How a brush calls this texture, shader or picture. Empty when it cannot have it.
    std::string brush_name(const std::string& asset) const;
    void use_texture(const std::string& name); // the one to paint with
    bool is_sky(const std::string& name) const;
    bool can_be_seen(const std::string& name) const; // on a block in the game
    // The chosen texture, or the last one that can be seen when it is a sky or a tool.
    std::string solid_texture() const;
    void apply_texture(const std::string& name); // to the selected sides or objects
    using FaceChange = std::function<void(Face&, FaceFormat, const std::vector<Vec3>&, TextureSize)>;
    using PatchChange = std::function<void(Patch&, TextureSize)>;
    Status change_faces(MapEdit& step, const FaceChange& change, const PatchChange& patch = {}) const;
    void edit_faces(const char* label, const FaceChange& change, const PatchChange& patch = {});
    std::vector<FaceRef> chosen_faces() const; // the selected sides, or all sides of the selected brushes
    std::function<TextureSize(const std::string&)> texture_size; // set by the window
    std::optional<Face> copied_face;
    FaceFormat copied_format = FaceFormat::quake;

    // ---- Hiding and locking. Neither changes the map.
    void hide_selection();
    void hide_others();
    void show_all();
    bool anything_hidden() const { return hidden_.any(); }
    bool object_hidden(ObjectId id) const { return hidden_.objects.contains(id); }
    bool layer_hidden(int layer) const { return hidden_.layer(layer); }
    void set_layer_hidden(int layer, bool hide);
    void set_object_hidden(ObjectId id, bool hide);
    bool layer_locked(int layer) const { return locked_layers_.contains(layer); }
    void set_layer_locked(int layer, bool lock);
    bool object_locked(ObjectId id) const { return locked_.contains(id); }
    void set_object_locked(ObjectId id, bool lock);
    std::map<std::string, std::vector<ObjectId>> selection_sets; // until the map is closed
    void set_kind_hidden(ThingKind kind, bool hide); // those that are there now
    bool kind_hidden(ThingKind kind) const { return (hidden_kinds_ >> static_cast<int>(kind)) & 1; }
    int active_layer = 0; // for new objects

    // ---- Drops from the asset browser
    void drop_asset(const AssetItem& asset, const Ray& ray, bool flat_view = false);

    // ---- Prefabs. See map/prefab.h
    std::filesystem::path prefab_folder() const;
    void find_prefab_files(); // in a job, for the asset list
    std::optional<PrefabCopy> selected_prefab() const;
    void save_prefab(const std::string& name); // of the selection, which becomes the first copy
    void update_prefab();   // the file and all copies become like the selected one
    void refresh_prefabs(); // the copies become like their files
    void unlink_selected_prefab();
    void place_prefab(const std::string& name, Vec3 place);
    std::function<void()> on_prefabs;                          // the list is new
    std::function<void(const std::string&)> on_prefab_saved; // time for a picture

    // ---- What is wrong with the map and the files
    const std::vector<Problem>& problems() const { return problems_; }
    const std::vector<MissingAsset>& missing() const { return missing_; }
    std::shared_ptr<const std::unordered_set<std::string>> used = std::make_shared<std::unordered_set<std::string>>(); // asset names in this map
    void check_soon();
    void fix(const Problem& problem);
    void fix_all();

    struct Note {
        Severity severity;
        std::string text;
    };
    void report(Severity severity, std::string text);
    void report(const Error& error) { report(Severity::error, error.text()); }
    const std::vector<Note>& notes() const { return notes_; } // newest last
    std::uint64_t notes_version = 0;

    // Call once per frame. Starts checks that became due.
    void update();
    bool busy() const { return mounting() || importing() || sets_job_ || loading() || saving() || check_due_ || check_job_ != nullptr || script.checking() || bots.checking(); }

    // ---- Copies for after a crash, in the data folder
    struct Recovered {
        std::filesystem::path file, original;
    };
    std::vector<Recovered> recovered; // what an editor that ended badly left behind
    void open_recovered(const Recovered& item);
    void forget_recovered();
    void autosave(); // now, in a job
    double seconds_to_autosave() const; // negative when nothing waits
    double seconds_to_update() const;   // until update() has something to do. Negative when nothing waits
    std::string activity() const; // what the running job does, for the status bar

private:
    bool joined(bool redo) const;
    void write_prefab(const std::string& name, std::vector<ObjectId> ids, const Transform& at, bool fresh);
    void look_for_old_prefabs();
    std::map<std::string, std::string> prefab_versions_;
    int objectives_ = 0;
    std::uint64_t practice_version_ = UINT64_MAX, practice_state_ = 0;
    void use_document(std::unique_ptr<MapDocument> document, Scene scene, std::filesystem::path path, std::optional<FileStamp> stamp);
    void sync();
    void scene_changed(const Scene::Changes& changes);
    void load_model(const std::string& name);
    void open_file(const std::filesystem::path& path, std::optional<Recovered> copy);
    void show_changes(); // hidden objects are different
    bool locked(const SceneObject& object) const;
    void set_sizes(Scene& scene) const;
    void remove_autosave();
    std::filesystem::path autosave_file() const;
    std::span<const ObjectId> targets(const char* what); // the selection, or a message when it is empty

    std::unique_ptr<MapDocument> document_ = std::make_unique<MapDocument>();
    Scene scene_;
    std::filesystem::path path_;
    std::optional<FileStamp> stamp_;
    std::vector<ObjectId> selection_;
    std::uint64_t autosaved_script_ = 0, autosaved_bots_ = 0, autosaved_text_ = 0;
    // Made when somebody asks, because a selection can hold the whole map.
    mutable std::unordered_set<ObjectId> selected_;
    mutable Aabb selected_box_;
    mutable std::uint64_t selected_version_ = UINT64_MAX, box_selection_ = UINT64_MAX, box_scene_ = UINT64_MAX;
    std::uint64_t scene_version_ = 0;
    std::unordered_set<std::string> requested_models_;
    std::vector<Diagnostic> parse_problems_;
    std::vector<Problem> problems_;
    std::vector<MissingAsset> missing_;
    std::vector<Note> notes_;
    std::vector<ObjectId> last_picks_;
    std::vector<FaceRef> faces_;
    std::unique_ptr<MapEdit> live_;
    std::string live_error_;
    Scene::Hidden hidden_;
    unsigned hidden_kinds_ = 0;
    std::unordered_set<ObjectId> locked_;
    std::unordered_set<int> locked_layers_;
    std::uint64_t autosaved_state_ = 0;
    std::chrono::steady_clock::time_point changed_at_{}, check_at_{};
    bool autosave_written_ = false;
    JobPtr autosave_job_;
    std::vector<std::filesystem::path> replaced_copies_; // of an older editor, until ours is written

    JobPtr sets_job_, mount_job_, load_job_, save_job_, check_job_, import_job_, settings_job_;
    ObjectId told_unseen_ = 0; // the thing that the last warning about invisible things was for
    bool mount_again_ = false, check_due_ = false;
    std::unique_ptr<FolderWatcher> watcher_;
    std::vector<std::filesystem::path> watched_;
    std::string last_settings_;
};

std::string to_text(ObjectId id, const MapDocument& document); // "brush 12 in worldspawn"

} // namespace spline
