#pragma once
// Finds textures, shaders, models and sounds, with pictures that load in the
// background.
#include "render/gl.h"
#include "ui/audio.h"
#include "ui/editor.h"

#include <imgui.h>

#include <list>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace spline {

class Thumbnails {
public:
    // Small ones are kept on disk. With a side they are made in this size, and say more about the thing.
    Thumbnails(Editor& editor, int side = 0, std::size_t most = 1500) : editor_(editor), side_(side), most_(most) {} // 1500 small ones are about 100 MB of graphics memory
    ~Thumbnails();
    Thumbnails(const Thumbnails&) = delete;
    Thumbnails& operator=(const Thumbnails&) = delete;

    struct Picture {
        GLuint texture = 0;
        int width = 0, height = 0;
        bool failed = false;
        bool see_through = false;
        std::string facts; // such as "256 x 128". Only of large ones
    };
    // Null while it is loading. Ask only for what is on screen.
    const Picture* get(const std::string& name, int turn = 0); // models can be turned, in degrees
    void clear(); // when the game files changed
    void next_frame();
    bool busy() const { return loading_ > 0; }

private:
    struct Entry {
        Picture picture;
        bool ready = false;
        std::uint64_t used = 0;
    };
    void drop_oldest();

    Editor& editor_;
    int side_;
    std::size_t most_;
    std::unordered_map<std::string, Entry> entries_;
    std::uint64_t frame_ = 0, generation_ = 0;
    std::size_t loading_ = 0;
    double brightness_ = 0; // as in the map
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

class AssetBrowser {
public:
    AssetBrowser(Editor& editor, SoundPlayer& sounds);

    void next_frame() { thumbnails_.next_frame(), previews_.next_frame(); } // before anything is drawn, because other windows use the pictures too
    void draw();
    void assets_changed();
    Thumbnails& thumbnails() { return thumbnails_; }
    bool loading() const { return thumbnails_.busy() || previews_.busy(); }
    void set_search(const std::string& text); // for tests and screenshots
    void set_kind(AssetKind kind);
    std::function<void(const std::string&, AssetKind)> on_place; // a double click on a model, a sound or a prefab
    void show_imported(const std::string& name = {}); // the category, with this one chosen
    std::function<void()> on_import;             // asks for files
    bool dropping = false;                       // files are held over the window
    void set_map(const std::string& map);       // "" for all, "*" for the open one
    void set_folder(const std::string& folder); // "" for all
    void set_group(int group);                  // -1 for all, else an index into texture_groups() and so on
    void set_order(const std::string& order);   // "kind", "folder" or "name"
    void choose(const std::string& name, AssetKind kind);
    std::size_t shown() const { return shown_->size(); }
    // The headings between the pictures, with how many are below each.
    struct Section {
        std::string title;
        std::uint32_t first = 0, count = 0;
    };
    const std::vector<Section>& sections() const { return *sections_; }
    bool searching() const { return searching_; }
    const std::string& chosen() const { return chosen_; }
    AssetKind chosen_kind() const { return chosen_kind_; }

private:
    enum class Marked { all, favourites, used }; // used: lately
    struct Filter {
        std::string text;
        AssetKind kind = AssetKind::texture;
        Marked marked = Marked::all;
        bool imported = false; // what the user imported, of all kinds
        bool lost = false; // also those without a picture
        std::string map;    // empty for all, "*" for the open map
        std::string folder; // empty for all, else such as "textures/egypt_walls_sd"
        int group = -1;
        std::string order;
        friend bool operator==(const Filter&, const Filter&) = default;
    };
    struct Folder {
        std::map<std::string, Folder> inside;
        std::size_t count = 0; // with all folders in it
    };
    struct Group {
        std::size_t count = 0;
        std::string sample; // whose picture stands for all of them
    };
    // What one line of the grid holds: a heading, or some pictures.
    struct Row {
        float at = 0;
        std::uint32_t section = 0, first = 0, count = 0; // count 0 for a heading
    };
    void search();
    void draw_top();
    void draw_side();
    void draw_folder(const std::string& name, const Folder& folder, const std::string& path);
    void draw_grid();
    void draw_item(std::size_t index, float side);
    void draw_backdrop(ImVec2 low, ImVec2 high) const;
    void draw_details();
    void draw_no_imports();
    void remember(const std::string& name);

    Editor& editor_;
    SoundPlayer& sounds_;
    Thumbnails thumbnails_, previews_;
    Filter filter_, searched_;
    char text_[256] = {};
    std::shared_ptr<const std::vector<std::uint32_t>> shown_ = std::make_shared<std::vector<std::uint32_t>>();
    std::shared_ptr<const AssetList> shown_list_ = std::make_shared<AssetList>();
    std::shared_ptr<const Folder> folders_ = std::make_shared<Folder>();
    std::shared_ptr<const std::vector<Group>> groups_ = std::make_shared<std::vector<Group>>();
    std::shared_ptr<const std::vector<Section>> sections_ = std::make_shared<std::vector<Section>>();
    std::shared_ptr<const std::vector<MapSet>> searched_sets_;
    std::shared_ptr<const std::unordered_set<std::string>> searched_used_;
    std::size_t searched_marks_ = 0;
    std::uint64_t request_ = 0;
    bool searching_ = false;
    std::string chosen_;
    AssetKind chosen_kind_ = AssetKind::texture;
    char tag_text_[256] = {};
    std::string tag_owner_;
    int turn_ = 0;           // of the model on the right
    float turning_ = 0;
    std::string last_large_; // shown until the next one is ready
    int last_turn_ = 0;

    std::unordered_set<std::string> closed_; // titles of sections
    std::vector<Row> rows_;
    float rows_height_ = 0;
    // What the rows were made for.
    const void* rows_of_ = nullptr;
    int rows_columns_ = 0;
    float rows_side_ = 0;
    std::size_t rows_closed_ = 0;
};

} // namespace spline
