#include "ui/workbench.h"

#include "core/build_info.h"
#include "core/platform.h"
#include "ui/theme.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>

namespace fs = std::filesystem;

namespace spline {
namespace {

ImVec4 color_of(Severity severity) { return severity == Severity::error ? colors::bad : severity == Severity::warning ? colors::warning : colors::quiet; }

void row(const char* name, const std::string& value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", name);
    ImGui::TableNextColumn();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopTextWrapPos();
}

std::string size_text(const Aabb& box) {
    const Vec3 s = box.size();
    char text[96];
    std::snprintf(text, sizeof text, "%.6g x %.6g x %.6g", s.x, s.y, s.z);
    return text;
}

} // namespace

Workbench::Workbench(Editor& editor, MapRenderer& renderer, Materials& materials, SDL_Window* window, const GpuInfo& gpu)
    : editor_(editor), window_(window), gpu_(gpu), sounds_(editor.jobs), views_(editor, renderer, materials), browser_(editor, sounds_), setup_(editor, window) {
    add_actions();
    actions_.set_changed_keys(editor_.settings.shortcuts);
    editor_.on_show = [this](ObjectId id) { views_.show(id); };
    editor_.on_conflict = [this](fs::path path, std::function<void()> then) {
        conflict_path_ = std::move(path);
        conflict_then_ = std::move(then);
        ask_conflict_ = true;
    };
}

void Workbench::add_actions() {
    Settings& s = editor_.settings;
    const auto option = [&](const char* id, const char* name, const char* help, bool Settings::*member, ImGuiKeyChord keys) {
        actions_.add({id, name, help, keys, 0, [this, member] { editor_.settings.*member = !(editor_.settings.*member); editor_.save_settings_soon(); }, {}, [this, member] { return editor_.settings.*member; }});
    };
    const auto panel = [&](const char* id, const char* name, bool* shown) { actions_.add({id, name, "", 0, 0, [shown] { *shown = !*shown; }, {}, [shown] { return *shown; }}); };
    static_cast<void>(s);

    actions_.add({"file.new", "New map", "Starts an empty map.", ImGuiMod_Ctrl | ImGuiKey_N, 0, [this] { when_saved([this] { editor_.new_map(); }); }, {}, {}});
    actions_.add({"file.open", "Open map...", "", ImGuiMod_Ctrl | ImGuiKey_O, 0,
                  [this] { when_saved([this] { ask_map_to_open(window_, editor_.jobs, editor_.path().empty() ? fs::path() : editor_.path().parent_path(), [this](fs::path path) { editor_.open(path); }); }); }, {}, {}});
    actions_.add({"file.save", "Save map", "Older versions stay in the .spline-backup folder beside the map.", ImGuiMod_Ctrl | ImGuiKey_S, 0,
                  [this] { editor_.path().empty() ? save_as() : editor_.save(); }, [this] { return !editor_.saving() && (editor_.modified() || editor_.path().empty()); }, {}});
    actions_.add({"file.save_as", "Save map as...", "", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, 0, [this] { save_as(); }, [this] { return !editor_.saving(); }, {}});
    actions_.add({"file.games", "Game folders...", "Where the textures, models and sounds come from.", 0, 0, [this] { setup_.open(); }, {}, {}});
    actions_.add({"file.reload_assets", "Reload game files", "Reads all game folders again. Changes there are also noticed without this.", ImGuiKey_F5, 0, [this] { editor_.mount(); }, [this] { return !editor_.mounting() && editor_.settings.active(); }, {}});
    actions_.add({"file.quit", "Quit", "", ImGuiMod_Ctrl | ImGuiKey_Q, 0, [this] { request_quit(); }, {}, {}});

    actions_.add({"edit.undo", "Undo", "", ImGuiMod_Ctrl | ImGuiKey_Z, 0, [this] { editor_.undo(); }, [this] { return editor_.document().history().can_undo(); }, {}});
    actions_.add({"edit.redo", "Redo", "", ImGuiMod_Ctrl | ImGuiKey_Y, 0, [this] { editor_.redo(); }, [this] { return editor_.document().history().can_redo(); }, {}});
    actions_.add({"edit.deselect", "Deselect", "", ImGuiKey_Escape, 0, [this] { editor_.select({}); }, [this] { return !editor_.selection().empty(); }, {}});
    actions_.add({"edit.preferences", "Preferences...", "", ImGuiMod_Ctrl | ImGuiKey_Comma, 0, [this] { show_preferences_ = true; }, {}, {}});
    actions_.add({"edit.shortcuts", "Keyboard shortcuts...", "", 0, 0, [this] { show_shortcuts_ = true; }, {}, {}});
    actions_.add({"edit.palette", "Command palette...", "Finds every command by its name.", ImGuiMod_Ctrl | ImGuiKey_P, 0, [this] { actions_.open_palette(); }, {}, {}});

    const std::pair<DrawMode, const char*> modes[] = {{DrawMode::textured, "As the game shows the surfaces, with an even light."}, {DrawMode::lit, "Textures with the light of the 32 nearest light entities. Compiled lighting will differ."},
                                                      {DrawMode::wireframe, "Edges only."}, {DrawMode::flat, "One colour for each texture."}, {DrawMode::overdraw, "Brighter where more surfaces lie behind each other."}};
    ImGuiKey key = ImGuiKey_1;
    for (const auto& [mode, help] : modes) {
        const std::string id = draw_mode_id(mode);
        actions_.add({"view." + id, to_string(mode), help, key, 0, [this, id] { editor_.settings.view_mode = id; editor_.save_settings_soon(); }, {}, [this, id] { return editor_.settings.view_mode == id; }});
        key = static_cast<ImGuiKey>(key + 1);
    }
    option("view.four", "Four views", "3D, top, front and side together.", &Settings::four_views, ImGuiKey_V);
    option("view.grid", "Grid", "", &Settings::grid, ImGuiKey_G);
    option("view.edges", "Edges on surfaces", "", &Settings::edges, 0);
    option("view.tools", "Tool surfaces", "Caulk, clip and other surfaces that the game does not draw.", &Settings::tool_surfaces, ImGuiKey_T);
    option("view.entities", "Models and entity boxes", "", &Settings::entities, 0);
    option("view.animate", "Moving textures", "Shows textures that scroll or turn. The window then draws all the time.", &Settings::animate, 0);
    actions_.add({"view.frame", "Look at selection", "Without a selection it shows the whole map.", ImGuiKey_F, 0, [this] { views_.frame_selection(); }, {}, {}});
    actions_.add({"view.frame_all", "Look at whole map", "", ImGuiKey_Home, 0, [this] { views_.frame_all(); }, {}, {}});
    actions_.add({"view.grid_smaller", "Smaller grid", "", ImGuiKey_LeftBracket, 0, [this] { editor_.settings.grid_size = std::max(editor_.settings.grid_size / 2, 0.125); editor_.save_settings_soon(); }, {}, {}});
    actions_.add({"view.grid_larger", "Larger grid", "", ImGuiKey_RightBracket, 0, [this] { editor_.settings.grid_size = std::min(editor_.settings.grid_size * 2, 1024.0); editor_.save_settings_soon(); }, {}, {}});

    panel("window.inspector", "Inspector", &show_inspector_);
    panel("window.assets", "Assets", &show_assets_);
    panel("window.problems", "Problems", &show_problems_);
    panel("window.messages", "Messages", &show_messages_);
    actions_.add({"window.reset", "Reset layout", "Puts all panels back where they were at the first start.", 0, 0, [this] { reset_layout_ = true; }, {}, {}});
    actions_.add({"help.about", "About SplineEditor", "", 0, 0, [this] { show_about_ = true; }, {}, {}});
}

void Workbench::when_saved(std::function<void()> then) {
    if (!editor_.modified()) return then();
    after_save_ = std::move(then);
    ask_unsaved_ = true;
}

void Workbench::save_as(std::function<void()> then) {
    ask_map_to_save(window_, editor_.jobs, editor_.path(), [this, then](fs::path path) { editor_.save(path, true, then); });
}

void Workbench::open_map(const fs::path& path) {
    when_saved([this, path] { editor_.open(path); });
}

void Workbench::request_quit() {
    when_saved([this] { quit_ = true; });
}

void Workbench::draw_menus() {
    if (!ImGui::BeginMainMenuBar()) return;
    const auto items = [&](std::initializer_list<const char*> ids) {
        for (const char* id : ids) id[0] ? actions_.menu_item(id) : ImGui::Separator();
    };
    if (ImGui::BeginMenu("File")) {
        items({"file.new", "file.open"});
        if (ImGui::BeginMenu("Recent maps", !editor_.settings.recent.empty())) {
            const std::vector<std::string> recent = editor_.settings.recent;
            for (const std::string& path : recent) {
                if (ImGui::MenuItem(path.c_str())) open_map(path_from_utf8(path));
            }
            ImGui::EndMenu();
        }
        items({"file.save", "file.save_as", "", "file.games", "file.reload_assets", "", "file.quit"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        items({"edit.undo", "edit.redo", "", "edit.deselect", "", "edit.palette", "edit.shortcuts", "edit.preferences"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        items({"view.textured", "view.lit", "view.wireframe", "view.flat", "view.overdraw", "", "view.four", "view.grid", "view.grid_smaller", "view.grid_larger", "", "view.edges", "view.tools", "view.entities", "view.animate", "",
               "view.frame", "view.frame_all"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        items({"window.inspector", "window.assets", "window.problems", "window.messages", "", "window.reset"});
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        items({"help.about"});
        ImGui::EndMenu();
    }
    const std::string title = editor_.title() + (editor_.modified() ? " *" : "");
    const float width = ImGui::CalcTextSize(title.c_str()).x;
    ImGui::SameLine(ImGui::GetWindowWidth() - width - ImGui::GetFontSize());
    ImGui::TextDisabled("%s", title.c_str());
    ImGui::EndMainMenuBar();
}

void Workbench::draw_toolbar() {
    const float unit = ImGui::GetFontSize();
    ImGui::SetCursorPos({ImGui::GetCursorPosX() + unit * 0.3f, ImGui::GetCursorPosY() + unit * 0.2f});
    ImGui::SetNextItemWidth(unit * 9);
    const DrawMode mode = draw_mode_from(editor_.settings.view_mode);
    if (ImGui::BeginCombo("##mode", to_string(mode))) {
        for (const DrawMode m : {DrawMode::textured, DrawMode::lit, DrawMode::wireframe, DrawMode::flat, DrawMode::overdraw}) {
            if (ImGui::Selectable(to_string(m), m == mode)) actions_.run(std::string("view.") + draw_mode_id(m));
            tooltip(actions_.find(std::string("view.") + draw_mode_id(m))->help.c_str());
        }
        ImGui::EndCombo();
    }
    for (const auto& [id, label] : {std::pair("view.four", "Four views"), std::pair("view.grid", "Grid"), std::pair("view.edges", "Edges"), std::pair("view.tools", "Tools"), std::pair("view.entities", "Models"), std::pair("view.frame", "Look at")}) {
        ImGui::SameLine();
        actions_.button(id, label);
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Grid %g", editor_.settings.grid_size);
}

void Workbench::draw_status_bar() {
    const float height = ImGui::GetFrameHeight();
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;
    if (ImGui::BeginViewportSideBar("##status", ImGui::GetMainViewport(), ImGuiDir_Down, height, flags)) {
        if (ImGui::BeginMenuBar()) {
            const std::string activity = editor_.activity();
            if (!activity.empty()) ImGui::TextColored(colors::accent, "%s", activity.c_str());
            else if (!views_.hint().empty()) ImGui::TextDisabled("%s", views_.hint().c_str());
            else if (!editor_.notes().empty()) ImGui::TextColored(color_of(editor_.notes().back().severity), "%s", editor_.notes().back().text.c_str());
            std::string right = views_.place();
            if (views_.flying()) right = "Speed " + std::to_string(static_cast<int>(editor_.settings.fly_speed)) + "    " + right;
            if (!editor_.selection().empty()) right = std::to_string(editor_.selection().size()) + " selected    " + right;
            const float width = ImGui::CalcTextSize(right.c_str()).x + ImGui::GetFontSize();
            ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - width));
            ImGui::TextUnformatted(right.c_str());
            ImGui::EndMenuBar();
        }
    }
    ImGui::End();
}

void Workbench::draw_inspector() {
    const MapDocument& doc = editor_.document();
    const auto table = [](const char* id) { return ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Resizable); };
    if (editor_.selection().empty()) {
        const MapStats stats = count_objects(doc.content());
        ImGui::SeparatorText(editor_.title().c_str());
        if (table("##map")) {
            row("Entities", std::to_string(stats.entities));
            row("Brushes", std::to_string(stats.brushes) + " (" + std::to_string(stats.detail_brushes) + " detail)");
            row("Patches", std::to_string(stats.patches));
            row("Faces", std::to_string(stats.faces));
            row("Textures", std::to_string(editor_.used->size()));
            ImGui::EndTable();
        }
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("Click something in the map to see its values.");
        ImGui::PopTextWrapPos();
        return;
    }
    if (editor_.selection().size() > 1) {
        ImGui::Text("%zu objects", editor_.selection().size());
        ImGui::TextDisabled("%s", size_text(editor_.selection_bounds()).c_str());
        return;
    }
    const ObjectId id = editor_.selection().front();
    const auto at = doc.locate(id);
    if (!at.found()) return;
    const Entity& entity = doc.content().entities[at.entity];
    if (at.is_primitive()) {
        const Primitive& p = *entity.primitives[at.primitive];
        ImGui::SeparatorText(to_text(id, doc).c_str());
        if (table("##object")) {
            row("Size", size_text(editor_.selection_bounds()));
            if (p.layer > 0 && static_cast<std::size_t>(p.layer) < doc.content().layers.size()) row("Layer", doc.content().layers[static_cast<std::size_t>(p.layer)].name);
            if (const Brush* brush = p.brush()) {
                row("Sides", std::to_string(brush->faces.size()));
                const bool detail = !brush->faces.empty() && (brush->faces[0].flags[0] & contents_detail) != 0;
                row("Kind", detail ? "detail" : "structural");
            } else if (const Patch* patch = p.patch()) {
                row("Points", std::to_string(patch->width) + " x " + std::to_string(patch->height));
            }
            ImGui::EndTable();
        }
        std::vector<ShaderId> shaders;
        if (const Brush* brush = p.brush()) {
            for (const Face& face : brush->faces) shaders.push_back(face.shader);
        } else if (const Patch* patch = p.patch()) {
            shaders.push_back(patch->shader);
        }
        std::sort(shaders.begin(), shaders.end());
        shaders.erase(std::unique(shaders.begin(), shaders.end()), shaders.end());
        ImGui::SeparatorText("Textures");
        const float side = ImGui::GetFontSize() * 3;
        for (const ShaderId shader : shaders) {
            const std::string& name = doc.content().shaders.name(shader);
            if (const auto* picture = browser_.thumbnails().get(normalize_asset_name("textures/" + name)); picture && picture->texture) ImGui::Image(static_cast<ImTextureID>(picture->texture), {side, side});
            else ImGui::Dummy({side, side});
            ImGui::SameLine();
            ImGui::TextUnformatted(name.c_str());
        }
        if (const auto* raw = std::get_if<RawBlock>(&p.data)) ImGui::TextWrapped("This block is kept as it is: %s", raw->reason.c_str());
    }
    if (!at.is_primitive() || at.entity != 0) {
        ImGui::SeparatorText((std::string(entity.classname()) + " (entity " + std::to_string(at.entity) + ")").c_str());
        if (at.is_primitive() && ImGui::SmallButton("Select the whole entity")) {
            std::vector<ObjectId> all;
            for (const PrimitivePtr& p : entity.primitives) all.push_back(p->id);
            editor_.select(std::move(all));
        }
        if (table("##keys")) {
            for (const KeyValue& kv : entity.keys) row(kv.key.c_str(), kv.value);
            ImGui::EndTable();
        }
    }
}

void Workbench::draw_problems() {
    const auto line = [&](int number, Severity severity, const std::string& text, ObjectId object) {
        ImGui::PushID(number);
        ImGui::PushStyleColor(ImGuiCol_Text, color_of(severity));
        if (ImGui::Selectable(text.c_str()) && object != 0) editor_.on_show(object);
        ImGui::PopStyleColor();
        if (object != 0) tooltip(("Click to go to " + to_text(object, editor_.document()) + ".").c_str());
        ImGui::PopID();
    };
    int number = 0;
    if (editor_.problems().empty() && editor_.missing().empty()) ImGui::TextDisabled(editor_.assets ? "No problems found." : "No problems found. Missing textures and models show up here once a game folder is set.");
    for (const Problem& p : editor_.problems()) line(number++, p.severity, p.text, p.object);
    if (!editor_.missing().empty()) {
        ImGui::SeparatorText(("Missing files: " + std::to_string(editor_.missing().size())).c_str());
        for (const MissingAsset& m : editor_.missing()) {
            line(number++, Severity::warning, (m.model ? "Model " : m.has_shader ? "Pictures of shader " : "Texture ") + m.name + ", used " + (m.uses == 1 ? "once" : std::to_string(m.uses) + " times"), m.object);
        }
    }
}

void Workbench::draw_messages() {
    ImGui::PushTextWrapPos(0);
    for (const Editor::Note& note : editor_.notes()) ImGui::TextColored(note.severity == Severity::info ? colors::text : color_of(note.severity), "%s", note.text.c_str());
    ImGui::PopTextWrapPos();
    if (seen_notes_ != editor_.notes_version) ImGui::SetScrollHereY(1);
}

void Workbench::draw_dialogs() {
    if (ask_unsaved_) {
        ask_unsaved_ = false;
        ImGui::OpenPopup("Save your changes?");
    }
    if (ask_conflict_) {
        ask_conflict_ = false;
        ImGui::OpenPopup("The file changed on disk");
    }
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal("Save your changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s has changes that are not saved.", editor_.title().c_str());
        ImGui::Spacing();
        const auto then = after_save_;
        if (ImGui::Button("Save")) {
            ImGui::CloseCurrentPopup();
            if (editor_.path().empty()) save_as(then);
            else editor_.save({}, false, then);
        }
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (ImGui::Button("Throw away")) {
            ImGui::CloseCurrentPopup();
            then();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::BeginPopupModal("The file changed on disk", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Another program changed %s since you opened it.", path_to_utf8(conflict_path_.filename()).c_str());
        ImGui::TextDisabled("If you replace it, the version on disk goes to the .spline-backup folder.");
        ImGui::Spacing();
        if (ImGui::Button("Save as another file...")) {
            ImGui::CloseCurrentPopup();
            save_as(conflict_then_);
        }
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (ImGui::Button("Replace it")) {
            ImGui::CloseCurrentPopup();
            editor_.save(conflict_path_, true, conflict_then_);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void Workbench::draw_preferences() {
    if (!show_preferences_) return;
    if (ImGui::Begin("Preferences", &show_preferences_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize)) {
        Settings& s = editor_.settings;
        bool done = false;
        const auto slider = [&](const char* name, double& value, float low, float high, const char* format, ImGuiSliderFlags flags = 0) {
            auto v = static_cast<float>(value);
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
            if (ImGui::SliderFloat(name, &v, low, high, format, flags | ImGuiSliderFlags_AlwaysClamp)) value = v;
            done |= ImGui::IsItemDeactivatedAfterEdit();
        };
        slider("Mouse speed", s.mouse_speed, 0.1f, 5, "%.2f", ImGuiSliderFlags_Logarithmic);
        slider("Fly speed", s.fly_speed, 50, 10000, "%.0f units per second", ImGuiSliderFlags_Logarithmic);
        slider("Brightness", s.brightness, 0.5f, 3, "%.1f");
        tooltip("ET textures are dark, because the game multiplies them with bright light.");
        slider("Text size", s.text_size, 10, 28, "%.0f");
        if (done) {
            ImGui::GetStyle().FontSizeBase = static_cast<float>(s.text_size);
            editor_.save_settings_soon();
        }
        actions_.button("edit.shortcuts", "Keyboard shortcuts...");
    }
    ImGui::End();
}

void Workbench::draw_about() {
    if (!show_about_) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    if (ImGui::Begin("About SplineEditor", &show_about_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize)) {
        const BuildInfo& build = build_info();
        ImGui::Text("SplineEditor %s, %s build, commit %s", build.version, build.type, build.commit);
        ImGui::Text("Graphics: %s", gpu_.renderer.c_str());
        ImGui::Text("Driver: OpenGL %s", gpu_.version.c_str());
        ImGui::TextDisabled("Free software under the GPL, version 3 or later. THIRD_PARTY.md lists the work of others.");
        if (ImGui::Button("Copy")) ImGui::SetClipboardText((std::string("SplineEditor ") + build.version + " " + build.commit + ", " + gpu_.renderer + ", " + gpu_.version).c_str());
        tooltip("Copies this text for a bug report.");
    }
    ImGui::End();
}

void Workbench::draw_error_toast() {
    if (seen_notes_ != editor_.notes_version) {
        const std::size_t fresh = std::min<std::size_t>(editor_.notes().size(), editor_.notes_version - seen_notes_);
        for (std::size_t i = editor_.notes().size() - fresh; i < editor_.notes().size(); ++i) {
            if (editor_.notes()[i].severity == Severity::error) toast_ = editor_.notes()[i].text;
        }
        seen_notes_ = editor_.notes_version;
    }
    if (toast_.empty()) return;
    const ImGuiViewport* screen = ImGui::GetMainViewport();
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowPos({screen->WorkPos.x + screen->WorkSize.x - unit, screen->WorkPos.y + unit}, ImGuiCond_Always, {1, 0});
    ImGui::SetNextWindowSizeConstraints({unit * 16, 0}, {unit * 34, FLT_MAX});
    if (ImGui::Begin("##error", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImGui::PushTextWrapPos(unit * 32);
        ImGui::TextColored(colors::bad, "%s", toast_.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Close")) toast_.clear();
    }
    ImGui::End();
}

void Workbench::default_layout(ImGuiID dock) {
    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, ImGui::GetMainViewport()->WorkSize);
    ImGuiID center = dock;
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.30f, nullptr, &center);
    const ImGuiID right = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.21f, nullptr, &center);
    ImGui::DockBuilderDockWindow("Map", center);
    ImGui::DockBuilderDockWindow("Inspector", right);
    for (const char* name : {"Assets", "Problems###Problems", "Messages"}) ImGui::DockBuilderDockWindow(name, bottom);
    ImGui::DockBuilderFinish(dock);
    show_inspector_ = show_assets_ = show_problems_ = show_messages_ = true;
}

void Workbench::draw(double seconds, float seconds_passed) {
    draw_menus();
    draw_status_bar();
    const ImGuiID dock = ImGui::GetID("dock");
    if (reset_layout_ || !ImGui::DockBuilderGetNode(dock)) {
        reset_layout_ = false;
        default_layout(dock);
    }
    ImGui::DockSpaceOverViewport(dock);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const bool map_shown = ImGui::Begin("Map", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    if (map_shown) {
        draw_toolbar();
        views_.draw(seconds, seconds_passed);
        if (framed_document_ != editor_.document_version) {
            framed_document_ = editor_.document_version;
            views_.frame_all();
        }
    }
    ImGui::End();
    const std::size_t problems = editor_.problems().size() + editor_.missing().size();
    const std::string problems_title = "Problems" + (problems ? " (" + std::to_string(problems) + ")" : std::string()) + "###Problems";
    const auto panel = [&](const char* name, bool& shown, auto draw_it) {
        if (!shown) return;
        if (ImGui::Begin(name, &shown)) draw_it();
        ImGui::End();
    };
    panel("Inspector", show_inspector_, [&] { draw_inspector(); });
    panel(problems_title.c_str(), show_problems_, [&] { draw_problems(); });
    panel("Messages", show_messages_, [&] { draw_messages(); });
    panel("Assets", show_assets_, [&] { browser_.draw(); });

    setup_.draw();
    draw_preferences();
    draw_about();
    if (show_shortcuts_) {
        bool changed = false;
        actions_.draw_shortcut_editor(&show_shortcuts_, changed);
        if (changed) {
            editor_.settings.shortcuts = actions_.changed_keys();
            editor_.save_settings_soon();
        }
    }
    draw_error_toast();
    draw_dialogs();
    if (!views_.flying()) actions_.run_shortcuts();
    actions_.draw_palette();
}

} // namespace spline
