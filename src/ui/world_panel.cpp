#include "ui/world_panel.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "ui/theme.h"

#include <imgui.h>
#include <imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

namespace spline {
namespace {

constexpr std::size_t max_tiles = 500; // about 130 MB of graphics memory
constexpr std::size_t tiles_per_job = 8;
constexpr int max_jobs = 2; // the servers are free ones, so few at once
constexpr double nearest = 20, farthest = 2;

struct Line { const char *text, *link; };
std::vector<Line> credits(WorldLayer layer, bool hills) {
    std::vector<Line> out;
    if (layer == WorldLayer::streets) out.push_back({"(c) OpenStreetMap contributors", "https://www.openstreetmap.org/copyright"});
    else out.push_back({"EOxCloudless https://cloudless.eox.at by EOX IT Services GmbH (Contains modified Copernicus Sentinel data 2017)", "https://cloudless.eox.at"});
    if (hills) out.push_back({"Hills: Terrain Tiles, Mapzen", "https://github.com/tilezen/joerd/blob/master/docs/attribution.md"});
    return out;
}
bool number(const char* name, double& value, double low, double high, const char* format, const char* help, bool curved) {
    float v = static_cast<float>(value);
    const float label = ImGui::GetFontSize() * 6;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(name);
    ImGui::SameLine(label);
    ImGui::SetNextItemWidth(-1);
    ImGui::PushID(name);
    const bool changed = ImGui::SliderFloat("##v", &v, static_cast<float>(low), static_cast<float>(high), format, ImGuiSliderFlags_AlwaysClamp | (curved ? ImGuiSliderFlags_Logarithmic : 0));
    ImGui::PopID();
    tooltip(help);
    if (changed) value = v;
    return changed;
}

} // namespace

// ---- The pictures

WorldTiles::~WorldTiles() { clear(); }

void WorldTiles::clear() {
    for (auto& [k, e] : entries_) if (e.texture) gl::DeleteTextures(1, &e.texture);
    entries_.clear(), wanted_.clear(), problem.clear();
    ++generation_, jobs_ = 0;
}

void WorldTiles::drop_oldest() {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ages;
    for (const auto& [k, e] : entries_) if (!e.loading && e.used + 2 < frame_) ages.emplace_back(e.used, k);
    std::sort(ages.begin(), ages.end());
    ages.resize(std::min(ages.size(), max_tiles / 4));
    for (const auto& [age, k] : ages) {
        const auto it = entries_.find(k);
        if (it->second.texture) gl::DeleteTextures(1, &it->second.texture);
        entries_.erase(it);
    }
}

GLuint WorldTiles::get(const WorldTile& t, bool load) {
    const auto it = entries_.find(key(t));
    if (it != entries_.end()) {
        it->second.used = frame_;
        if (it->second.texture) return it->second.texture;
        if (it->second.loading || ImGui::GetTime() < it->second.again) return 0;
    }
    if (load) wanted_.push_back(t);
    return 0;
}

void WorldTiles::load_wanted(const PlaceFetch& fetch) {
    if (entries_.size() > max_tiles) drop_oldest();
    for (std::size_t from = 0; from < wanted_.size() && jobs_ < max_jobs; from += tiles_per_job) {
        const std::vector<WorldTile> part(wanted_.begin() + static_cast<std::ptrdiff_t>(from), wanted_.begin() + static_cast<std::ptrdiff_t>(std::min(from + tiles_per_job, wanted_.size())));
        for (const WorldTile& t : part) {
            Entry& e = entries_[key(t)];
            e.loading = true, e.used = frame_;
        }
        ++jobs_;
        editor_.jobs.submit("Get the map of the world", [this, alive = std::weak_ptr<bool>(alive_), generation = generation_, part, fetch, clean = !std::exchange(cleaned_, true), &jobs = editor_.jobs](Job& job) {
            const Status got = get_world_tiles(fetch, part, [&](const WorldTile& t, std::optional<Image> image) {
                jobs.post_to_main([this, alive, generation, t, image = std::make_shared<std::optional<Image>>(std::move(image))] {
                    if (alive.expired() || generation != generation_) return;
                    Entry& e = entries_[key(t)];
                    e.loading = false;
                    if (!*image) {
                        e.again = ImGui::GetTime() + 8 * std::exp2(std::min(e.failed++, 5));
                        return;
                    }
                    gl::CreateTextures(GL_TEXTURE_2D, 1, &e.texture);
                    gl::TextureStorage2D(e.texture, 1, GL_RGBA8, (*image)->width, (*image)->height);
                    gl::TextureSubImage2D(e.texture, 0, 0, 0, (*image)->width, (*image)->height, GL_RGBA, GL_UNSIGNED_BYTE, (*image)->rgba.data());
                    gl::TextureParameteri(e.texture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                    gl::TextureParameteri(e.texture, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    gl::TextureParameteri(e.texture, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    gl::TextureParameteri(e.texture, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                });
            }, [&] { return job.cancel_requested() || alive.expired(); });
            jobs.post_to_main([this, alive, generation, got] {
                if (alive.expired() || generation != generation_) return;
                --jobs_;
                problem = got ? std::string() : got.error().message + " " + got.error().hint;
                if (!problem.empty()) problem[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(problem[0])));
            });
            if (clean) forget_old_tiles(fetch.cache);
        });
    }
}

// ---- Where one is

WorldPanel::WorldPanel(Editor& editor, PlacePanel& place) : editor_(editor), place_(place), tiles_(editor) {}

PlaceFetch WorldPanel::fetch() const {
    PlaceFetch f;
    f.servers = servers_, f.cache = place_.cache.empty() ? editor_.data_folder / "places" : place_.cache, f.get = web;
    return f;
}

void WorldPanel::opened() {
    if (!std::exchange(read_, true)) { // two small files that come with the editor
        const auto folder = executable_path().parent_path() / "data";
        if (auto s = read_place_servers(folder)) servers_ = std::move(*s);
        else editor_.report(Severity::error, s.error().text());
        if (const auto text = read_file(folder / "world_places.json", 1u << 20)) {
            const auto root = nlohmann::json::parse(*text, nullptr, false);
            if (root.is_object() && root.contains("places")) for (const auto& p : root["places"]) {
                if (p.is_array() && p.size() == 3 && p[0].is_string() && p[1].is_number() && p[2].is_number()) places_.push_back({p[0], {p[2], p[1]}});
            }
        }
    }
    const Settings::Spot& last = editor_.settings.world_last;
    if (editor_.settings.world_random || last.name.empty()) random_place();
    else go({last.lon, last.lat}, last.zoom, last.name);
}

void WorldPanel::random_place() {
    if (places_.empty()) return;
    static std::mt19937 dice{std::random_device{}()};
    std::size_t n = std::uniform_int_distribution<std::size_t>(0, places_.size() - 1)(dice);
    if (n == last_random_) n = (n + 1) % places_.size();
    last_random_ = n;
    go(places_[n].at, 15.5, places_[n].name);
}

void WorldPanel::go(GeoPoint at, double zoom, const std::string& name) {
    middle_ = to_world(at), zoom_ = zoom;
    keep_inside();
    move_to(at);
    name_ = name;
    remember();
}
void WorldPanel::move_to(GeoPoint at) {
    at.lon = std::remainder(at.lon, 360.0), at.lat = std::clamp(at.lat, -84.0, 84.0);
    frame_ = at, name_.clear();
}
void WorldPanel::keep_inside() {
    zoom_ = std::clamp(zoom_, farthest, nearest);
    middle_.x -= std::floor(middle_.x);
    const double half = std::min(0.5, size_.y / 2 / pixels()); // no empty space beyond the poles
    middle_.y = std::clamp(middle_.y, half, 1 - half);
}
void WorldPanel::remember() {
    char name[64];
    std::snprintf(name, sizeof name, "%.5f, %.5f", frame_.lat, frame_.lon);
    editor_.settings.world_last = {name_.empty() ? name : name_, frame_.lon, frame_.lat, zoom_};
    editor_.save_settings_soon();
}
void WorldPanel::zoom_by(double steps, ImVec2 around) {
    const GeoXY fixed = world_at(around);
    zoom_ = std::clamp(zoom_ + steps, farthest, nearest);
    const GeoXY now = world_at(around);
    middle_.x += fixed.x - now.x, middle_.y += fixed.y - now.y;
    keep_inside();
}
GeoXY WorldPanel::world_at(ImVec2 p) const { return {middle_.x + (p.x - at_.x - size_.x / 2) / pixels(), middle_.y + (p.y - at_.y - size_.y / 2) / pixels()}; }
ImVec2 WorldPanel::screen(GeoPoint p) const {
    const GeoXY w = to_world(p);
    const double x = std::remainder(w.x - middle_.x, 1.0); // the shorter way around the Earth
    return {at_.x + size_.x / 2 + static_cast<float>(x * pixels()), at_.y + size_.y / 2 + static_cast<float>((w.y - middle_.y) * pixels())};
}
std::array<ImVec2, 4> WorldPanel::corners() const {
    const LocalFrame metres(frame_);
    const PlaceSpec& s = place_.spec;
    const double a = -s.turn * std::numbers::pi / 180, c = std::cos(a), n = std::sin(a);
    std::array<ImVec2, 4> out;
    for (int i = 0; i < 4; ++i) {
        const double x = (i == 0 || i == 3 ? -0.5 : 0.5) * s.width, y = (i < 2 ? 0.5 : -0.5) * s.depth;
        out[static_cast<std::size_t>(i)] = screen(metres.to_degrees({x * c - y * n, x * n + y * c}));
    }
    return out;
}

void WorldPanel::build() {
    if (place_.busy()) return;
    remember();
    place_.forget_found();
    place_.get(frame_, editor_.settings.world_last.name);
}

// ---- What is drawn

void WorldPanel::draw() {
    focused_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
    tiles_.next_frame();
    draw_bar();
    const float side = ImGui::GetFontSize() * 19, gap = ImGui::GetStyle().ItemSpacing.x;
    const ImVec2 all = ImGui::GetContentRegionAvail();
    const bool beside = all.x > side * 1.8f; // in a narrow window the settings are below
    const ImVec2 canvas = beside ? ImVec2{all.x - side - gap, all.y} : ImVec2{all.x, std::max(all.y * 0.55f, 60.0f)};
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (canvas.x < 40 || canvas.y < 40) return;
    draw_canvas(at, canvas);
    ImGui::SetCursorScreenPos(beside ? ImVec2{at.x + canvas.x + gap, at.y} : ImVec2{at.x, at.y + canvas.y + gap});
    if (ImGui::BeginChild("##side", {beside ? side : 0, 0})) draw_side();
    ImGui::EndChild();
    draw_found(at);
    tiles_.load_wanted(fetch());
}

void WorldPanel::draw_bar() {
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextItemWidth(unit * 17);
    const bool enter = ImGui::InputTextWithHint("##find", "Town, street or 49.305, -1.243", &place_.text, ImGuiInputTextFlags_EnterReturnsTrue);
    tooltip("A name, coordinates, or a link from a map on the internet. It only brings you there. Afterwards you can go anywhere.");
    ImGui::SameLine();
    ImGui::BeginDisabled(place_.busy() || place_.text.empty());
    if (ImGui::Button("Search", {unit * 5, 0}) || (enter && !place_.busy() && !place_.text.empty())) {
        place_.search(true);
        listed_for_ = place_.text;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Random place")) random_place();
    tooltip("One of many places that make a good map: old towns, castles, bridges and villages all over the world.");
    ImGui::SameLine(0, unit);
    if (ImGui::RadioButton("Streets", layer == WorldLayer::streets)) layer = WorldLayer::streets;
    ImGui::SameLine();
    ImGui::BeginDisabled(servers_.satellite.empty());
    if (ImGui::RadioButton("Satellite", layer == WorldLayer::satellite)) layer = WorldLayer::satellite;
    ImGui::EndDisabled();
    tooltip("The Earth from above. One point is 10 metres, so it is good for landscapes, not for single houses.");
    ImGui::SameLine();
    ImGui::Checkbox("Hills", &hills);
    tooltip("Shades the slopes, to find a place with hills and valleys.");
}

// Below the search, over the map.
void WorldPanel::draw_found(ImVec2 at) {
    const std::vector<PlaceFound>& found = place_.found();
    if (found.empty() || listed_for_.empty()) return;
    if (found.size() == 1) { // nothing to choose
        const PlaceFound one = found[0];
        place_.forget_found(), listed_for_.clear();
        go(one.at, one.reach > 0 ? std::clamp(std::log2(metres_across(one.at.lat) / (one.reach * 2) * std::min(size_.x, size_.y) / 256), 3.0, 16.0) : 16, one.name);
        return;
    }
    ImGui::SetNextWindowPos({at.x + ImGui::GetFontSize() * 0.5f, at.y + ImGui::GetFontSize() * 0.5f});
    if (ImGui::Begin("##found", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImGui::TextDisabled("Which one?");
        std::optional<PlaceFound> chosen;
        for (std::size_t i = 0; i < found.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(found[i].name.c_str(), false, 0, {ImGui::GetFontSize() * 30, 0})) chosen = found[i];
            ImGui::PopID();
        }
        if (ImGui::Button("Close")) place_.forget_found(), listed_for_.clear();
        if (chosen) {
            place_.forget_found(), listed_for_.clear();
            // A country is shown as a whole, a house from near.
            const double reach = std::max(chosen->reach, 60.0);
            go(chosen->at, std::clamp(std::log2(metres_across(chosen->at.lat) / (reach * 2) * std::min(size_.x, size_.y) / 256), 3.0, 16.5), chosen->name);
        }
    }
    ImGui::End();
}

void WorldPanel::draw_tiles(WorldLayer what, unsigned tint) {
    ImDrawList& list = *ImGui::GetWindowDrawList();
    const int zoom = std::clamp(static_cast<int>(std::floor(zoom_ + 0.5)), 0, finest_zoom(what)), across = 1 << zoom;
    const GeoXY low = world_at(at_), high = world_at({at_.x + size_.x, at_.y + size_.y});
    const int x0 = static_cast<int>(std::floor(low.x * across)), x1 = static_cast<int>(std::floor(high.x * across)), y0 = std::max(0, static_cast<int>(std::floor(low.y * across))), y1 = std::min(across - 1, static_cast<int>(std::floor(high.y * across)));
    const double side = pixels() / across;
    struct One { int x, y; double far_off; };
    std::vector<One> all; // the middle of the window comes first
    for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) all.push_back({x, y, std::hypot(x + 0.5 - middle_.x * across, y + 0.5 - middle_.y * across)});
    std::sort(all.begin(), all.end(), [](const One& a, const One& b) { return a.far_off < b.far_off; });
    for (const One& t : all) {
        const int x = ((t.x % across) + across) % across;
        // Rounded, so that there are no lines between them.
        const auto place = [&](int px, int py) { return ImVec2{std::round(at_.x + size_.x / 2 + static_cast<float>((px - middle_.x * across) * side)), std::round(at_.y + size_.y / 2 + static_cast<float>((py - middle_.y * across) * side))}; };
        const ImVec2 a = place(t.x, t.y), b = place(t.x + 1, t.y + 1);
        // Until it is there, a part of a coarser one that covers it.
        for (int up = 0; up <= std::min(zoom, 6); ++up) {
            const GLuint texture = tiles_.get({what, zoom - up, x >> up, t.y >> up}, up == 0);
            if (!texture) continue;
            const float part = 1.0f / static_cast<float>(1 << up);
            const ImVec2 uv{static_cast<float>(x & ((1 << up) - 1)) * part, static_cast<float>(t.y & ((1 << up) - 1)) * part};
            list.AddImage(static_cast<ImTextureID>(texture), a, b, uv, {uv.x + part, uv.y + part}, tint);
            break;
        }
    }
}

void WorldPanel::draw_canvas(ImVec2 at, ImVec2 size) {
    at_ = at, size_ = size;
    keep_inside();
    ImGuiIO& io = ImGui::GetIO();
    const float unit = ImGui::GetFontSize();
    PlaceSpec& spec = place_.spec;
    ImGui::SetNextItemAllowOverlap(); // for the buttons on it
    ImGui::InvisibleButton("##world", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive(), pressed = ImGui::IsItemActivated();
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    if (hovered && io.MouseWheel != 0) zoom_by(io.MouseWheel * 0.5, io.MousePos);
    if (focused_ && !io.WantTextInput) {
        const double step = 40 / pixels() * io.DeltaTime * 15;
        const double x = ImGui::IsKeyDown(ImGuiKey_RightArrow) - ImGui::IsKeyDown(ImGuiKey_LeftArrow), y = ImGui::IsKeyDown(ImGuiKey_DownArrow) - ImGui::IsKeyDown(ImGuiKey_UpArrow);
        if (x != 0 || y != 0) middle_.x += x * step, middle_.y += y * step, keep_inside();
        const ImVec2 centre{at.x + size.x / 2, at.y + size.y / 2};
        if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)) zoom_by(0.5, centre);
        if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)) zoom_by(-0.5, centre);
    }

    // ---- The frame: what is below the mouse
    std::array<ImVec2, 4> c = corners();
    const auto between = [](ImVec2 a, ImVec2 b) { return ImVec2{(a.x + b.x) / 2, (a.y + b.y) / 2}; };
    const auto off = [&](ImVec2 p) { return std::hypot(p.x - io.MousePos.x, p.y - io.MousePos.y); };
    const auto handle = [&] { // the round one, outside of the north side
        const ImVec2 north = between(c[0], c[1]), mid = between(c[0], c[2]);
        const float l = std::max(std::hypot(north.x - mid.x, north.y - mid.y), 1.0f);
        return ImVec2{north.x + (north.x - mid.x) / l * unit * 1.6f, north.y + (north.y - mid.y) / l * unit * 1.6f};
    };
    const bool tiny = std::hypot(c[0].x - c[2].x, c[0].y - c[2].y) < unit * 3; // only a pin then
    const ImVec2 mid = screen(frame_);
    const auto below_mouse = [&] {
        const float reach = unit * 0.6f;
        if (tiny) return off({mid.x, mid.y - unit * 0.7f}) < unit ? Drag::move : Drag::pan;
        if (off(handle()) < reach) return Drag::turn;
        for (const ImVec2 p : c) if (off(p) < reach) return Drag::both;
        if (off(between(c[1], c[2])) < reach || off(between(c[3], c[0])) < reach) return Drag::wide;
        if (off(between(c[0], c[1])) < reach || off(between(c[2], c[3])) < reach) return Drag::deep;
        for (int i = 0; i < 4; ++i) {
            const ImVec2 a = c[static_cast<std::size_t>(i)], b = c[static_cast<std::size_t>((i + 1) % 4)];
            if ((b.x - a.x) * (io.MousePos.y - a.y) - (b.y - a.y) * (io.MousePos.x - a.x) < 0) return Drag::pan;
        }
        return Drag::move;
    };
    const Drag over = drag_ != Drag::none ? drag_ : hovered ? below_mouse() : Drag::none;
    if (pressed) {
        drag_ = io.MouseDown[0] ? below_mouse() : Drag::pan, moved_ = false;
        const GeoXY m = world_at(io.MousePos), f = to_world(frame_);
        grab_ = drag_ == Drag::pan ? m : GeoXY{std::remainder(f.x - m.x, 1.0), f.y - m.y};
    }
    if (active && drag_ != Drag::none) {
        moved_ |= ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 4);
        const GeoXY m = world_at(io.MousePos);
        if (moved_ && drag_ == Drag::pan) middle_.x += grab_.x - m.x, middle_.y += grab_.y - m.y, keep_inside(), grab_ = world_at(io.MousePos);
        else if (moved_ && drag_ == Drag::move) move_to(from_world({m.x + grab_.x, std::clamp(m.y + grab_.y, 0.0, 1.0)}));
        else if (moved_) {
            GeoPoint p = from_world(m);
            p.lon = frame_.lon + std::remainder(p.lon - frame_.lon, 360.0);
            const GeoXY d = LocalFrame(frame_).to_metres(p);
            const double a = -spec.turn * std::numbers::pi / 180, x = d.x * std::cos(a) + d.y * std::sin(a), y = -d.x * std::sin(a) + d.y * std::cos(a);
            const auto side = [&](double half) { return std::clamp(std::round(std::abs(half) * 2 / 5) * 5, PlacePanel::least_metres, place_.most_metres()); };
            if (drag_ == Drag::wide || drag_ == Drag::both) spec.width = side(x);
            if (drag_ == Drag::deep || drag_ == Drag::both) spec.depth = side(y);
            if (drag_ == Drag::turn) spec.turn = std::round(std::atan2(d.x, d.y) * 180 / std::numbers::pi / (io.KeyShift ? 15 : 1)) * (io.KeyShift ? 15 : 1), place_.straight = false;
        }
        c = corners();
    } else if (drag_ != Drag::none) {
        if (!moved_ && drag_ == Drag::pan && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && hovered) move_to(from_world(world_at(io.MousePos))), c = corners(); // a click brings the frame here
        remember();
        drag_ = Drag::none;
    }
    if (hovered || active) {
        constexpr ImGuiMouseCursor cursors[] = {ImGuiMouseCursor_Arrow, ImGuiMouseCursor_Arrow, ImGuiMouseCursor_ResizeAll, ImGuiMouseCursor_Hand, ImGuiMouseCursor_Hand, ImGuiMouseCursor_Hand, ImGuiMouseCursor_Hand};
        ImGui::SetMouseCursor(cursors[static_cast<int>(over)]);
    }

    // ---- The picture
    ImDrawList& list = *ImGui::GetWindowDrawList();
    const ImVec2 end{at.x + size.x, at.y + size.y};
    list.PushClipRect(at, end, true);
    list.AddRectFilled(at, end, IM_COL32(170, 200, 210, 255));
    draw_tiles(layer, IM_COL32_WHITE);
    if (hills) draw_tiles(WorldLayer::hills, IM_COL32_WHITE);
    const ImU32 color = ImGui::GetColorU32(colors::selected), dark = IM_COL32(20, 22, 26, 210);
    const auto label = [&](ImVec2 p, const char* text, ImU32 ink = IM_COL32_WHITE) {
        const ImVec2 s = ImGui::CalcTextSize(text);
        list.AddRectFilled({p.x - unit * 0.3f, p.y - unit * 0.1f}, {p.x + s.x + unit * 0.3f, p.y + s.y + unit * 0.1f}, dark, unit * 0.2f);
        list.AddText(p, ink, text);
    };
    for (const Settings::Spot& s : editor_.settings.world_saved) {
        const ImVec2 p = screen({s.lon, s.lat});
        if (p.x < at.x - unit * 20 || p.x > end.x || p.y < at.y || p.y > end.y) continue;
        list.AddCircleFilled(p, unit * 0.3f, ImGui::GetColorU32(colors::accent)), list.AddCircle(p, unit * 0.3f, IM_COL32_WHITE, 0, 1.5f);
        label({p.x + unit * 0.7f, p.y - unit * 0.5f}, s.name.c_str());
    }
    if (tiny) {
        const ImVec2 p = screen(frame_), head{p.x, p.y - unit * 1.1f};
        list.AddTriangleFilled({p.x - unit * 0.42f, p.y - unit * 0.85f}, {p.x + unit * 0.42f, p.y - unit * 0.85f}, p, color);
        list.AddCircleFilled(head, unit * 0.5f, color), list.AddCircleFilled(head, unit * 0.2f, IM_COL32_WHITE);
    } else {
        list.AddQuadFilled(c[0], c[1], c[2], c[3], ImGui::GetColorU32(ImVec4(colors::selected.x, colors::selected.y, colors::selected.z, 0.13f)));
        list.AddPolyline(c.data(), 4, dark, 4.5f, ImDrawFlags_Closed), list.AddPolyline(c.data(), 4, color, 2.5f, ImDrawFlags_Closed);
        const ImVec2 north = between(c[0], c[1]), round = handle();
        list.AddLine(north, round, color, 2);
        const auto dot = [&](ImVec2 p, bool on) { list.AddCircleFilled(p, unit * (on ? 0.42f : 0.32f), IM_COL32_WHITE), list.AddCircle(p, unit * (on ? 0.42f : 0.32f), color, 0, 2); };
        for (const ImVec2 p : c) dot(p, over == Drag::both);
        dot(between(c[1], c[2]), over == Drag::wide), dot(between(c[3], c[0]), over == Drag::wide), dot(north, over == Drag::deep), dot(between(c[2], c[3]), over == Drag::deep);
        dot(round, over == Drag::turn);
        char text[80];
        std::snprintf(text, sizeof text, "%.0f x %.0f m", spec.width, spec.depth);
        const float bottom = std::max({c[0].y, c[1].y, c[2].y, c[3].y});
        label({mid.x - ImGui::CalcTextSize(text).x / 2, bottom + unit * 0.7f}, text);
    }
    // A bar for the size, where the mouse is, and who made the map.
    const GeoPoint under = from_world(world_at(hovered ? io.MousePos : ImVec2{at.x + size.x / 2, at.y + size.y / 2}));
    const double metre = pixels() / metres_across(middle().lat);
    double length = std::pow(10, std::floor(std::log10(unit * 9 / metre)));
    for (const double k : {5.0, 2.0}) if (length * k * metre < unit * 9) { length *= k; break; }
    char text[120];
    length >= 1000 ? std::snprintf(text, sizeof text, "%.0f km", length / 1000) : std::snprintf(text, sizeof text, "%.0f m", length);
    const ImVec2 bar{at.x + unit * 0.8f, end.y - unit * 0.7f};
    label({bar.x, bar.y - unit * 1.6f}, text);
    list.AddRectFilled({bar.x - 1, bar.y - 1}, {bar.x + static_cast<float>(length * metre) + 1, bar.y + 5}, dark), list.AddRectFilled(bar, {bar.x + static_cast<float>(length * metre), bar.y + 4}, IM_COL32_WHITE);
    std::snprintf(text, sizeof text, "%.5f, %.5f", under.lat, std::remainder(under.lon, 360.0));
    label({bar.x + unit * 11, bar.y - unit * 0.7f}, text);
    if (tiles_.busy()) label({at.x + unit * 0.8f, at.y + unit * 0.5f}, "Loading...");
    else if (!tiles_.problem.empty()) label({at.x + unit * 0.8f, at.y + unit * 0.5f}, tiles_.problem.c_str(), ImGui::GetColorU32(colors::warning));
    list.PopClipRect();
    float up = end.y - unit * 1.5f;
    for (const Line& l : credits(layer, hills)) {
        const float wide = ImGui::CalcTextSize(l.text).x;
        const ImVec2 p{std::max(at.x + unit * 0.4f, end.x - wide - unit * 0.6f), up - (layer == WorldLayer::satellite ? unit * 1.4f : 0)};
        list.PushClipRect(at, end, true), label(p, l.text), list.PopClipRect();
        if (hovered && !moved_ && io.MousePos.x > p.x && io.MousePos.y > p.y && io.MousePos.y < p.y + unit * 1.2f) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (pressed && open_link) open_link(l.link);
            if (pressed) drag_ = Drag::none;
        }
        up -= unit * 1.4f;
    }
    // Buttons for those without a wheel.
    ImGui::SetCursorScreenPos({end.x - unit * 2.4f, at.y + unit * 0.6f});
    ImGui::BeginGroup();
    const ImVec2 centre{at.x + size.x / 2, at.y + size.y / 2};
    if (ImGui::Button("+", {unit * 1.8f, unit * 1.8f})) zoom_by(1, centre);
    tooltip("Nearer. The wheel does the same, around the mouse.");
    if (ImGui::Button("-", {unit * 1.8f, unit * 1.8f})) zoom_by(-1, centre);
    tooltip("Farther away.");
    ImGui::EndGroup();
}

void WorldPanel::draw_side() {
    PlaceSpec& spec = place_.spec;
    const float unit = ImGui::GetFontSize();
    ImGui::SeparatorText("Your map");
    char coordinates[64];
    std::snprintf(coordinates, sizeof coordinates, "%.5f, %.5f", frame_.lat, frame_.lon);
    if (!name_.empty()) ImGui::TextWrapped("%s", name_.c_str());
    ImGui::TextDisabled("%s", coordinates);
    ImGui::SameLine();
    if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(coordinates);
    ImGui::PushTextWrapPos(0);
    ImGui::TextDisabled("Click on the map to bring the orange frame there, or drag it. What is inside becomes your map.");
    ImGui::PopTextWrapPos();
    const float third = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    constexpr std::pair<const char*, double> sizes[] = {{"Small", 150}, {"Normal", 300}, {"Large", 600}};
    for (const auto& [name, metres] : sizes) {
        if (metres != 150) ImGui::SameLine();
        if (ImGui::Button(name, {third, 0})) spec.width = spec.depth = std::min(metres, place_.most_metres());
    }
    number("Wide", spec.width, PlacePanel::least_metres, place_.most_metres(), "%.0f m", "From one side of the map to the other. The round handles on the frame do the same.", true);
    number("Long", spec.depth, PlacePanel::least_metres, place_.most_metres(), "%.0f m", "The other side.", true);
    double percent = spec.scale / 39.37 * 100;
    if (number("Real size", percent, 25, 150, "%.0f %%", "100 is the true size, where a player is as large as a person. With less, more of the world fits into the map, and long streets are shorter to walk.", false)) {
        spec.scale = percent / 100 * 39.37;
        spec.width = std::min(spec.width, place_.most_metres()), spec.depth = std::min(spec.depth, place_.most_metres());
    }
    if (number("Turn", spec.turn, -180, 180, "%.0f", "Degrees. The handle above the frame does the same. Hold Shift there for steps of 15.", false)) place_.straight = false;
    ImGui::Checkbox("Turn it so that houses fit the grid", &place_.straight);
    tooltip("When the place arrives, the frame turns so that most walls lie on the lines of the grid. That is easier to build on, and faster in the game.");
    ImGui::TextDisabled("%.0f x %.0f units", spec.width * spec.scale, spec.depth * spec.scale);
    if (place_.busy()) {
        const Job* job = place_.job();
        const std::string message = job->message();
        ImGui::ProgressBar(job->progress(), {-1, 0}, message.empty() ? "One moment..." : message.c_str());
        if (ImGui::Button("Stop", {-1, 0})) place_.cancel();
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(colors::accent.x * 0.7f, colors::accent.y * 0.7f, colors::accent.z * 0.7f, 1));
        if (ImGui::Button("Build this place", {-1, unit * 2.2f})) build();
        ImGui::PopStyleColor();
        tooltip("Gets the houses, streets, water and heights inside of the frame, and shows them in your map. There you choose the look and more. Nothing is final before Keep it.");
        if (place_.ready() && show_settings && ImGui::Button("Back to the last place", {-1, 0})) show_settings();
    }
    if (const std::string problem = place_.problem(); !problem.empty()) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(colors::warning, "%s", problem.c_str());
        ImGui::PopTextWrapPos();
    }

    ImGui::SeparatorText("Saved places");
    std::vector<Settings::Spot>& saved = editor_.settings.world_saved;
    if (ImGui::Button("Save this place", {-1, 0}) && saved.size() < 200) saved.push_back({name_.empty() ? coordinates : name_, frame_.lon, frame_.lat, zoom_}), editor_.save_settings_soon();
    std::size_t gone = SIZE_MAX;
    std::optional<Settings::Spot> chosen;
    for (std::size_t i = 0; i < saved.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::SmallButton("x")) gone = i;
        tooltip("Takes it off the list.");
        ImGui::SameLine();
        if (ImGui::Selectable(saved[i].name.c_str())) chosen = saved[i];
        ImGui::PopID();
    }
    if (chosen) go({chosen->lon, chosen->lat}, chosen->zoom, chosen->name);
    if (gone < saved.size()) saved.erase(saved.begin() + static_cast<std::ptrdiff_t>(gone)), editor_.save_settings_soon();

    ImGui::SeparatorText("More");
    if (ImGui::Checkbox("Open at a random place", &editor_.settings.world_random)) editor_.save_settings_soon();
    tooltip("Each time you open this tab. Without it, it opens where you were the last time.");
    ImGui::BeginDisabled(place_.busy());
    if (ImGui::Button("Files from QGIS...", {-1, 0})) place_.ask_files();
    ImGui::EndDisabled();
    tooltip("Layers that you saved in QGIS: .geojson for houses, roads and water, and .tif or .asc for heights. Choose several at once.");
    if (open_link && ImGui::Button("Something is wrong on the map...", {-1, 0})) open_link("https://www.openstreetmap.org/fixthemap");
    tooltip("Opens the page of OpenStreetMap that tells how to correct it. Everybody can help.");
}

} // namespace spline
