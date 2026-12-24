#include "ui/message_text.h"

#include "core/color_text.h"
#include "ui/theme.h"

#include <imgui_stdlib.h>

#include <algorithm>

namespace spline {

namespace {
ImU32 color_of(char code) {
    const auto c = text_color(code);
    return IM_COL32(c[0], c[1], c[2], 255);
}

struct Place { // of the cursor in the field that had it last
    ImGuiID field = 0;
    int from = 0, to = 0;
};
Place last_place;

int remember(ImGuiInputTextCallbackData* data) {
    last_place.field = *static_cast<const ImGuiID*>(data->UserData);
    last_place.from = data->SelectionStart, last_place.to = data->SelectionEnd;
    if (last_place.from == last_place.to) last_place.from = last_place.to = data->CursorPos;
    return 0;
}
} // namespace

void draw_message(ImDrawList* list, float size, ImVec2 at, ImU32 plain, const std::string& text, const ImVec4* clip) {
    ImFont* font = ImGui::GetFont();
    for (const ColorRun& run : color_runs(text)) {
        const char *from = run.text.data(), *to = from + run.text.size();
        const ImU32 color = run.code ? color_of(run.code) : plain;
        if (run.code) {
            // Dark colours need something behind them on our dark ground.
            const auto c = text_color(run.code);
            if (c[0] * 3 + c[1] * 6 + c[2] < 700) {
                for (const ImVec2 d : {ImVec2{-1, 0}, ImVec2{1, 0}, ImVec2{0, -1}, ImVec2{0, 1}}) list->AddText(font, size, {at.x + d.x, at.y + d.y}, IM_COL32(190, 190, 190, 90), from, to, 0, clip);
            }
        }
        list->AddText(font, size, at, color, from, to, 0, clip);
        at.x += font->CalcTextSizeA(size, 1e9f, 0, from, to).x;
    }
}

void message_text(const std::string& text) {
    if (text.find('^') == std::string::npos) return ImGui::TextUnformatted(text.c_str());
    const std::string shown = without_colors(text);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImGui::CalcTextSize(shown.c_str(), shown.c_str() + shown.size()));
    draw_message(ImGui::GetWindowDrawList(), ImGui::GetFontSize(), at, ImGui::GetColorU32(ImGuiCol_Text), text);
}

void message_preview(const std::string& text) {
    const float unit = ImGui::GetFontSize(), pad = unit * 0.4f, wide = ImGui::GetContentRegionAvail().x;
    const std::string shown = without_colors(text);
    // Long texts go on in the next line, as in the game.
    const auto runs = color_runs(text);
    const ImVec2 a = ImGui::GetCursorScreenPos();
    float x = pad, y = pad * 0.6f;
    const float line = ImGui::GetTextLineHeight();
    struct Piece {
        ImVec2 at;
        std::string_view text;
        char code;
    };
    std::vector<Piece> pieces;
    for (const ColorRun& run : runs) {
        for (std::size_t i = 0; i < run.text.size();) {
            const std::size_t space = run.text.find(' ', i), end = space == std::string_view::npos ? run.text.size() : space + 1;
            const std::string_view word = run.text.substr(i, end - i);
            const float w = ImGui::CalcTextSize(word.data(), word.data() + word.size()).x;
            if (x + w > wide - pad && x > pad) x = pad, y += line;
            pieces.push_back({{a.x + x, a.y + y}, word, run.code});
            x += w;
            i = end;
        }
    }
    const float high = y + line + pad * 0.6f;
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(a, {a.x + wide, a.y + high}, IM_COL32(88, 92, 98, 255), 3);
    list->PushClipRect(a, {a.x + wide, a.y + high}, true);
    for (const Piece& p : pieces) {
        const char *from = p.text.data(), *to = from + p.text.size();
        // The game puts a shadow behind its messages.
        if (const auto c = text_color(p.code ? p.code : '7'); c[0] + c[1] + c[2] > 160) list->AddText({p.at.x + 1, p.at.y + 1}, IM_COL32(0, 0, 0, 200), from, to);
        list->AddText(p.at, color_of(p.code ? p.code : '7'), from, to);
    }
    list->PopClipRect();
    ImGui::Dummy({wide, high});
    tooltip("So it looks in the game. ^1 in the text makes what follows red, ^2 green, and so on.");
}

bool message_field(const char* id, std::string& value) {
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(-FLT_MIN);
    const ImGuiID field = ImGui::GetID("##text");
    ImGui::InputText("##text", &value, ImGuiInputTextFlags_CallbackAlways, remember, const_cast<ImGuiID*>(&field));
    bool changed = ImGui::IsItemDeactivatedAfterEdit();
    const float side = ImGui::GetFontSize() * 1.15f, gap = ImGui::GetFontSize() * 0.22f;
    const auto swatch = [&](int i) {
        const char code = text_color_code(i);
        const auto c = text_color(code);
        ImGui::PushID(i);
        if (ImGui::ColorButton("##color", {static_cast<float>(c[0]) / 255, static_cast<float>(c[1]) / 255, static_cast<float>(c[2]) / 255, 1}, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop | ImGuiColorEditFlags_NoAlpha, {side, side})) {
            if (last_place.field != field) last_place = {field, 0, 0}; // the whole text
            const std::size_t at = insert_color(value, static_cast<std::size_t>(std::max(last_place.from, 0)), static_cast<std::size_t>(std::max(last_place.to, 0)), code);
            last_place.from = last_place.to = static_cast<int>(at);
            changed = true;
        }
        tooltip((std::string(text_color_name(i)) + "  ^" + code + "\nColours what is marked in the text, or everything after the cursor.").c_str());
        ImGui::PopID();
    };
    for (int i = 0; i < 10; ++i) {
        if (i > 0) ImGui::SameLine(0, gap);
        swatch(i);
    }
    if (ImGui::SmallButton("More colours##colors")) ImGui::OpenPopup("##colors");
    tooltip("All colours of the game");
    if (value.find('^') != std::string::npos) {
        ImGui::SameLine(0, gap * 2);
        if (ImGui::SmallButton("No colours##colors")) value = without_colors(value), changed = true, last_place = {};
        tooltip("Takes all colours out of this text");
    }
    if (ImGui::BeginPopup("##colors")) {
        int shown = 0;
        for (int i = 0; i < text_color_count; ++i) {
            if (i == 11) continue; // the same as 10
            if (shown++ % 8 != 0) ImGui::SameLine(0, gap);
            swatch(i);
        }
        ImGui::EndPopup();
    }
    if (!value.empty()) message_preview(value);
    ImGui::PopID();
    return changed;
}

} // namespace spline
