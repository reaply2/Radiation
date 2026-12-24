#pragma once
// Texts for players, with their colours as the game shows them.
#include <imgui.h>

#include <string>

namespace spline {

// Where no colour was chosen it is drawn in the given one. Cut off at the clip.
void draw_message(ImDrawList* list, float size, ImVec2 at, ImU32 plain, const std::string& text, const ImVec4* clip = nullptr);
// As text in a window, on one line.
void message_text(const std::string& text);
// How it looks in the game, on a ground where dark colours can be read too.
void message_preview(const std::string& text);
// A field with the colours to choose from and a preview. True when it was changed.
bool message_field(const char* id, std::string& value);

} // namespace spline
