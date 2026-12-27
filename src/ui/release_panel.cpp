#include "ui/release_panel.h"

#include "bots/radar.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/sky_flight.h"
#include "map/solid.h"
#include "ui/game_setup.h"
#include "ui/theme.h"

#include <SDL3/SDL.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <tuple>

namespace fs = std::filesystem;

namespace spline {
namespace {
fs::path beside(const fs::path& map, const char* ending) { return map.parent_path() / path_from_utf8(path_to_utf8(map.stem()) + ending); }
fs::path arena_file(const fs::path& map) { return beside(map, ".arena"); }

// The objectives that the script has, with the names that Add objective wrote there.
std::vector<std::string> objective_names(const Graph& graph) {
    std::size_t count = 0;
    std::array<std::string, max_objective_texts> names;
    for (const auto& node : graph.nodes) {
        const GraphNode& n = *node;
        if (n.kind != NodeKind::action || n.args.empty()) continue;
        const int number = std::atoi(n.args[0].c_str());
        if (number < 1 || number > max_objective_texts) continue;
        if (iequals(n.name, "wm_number_of_objectives")) count = std::max(count, static_cast<std::size_t>(number));
        if (!iequals(n.name, "wm_objective_status")) continue;
        const std::string mark = "// " + std::to_string(number) + ": ";
        for (const std::string& c : n.comments) if (c.starts_with(mark)) names[static_cast<std::size_t>(number) - 1] = c.substr(mark.size());
    }
    return {names.begin(), names.begin() + static_cast<std::ptrdiff_t>(count)};
}
} // namespace

void ReleasePanel::load() {
    loaded_ = editor_.document_version;
    arena_ = new_arena(name());
    result_.reset();
    objectives_ = {}, objectives_wrong_.clear();
    imported_.clear();
    if (editor_.path().empty()) return;
    struct Found {
        std::optional<ArenaInfo> arena;
        std::optional<Error> error;
        ObjectiveTexts objectives;
        std::string objectives_wrong;
        bool loading = false, map = false;
    };
    editor_.jobs.submit("Look for the texts of the map", [this, version = loaded_, file = arena_file(editor_.path()), objdata = beside(editor_.path(), ".objdata"), pictures = play_.output() / "etmain" / "levelshots", files = editor_.assets, map = name(), &back = editor_.jobs](Job&) {
        auto found = std::make_shared<Found>();
        if (const auto text = read_file(file, 1 << 20)) {
            auto arena = parse_arena(*text);
            if (arena) found->arena = std::move(*arena);
            else found->error = arena.error();
        }
        if (const auto text = read_file(objdata, 1 << 20)) {
            auto texts = read_objdata(*text);
            if (texts) found->objectives = std::move(*texts);
            else found->objectives_wrong = texts.error().text();
        } else if (text.error().code != ErrorCode::not_found) found->objectives_wrong = text.error().text();
        const auto there = [&](const std::string& picture) {
            std::error_code ec;
            for (const char* ending : {".tga", ".jpg"}) {
                if (fs::exists(pictures / (picture + ending), ec) || (files && files->vfs->contains("levelshots/" + picture + ending))) return true;
            }
            return false;
        };
        found->loading = there(map);
        found->map = there(map + "_cc");
        back.post_to_main([this, version, found] {
            if (version != editor_.document_version) return;
            if (found->arena) arena_ = std::move(*found->arena);
            if (found->error) editor_.report(*found->error);
            if (!saving_texts_) objectives_ = std::move(found->objectives), objectives_wrong_ = std::move(found->objectives_wrong);
            has_loading_ = found->loading, has_map_ = found->map;
        });
    });
}

void ReleasePanel::save_arena() {
    if (editor_.path().empty()) return;
    arena_.set("map", name());
    editor_.jobs.submit("Save the texts of the map", [this, file = arena_file(editor_.path()), text = write_arena(arena_), &back = editor_.jobs](Job&) {
        if (auto s = save_file(file, text); !s) back.post_to_main([this, e = s.error()] { editor_.report(e); });
    });
}

void ReleasePanel::set_objective(ObjectiveField field, std::string text) {
    if (editor_.path().empty()) return;
    objectives_.at(field) = text;
    waiting_texts_.push_back({beside(editor_.path(), ".objdata"), field, std::move(text)});
    save_objectives();
}

void ReleasePanel::save_objectives() {
    if (saving_texts_ || waiting_texts_.empty()) return;
    saving_texts_ = true;
    editor_.jobs.submit("Save the texts of the objectives", [this, changes = std::exchange(waiting_texts_, {}), &back = editor_.jobs](Job&) {
        // Only what was typed is put into the file as it is now, so nobody's own lines are lost.
        std::optional<Error> error;
        for (const TextChange& c : changes) {
            auto old = read_file(c.file, 1 << 20);
            if (!old && old.error().code != ErrorCode::not_found) {
                error = old.error();
                continue;
            }
            const std::string before = old ? std::move(*old) : std::string();
            const auto text = change_objdata(before, c.field, c.text);
            if (!text) error = text.error();
            else if (*text != before) if (auto s = save_file(c.file, *text); !s) error = s.error();
        }
        back.post_to_main([this, error] {
            saving_texts_ = false;
            if (error) editor_.report(*error);
            save_objectives();
        });
    });
}

ReleasePanel::~ReleasePanel() {
    if (shown_) gl::DeleteTextures(1, &shown_);
}
void ReleasePanel::save_picture(const std::string& file, Image image, std::string shader, bool transparent) {
    ++pictures_;
    editor_.jobs.submit("Save picture", [this, folder = play_.output() / "etmain", file, transparent, image = std::move(image), shader = std::move(shader), map = name(), &back = editor_.jobs](Job&) {
        std::error_code ec;
        fs::create_directories(folder / "levelshots", ec);
        fs::create_directories(folder / "scripts", ec);
        Status s = save_file(folder / "levelshots" / (file + ".tga"), encode_tga(image, transparent), {.backups = 2});
        if (s && !shader.empty()) s = save_file(folder / "scripts" / ("levelshots_" + map + ".shader"), shader, {.backups = 1});
        back.post_to_main([this, s, shown = path_to_utf8(folder / "levelshots" / (file + ".tga"))] {
            --pictures_;
            if (s) editor_.report(Severity::info, "Saved the picture as " + shown + ".");
            else editor_.report(s.error());
        });
    });
}

void ReleasePanel::make_loading_picture() {
    if (busy() || play_.busy()) return;
    // The game shows it with 4 to 3 (cg_loadpanel.c), and likes square files.
    from_ = views_.camera().view(1024, 768);
    want_loading_ = true;
    shoot();
}

void ReleasePanel::import_loading_picture(const fs::path& from) {
    if (editor_.path().empty()) return editor_.report(Severity::error, "Save the map first. Its file name becomes its name in the game.");
    if (pictures_ > 0) return;
    ++pictures_;
    const std::string& how = editor_.settings.picture_fit;
    const PictureFit fit = how == "whole" ? PictureFit::whole : how == "stretch" ? PictureFit::stretch : PictureFit::cut;
    editor_.jobs.submit("Import the loading picture", [this, from, fit, version = editor_.document_version, folder = play_.output() / "etmain" / "levelshots", map = name(), &back = editor_.jobs](Job&) {
        const fs::path to = folder / (map + ".tga");
        const Status s = [&]() -> Status {
            const auto data = read_file(from, 256 << 20);
            if (!data) return data.error();
            const auto image = decode_image(*data);
            if (!image) return Error{image.error().code, "this picture cannot be read: " + image.error().message, path_to_utf8(from), "Use a PNG, JPG or TGA file."};
            std::error_code ec;
            fs::create_directories(folder, ec);
            // The game shows it with 4 to 3 (cg_loadpanel.c), and likes square files.
            return save_file(to, encode_tga(fit_picture(*image, 4.0 / 3, 512, fit)), {.backups = 2});
        }();
        back.post_to_main([this, s, from, to, version] {
            --pictures_;
            if (!s) return editor_.report(s.error());
            if (version == editor_.document_version) has_loading_ = true, imported_ = from;
            editor_.report(Severity::info, path_to_utf8(from.filename()) + " is the loading picture now. It is saved as " + path_to_utf8(to) + ".");
        });
    });
}

void ReleasePanel::make_command_map() {
    if (busy() || play_.busy()) return;
    want_map_ = true;
    shoot();
}

void ReleasePanel::shoot() {
    if (editor_.path().empty()) {
        want_loading_ = want_map_ = false;
        return editor_.report(Severity::error, "Save the map first. Its file name becomes its name in the game.");
    }
    shooting_ = true, started_ = false, calm_ = 0, runs_ = play_.runs;
    compile();
}

void ReleasePanel::take_loading_picture() {
    imported_.clear();
    DrawOptions o = views_.options(0);
    o.mode = DrawMode::game;
    const Image seen = views_.picture(*from_, o);
    save_picture(name(), stretch(seen, 512, 512), {});
    has_loading_ = true;
}

void ReleasePanel::take_command_map() {
    const Aabb box = editor_.scene().bounds();
    if (box.empty()) return editor_.report(Severity::error, "The map is empty.");
    const MapArea area = area_around(box);
    FlatCamera above;
    above.center = {(area.left + area.right) / 2, (area.top + area.bottom) / 2, box.center().z};
    constexpr int size = 1024;
    above.units_per_pixel = (area.right - area.left) / size;
    DrawOptions o = views_.options(0);
    o.mode = DrawMode::game;
    o.sky = false;
    Image seen = views_.picture(above.view(size, size), o);
    for (std::size_t i = 3; i < seen.rgba.size(); i += 4) seen.rgba[i] = 255; // the file has no transparency either
    show_map(seen, false);
    save_picture(name() + "_cc", std::move(seen), command_map_shader(name()));
    has_map_ = true;
    set_map_area(area);
}
void ReleasePanel::set_map_area(const MapArea& area) {
    // The upper left and the lower right corner. CG_ParseServerinfo and friends turn places into dots with them.
    const auto [low, high] = keys_of(area);
    const Entity& world = editor_.document().content().entities.front();
    const std::string *old_low = world.find("mapcoordsmins"), *old_high = world.find("mapcoordsmaxs");
    if (old_low && *old_low == low && old_high && *old_high == high) return;
    editor_.edit("Set area of command map", [&, first = low, second = high](MapEdit& e) -> Status {
        if (auto s = e.set_key(world.id, "mapcoordsmins", first); !s) return s;
        return e.set_key(world.id, "mapcoordsmaxs", second);
    });
}
void ReleasePanel::make_radar() {
    if (busy() || play_.busy()) return;
    ++pictures_;
    editor_.jobs.submit("Draw the command map", [this, map = editor_.document().content(), files = editor_.assets, version = editor_.document_version, &back = editor_.jobs](Job& job) mutable {
        if (files) add_solids(map, *files->vfs, files->shaders);
        const NavWorld world = NavWorld::build(map, files ? surfaces_of({files, &files->shaders}) : SurfaceLookup(surface_by_name));
        auto made = std::make_shared<Result<Radar>>(draw_radar(world, map, back, &job));
        back.post_to_main([this, made, version] {
            --pictures_;
            if (version != editor_.document_version) return; // another map is open now
            if (!*made) {
                if (made->error().code != ErrorCode::cancelled) editor_.report(made->error());
                return;
            }
            for (const std::string& n : (*made)->notes) editor_.report(Severity::info, n);
            show_map((*made)->image, true);
            save_picture(name() + "_cc", std::move((*made)->image), command_map_shader(name()), true);
            has_map_ = true;
            set_map_area((*made)->area);
        });
    });
}
void ReleasePanel::show_map(const Image& image, bool styled) {
    if (shown_) gl::DeleteTextures(1, &shown_);
    gl::CreateTextures(GL_TEXTURE_2D, 1, &shown_);
    shown_of_ = editor_.document_version, shown_styled_ = styled;
    gl::TextureStorage2D(shown_, 1, GL_RGBA8, image.width, image.height);
    gl::TextureSubImage2D(shown_, 0, 0, 0, image.width, image.height, GL_RGBA, GL_UNSIGNED_BYTE, image.rgba.data());
}

void ReleasePanel::make_package() {
    if (busy() || play_.busy()) return;
    if (editor_.path().empty()) return editor_.report(Severity::error, "Save the map first. Its file name becomes its name in the game.");
    result_.reset();
    want_package_ = true;
}

void ReleasePanel::update() {
    if (want_package_ && !saving_texts_) {
        want_package_ = false;
        waiting_ = true, compiled_ = false;
        save_arena();
        return compile();
    }
    if (shooting_) {
        started_ = started_ || play_.busy() || play_.runs != runs_;
        if (play_.busy()) return;
        if (!started_) {
            if (!editor_.saving()) shooting_ = want_loading_ = want_map_ = false; // it did not even begin
            return;
        }
        if (!play_.result() || play_.result()->bsp.empty()) {
            shooting_ = want_loading_ = want_map_ = false;
            return editor_.report(Severity::error, "There is no picture, because the map could not be compiled. The Compile window says why.");
        }
        // The view reads the new map in a job, and then its textures.
        calm_ = views_.pictures_ready() ? calm_ + 1 : 0;
        if (calm_ < 5) return;
        if (!views_.compiled.has_light()) editor_.report(Severity::warning, "This map was compiled without light, so the picture is evenly bright. Add lights or a sky, and choose a quality with light.");
        shooting_ = false;
        if (std::exchange(want_loading_, false)) take_loading_picture();
        if (std::exchange(want_map_, false)) take_command_map();
        return;
    }
    if (!waiting_ || job_) return;
    if (play_.busy()) {
        compiled_ = true;
        return;
    }
    if (!compiled_) {
        if (!editor_.saving()) waiting_ = play_.busy(); // it did not even begin
        return;
    }
    waiting_ = false;
    if (!play_.result() || play_.result()->bsp.empty()) return; // it says why itself
    PackageRequest r;
    r.name = name();
    r.source_map = editor_.path();
    r.home = play_.output();
    if (const GameProfile* p = editor_.settings.active()) r.profile = editor_.with_imported(*p);
    r.to = editor_.path().parent_path() / "release" / (r.name + ".pk3");
    made_ = r.to;
    job_ = editor_.jobs.submit("Make the pk3", [this, r, &back = editor_.jobs](Job& own) {
        auto made = std::make_shared<Result<PackageResult>>(spline::make_package(r, &own));
        back.post_to_main([this, made] {
            job_.reset();
            if (!*made) return editor_.report(made->error());
            result_ = std::move(**made);
            open_ = true;
            editor_.report(result_->missing.empty() ? Severity::info : Severity::warning, "Made " + path_to_utf8(made_) + (result_->missing.empty() ? "." : ". " + std::to_string(result_->missing.size()) + " things are missing, see the Release window."));
        });
    });
}

void ReleasePanel::draw_objectives() {
    const float unit = ImGui::GetFontSize();
    if (!objectives_wrong_.empty()) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(colors::warning, "%s", objectives_wrong_.c_str());
        ImGui::PopTextWrapPos();
        return;
    }
    if (!ImGui::BeginTabBar("objectives")) return;
    const std::vector<std::string> names = objective_names(editor_.script.graph());
    for (const auto& [team, tab, help] : {std::tuple(Readers::axis, "Axis", "What Axis players read in the limbo screen, where they choose their team and class."), std::tuple(Readers::allies, "Allies", "What Allied players read in the limbo screen, where they choose their team and class."), std::tuple(Readers::spectators, "Spectators", "What those read who have no team yet. Last man standing has a file of its own, which ends in _lms.objdata.")}) {
        const bool shown = ImGui::BeginTabItem(tab);
        tooltip(help);
        if (!shown) continue;
        const auto field = [&](int number, const std::string& label, const char* what, std::size_t most) {
            const ObjectiveField f{team, number};
            ImGui::PushID(number);
            const float top = ImGui::GetCursorPosY();
            ImGui::PushTextWrapPos(unit * 9.5f);
            ImGui::TextUnformatted(label.c_str());
            ImGui::PopTextWrapPos();
            tooltip(what);
            std::string value = objectives_.at(f);
            if (value.size() > most) ImGui::TextColored(colors::warning, "%zu too long", value.size() - most), tooltip("The game cuts the end off.");
            else ImGui::TextDisabled("%zu left", most - value.size());
            const float after = ImGui::GetCursorPosY();
            ImGui::SetCursorPos({unit * 10, top});
            std::replace(value.begin(), value.end(), '*', '\n');
            const bool typed = ImGui::InputTextMultiline("##text", &value, {-1, unit * 3.6f}, ImGuiInputTextFlags_WordWrap);
            const bool done = ImGui::IsItemDeactivatedAfterEdit();
            if (typed) std::replace(value.begin(), value.end(), '\n', '*'), objectives_.at(f) = std::move(value);
            if (done) set_objective(f, objectives_.at(f));
            ImGui::SetCursorPosY(std::max(after, ImGui::GetCursorPosY()));
            ImGui::PopID();
        };
        field(0, "Overview", "What the match is about. It is the first page of the objectives.", max_overview_text);
        if (team != Readers::spectators) {
            for (int n = 1; n <= max_objective_texts; ++n) {
                const auto i = static_cast<std::size_t>(n) - 1;
                const bool in_script = i < names.size();
                if (!in_script && objectives_.at({team, n}).empty()) continue;
                field(n, std::to_string(n) + ". " + (in_script ? names[i].empty() ? "Objective" : names[i] : "Not in the script"), in_script ? "What this team has to do here. Players turn the pages with the arrows." : "The game does not show it, because the script has fewer objectives (wm_number_of_objectives).", max_objective_text);
            }
            if (names.empty()) ImGui::TextDisabled("The script has no objectives yet. Each one gets a field here.");
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void ReleasePanel::draw() {
    if (!open_) return;
    if (loaded_ != editor_.document_version) load();
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowSize({unit * 42, unit * 46}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    if (ImGui::Begin("Release", &open_, ImGuiWindowFlags_NoDocking)) {
        if (editor_.path().empty()) {
            ImGui::TextWrapped("Save the map first. Its file name becomes its name in the game.");
            ImGui::End();
            return;
        }
        bool changed = false;
        const auto field = [&](const char* text, const char* key, const char* help, bool tall = false) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(text);
            tooltip(help);
            ImGui::SameLine(unit * 10);
            std::string value = arena_.get(key);
            ImGui::PushID(key);
            ImGui::SetNextItemWidth(-1);
            const bool typed = tall ? ImGui::InputTextMultiline("##text", &value, {-1, unit * 3.6f}, ImGuiInputTextFlags_WordWrap) : ImGui::InputText("##text", &value);
            changed |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::PopID();
            if (typed) arena_.set(key, value);
        };
        ImGui::SeparatorText("1. What players read");
        field("Name", "longname", "As the menus show it, such as Gold Rush.");
        field("Minutes", "timelimit", "How long a round takes, unless the script says something else.");
        field("Briefing", "briefing", "The story on the loading screen. * begins a new line.", true);
        field("When Axis win", "axiswintext", "The end of the story.");
        field("When Allies win", "alliedwintext", "The end of the story.");
        if (changed) save_arena();

        ImGui::SeparatorText("2. Objectives in the limbo screen");
        draw_objectives();

        ImGui::SeparatorText("3. Pictures");
        ImGui::BeginDisabled(busy() || play_.busy());
        if (ImGui::Button("Take the loading picture")) make_loading_picture();
        tooltip("What the 3D view shows now, as it looks in the game: with the compiled light, and without markers. Move the camera to a good place first. It compiles the map when something changed.");
        ImGui::SameLine();
        if (ImGui::Button("Import a picture...")) ask_picture_to_open(window_, editor_.jobs, imported_.empty() ? editor_.path().parent_path() : imported_.parent_path(), [this, version = editor_.document_version](fs::path file) {
            if (version == editor_.document_version) import_loading_picture(file);
        });
        tooltip("Uses a PNG, JPG or TGA file of your own as the loading picture.");
        ImGui::SameLine();
        ImGui::TextColored(has_loading_ ? colors::good : colors::warning, has_loading_ ? "There is one." : "There is none yet.");
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Imported picture");
        for (const auto& [id, label, help] : {std::tuple("cut", "Fill", "Cuts off what is too wide or too high. The game shows the picture 4 wide and 3 high."), std::tuple("whole", "Show all of it", "Black bars fill the rest."), std::tuple("stretch", "Stretch", "Pulls it into shape. For pictures that were made for the game, which are often square.")}) {
            ImGui::SameLine();
            if (ImGui::RadioButton(label, editor_.settings.picture_fit == id) && editor_.settings.picture_fit != id) {
                editor_.settings.picture_fit = id, editor_.save_settings_soon();
                if (!imported_.empty()) import_loading_picture(fs::path(imported_));
            }
            tooltip(help);
        }
        if (ImGui::Button("Make the command map")) make_command_map();
        tooltip("The whole map from above. It also writes into the map which area the picture shows, so that players and objectives appear in the right place.");
        ImGui::SameLine();
        if (ImGui::Button("Make the styled command map")) make_radar();
        tooltip("A drawing of the map from above, as in Counter-Strike 2: the ground coloured by its height, walls left out, cover in grey, green zones where teams begin, and orange zones at the objectives. It needs no compiled map.");
        ImGui::SameLine();
        ImGui::TextColored(has_map_ ? colors::good : colors::warning, has_map_ ? "There is one." : "There is none yet.");
        ImGui::EndDisabled();
        if (shooting_) ImGui::TextDisabled("Compiling the map for the picture...");
        if (shown_ && shown_of_ == editor_.document_version) {
            ImGui::TextDisabled("%s", shown_styled_ ? "The command map now: styled" : "The command map now: from above");
            ImGui::Image(static_cast<ImTextureID>(shown_), {unit * 12, unit * 12});
            if (ImGui::BeginItemTooltip()) {
                const float side = std::min(1024.0f, ImGui::GetMainViewport()->Size.y * 0.9f);
                ImGui::Image(static_cast<ImTextureID>(shown_), {side, side});
                ImGui::EndTooltip();
            }
        }

        ImGui::SeparatorText("4. The file for players");
        ImGui::BeginDisabled(busy() || play_.busy());
        if (ImGui::Button("Compile and make the pk3")) make_package();
        ImGui::EndDisabled();
        tooltip("Everything that the map needs and that does not come with the game, in one file.");
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        const std::string quality = play_.preset().name;
        if (busy()) ImGui::TextDisabled("%s", play_.busy() ? play_.step().c_str() : job_ ? job_->message().c_str() : "Saving");
        else if (quality == "Quick look") ImGui::TextColored(colors::warning, "The quality is \"Quick look\". Choose Final in the Compile window for good light.");
        else ImGui::TextDisabled("Quality: %s", quality.c_str());
        if (result_) {
            ImGui::TextWrapped("%s, %zu files, %.1f MB", path_to_utf8(made_).c_str(), result_->files.size(), static_cast<double>(result_->size) / 1048576);
            if (ImGui::Button("Open its folder")) SDL_OpenURL(url_of_file(made_.parent_path()).c_str());
            ImGui::PushTextWrapPos(0);
            if (result_->missing.empty()) ImGui::TextColored(colors::good, "Nothing is missing.");
            else ImGui::TextColored(colors::warning, "Missing:");
            for (const std::string& m : result_->missing) ImGui::BulletText("%s", m.c_str());
            for (const std::string& n : result_->notes) ImGui::TextColored(colors::quiet, "%s", n.c_str());
            if (ImGui::TreeNode("What is in it")) {
                for (const std::string& f : result_->files) ImGui::TextUnformatted(f.c_str());
                ImGui::TreePop();
            }
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::End();
}

} // namespace spline
