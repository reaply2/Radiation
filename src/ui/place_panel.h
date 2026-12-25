#pragma once
// The settings for a map of a real place: which place, how large, and what is
// built of it. A part of the windows in ui/maker.h, which shows the result.
#include "build/place_fetch.h"
#include "map/place.h"
#include "ui/editor.h"

#include <chrono>

struct SDL_Window;

namespace spline {

class PlacePanel {
public:
    PlacePanel(Editor& editor, SDL_Window* window);

    // The controls of the window. True when the map must be made again.
    bool draw(const std::function<bool(const char*, double&, double, double, const char*, const char*, bool)>& slider);
    void use_look(int number); // textures and plants of the game
    static const char* look_name(int number);
    static constexpr int looks = 3;

    void search(bool only_find = false);                             // for `text`, in a job. Coordinates get the place at once unless only_find
    void get(GeoPoint middle, const std::string& name);             // in a job
    void open_files(const std::vector<std::filesystem::path>& files); // in a job
    void set(PlaceData data);                                       // and begins to show it
    void cancel();
    bool busy() const { return job_ != nullptr; }
    bool ready() const { return data != nullptr; }
    std::string note(const PlaceResult& made, double seconds) const;

    const std::vector<PlaceFound>& found() const { return found_; }
    void forget_found() { found_.clear(); }
    std::string problem() const; // empty when all is well
    const Job* job() const { return job_.get(); }
    void ask_files();
    double most_metres() const;  // for one side of the map
    static constexpr double least_metres = 60;
    std::function<void(GeoPoint)> on_world; // shows this place in the World tab

    std::string text;
    PlaceSpec spec;
    int look = 0;
    bool straight = true;
    std::shared_ptr<const PlaceData> data;
    std::function<void()> on_data;          // a new place is there
    WebGet web = web_get;                   // tests put another one here
    std::filesystem::path cache;            // empty for the usual one
    std::function<std::string()> sky;       // a texture for it

private:
    void turn_straight();
    bool draw_plan();
    void start(std::string name, std::function<void(Job&)> work);
    PlaceFetch fetch() const;

    Editor& editor_;
    SDL_Window* window_;
    JobPtr job_;
    std::vector<PlaceFound> found_;
    std::string problem_, hint_, about_, asked_;
    GeoPoint chosen_;
    std::string chosen_name_;
    bool has_place_ = false;
    std::chrono::steady_clock::time_point last_search_{};
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    // The plan as lines in metres, so that drawing needs no projection.
    struct Drawn { PlaceKind kind; std::vector<GeoXY> line; double width; bool area; };
    std::vector<Drawn> drawn_;
};

} // namespace spline
