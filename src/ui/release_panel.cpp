#include "ui/release_panel.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "ui/theme.h"

#include <SDL3/SDL.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace fs = std::filesystem;

namespace spline {
namespace {
fs::path arena_file(const fs::path& map) { return map.parent_path() / (path_to_utf8(map.stem()) + ".arena"); }
} // namespace

void ReleasePanel::load() {
    loaded_ = editor_.document_version;
    arena_ = new_arena(name());
    result_.reset();
    if (editor_.path().empty()) return;
    struct Found {
        std::optional<ArenaInfo> arena;
        std::optional<Error> error;
        bool loading = false, map = false;
    };
    editor_.jobs.submit("Look for the texts of the map", [this, version = loaded_, file = arena_file(editor_.path()), pictures = play_.output() / "etmain" / "levelshots", files = editor_.assets, map = name(), &back = editor_.jobs](Job&) {
        auto found = std::make_shared<Found>();
        if (const auto text = read_file(file, 1 << 20)) {
            auto arena = parse_arena(*text);
            if (arena) found->arena = std::move(*arena);
            else found->error = arena.error();
        }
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

void ReleasePanel::save_picture(const std::string& file, Image image, std::string shader) {
    ++pictures_;
    editor_.jobs.submit("Save picture", [this, folder = play_.output() / "etmain", file, image = std::move(image), shader = std::move(shader), map = name(), &back = editor_.jobs](Job&) {
        std::error_code ec;
        fs::create_directories(folder / "levelshots", ec);
        fs::create_directories(folder / "scripts", ec);
        Status s = save_file(folder / "levelshots" / (file + ".tga"), encode_tga(image), {.backups = 2});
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
    DrawOptions o = views_.options(0);
    o.mode = DrawMode::game;
    const Image seen = views_.picture(*from_, o);
    save_picture(name(), stretch(seen, 512, 512), {});
    has_loading_ = true;
}

void ReleasePanel::take_command_map() {
    const Aabb box = editor_.scene().bounds();
    if (box.empty()) return editor_.report(Severity::error, "The map is empty.");
    const Vec3 middle = box.center();
    const double side = std::ceil(std::max(box.max.x - box.min.x, box.max.y - box.min.y) * 1.04 / 2 / 64) * 64, x = std::round(middle.x / 64) * 64, y = std::round(middle.y / 64) * 64;
    FlatCamera above;
    above.center = {x, y, middle.z};
    constexpr int size = 1024;
    above.units_per_pixel = side * 2 / size;
    DrawOptions o = views_.options(0);
    o.mode = DrawMode::game;
    o.sky = false;
    save_picture(name() + "_cc", views_.picture(above.view(size, size), o), command_map_shader(name()));
    has_map_ = true;
    // The upper left and the lower right corner. CG_ParseServerinfo and friends turn places into dots with them.
    const auto pair = [](double a, double b) { return std::to_string(static_cast<long>(a)) + " " + std::to_string(static_cast<long>(b)); };
    const std::string low = pair(x - side, y + side), high = pair(x + side, y - side);
    const Entity& world = editor_.document().content().entities.front();
    const std::string *old_low = world.find("mapcoordsmins"), *old_high = world.find("mapcoordsmaxs");
    if (old_low && *old_low == low && old_high && *old_high == high) return;
    editor_.edit("Set area of command map", [&](MapEdit& e) -> Status {
        if (auto s = e.set_key(world.id, "mapcoordsmins", low); !s) return s;
        return e.set_key(world.id, "mapcoordsmaxs", high);
    });
}

void ReleasePanel::make_package() {
    if (busy() || play_.busy()) return;
    if (editor_.path().empty()) return editor_.report(Severity::error, "Save the map first. Its file name becomes its name in the game.");
    result_.reset();
    waiting_ = true, compiled_ = false;
    save_arena();
    compile();
}

void ReleasePanel::update() {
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
    if (const GameProfile* p = editor_.settings.active()) r.profile = *p;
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

void ReleasePanel::draw() {
    if (!open_) return;
    if (loaded_ != editor_.document_version) load();
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowSize({unit * 40, unit * 38}, ImGuiCond_FirstUseEver);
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

        ImGui::SeparatorText("2. Pictures");
        ImGui::BeginDisabled(busy() || play_.busy());
        if (ImGui::Button("Take the loading picture")) make_loading_picture();
        tooltip("What the 3D view shows now, as it looks in the game: with the compiled light, and without markers. Move the camera to a good place first. It compiles the map when something changed.");
        ImGui::SameLine();
        ImGui::TextColored(has_loading_ ? colors::good : colors::warning, has_loading_ ? "There is one." : "There is none yet.");
        if (ImGui::Button("Make the command map")) make_command_map();
        tooltip("The whole map from above. It also writes into the map which area the picture shows, so that players and objectives appear in the right place.");
        ImGui::SameLine();
        ImGui::TextColored(has_map_ ? colors::good : colors::warning, has_map_ ? "There is one." : "There is none yet.");
        ImGui::EndDisabled();
        if (shooting_) ImGui::TextDisabled("Compiling the map for the picture...");

        ImGui::SeparatorText("3. The file for players");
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
            if (ImGui::Button("Open its folder")) SDL_OpenURL(("file:///" + path_to_utf8(made_.parent_path())).c_str());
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
