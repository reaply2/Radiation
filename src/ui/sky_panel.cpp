#include "ui/sky_panel.h"

#include "core/platform.h"
#include "ui/theme.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace spline {

const std::vector<std::string>& SkyPanel::skies() {
    const std::uint64_t state = editor_.document().history().state();
    if (seen_state_ == state && seen_document_ == editor_.document_version && seen_assets_ == editor_.assets.get()) return skies_;
    seen_state_ = state, seen_document_ = editor_.document_version, seen_assets_ = editor_.assets.get();
    skies_.clear();
    if (!editor_.assets) return skies_;
    const MapContent& map = editor_.document().content();
    std::vector<bool> sky(map.shaders.size()), used(map.shaders.size());
    for (ShaderId i = 0; i < sky.size(); ++i) {
        const ShaderIndex::Entry* entry = editor_.assets->shaders.find("textures/" + std::string(map.shaders.name(i)));
        sky[i] = entry && entry->def.sky;
    }
    for (const Entity& e : map.entities) {
        for (const PrimitivePtr& p : e.primitives) {
            if (const Brush* b = p->brush()) {
                for (const Face& f : b->faces) used[f.shader] = true;
            } else if (const Patch* q = p->patch()) used[q->shader] = true;
        }
    }
    for (ShaderId i = 0; i < sky.size(); ++i) {
        const std::string name = ascii_lower(map.shaders.name(i));
        if (sky[i] && used[i] && std::find(skies_.begin(), skies_.end(), name) == skies_.end()) skies_.push_back(name);
    }
    return skies_;
}

void SkyPanel::change(const SkyLight& light) {
    dragging_ = true;
    editor_.live("Change light of the sky", [&](MapEdit& e) { return set_sky_light(e, light); });
}

void SkyPanel::draw() {
    if (dragging_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::GetIO().WantTextInput) {
        dragging_ = false;
        if (editor_.live_active()) editor_.finish_live();
    }
    if (!shown) return;
    const float unit = ImGui::GetFontSize();
    ImGui::SetNextWindowSize({unit * 27, unit * 33}, ImGuiCond_FirstUseEver);
    const ImVec2 middle = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos({middle.x + unit * 16, middle.y}, ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    if (!ImGui::Begin("Sky and sun", &shown, ImGuiWindowFlags_NoDocking)) return ImGui::End();
    const std::vector<std::string>& all = skies();
    if (all.empty()) {
        ImGui::TextWrapped("%s", editor_.assets ? "This map has no sky yet. Put a sky texture on a ceiling, or on the inside of a box around everything. Its light then shines into the map." : "Choose your game folder first: File, Game folders. The skies come from the game.");
        if (editor_.assets && ImGui::Button("Show sky textures") && find_skies) find_skies();
        return ImGui::End();
    }
    if (std::find(all.begin(), all.end(), chosen_) == all.end()) chosen_ = all.front();
    if (all.size() > 1) {
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##sky", chosen_.c_str())) {
            for (const std::string& name : all) {
                if (ImGui::Selectable(name.c_str(), name == chosen_)) chosen_ = name;
            }
            ImGui::EndCombo();
        }
    } else ImGui::TextDisabled("%s", chosen_.c_str());

    const ShaderIndex::Entry* entry = editor_.assets->shaders.find("textures/" + chosen_);
    if (!entry) return ImGui::End();
    const SkyShader original = read_sky(chosen_, entry->def.text);
    SkyLight light = original.light;
    bool own = false;
    for (const SkyLight& l : sky_lights(editor_.document().content())) {
        if (iequals(l.texture, chosen_)) light = l, own = true;
    }

    bool changed = false;
    const auto label = [&](const char* text, const char* help) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(text, std::strstr(text, "##"));
        tooltip(help);
        ImGui::SameLine(unit * 8);
        ImGui::SetNextItemWidth(-1);
    };
    const auto slider = [&](const char* text, const char* help, double& value, float low, float high, const char* format, bool curved = false) {
        label(text, help);
        auto v = static_cast<float>(value);
        // Numbers beyond the slider can be typed after Ctrl+click.
        if (ImGui::SliderFloat((std::string("##") + text).c_str(), &v, low, high, format, curved ? ImGuiSliderFlags_Logarithmic : ImGuiSliderFlags_None)) value = std::max(static_cast<double>(v), static_cast<double>(low)), changed = true;
    };
    const auto color = [&](const char* text, const char* help, std::array<double, 3>& value) {
        label(text, help);
        // Only the ratio counts for the compiler, so the brightest part shows as full.
        const double most = std::max({value[0], value[1], value[2], 1e-6});
        float rgb[3];
        for (std::size_t i = 0; i < 3; ++i) rgb[i] = static_cast<float>(std::max(value[i], 0.0) / most);
        if (ImGui::ColorEdit3((std::string("##") + text).c_str(), rgb, ImGuiColorEditFlags_Float)) {
            for (std::size_t i = 0; i < 3; ++i) value[i] = std::round(static_cast<double>(rgb[i]) * 1000) / 1000;
            if (value[0] + value[1] + value[2] <= 0) value = {1, 1, 1};
            changed = true;
        }
    };

    ImGui::SeparatorText("Sun");
    changed |= ImGui::Checkbox("The sun shines", &light.sun);
    tooltip("Comes from one side and throws shadows.");
    ImGui::BeginDisabled(!light.sun);
    slider("Brightness##sun", "100 is a fairly bright sun.", light.sun_amount, 0, 500, "%.0f");
    color("Colour##sun", "Warm in the evening, bluish for the moon.", light.sun_color);
    slider("Direction", "Where the sun stands: 0 is east, 90 north, 180 west, 270 south.", light.direction, 0, 360, "%.0f degrees");
    slider("Height", "0 is the horizon, 90 straight above.", light.height, 0, 90, "%.0f degrees");
    slider("Soft shadows", "Makes the edges of shadows soft. Costs time when compiling.", light.softness, 0, 10, "%.1f degrees");
    Camera& camera = views_.camera();
    if (ImGui::Button("Put the sun where I look")) {
        light.direction = std::round(std::fmod(camera.yaw + 720, 360));
        light.height = std::clamp(std::round(camera.pitch), 1.0, 90.0);
        changed = true;
    }
    tooltip("Turn the 3D view to the place in the sky first.");
    ImGui::SameLine();
    if (ImGui::Button("Look at the sun")) camera.yaw = light.direction, camera.pitch = std::clamp(light.height, -89.0, 89.0);
    ImGui::EndDisabled();
    if (original.suns > 1) {
        changed |= ImGui::Checkbox(("Keep the " + std::to_string(original.suns - 1) + " weaker suns of this sky").c_str(), &light.other_suns);
        tooltip("Its author placed more of them, for light from other sides.");
    }

    ImGui::SeparatorText("Light from the whole sky");
    slider("Brightness##sky", "Comes from everywhere and makes shadows less dark. 0 turns it off.", light.sky, 0, 300, "%.0f");
    changed |= ImGui::Checkbox("Own colour", &light.own_color);
    tooltip("Otherwise it has the colour of the picture of the sky.");
    if (light.own_color) color("Colour##sky", "", light.sky_color);
    slider("Glow", "An older way of lighting: the surface itself shines on what is near. Many skies of the game use it.", light.glow, 0, 300, "%.0f");

    if (changed) change(light);
    ImGui::Separator();
    ImGui::BeginDisabled(!own);
    if (ImGui::Button("Back to how the texture is")) editor_.edit("Reset light of the sky", [&](MapEdit& e) { return reset_sky_light(e, chosen_); });
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Compile and look") && compile) {
        editor_.settings.view_mode = draw_mode_id(DrawMode::game);
        editor_.save_settings_soon();
        compile();
    }
    tooltip("The new light shows after compiling, in the view \"As in the game\".");
    ImGui::TextDisabled("Only this map changes, not the texture in the game.");
    ImGui::End();
}

} // namespace spline
