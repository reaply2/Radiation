#include "ui/theme.h"

#include "core/platform.h"

namespace spline {

void apply_theme(float text_size, float display_scale, const Look& look) {
    colors::text = look.contrast ? ImVec4(1, 1, 1, 1) : ImVec4(0.88f, 0.89f, 0.91f, 1);
    colors::quiet = look.contrast ? ImVec4(0.80f, 0.82f, 0.86f, 1) : ImVec4(0.58f, 0.61f, 0.66f, 1);
    colors::accent = look.contrast ? ImVec4(0.45f, 0.78f, 1, 1) : ImVec4(0.30f, 0.62f, 0.85f, 1);
    colors::selected = {0.95f, 0.60f, 0.22f, 1};
    // Blue, yellow and pink differ for all common kinds of colour-blindness (after Okabe and Ito).
    colors::good = look.safe_colors ? ImVec4(0.45f, 0.75f, 0.98f, 1) : ImVec4(0.42f, 0.76f, 0.48f, 1);
    colors::warning = look.safe_colors ? ImVec4(0.96f, 0.90f, 0.30f, 1) : ImVec4(0.94f, 0.76f, 0.32f, 1);
    colors::bad = look.safe_colors ? ImVec4(0.93f, 0.48f, 0.78f, 1) : ImVec4(0.95f, 0.42f, 0.38f, 1);
    ImGui::GetIO().ConfigInputTextCursorBlink = !look.calm;

    ImGuiStyle style;
    style.FontSizeBase = text_size;
    style.WindowPadding = {10, 8};
    style.FramePadding = {8, 4};
    style.ItemSpacing = {8, 6};
    style.ItemInnerSpacing = {6, 4};
    style.ScrollbarSize = 13;
    style.WindowRounding = 4;
    style.ChildRounding = style.FrameRounding = style.PopupRounding = style.GrabRounding = style.TabRounding = 3;
    style.WindowBorderSize = style.PopupBorderSize = 1;
    style.FrameBorderSize = style.TabBorderSize = 0;
    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.DockingSeparatorSize = 2;
    style.HoverStationaryDelay = 0.12f;

    const auto shade = [](float v, float a = 1) { return ImVec4(v * 0.94f, v * 0.98f, v * 1.06f, a); };
    const auto tint = [](ImVec4 c, float a) { return ImVec4(c.x, c.y, c.z, a); };
    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = colors::text;
    c[ImGuiCol_TextDisabled] = colors::quiet;
    c[ImGuiCol_WindowBg] = shade(0.135f);
    c[ImGuiCol_ChildBg] = shade(0, 0);
    c[ImGuiCol_PopupBg] = shade(0.115f, 0.98f);
    c[ImGuiCol_Border] = shade(0.24f);
    c[ImGuiCol_FrameBg] = shade(0.20f);
    c[ImGuiCol_FrameBgHovered] = shade(0.25f);
    c[ImGuiCol_FrameBgActive] = shade(0.29f);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = shade(0.10f);
    c[ImGuiCol_MenuBarBg] = shade(0.10f);
    c[ImGuiCol_ScrollbarBg] = shade(0, 0);
    c[ImGuiCol_ScrollbarGrab] = shade(0.30f);
    c[ImGuiCol_ScrollbarGrabHovered] = shade(0.38f);
    c[ImGuiCol_ScrollbarGrabActive] = shade(0.45f);
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] = colors::accent;
    c[ImGuiCol_Button] = shade(0.24f);
    c[ImGuiCol_ButtonHovered] = shade(0.31f);
    c[ImGuiCol_ButtonActive] = shade(0.36f);
    c[ImGuiCol_Header] = tint(colors::accent, 0.30f);
    c[ImGuiCol_HeaderHovered] = tint(colors::accent, 0.22f);
    c[ImGuiCol_HeaderActive] = tint(colors::accent, 0.42f);
    c[ImGuiCol_Separator] = shade(0.22f);
    c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = colors::accent;
    c[ImGuiCol_ResizeGrip] = shade(0, 0);
    c[ImGuiCol_ResizeGripHovered] = c[ImGuiCol_ResizeGripActive] = colors::accent;
    c[ImGuiCol_Tab] = c[ImGuiCol_TabDimmed] = shade(0.10f);
    c[ImGuiCol_TabHovered] = shade(0.22f);
    c[ImGuiCol_TabSelected] = c[ImGuiCol_TabDimmedSelected] = shade(0.135f);
    c[ImGuiCol_TabSelectedOverline] = colors::accent;
    c[ImGuiCol_TabDimmedSelectedOverline] = shade(0.3f);
    c[ImGuiCol_DockingPreview] = tint(colors::accent, 0.5f);
    c[ImGuiCol_DockingEmptyBg] = shade(0.08f);
    c[ImGuiCol_TableHeaderBg] = shade(0.17f);
    c[ImGuiCol_TableBorderStrong] = shade(0.22f);
    c[ImGuiCol_TableBorderLight] = shade(0.19f);
    c[ImGuiCol_TableRowBgAlt] = shade(1, 0.02f);
    c[ImGuiCol_TextSelectedBg] = tint(colors::accent, 0.45f);
    c[ImGuiCol_NavCursor] = colors::accent;
    c[ImGuiCol_DragDropTarget] = colors::selected;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.5f);

    if (look.contrast) {
        for (const ImGuiCol i : {ImGuiCol_WindowBg, ImGuiCol_PopupBg, ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_TitleBgCollapsed, ImGuiCol_MenuBarBg, ImGuiCol_DockingEmptyBg, ImGuiCol_Tab, ImGuiCol_TabDimmed, ImGuiCol_TabSelected, ImGuiCol_TabDimmedSelected}) c[i] = ImVec4(0, 0, 0, 1);
        for (const ImGuiCol i : {ImGuiCol_Border, ImGuiCol_Separator, ImGuiCol_TableBorderStrong, ImGuiCol_TableBorderLight, ImGuiCol_ScrollbarGrab}) c[i] = shade(0.62f);
        for (const ImGuiCol i : {ImGuiCol_FrameBg, ImGuiCol_Button}) c[i] = shade(0.10f);
        for (const ImGuiCol i : {ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive}) c[i] = tint(colors::accent, 0.55f);
        style.FrameBorderSize = style.TabBorderSize = 1;
        style.DisabledAlpha = 0.75f;
    }

    style.ScaleAllSizes(display_scale);
    style.FontScaleDpi = display_scale;
    ImGui::GetStyle() = style;
}

void load_font(const std::filesystem::path& data_folder) {
    const std::string file = path_to_utf8(data_folder / "fonts" / "Roboto-Medium.ttf");
    std::error_code ec;
    // Without the file the editor still works, with the plain built-in font.
    if (std::filesystem::exists(path_from_utf8(file), ec)) ImGui::GetIO().Fonts->AddFontFromFileTTF(file.c_str());
    // All letters of this one have the same width, for scripts. It comes with
    // Dear ImGui, and takes letters that it does not have from the other.
    code_font = ImGui::GetIO().Fonts->AddFontDefaultVector();
    if (std::filesystem::exists(path_from_utf8(file), ec)) {
        ImFontConfig more;
        more.MergeMode = true;
        ImGui::GetIO().Fonts->AddFontFromFileTTF(file.c_str(), 0, &more);
    }
}

void tooltip(const char* text) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) || !ImGui::BeginTooltip()) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void help_marker(const char* text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    tooltip(text);
}

} // namespace spline
