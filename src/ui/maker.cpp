#include "ui/maker.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "map/solid.h"
#include "map/landscape.h"
#include "ui/game_setup.h"
#include "ui/theme.h"
#include "ui/viewport.h"
#include "vfs/image.h"
#include "vfs/plants.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace spline {
namespace {

// Textures of the game that fit together. The first of each that is there is taken.
struct Theme {
    const char* name;
    std::array<const char*, 2> ground, steep, low, high, path;
    std::vector<Plant::Group> plants;
};
const std::vector<Theme>& themes() {
    using G = Plant::Group;
    static const std::vector<Theme> all{
        {"Green country", {"temperate_sd/grass_dense1", "temperate_sd/master_grass_dirt3"}, {"temperate_sd/rock_grayvar", "temperate_sd/rock_ugly_brown"}, {"temperate_sd/dirt_m03icmp_brown", "temperate_sd/sand_patchnoise"}, {"temperate_sd/rocky_sand", ""}, {"temperate_sd/dirt_m04cmp_brown", "temperate_sd/dirt3"}, {G::trees, G::bushes, G::grass, G::rocks}},
        {"Desert", {"desert_sd/sand_wave_desert", "desert_sd/sand_patchy"}, {"desert_sd/rock_edged_smooth", "temperate_sd/rock_ugly_brown"}, {"desert_sd/sand_disturb_desert", "desert_sd/sand_dirt_medium"}, {"desert_sd/sand_gravels_bright", ""}, {"desert_sd/road_dirty_gravel", "desert_sd/sand_dirt_medium"}, {G::dry, G::rocks}},
        {"Snow", {"snow_sd/snow_var01", "snow_sd/snow_var01_big"}, {"snow_sd/mxrock4b_snow", "snow_sd/bigrock_rounded_faint"}, {"snow_sd/icelake2", "snow_sd/snow_noisy"}, {"snow_sd/snow_var02", ""}, {"snow_sd/snow_path01", "snow_sd/snow_muddy"}, {G::snow, G::rocks}},
    };
    return all;
}
constexpr const char* stage_names[][2] = {{"dynamite", "Blow up"}, {"bridge", "Build"}, {"flag", "Capture a flag"}, {"documents", "Steal documents"}, {"vehicle", "Escort a vehicle"}};
const char* usual_name(std::string_view id) { return id == "bridge" ? "Old Bridge" : id == "flag" ? "Forward Flag" : id == "documents" ? "Secret Documents" : id == "vehicle" ? "Truck" : "Main Wall"; }

} // namespace

Maker::Maker(Editor& editor, Viewports& views, SDL_Window* window) : place(editor, window), editor_(editor), views_(views), window_(window) {
    place.sky = [this] { return views_.tools().terrain.sky_texture(); };
    place.on_data = [this] {
        if (page_ != Page::place) open(Page::place); // it was asked for in the World tab
        if (place.spec.look.ground.empty()) place.use_look(place.look);
        change(), look_ = true;
        if (on_place) on_place();
    };
    plan.stages = {{"dynamite", "Main Wall", {}, {}, true}, {"documents", "Secret Documents", {}, {}, false}};
}

const char* Maker::title(Page page) {
    constexpr const char* names[] = {"", "Make it break", "Landscape", "Real place", "Plan the match", "Behaviour", "Mirror the map", "Scale", "Find and replace", "Rename everywhere", "Ready-made scripts", "What the map holds", "Show and hide", "Balance check"};
    return names[static_cast<std::size_t>(page)];
}

void Maker::open(Page page) {
    close();
    page_ = page, fresh_ = true, changed_ = begun_ = false, note_.clear(), made_.clear(), made_land_.reset(), made_place_.reset(), made_half_.reset();
    from_ = editor_.selection();
    size_ = editor_.selection_bounds();
    switch (page) {
    case Page::breaking: {
        if (from_.empty()) {
            editor_.report(Severity::info, "Select a wall, a window or a crate first. Then make it break.");
            page_ = Page::none;
            return;
        }
        std::string name = editor_.solid_texture();
        if (const auto parts = primitives_of(editor_.document().content(), editor_.document(), from_); !parts.empty()) {
            const auto at = editor_.document().locate(parts[0]);
            const MapContent& map = editor_.document().content();
            if (const Brush* b = map.entities[at.entity].primitives[at.primitive]->brush()) {
                for (const Face& f : b->faces) if (!is_hidden_surface(map.shaders.name(f.shader))) name = map.shaders.name(f.shader);
            }
        }
        breaking = usual_break(name);
        // A hole makes sense only in something larger than the hole.
        const Vec3 size = size_.size();
        if (std::max(size.x, size.y) < breaking.width * 1.5) breaking.hole = false;
        breaking.rubble &= breaking.hole;
        objective = false;
        changed_ = true;
        break;
    }
    case Page::landscape:
        if (land.ground.empty()) use_theme();
        break;
    case Page::place:
        place.use_look(place.look);
        if (place.ready()) change(); // the place of the last time
        break;
    case Page::symmetry: {
        const MapContent& map = editor_.document().content();
        size_ = {};
        for (const Entity& e : map.entities) for (const PrimitivePtr& p : e.primitives) size_.add(bounds_of(*p));
        if (size_.empty()) {
            editor_.report(Severity::info, "Build one half of the map first. Then mirror it.");
            page_ = Page::none;
            return;
        }
        // The same line as the last time in this map, so that the other half can be made again.
        if (half_map_ != editor_.document_version) half = guess_symmetry(map), half_map_ = editor_.document_version;
        changed_ = true;
        break;
    }
    case Page::plan: begin_plan(); break;
    case Page::balance: check_balance_now(); break;
    case Page::rename:
        old_name.clear(), new_name.clear();
        for (const ObjectId id : from_) {
            const auto at = editor_.document().locate(editor_.whole(id));
            if (!at.found() || at.is_primitive() || at.entity == 0) continue;
            for (const char* key : {"targetname", "scriptname", "description", "target"}) {
                if (const std::string* v = editor_.document().content().entities[at.entity].find(key); v && old_name.empty()) old_name = new_name = *v;
            }
        }
        break;
    case Page::behaviour:
    case Page::scale:
        if (from_.empty()) {
            editor_.report(Severity::info, page == Page::scale ? "Select what you want to scale first." : "Select what should do something first, such as a platform.");
            page_ = Page::none;
            return;
        }
        factor = {1, 1, 1};
        if (page == Page::behaviour) {
            if (behaviour.id.empty()) behaviour = {behaviours()[0].id, behaviours()[0].usual, behaviours()[0].usual_speed};
            changed_ = true;
        }
        break;
    default: break;
    }
}

void Maker::close() {
    if (page_ != Page::none && page_ <= Page::scale) editor_.cancel_live();
    if (page_ == Page::breaking) editor_.select(from_);
    if (page_ == Page::place) place.cancel();
    page_ = Page::none;
}

// ---- What the settings say, in the map

bool Maker::show() {
    const auto begin = std::chrono::steady_clock::now();
    bool fine = false;
    note_.clear();
    MapDocument& map = editor_.document();
    switch (page_) {
    case Page::breaking:
        fine = editor_.live("Make it break", [&](MapEdit& e) -> Status {
            auto made = make_breakable(map, e, from_, breaking, editor_.extent());
            if (!made) return made.error();
            made_ = {made->broken};
            return {};
        });
        if (fine) editor_.select(made_); // so that one sees what will go
        break;
    case Page::landscape:
        fine = editor_.live("Landscape", [&](MapEdit& e) -> Status {
            auto made = make_landscape(map, e, land);
            if (!made) return made.error();
            made_land_ = *made, made_ = {made->objects.front()};
            return {};
        });
        break;
    case Page::place:
        if (!place.ready()) return false;
        fine = editor_.live("Real place", [&](MapEdit& e) -> Status {
            auto made = make_place(map, e, *place.data, place.spec);
            if (!made) return made.error();
            made_place_ = *made, made_ = {made->objects.front()};
            return {};
        });
        if (fine && std::exchange(look_, false)) {
            const double wide = made_place_->size_x;
            views_.look_at(place.spec.middle);
            Camera& c = views_.camera();
            c.yaw = 90, c.pitch = -35, c.position = place.spec.middle + Vec3{0, -wide * 0.42, wide * 0.32};
        }
        break;
    case Page::plan: {
        editor_.cancel_live(); // the floor must be seen without the last plan
        if (const std::string problem = mission_problem(plan); !problem.empty()) {
            note_ = problem;
            static_cast<void>(editor_.live("Plan", [](MapEdit&) { return Status{}; }));
            return false;
        }
        plan.floor = floor(), plan.extent = editor_.extent(), plan.texture = editor_.solid_texture();
        Graph graph = editor_.script.graph(); // only to look at it
        fine = editor_.live("Plan", [&](MapEdit& e) -> Status {
            auto made = add_mission(plan, map, e, *editor_.catalogue, graph);
            if (!made) return made.error();
            made_ = made->objects;
            return {};
        });
        break;
    }
    case Page::behaviour:
        fine = editor_.live("Behaviour", [&](MapEdit& e) -> Status {
            auto made = add_behaviour(map, e, *editor_.catalogue, from_, behaviour, editor_.extent());
            if (!made) return made.error();
            made_ = *made;
            return {};
        });
        break;
    case Page::symmetry: {
        editor_.cancel_live();
        made_half_.reset(), made_.clear();
        Graph graph = editor_.script.graph(); // only to look at it
        fine = editor_.live("Mirror the map", [&](MapEdit& e) -> Status {
            auto made = make_symmetrical(half, map, e, *editor_.catalogue, graph, model_of());
            if (!made) return made.error();
            made_ = made->objects, made_half_ = std::move(*made);
            return {};
        });
        break;
    }
    case Page::scale:
        fine = editor_.live("Scale", [&](MapEdit& e) {
            // The foot stays on the floor.
            const Vec3 middle{size_.center().x, size_.center().y, size_.min.z};
            return scale(editor_.document(), e, from_, Transform::scale(factor, middle), editor_.settings.texture_lock);
        });
        made_ = from_;
        break;
    default: break;
    }
    if (!fine) note_ = editor_.live_error();
    seconds_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    return fine;
}

bool Maker::keep() {
    if (changed_ || !editor_.live_active()) changed_ = false, static_cast<void>(show());
    if (!note_.empty() || !editor_.live_active()) return false;
    const auto end = [&](std::vector<ObjectId> select) {
        page_ = Page::none;
        std::erase_if(select, [&](ObjectId id) { return !editor_.document().locate(id).found(); });
        editor_.select(std::move(select));
        return true;
    };
    if (page_ == Page::plan) {
        editor_.cancel_live();
        plan.floor = floor();
        if (!editor_.edit_both("Plan of the match", [&](MapEdit& e, Graph& g) -> Status {
                auto made = add_mission(plan, editor_.document(), e, *editor_.catalogue, g);
                if (!made) return made.error();
                made_ = made->objects;
                return {};
            })) return false;
        editor_.report(Severity::info, "The match is planned: " + std::to_string(plan.stages.size()) + " stages with their script. Move each part to where it belongs. The script window shows how one stage opens the next.");
        return end(made_);
    }
    if (page_ == Page::symmetry && made_half_) {
        if (made_half_->script_changed) {
            editor_.cancel_live();
            if (!editor_.edit_both("Mirror the map", [&](MapEdit& e, Graph& g) -> Status {
                    auto made = make_symmetrical(half, editor_.document(), e, *editor_.catalogue, g, model_of());
                    if (!made) return made.error();
                    made_ = made->objects, made_half_ = std::move(*made);
                    return {};
                })) return false;
        } else if (!editor_.finish_live()) return false;
        editor_.report(Severity::info, "The map is symmetrical now. When you change the finished half, open Mirror the map again and the other half follows.");
        // What needs a look is selected, and otherwise nothing.
        std::vector<ObjectId> look = made_half_->left;
        look.insert(look.end(), made_half_->moved.begin(), made_half_->moved.end());
        return end(std::move(look));
    }
    if (page_ == Page::breaking && objective) {
        editor_.cancel_live();
        std::string next;
        if (!editor_.edit_both(objective_name, [&](MapEdit& e, Graph& g) -> Status {
                auto made = make_breakable(editor_.document(), e, from_, breaking, editor_.extent());
                if (!made) return made.error();
                // It becomes a new thing, which still needs its rubble and the looks of its pieces.
                const auto keys = editor_.document().content().entities[editor_.document().locate(made->broken).entity].keys;
                TemplateOptions o;
                o.id = "dynamite", o.name = objective_name, o.allies_attack = allies_attack, o.brushes = {made->broken}, o.extent = editor_.extent();
                auto added = add_template(o, editor_.document(), e, *editor_.catalogue, g);
                if (!added) return added.error();
                std::vector<ObjectId> walls;
                for (const Entity& x : editor_.document().content().entities) if (const std::string* n = x.find("targetname"); n && *n == added->base && iequals(x.classname(), "func_explosive")) walls.push_back(x.id);
                for (const ObjectId id : walls) {
                    for (const KeyValue& k : keys) {
                        if (k.key != "target" && k.key != "type" && k.key != "mass" && k.key != "constructible_weaponclass") continue;
                        if (auto s = e.set_key(id, k.key, k.value); !s) return s;
                    }
                }
                made_ = added->objects, next = added->next;
                return {};
            })) return false;
        editor_.report(Severity::info, next);
        return end(made_);
    }
    if (!editor_.finish_live()) return false;
    if (page_ == Page::place && made_place_) {
        bases_ = made_place_->bases;
        editor_.report(Severity::info, "The place is ready: " + place.note(*made_place_, 0) + " Plan the match on it next, or shape the ground further.");
        return end({});
    }
    if (page_ == Page::landscape && made_land_) {
        bases_ = made_land_->bases;
        editor_.report(Severity::info, "The landscape is ready" + std::string(made_land_->plants ? " with " + std::to_string(made_land_->plants) + " plants" : "") + ". Shape it further with the tool Ground, or plan the match on it.");
        const LandResult made = *made_land_;
        end({});
        views_.look_at(land.middle);
        return true;
    }
    return end(made_);
}

// ---- Places

Vec3 Maker::looked_at() const {
    const Camera& camera = views_.camera();
    const Vec3 forward = camera.forward();
    const std::vector<Hit> hits = editor_.scene().pick({camera.position, forward});
    const double away = hits.empty() ? 512 : std::clamp(hits[0].distance, 64.0, 16384.0);
    Vec3 spot = camera.position + forward * away;
    spot.z = floor()(spot.x, spot.y, spot.z);
    return spot;
}

std::function<double(double, double, double)> Maker::floor() const {
    auto ground = std::make_shared<GroundHeight>(editor_.document().content());
    return [this, ground](double x, double y, double z) {
        // What one would stand on: a floor just below, or else the open ground.
        double best = -1e9;
        for (const Hit& hit : editor_.scene().pick({{x, y, z + 40}, {0, 0, -1}})) {
            if (z + 40 - hit.distance > best && hit.distance > 0.1) best = z + 40 - hit.distance;
        }
        const auto open = ground->at(x, y);
        if (open && (best < -1e8 || best < *open - 1 || *open > z - 512)) return std::max(*open, best < *open + 200 ? best : *open);
        return best < -1e8 ? z : best;
    };
}

void Maker::begin_plan() {
    // Spawn points that are there say where the match begins and ends.
    Vec3 sum[2];
    int count[2]{};
    for (const Entity& e : editor_.document().content().entities) {
        const int team = iequals(e.classname(), "team_CTF_bluespawn") ? 1 : iequals(e.classname(), "team_CTF_redspawn") ? 0 : -1;
        const std::string* origin = e.find("origin");
        Vec3 at;
        if (team < 0 || !origin || !parse_vector(*origin, at)) continue;
        sum[team] = sum[team] + at, ++count[team];
    }
    plan.first_spawns = !count[0] || !count[1];
    if (!plan.first_spawns) {
        const Vec3 axis = sum[0] * (1.0 / count[0]), allies = sum[1] * (1.0 / count[1]);
        plan.from = plan.allies_attack ? allies : axis, plan.to = plan.allies_attack ? axis : allies;
        // Not right in the middle of the defenders.
        plan.to = plan.to + (plan.from - plan.to) * 0.12;
        plan.from.z -= 24, plan.to.z -= 24;
    } else if (bases_) {
        plan.from = (*bases_)[0], plan.to = (*bases_)[1];
        plan.to = plan.to + (plan.from - plan.to) * 0.1;
    } else {
        const Vec3 here = looked_at(), way = views_.camera().forward();
        const Vec3 along = std::abs(way.x) >= std::abs(way.y) ? Vec3{way.x < 0 ? -1.0 : 1.0, 0, 0} : Vec3{0, way.y < 0 ? -1.0 : 1.0, 0};
        plan.from = here, plan.to = here + along * 3000;
    }
    changed_ = true;
}

void Maker::use_theme() {
    const Theme& t = themes()[static_cast<std::size_t>(std::clamp(theme, 0, static_cast<int>(themes().size()) - 1))];
    const auto there = [&](std::initializer_list<const char*> names) -> std::string {
        if (!editor_.assets) return {};
        for (const char* n : names) if (n[0] && !editor_.assets->shaders.picture(*editor_.assets->vfs, std::string("textures/") + n).empty()) return n;
        return {};
    };
    land.ground = there({t.ground[0], t.ground[1]}), land.steep = there({t.steep[0], t.steep[1]}), land.low = there({t.low[0], t.low[1]}), land.high = there({t.high[0], t.high[1]}), land.path = there({t.path[0], t.path[1]});
    if (land.ground.empty()) land.ground = editor_.solid_texture();
    const bool wet = !land.water.empty();
    land.water = wet ? there({"liquids_sd/siwa_water", "liquids_sd/sea_bright_na", "liquids/lake_m01"}) : "";
    land.sky = views_.tools().terrain.sky_texture();
    land.plants.clear();
    if (editor_.assets) {
        for (const Plant& p : plants()) {
            const std::string file = std::string(plant_folder) + p.file + ".md3";
            if (std::find(t.plants.begin(), t.plants.end(), p.group) == t.plants.end() || !editor_.assets->vfs->contains(file)) continue;
            using Place = LandPlant::Place;
            const Place where = p.group == Plant::Group::rocks ? Place::rocky : p.group == Plant::Group::grass || p.group == Plant::Group::bushes ? Place::meadow : Place::forest;
            land.plants.push_back({file, p.space, where});
        }
    }
}

// ---- Height pictures

void Maker::load_height_picture(const std::filesystem::path& file) {
    editor_.jobs.submit("Read height picture", [this, file, &jobs = editor_.jobs](Job&) {
        auto data = read_file(file, 256u << 20);
        Result<Image> image = data ? decode_image(*data) : Result<Image>(data.error());
        if (!image) {
            jobs.post_to_main([this, error = image.error()] { editor_.report(error); });
            return;
        }
        HeightPicture p;
        const Image small = std::max(image->width, image->height) > 1024 ? shrink(*image, 1024) : std::move(*image);
        p.width = small.width, p.height = small.height;
        for (std::size_t i = 0; i + 3 < small.rgba.size(); i += 4) p.values.push_back(static_cast<float>((small.rgba[i] * 0.299 + small.rgba[i + 1] * 0.587 + small.rgba[i + 2] * 0.114) / 255));
        jobs.post_to_main([this, p = std::move(p)] {
            land.picture = p;
            if (page_ == Page::landscape) change();
        });
    });
}

void Maker::save_height_picture() {
    double lowest = 0, highest = 0;
    const auto picture = ground_picture(editor_.document().content(), 512, lowest, highest);
    if (!picture) return editor_.report(picture.error());
    Image image;
    image.width = picture->width, image.height = picture->height;
    for (const float v : picture->values) {
        const auto g = static_cast<std::uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f);
        image.rgba.insert(image.rgba.end(), {g, g, g, 255});
    }
    ask_picture_to_save(window_, editor_.jobs, editor_.path().parent_path(), [this, image = std::move(image), lowest, highest](std::filesystem::path file) {
        editor_.jobs.submit("Save height picture", [this, image, file, lowest, highest, &jobs = editor_.jobs](Job&) {
            const Status done = save_file(file, encode_png(image));
            jobs.post_to_main([this, done, file, lowest, highest] {
                if (!done) editor_.report(done.error());
                else editor_.report(Severity::info, "Saved " + path_to_utf8(file.filename()) + ". Black is " + std::to_string(std::llround(lowest)) + " and white is " + std::to_string(std::llround(highest)) + ".");
            });
        });
    });
}

void Maker::fit_ground_to_selection() {
    if (editor_.selection().empty()) return editor_.report(Severity::info, "Select a building that stands on the ground first.");
    const std::vector<ObjectId> ids = editor_.selection();
    if (editor_.edit("Fit the ground", [&](MapEdit& e) { return fit_ground(editor_.document(), e, ids, 256); })) editor_.report(Severity::info, "The ground is level below it now, and rises softly around it.");
}

// ---- Windows

bool Maker::slider(const char* name, double& value, double low, double high, const char* help, const char* format, bool curved) {
    const float unit = ImGui::GetFontSize();
    auto v = static_cast<float>(value);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(name);
    ImGui::SameLine(unit * 9);
    ImGui::SetNextItemWidth(unit * 13);
    const bool moved = ImGui::SliderFloat((std::string("##") + name).c_str(), &v, static_cast<float>(low), static_cast<float>(high), format, (curved ? ImGuiSliderFlags_Logarithmic : 0) | ImGuiSliderFlags_AlwaysClamp);
    if (moved) value = v;
    tooltip((std::string(help) + " Ctrl+click to type a number.").c_str());
    // The map follows while it is dragged, as long as that is quick.
    const bool now = ImGui::IsItemDeactivatedAfterEdit() || (moved && seconds_ < 0.05);
    changed_ |= now;
    return now;
}

bool Maker::texture(const char* name, std::string& value) {
    const float unit = ImGui::GetFontSize();
    bool changed = false;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(name);
    ImGui::SameLine(unit * 9);
    ImGui::PushID(name);
    if (draw_texture) draw_texture(value, ImGui::GetFrameHeight());
    ImGui::PopID();
    tooltip((value + "\nClick to use the texture that is chosen in Assets. Dragging one here works too.").c_str());
    if (ImGui::IsItemClicked() && !editor_.settings.texture.empty()) value = editor_.settings.texture, changed = true;
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(AssetDrag::type)) {
            const std::string_view asset = static_cast<const AssetDrag*>(payload->Data)->name;
            if (asset.starts_with("textures/")) value = std::string(asset.substr(9)), changed = true;
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::SameLine();
    const std::size_t cut = value.rfind('/');
    ImGui::TextDisabled("%s", value.empty() ? "none" : value.c_str() + (cut == std::string::npos ? 0 : cut + 1));
    changed_ |= changed;
    return changed;
}

void Maker::draw() {
    if (page_ == Page::none) return;
    const float unit = ImGui::GetFontSize();
    const ImGuiWindow* map = ImGui::FindWindowByName("Map");
    if (map) ImGui::SetNextWindowPos({map->Pos.x + unit, map->Pos.y + unit * 5}, ImGuiCond_FirstUseEver);
    if (fresh_) ImGui::SetNextWindowFocus();
    const bool first = std::exchange(fresh_, false);
    bool open = true;
    const Page now = page_;
    const bool preview = now <= Page::scale;
    if (ImGui::Begin(title(now), &open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking)) {
        ImGui::PushTextWrapPos(unit * 23);
        switch (now) {
        case Page::breaking: draw_breaking(); break;
        case Page::landscape: draw_landscape(); break;
        case Page::place: draw_place(); break;
        case Page::plan: draw_plan(); break;
        case Page::behaviour: draw_behaviour(); break;
        case Page::symmetry: draw_symmetry(); break;
        case Page::scale: draw_scale(); break;
        case Page::replace: draw_replace(); break;
        case Page::rename: draw_rename(); break;
        case Page::recipes: draw_recipes(); break;
        case Page::numbers: draw_numbers(); break;
        case Page::kinds: draw_kinds(); break;
        case Page::balance: draw_balance(); break;
        case Page::none: break;
        }
        // Something else in the map changed or ended the preview.
        const bool was_shown = editor_.live_active();
        if (preview && changed_ && page_ == now) changed_ = false, static_cast<void>(show());
        else if (preview && !first && !was_shown && !made_.empty() && page_ == now) open = false;
        if (preview && page_ == now) {
            if (!note_.empty()) ImGui::TextColored(colors::warning, "%c%s", static_cast<char>(std::toupper(static_cast<unsigned char>(note_[0]))), note_.c_str() + 1);
            ImGui::BeginDisabled(!note_.empty() || !editor_.live_active());
            if (ImGui::Button("Keep it", {unit * 7, 0})) keep();
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel", {unit * 7, 0})) open = false;
        }
        ImGui::PopTextWrapPos();
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape)) open = false;
    }
    ImGui::End();
    if (!open && page_ == now) close();
}

void Maker::draw_breaking() {
    const float unit = ImGui::GetFontSize();
    ImGui::TextDisabled("What breaks it?");
    int by = static_cast<int>(breaking.by);
    for (int i = 0; i < 4; ++i) {
        changed_ |= ImGui::RadioButton(to_string(static_cast<BreakBy>(i)), &by, i);
    }
    breaking.by = static_cast<BreakBy>(by);
    if (breaking.by == BreakBy::anything) {
        double health = breaking.health;
        slider("Strength", health, 1, 1000, "Health points. A knife takes 10, a rifle about 30, a grenade up to 250.", "%.0f", true);
        breaking.health = static_cast<int>(std::lround(health));
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Pieces of");
    ImGui::SameLine(unit * 9);
    ImGui::SetNextItemWidth(unit * 13);
    if (ImGui::BeginCombo("##stuff", to_string(breaking.stuff))) {
        for (int i = 0; i < 6; ++i) if (const auto s = static_cast<BreakStuff>(i); ImGui::Selectable(to_string(s), s == breaking.stuff)) breaking.stuff = s, changed_ = true;
        ImGui::EndCombo();
    }
    tooltip("How the flying pieces look and sound.");
    ImGui::Separator();
    changed_ |= ImGui::Checkbox("Only a hole breaks out of it", &breaking.hole);
    tooltip("The rest of the wall stays. The edge of the hole is ragged.");
    if (breaking.hole) {
        slider("Hole width", breaking.width, 48, 512, "A player is 36 wide.");
        slider("Hole height", breaking.height, 48, 512, "A player is 72 high.");
        const auto place_button = [&](const char* name, double part) {
            if (ImGui::Button(name)) {
                const Vec3 size = size_.size();
                Vec3 at{size_.center().x, size_.center().y, size_.min.z + std::min(breaking.height, size.z) / 2};
                const int axis = size.x >= size.y ? 0 : 1;
                at[axis] = size_.min[axis] + size[axis] * part;
                breaking.place = at, changed_ = true;
            }
        };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Where");
        ImGui::SameLine(unit * 9);
        place_button("One end", 0.2);
        ImGui::SameLine();
        place_button("Middle", 0.5);
        ImGui::SameLine();
        place_button("Other end", 0.8);
        if (ImGui::Button("Another edge")) ++breaking.seed, changed_ = true;
        tooltip("The same hole with other corners.");
        ImGui::SameLine();
    }
    changed_ |= ImGui::Checkbox("Rubble stays behind", &breaking.rubble);
    tooltip("Pieces that lie there afterwards. Nobody sees them before.");
    if (breaking.by == BreakBy::dynamite) {
        ImGui::Checkbox("It is an objective of the match", &objective);
        tooltip("Adds the area for the dynamite, the entry in the list of objectives and the script.");
        if (objective) {
            ImGui::SetNextItemWidth(unit * 13);
            ImGui::InputText("Name for players", &objective_name);
            if (ImGui::RadioButton("Allies attack", allies_attack)) allies_attack = true;
            ImGui::SameLine();
            if (ImGui::RadioButton("Axis attack", !allies_attack)) allies_attack = false;
        }
    } else objective = false;
}

void Maker::draw_place() {
    changed_ |= place.draw([this](const char* name, double& v, double low, double high, const char* help, const char* format, bool curved) { return slider(name, v, low, high, help, format, curved); });
    if (!place.ready()) changed_ = false;
    else if (made_place_ && note_.empty() && editor_.live_active()) ImGui::TextDisabled("%s", place.note(*made_place_, seconds_).c_str());
}

void Maker::draw_landscape() {
    const float unit = ImGui::GetFontSize();
    ImGui::TextUnformatted("Makes hills, paths, water and plants in one step. Everything can be changed by hand afterwards.");
    const std::vector<Theme>& all = themes();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (i) ImGui::SameLine();
        if (ImGui::RadioButton(all[i].name, theme == static_cast<int>(i))) theme = static_cast<int>(i), use_theme(), changed_ = made_land_.has_value();
    }
    const bool picture = !land.picture.values.empty();
    if (!picture) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Shape");
        ImGui::SameLine(unit * 9);
        ImGui::SetNextItemWidth(unit * 13);
        if (ImGui::BeginCombo("##kind", to_string(land.kind))) {
            for (int i = 0; i < 6; ++i) if (const auto k = static_cast<LandKind>(i); ImGui::Selectable(to_string(k), k == land.kind)) {
                land.kind = k, changed_ = made_land_.has_value();
                if ((k == LandKind::coast || k == LandKind::islands) && land.water.empty()) land.water = "liquids_sd/siwa_water", use_theme();
            }
            ImGui::EndCombo();
        }
    }
    const bool shown = made_land_.has_value();
    double size = land.width;
    if (slider("Size", size, 2048, 16384, "From one end to the other. 8192 suits a normal match.", "%.0f", true)) land.width = land.depth = std::round(size / 512) * 512, land.spacing = land.width > 10000 ? 192 : 128;
    slider("Highest hill", land.relief, 64, 2048, "From the lowest to the highest place.", "%.0f", true);
    slider("Rugged", land.detail, 0, 1, "0 is wide and soft, 1 has many small bumps.", "%.2f");
    slider("Weather", land.weather, 0, 1, "How much the rain has worn away. More gives sharper valleys.", "%.2f");
    changed_ |= ImGui::Checkbox("Mountains around it", &land.closed);
    tooltip("They are too steep to climb, so nobody leaves the map.");
    ImGui::SameLine(unit * 12);
    changed_ |= ImGui::Checkbox("A path across", &land.way);
    tooltip("From one end to the other, with a level place for a base at both.");
    bool wet = !land.water.empty(), sky = !land.sky.empty();
    if (ImGui::Checkbox("Water", &wet)) land.water = wet ? "x" : "", use_theme(), changed_ = true;
    tooltip("Lakes in the low places. At a coast, the sea.");
    ImGui::SameLine(unit * 12);
    if (ImGui::Checkbox("Sky", &sky)) land.sky = sky ? views_.tools().terrain.sky_texture() : std::string(), changed_ = true;
    slider("Plants", land.growth, 0, 1, "0 for none, 1 for a jungle. They belong to the game that is installed.", "%.2f");
    if (ImGui::CollapsingHeader("Textures")) {
        texture("Ground", land.ground), texture("Steep places", land.steep), texture("Low places", land.low), texture("High places", land.high), texture("Path", land.path);
        slider("Steep from", land.steep_from, 15, 70, "Degrees.");
    }
    if (ImGui::CollapsingHeader("Heights from a picture")) {
        ImGui::TextDisabled("%s", picture ? "Bright is high. The shape above is not used." : "White is high and black is low. Any grey picture works.");
        if (ImGui::Button("Choose a picture...")) ask_picture_to_open(window_, editor_.jobs, editor_.path().parent_path(), [this](std::filesystem::path file) { load_height_picture(file); });
        if (picture) {
            ImGui::SameLine();
            if (ImGui::Button("Without it")) land.picture = {}, changed_ = shown;
        }
    }
    // Nothing happens before the first click, because this fills the whole map.
    if (!shown) {
        if (ImGui::Button("Make it", {unit * 14, 0})) change();
    } else if (ImGui::Button("Another one", {unit * 14, 0})) ++land.seed, changed_ = true;
    tooltip("The same settings give the same landscape. Each click here changes the chance.");
    if (!begun_) changed_ = false;
}

void Maker::draw_plan() {
    const float unit = ImGui::GetFontSize();
    ImGui::TextUnformatted("The attackers go from stage to stage. Each stage comes with its things in the map and its script.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Who attacks?");
    for (const bool allies : {true, false}) {
        ImGui::SameLine();
        if (ImGui::RadioButton(allies ? "Allies" : "Axis", plan.allies_attack == allies) && plan.allies_attack != allies) {
            plan.allies_attack = allies, changed_ = true;
            if (!plan.first_spawns) std::swap(plan.from, plan.to);
        }
    }
    std::optional<std::size_t> gone, up;
    for (std::size_t i = 0; i < plan.stages.size(); ++i) {
        MissionStage& s = plan.stages[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Separator();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%zu", i + 1);
        ImGui::SameLine(unit * 1.5f);
        ImGui::SetNextItemWidth(unit * 9);
        const char* kind = "";
        for (const auto& n : stage_names) if (s.id == n[0]) kind = n[1];
        if (ImGui::BeginCombo("##kind", kind)) {
            for (const auto& n : stage_names) {
                if (!ImGui::Selectable(n[1], s.id == n[0]) || s.id == n[0]) continue;
                if (s.name == usual_name(s.id)) s.name = usual_name(n[0]);
                s.id = n[0], changed_ = true;
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(unit * 11);
        ImGui::InputText("##name", &s.name);
        changed_ |= ImGui::IsItemDeactivatedAfterEdit();
        tooltip("The name that players see.");
        ImGui::Dummy({unit, 0});
        ImGui::SameLine(unit * 1.5f);
        if (ImGui::SmallButton(s.place ? "Put it on the way" : "Put it where I look")) {
            if (s.place) s.place.reset();
            else editor_.cancel_live(), s.place = looked_at();
            changed_ = true;
        }
        tooltip("Without a place of its own it stands on the straight way between the start and the end.");
        if (s.id != "flag") {
            ImGui::SameLine();
            changed_ |= ImGui::Checkbox("They spawn here next", &s.spawns_move);
            tooltip("When it is done, the attackers get spawn points near it.");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(i == 0);
        if (ImGui::SmallButton("Earlier")) up = i;
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(plan.stages.size() == 1);
        if (ImGui::SmallButton("Remove")) gone = i;
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    if (up) std::swap(plan.stages[*up], plan.stages[*up - 1]), changed_ = true;
    if (gone) plan.stages.erase(plan.stages.begin() + static_cast<std::ptrdiff_t>(*gone)), changed_ = true;
    ImGui::Separator();
    ImGui::BeginDisabled(plan.stages.size() >= 8);
    if (ImGui::Button("Add a stage")) {
        // A name that is free, before the last one, which ends the match.
        std::string name = usual_name("bridge");
        for (int n = 2; std::any_of(plan.stages.begin(), plan.stages.end(), [&](const MissionStage& s) { return s.name == name; }); ++n) name = std::string(usual_name("bridge")) + " " + std::to_string(n);
        plan.stages.insert(plan.stages.end() - 1, MissionStage{"bridge", name, {}, {}, false}), changed_ = true;
    }
    ImGui::EndDisabled();
    changed_ |= ImGui::Checkbox("One after the other", &plan.in_order);
    tooltip("A stage is locked until the one before it is done. Without this all are open from the start.");
    changed_ |= ImGui::Checkbox("Spawn points for both teams", &plan.first_spawns);
    if (ImGui::Button("It begins where I look")) editor_.cancel_live(), plan.from = looked_at(), changed_ = true;
    ImGui::SameLine();
    if (ImGui::Button("It ends where I look")) editor_.cancel_live(), plan.to = looked_at(), changed_ = true;
}

void Maker::draw_behaviour() {
    const BehaviourInfo* chosen = nullptr;
    for (const BehaviourInfo& b : behaviours()) {
        if (ImGui::RadioButton(b.name, behaviour.id == b.id) && behaviour.id != b.id) behaviour = {b.id, b.usual, b.usual_speed}, changed_ = true;
        tooltip(b.help);
        if (behaviour.id == b.id) chosen = &b;
    }
    ImGui::Separator();
    if (!chosen) return;
    ImGui::TextDisabled("%s", chosen->help);
    if (chosen->amount[0]) slider(chosen->amount, behaviour.amount, chosen->low, chosen->high, "In units, seconds or points.");
    if (chosen->speed[0]) slider(chosen->speed, behaviour.speed, chosen->slow, chosen->fast, "", chosen->fast < 100 ? "%.1f" : "%.0f");
}

ModelOf Maker::model_of() const {
    return [this](ObjectId id) -> const Model* {
        const auto slot = editor_.scene().find(id);
        return slot ? editor_.scene().model(editor_.scene().objects()[*slot].model) : nullptr;
    };
}

void Maker::draw_symmetry() {
    const float unit = ImGui::GetFontSize();
    ImGui::TextUnformatted("Which half is finished?");
    ImGui::TextDisabled("Seen from above, as in the view Top.");
    // Laid out like a compass.
    struct Side { const char* name; int axis; bool high; float x; };
    const auto choose = [&](const Side& s) {
        ImGui::SetCursorPosX(ImGui::GetCursorStartPos().x + unit * s.x);
        if (ImGui::RadioButton(s.name, half.axis == s.axis && half.keep_high == s.high)) half.axis = s.axis, half.keep_high = s.high, changed_ = true;
    };
    choose({"Top", 1, true, 6});
    choose({"Left", 0, false, 1});
    ImGui::SameLine();
    choose({"Right", 0, true, 11});
    choose({"Bottom", 1, false, 6});
    ImGui::Spacing();
    ImGui::TextUnformatted("The other half becomes");
    if (ImGui::RadioButton("its mirror image", !half.turned)) half.turned = false, changed_ = true;
    tooltip("As in a mirror that stands on the middle line.");
    ImGui::SameLine();
    if (ImGui::RadioButton("the same, turned around", half.turned)) half.turned = true, changed_ = true;
    tooltip("Turned by half a circle around the middle. Both teams then have the same things on their left and right.");
    for (const int axis : {half.axis, 1 - half.axis}) {
        if (axis != half.axis && !half.turned) continue;
        double at = half.middle[axis];
        if (slider(axis == half.axis ? "Middle line" : "Turns around", at, std::min(size_.min[axis], at), std::max(size_.max[axis], at), axis == half.axis ? "The orange line in the map. What is beyond it is replaced." : "Where the middle is along that line.")) at = std::round(at);
        half.middle[axis] = std::round(at);
    }
    if (!from_.empty()) {
        if (ImGui::Button("Middle at the selection")) {
            editor_.cancel_live(); // the selection as it was
            if (const Aabb box = bounds_of(editor_.document(), from_); !box.empty()) half.middle = box.center(), half.middle.z = 0;
            changed_ = true;
        }
        tooltip("Through the middle of what was selected when this window opened, such as a bridge.");
    }
    changed_ |= ImGui::Checkbox("It belongs to the other team there", &half.swap_teams);
    tooltip("Spawn points, areas, doors, command posts and gun nests for one team are for the other team on the other side.");
    if (!made_half_) return;
    const SymmetryResult& m = *made_half_;
    ImGui::Separator();
    if (m.removed) ImGui::TextColored(colors::warning, "%zu things in the other half are replaced.", m.removed);
    if (m.cut) ImGui::TextDisabled("%zu blocks are cut at the middle.", m.cut);
    if (!m.left.empty()) ImGui::TextColored(colors::warning, "%zu things over the middle stay as they are. Keep it selects them.", m.left.size());
    if (!m.moved.empty()) ImGui::TextColored(colors::warning, "%zu cameras or markers would be outside now. They move into the finished half, and Keep it selects them.", m.moved.size());
    if (m.vehicles) ImGui::TextDisabled("Trucks and tanks with their way stay alone.");
    if (m.scripted) ImGui::TextColored(colors::warning, "%zu new things use the same script as their original. Give them one of their own if they should act alone.", m.scripted);
    if (m.step > 4) ImGui::TextColored(colors::warning, "The ground has a step of %.0f units at the middle. Smooth it there with the tool Ground, or use the mirror image.", m.step);
}

void Maker::draw_middle(const PaneInput& pane, ImDrawList* list) const {
    if (page_ != Page::symmetry || size_.empty()) return;
    const int across = 1 - half.axis;
    const double more = 64;
    Vec3 a = half.middle, b = half.middle;
    a[across] = size_.min[across] - more, b[across] = size_.max[across] + more;
    if (half.turned) { // as long on both sides
        const double away = std::max(half.middle[across] - a[across], b[across] - half.middle[across]);
        a[across] = half.middle[across] - away, b[across] = half.middle[across] + away;
    }
    const ImU32 color = ImGui::GetColorU32(colors::selected);
    a.z = b.z = size_.min.z;
    const Vec3 up{0, 0, size_.size().z + more};
    draw_map_line(pane, list, a, b, color, 2);
    draw_map_line(pane, list, a + up, b + up, color, 2);
    draw_map_line(pane, list, a, a + up, color, 2);
    draw_map_line(pane, list, b, b + up, color, 2);
    if (half.turned) draw_map_line(pane, list, {half.middle.x, half.middle.y, a.z}, {half.middle.x, half.middle.y, a.z + up.z}, color, 3);
}

void Maker::draw_scale() {
    const float unit = ImGui::GetFontSize();
    double all = factor.x;
    if (slider("Everything", all, 0.1, 10, "1 is the size it had.", "%.2f x", true)) factor = {all, all, all};
    const Vec3 size = size_.size();
    ImGui::TextDisabled("Or type the size it should have:");
    for (int axis = 0; axis < 3; ++axis) {
        constexpr const char* names[] = {"Along X", "Along Y", "Height"};
        if (size[axis] <= 0) continue;
        double v = size[axis] * factor[axis];
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(names[axis]);
        ImGui::SameLine(unit * 9);
        ImGui::SetNextItemWidth(unit * 13);
        ImGui::InputDouble((std::string("##") + names[axis]).c_str(), &v, 0, 0, "%.6g");
        if (ImGui::IsItemDeactivatedAfterEdit() && v >= 0.125 && v <= 65536) factor[axis] = v / size[axis], changed_ = true;
    }
    ImGui::TextDisabled("Its lowest side stays where it is.");
}

void Maker::draw_replace() {
    const float unit = ImGui::GetFontSize();
    const std::uint64_t state = editor_.document().history().state() * 31 + editor_.selection_version + editor_.document_version * 7919;
    bool changed = state != found_state_;
    ImGui::SetNextItemWidth(unit * 16);
    changed |= ImGui::InputText("Find", &replace.find);
    ImGui::SetNextItemWidth(unit * 16);
    ImGui::InputText("Put there", &replace.with);
    if (ImGui::Button("Find the texture of the selection")) {
        const MapContent& map = editor_.document().content();
        std::optional<ShaderId> name;
        if (!editor_.faces().empty()) {
            const auto at = editor_.document().locate(editor_.faces()[0].brush);
            if (at.found() && at.is_primitive()) if (const Brush* b = map.entities[at.entity].primitives[at.primitive]->brush()) name = b->faces[static_cast<std::size_t>(editor_.faces()[0].side)].shader;
        } else if (const auto parts = primitives_of(map, editor_.document(), editor_.selection()); !parts.empty()) {
            const auto at = editor_.document().locate(parts[0]);
            const Primitive& p = *map.entities[at.entity].primitives[at.primitive];
            if (const Brush* b = p.brush(); b && !b->faces.empty()) name = b->faces[0].shader;
            else if (p.patch()) name = p.patch()->shader;
        }
        if (name) replace.find = map.shaders.name(*name), replace.textures = replace.whole = changed = true;
    }
    if (ImGui::Button("Put the texture from Assets there") && !editor_.settings.texture.empty()) replace.with = editor_.settings.texture;
    changed |= ImGui::Checkbox("Textures", &replace.textures);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Values of things", &replace.values);
    tooltip("Everything that the Inspector shows, such as names, models and sounds.");
    changed |= ImGui::Checkbox("The whole name", &replace.whole);
    tooltip("Otherwise a part of it is enough: \"grass\" finds every kind of grass.");
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Only in the selection", &only_selection);
    if (replace.values) {
        ImGui::SetNextItemWidth(unit * 10);
        changed |= ImGui::InputTextWithHint("Only this key", "all keys", &replace.key);
    }
    const std::span<const ObjectId> within = only_selection ? std::span<const ObjectId>(editor_.selection()) : std::span<const ObjectId>();
    const bool nowhere = only_selection && within.empty();
    if (changed) found_ = nowhere ? Replaced{} : find_all(editor_.document(), replace, within), found_state_ = state;
    if (!replace.find.empty()) ImGui::TextDisabled("Found on %zu surfaces and in %zu values.", found_.surfaces, found_.values);
    ImGui::BeginDisabled(found_.objects.empty());
    if (ImGui::Button("Select them")) {
        std::vector<ObjectId> all = found_.objects;
        std::erase_if(all, [&](ObjectId id) { return id == editor_.document().content().entities.front().id; });
        editor_.select(std::move(all));
    }
    ImGui::SameLine();
    if (ImGui::Button("Replace all")) {
        Replaced done;
        const std::vector<ObjectId> ids(within.begin(), within.end());
        if (editor_.edit("Replace", [&](MapEdit& e) -> Status {
                auto r = replace_all(editor_.document(), e, replace, ids);
                if (!r) return r.error();
                done = *r;
                return {};
            })) editor_.report(Severity::info, "Replaced on " + std::to_string(done.surfaces) + " surfaces and in " + std::to_string(done.values) + " values.");
    }
    ImGui::EndDisabled();
    if (replace.values) {
        ImGui::TextDisabled("This does not change the script.");
        if (ImGui::Button("Rename in the script too...")) rename(replace.find);
    }
}

// ---- Names in the map and the script

void Maker::rename(const std::string& name) {
    open(Page::rename);
    old_name = new_name = name;
}

bool Maker::rename_now() {
    NameUses done;
    const std::string from = old_name, to = new_name;
    if (!editor_.edit_both("Rename " + from + " to " + to, [&](MapEdit& e, Graph& g) -> Status {
            auto r = rename_everywhere(editor_.document(), e, g, *editor_.script.catalogue, from, to);
            if (!r) return r.error();
            done = *r;
            return {};
        })) return false;
    editor_.report(Severity::info, "Renamed " + from + " to " + to + " in " + std::to_string(done.map) + " values of the map and " + std::to_string(done.script) + " places of the script. Undo takes it back.");
    old_name = to;
    return true;
}

void Maker::draw_rename() {
    ImGui::TextDisabled("Gives something another name, in the map and in the script at once.");
    static_cast<void>(thing("Old name", "The name as it is now.", old_name, ArgType::text));
    const float unit = ImGui::GetFontSize();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("New name");
    ImGui::SameLine(unit * 9);
    ImGui::SetNextItemWidth(unit * 13);
    const bool enter = ImGui::InputText("##new", &new_name, ImGuiInputTextFlags_EnterReturnsTrue);
    const MapContent& map = editor_.document().content();
    const Graph& graph = editor_.script.graph();
    const ScriptCatalogue& catalogue = *editor_.script.catalogue;
    const std::string key = old_name + "\n" + new_name + "\n" + std::to_string(editor_.document().history().state()) + "\n" + std::to_string(editor_.script.document().version());
    if (key != name_key_) name_key_ = key, uses_ = count_name(map, graph, catalogue, old_name), bad_name_ = bad_new_name(map, graph, catalogue, old_name, new_name);
    if (uses_.any()) ImGui::TextDisabled("Used in %zu values of the map and in %zu places of the script.", uses_.map, uses_.script);
    if (!bad_name_.empty() && !old_name.empty() && new_name != old_name) ImGui::TextColored(colors::warning, "%s", bad_name_.c_str());
    ImGui::BeginDisabled(!bad_name_.empty());
    if (ImGui::Button("Rename everywhere") || (enter && bad_name_.empty())) rename_now();
    ImGui::EndDisabled();
}

std::string Maker::selected_name(const char* key) {
    const ObjectId id = editor_.selection().empty() ? 0 : editor_.whole(editor_.selection()[0]);
    const auto at = editor_.document().locate(id);
    if (!at.found() || at.is_primitive() || at.entity == 0) {
        editor_.report(Severity::error, editor_.selection().empty() ? "Select the thing in the map first." : "A plain brush has no name. Give it a behaviour first, or make it something else with a right click.");
        return {};
    }
    const Entity& e = editor_.document().content().entities[at.entity];
    if (const std::string* has = e.find(key); has && !has->empty()) return *has;
    const std::string name = name_for ? name_for(e, key) : std::string();
    if (name.empty() || !editor_.edit("Name it for the script", [&](MapEdit& edit) { return edit.set_key(id, key, name); })) return {};
    return name;
}

bool Maker::thing(const char* name, const char* help, std::string& value, ArgType type) {
    const float unit = ImGui::GetFontSize();
    ImGui::PushID(name);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(name);
    tooltip(help);
    ImGui::SameLine(unit * 9);
    ImGui::SetNextItemWidth(unit * 8);
    bool changed = false;
    if (ImGui::BeginCombo("##list", value.empty() ? "choose" : value.c_str())) {
        const MapNames& names = *editor_.script.names;
        std::vector<std::string> seen;
        const auto offer = [&](const std::vector<MapNames::Named>& list) {
            for (const MapNames::Named& n : list) {
                if ((type == ArgType::marker && !iequals(n.classname, "path_corner")) || std::find(seen.begin(), seen.end(), n.name) != seen.end()) continue;
                seen.push_back(n.name);
                if (ImGui::Selectable((n.name + "##" + n.classname).c_str(), iequals(n.name, value))) value = n.name, changed = true;
                ImGui::SameLine();
                ImGui::TextDisabled("%s", n.classname.c_str());
            }
        };
        if (type != ArgType::scriptname) offer(names.targetnames);
        if (type == ArgType::scriptname || type == ArgType::text) offer(names.scriptnames);
        if (type == ArgType::text) offer(names.spawn_areas);
        if (seen.empty()) ImGui::TextDisabled("Nothing in the map has a name yet.");
        ImGui::EndCombo();
    }
    tooltip(help);
    ImGui::SameLine();
    ImGui::BeginDisabled(editor_.selection().empty());
    if (ImGui::Button("Selected", {unit * 4.6f, 0})) {
        if (const std::string n = selected_name(type == ArgType::scriptname ? "scriptname" : "targetname"); !n.empty()) value = n, changed = true;
    }
    ImGui::EndDisabled();
    tooltip("Takes what is selected in the map. It gets a name if it has none.");
    ImGui::PopID();
    return changed;
}

bool Maker::add_recipe_now() {
    const auto& all = script_recipes();
    const auto r = std::find_if(all.begin(), all.end(), [&](const ScriptRecipe& x) { return x.id == recipe; });
    if (r == all.end()) return false;
    NodeId first = 0;
    if (!editor_.script.edit(r->title.c_str(), [&](Graph& g) -> Status {
            const auto made = add_recipe(g, *r, answers);
            if (!made) return made.error();
            first = made->front();
            return {};
        })) return false;
    editor_.report(Severity::info, "Added the script \"" + r->title + "\". Undo in the script window takes it back.");
    if (on_node) on_node(first);
    return true;
}

void Maker::draw_recipes() {
    const float unit = ImGui::GetFontSize();
    ImGui::TextDisabled("Whole scripts. You only say which things they are for.");
    const ScriptRecipe* chosen = nullptr;
    for (const ScriptRecipe& r : script_recipes()) {
        if (ImGui::RadioButton(r.title.c_str(), recipe == r.id) && recipe != r.id) recipe = r.id, answers.clear();
        tooltip(r.text.c_str());
        if (recipe == r.id) chosen = &r;
    }
    if (!chosen) return;
    ImGui::Separator();
    ImGui::TextDisabled("%s", chosen->text.c_str());
    for (std::size_t i = answers.size(); i < chosen->asks.size(); ++i) answers.push_back(chosen->asks[i].preset);
    for (std::size_t i = 0; i < chosen->asks.size(); ++i) {
        const ScriptArg& ask = chosen->asks[i];
        if (ask.type == ArgType::entity || ask.type == ArgType::marker || ask.type == ArgType::scriptname) {
            static_cast<void>(thing(ask.name.c_str(), ask.text.c_str(), answers[i], ask.type));
            continue;
        }
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(ask.name.c_str());
        ImGui::SameLine(unit * 9);
        ImGui::SetNextItemWidth(unit * 13);
        if (ask.type == ArgType::choice) {
            if (ImGui::BeginCombo("##choice", answers[i].c_str())) {
                for (const std::string& w : ask.words) if (ImGui::Selectable(w.c_str(), w == answers[i])) answers[i] = w;
                ImGui::EndCombo();
            }
        } else ImGui::InputText("##value", &answers[i]);
        tooltip(ask.text.c_str());
        ImGui::PopID();
    }
    const std::string bad = recipe_problem(*chosen, answers);
    if (!bad.empty()) ImGui::TextColored(colors::warning, "%s", bad.c_str());
    ImGui::BeginDisabled(!bad.empty());
    if (ImGui::Button("Add to the script", {unit * 10, 0})) add_recipe_now();
    ImGui::EndDisabled();
}

void Maker::draw_numbers() {
    const float unit = ImGui::GetFontSize();
    const std::uint64_t state = editor_.document().history().state() * 31 + editor_.document_version + editor_.script.checked().version * 1009;
    if (state != numbers_state_) numbers_state_ = state, numbers_ = map_numbers(editor_.document().content(), load_of(editor_.script.checked().compiled.script));
    for (const MapNumber& n : numbers_) {
        std::string help = n.help;
        if (!n.over.empty()) help += " Above the limit: " + n.over;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(n.name.c_str());
        tooltip(help.c_str());
        ImGui::SameLine(unit * 18);
        if (n.limit) {
            const float part = static_cast<float>(n.count) / static_cast<float>(n.limit);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, part > 1 ? colors::bad : part > 0.75f || (n.advice && n.count > n.advice) ? colors::warning : ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
            ImGui::ProgressBar(std::min(part, 1.0f), {unit * 11, 0}, (std::to_string(n.count) + " of " + std::to_string(n.limit)).c_str());
            ImGui::PopStyleColor();
        } else ImGui::Text("%zu", n.count);
        tooltip(help.c_str());
    }
    ImGui::TextDisabled("Both games have these limits. Hold the mouse over a line to read more.");
}

void Maker::check_balance_now() {
    if (balance_job_) return;
    balance_state_ = {editor_.document_version, editor_.document().history().state()};
    balance_job_ = editor_.jobs.submit("Balance check", [this, map = editor_.document().content(), ways = editor_.bots.data().nav, files = editor_.assets, state = balance_state_, &back = editor_.jobs](Job& job) mutable {
        if (files) add_solids(map, *files->vfs, files->shaders);
        auto out = std::make_shared<const Result<Balance>>(check_balance(map, files ? surfaces_of({files, &files->shaders}) : SurfaceLookup(surface_by_name), ways, back, &job));
        back.post_to_main([this, out, state] {
            balance_job_.reset();
            if (state.first == editor_.document_version) balance_ = out; // and not for another map
        });
    });
}

void Maker::draw_balance() {
    const float unit = ImGui::GetFontSize();
    ImGui::TextDisabled("How long each team runs from its spawn points at the start, without sprinting. Click a line to go there.");
    if (balance_job_) ImGui::TextUnformatted("Checking the map...");
    else if (balance_ && !*balance_) {
        ImGui::TextColored(colors::warning, "Not possible yet: %s %s", balance_->error().message.c_str(), balance_->error().hint.c_str());
    } else if (balance_) {
        const Balance& b = **balance_;
        const auto wrapped = [&](const std::string& text, const ImVec4& color) {
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopStyleColor();
        };
        const auto time = [](double s) { return s < 0 ? std::string("never") : std::to_string(std::max(1L, std::lround(s))) + " s"; };
        if (!b.rows.empty() && ImGui::BeginTable("##balance", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit, {unit * 23, 0})) {
            ImGui::TableSetupColumn("Objective", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Axis", 0, unit * 4);
            ImGui::TableSetupColumn("Allies", 0, unit * 4);
            ImGui::TableHeadersRow();
            for (std::size_t i = 0; i < b.rows.size(); ++i) {
                const BalanceRow& r = b.rows[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ImGui::Selectable((r.name + (r.later ? " *" : "")).c_str(), false, ImGuiSelectableFlags_SpanAllColumns) && editor_.document().locate(r.object).found() && editor_.on_show) editor_.on_show(r.object);
                if (r.later) tooltip("Only after something else was built or blown up.");
                if (!r.problem.empty()) ImGui::PushTextWrapPos(0), wrapped(r.problem, colors::warning), ImGui::PopTextWrapPos(); // within the column
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(time(r.axis).c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(time(r.allies).c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        for (const SeenSpawns& s : b.seen) {
            ImGui::PushID(s.team);
            const std::string enemy = s.team == 2 ? "Allies" : "Axis";
            wrapped("The " + enemy + (s.from_spawn ? " see " : " can look at ") + std::to_string(s.seen) + " of " + std::to_string(s.all) + " spawn points of the " + (s.team == 2 ? "Axis" : "Allies") + (s.from_spawn ? " from their own spawn points." : " from places that they reach first.") + " A wall or a hill between them helps.", colors::warning);
            if (ImGui::SmallButton("Show one") && editor_.document().locate(s.spawn).found() && editor_.on_show) editor_.on_show(s.spawn);
            ImGui::PopID();
        }
        for (const std::string& n : b.notes) ImGui::TextDisabled("%s", n.c_str());
        if (b.problems == 0) wrapped("Nothing unfair was found.", colors::good);
        if (balance_state_ != std::pair{editor_.document_version, editor_.document().history().state()}) ImGui::TextDisabled("The map has changed since then.");
    }
    ImGui::BeginDisabled(balance_job_ != nullptr);
    if (ImGui::Button("Check again")) check_balance_now();
    ImGui::EndDisabled();
}

void Maker::draw_kinds() {
    ImGui::TextDisabled("Hides things only here, not in the game.");
    for (int i = 0; i < thing_kinds; ++i) {
        const auto kind = static_cast<ThingKind>(i);
        bool shown = !editor_.kind_hidden(kind);
        if (ImGui::Checkbox(to_string(kind), &shown)) editor_.set_kind_hidden(kind, !shown);
        tooltip(describe(kind));
    }
    if (ImGui::Button("Show all")) editor_.show_all();
}

} // namespace spline
