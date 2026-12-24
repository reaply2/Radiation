#pragma once
// Finds textures, shaders, models and sounds, with pictures that load in the
// background.
#include "render/gl.h"
#include "ui/audio.h"
#include "ui/editor.h"

#include <list>
#include <map>
#include <unordered_map>

namespace spline {

class Thumbnails {
public:
    Thumbnails(Editor& editor) : editor_(editor) {}
    ~Thumbnails();
    Thumbnails(const Thumbnails&) = delete;
    Thumbnails& operator=(const Thumbnails&) = delete;

    struct Picture {
        GLuint texture = 0;
        int width = 0, height = 0;
        bool failed = false;
    };
    // Null while it is loading. Ask only for what is on screen.
    const Picture* get(const std::string& name);
    void clear(); // when the game files changed
    void next_frame() { ++frame_; }
    bool busy() const { return loading_ > 0; }

private:
    struct Entry {
        Picture picture;
        bool ready = false;
        std::uint64_t used = 0;
    };
    void drop_oldest();

    Editor& editor_;
    std::unordered_map<std::string, Entry> entries_;
    std::uint64_t frame_ = 0, generation_ = 0;
    std::size_t loading_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

class AssetBrowser {
public:
    AssetBrowser(Editor& editor, SoundPlayer& sounds);

    void draw();
    void assets_changed();
    Thumbnails& thumbnails() { return thumbnails_; }
    void set_search(const std::string& text); // for tests and screenshots
    void set_kind(AssetKind kind);
    std::function<void(const std::string&)> on_place; // a double click on a prefab
    void set_map(const std::string& map);       // "" for all, "*" for the open one
    void set_folder(const std::string& folder); // "" for all
    std::size_t shown() const { return shown_->size(); }
    bool searching() const { return searching_; }
    const std::string& chosen() const { return chosen_; }
    AssetKind chosen_kind() const { return chosen_kind_; }

private:
    struct Filter {
        std::string text;
        AssetKind kind = AssetKind::texture;
        bool favourites = false;
        bool lost = false; // also those without a picture
        std::string map;    // empty for all, "*" for the open map
        std::string folder; // empty for all, else such as "textures/egypt_walls_sd"
        friend bool operator==(const Filter&, const Filter&) = default;
    };
    struct Folder {
        std::map<std::string, Folder> inside;
        std::size_t count = 0; // with all folders in it
    };
    void search();
    void draw_folders();
    void draw_folder(const std::string& name, const Folder& folder, const std::string& path);
    void draw_item(std::size_t index, float side);
    void draw_details();

    Editor& editor_;
    SoundPlayer& sounds_;
    Thumbnails thumbnails_;
    Filter filter_, searched_;
    char text_[256] = {};
    std::shared_ptr<const std::vector<std::uint32_t>> shown_ = std::make_shared<std::vector<std::uint32_t>>();
    std::shared_ptr<const AssetList> shown_list_ = std::make_shared<AssetList>();
    std::shared_ptr<const Folder> folders_ = std::make_shared<Folder>();
    std::shared_ptr<const std::vector<MapSet>> searched_sets_;
    std::shared_ptr<const std::unordered_set<std::string>> searched_used_;
    std::size_t searched_marks_ = 0;
    std::uint64_t request_ = 0;
    bool searching_ = false;
    std::string chosen_;
    AssetKind chosen_kind_ = AssetKind::texture;
    char tag_text_[256] = {};
    std::string tag_owner_;
    float picture_size_ = 96;
};

} // namespace spline
