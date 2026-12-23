#pragma once
// The state of the editor and everything it can do, without a window. All slow
// work runs in jobs, and results arrive on the main thread.
#include "core/jobs.h"
#include "map/asset_check.h"
#include "map/edit.h"
#include "map/io.h"
#include "map/scene.h"
#include "render/materials.h"
#include "ui/settings.h"
#include "vfs/watch.h"

#include <functional>
#include <memory>
#include <optional>
#include <unordered_set>

namespace spline {

enum class AssetKind { texture, shader, model, sound };
struct AssetItem {
    std::string name; // what the game calls it
    std::string file; // image, script, model or sound
    AssetKind kind = AssetKind::texture;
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
};

class Editor {
public:
    Editor(JobSystem& jobs, std::filesystem::path data_folder, Settings loaded);
    ~Editor();

    JobSystem& jobs;
    const std::filesystem::path data_folder;
    Settings settings;
    void save_settings_soon(); // in a job

    // ---- Game files
    AssetsPtr assets;                        // null until the first folder is ready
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
    bool modified() const { return document_->history().modified(); }
    bool loading() const { return load_job_ != nullptr; }
    bool saving() const { return save_job_ != nullptr; }
    // Bumped when another map is open. The renderer starts over then.
    std::uint64_t document_version = 0;

    void new_map();
    void open(const std::filesystem::path& path);
    // An empty path means the current one. Without replace it stops when the
    // file changed on disk, and calls on_conflict.
    void save(std::filesystem::path path = {}, bool replace = false, std::function<void()> then = {});
    std::function<void(std::filesystem::path, std::function<void()>)> on_conflict;

    // Runs an edit as one undo step and reports a failure.
    bool edit(const char* label, const std::function<Status(MapEdit&)>& change);
    void undo();
    void redo();
    std::function<void(const Scene::Changes&)> on_scene; // after every change of the scene

    // ---- Selection
    const std::vector<ObjectId>& selection() const { return selection_; }
    std::uint64_t selection_version = 0;
    void select(std::vector<ObjectId> objects);
    void toggle(ObjectId object);
    bool selected(ObjectId object) const;
    Aabb selection_bounds() const;
    // What a click on this ray picks. Another click on the same place goes one deeper.
    std::optional<Hit> pick(const Ray& ray, bool hidden_tools, bool hidden_entities, bool deeper, bool smallest = false);
    std::function<void(ObjectId)> on_show; // look at this object

    // ---- Drops from the asset browser
    void drop_asset(const AssetItem& asset, const Ray& ray, bool flat_view = false);

    // ---- What is wrong with the map and the files
    const std::vector<Problem>& problems() const { return problems_; }
    const std::vector<MissingAsset>& missing() const { return missing_; }
    std::shared_ptr<const std::unordered_set<std::string>> used = std::make_shared<std::unordered_set<std::string>>(); // asset names in this map
    void check_soon();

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
    bool busy() const { return mounting() || loading() || saving() || check_job_ != nullptr; }
    std::string activity() const; // what the running job does, for the status bar

private:
    void use_document(std::unique_ptr<MapDocument> document, Scene scene, std::filesystem::path path, std::optional<FileStamp> stamp);
    void sync();
    void scene_changed(const Scene::Changes& changes);
    void load_model(const std::string& name);

    std::unique_ptr<MapDocument> document_ = std::make_unique<MapDocument>();
    Scene scene_;
    std::filesystem::path path_;
    std::optional<FileStamp> stamp_;
    std::vector<ObjectId> selection_;
    std::unordered_set<std::string> requested_models_;
    std::vector<Diagnostic> parse_problems_;
    std::vector<Problem> problems_;
    std::vector<MissingAsset> missing_;
    std::vector<Note> notes_;
    std::vector<ObjectId> last_picks_;

    JobPtr mount_job_, load_job_, save_job_, check_job_;
    bool mount_again_ = false, check_due_ = false;
    std::unique_ptr<FolderWatcher> watcher_;
    std::vector<std::filesystem::path> watched_;
    std::string last_settings_;
};

std::string to_text(ObjectId id, const MapDocument& document); // "brush 12 in worldspawn"

} // namespace spline
