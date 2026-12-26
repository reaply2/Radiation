#pragma once
// <map>.objdata beside the map: what the limbo screen says about the match and
// about each objective (CG_LoadObjectiveData in cg_main.c, and
// CG_LimboPanel_RenderObjectiveText in cg_limbopanel.c).
#include "core/result.h"

#include <array>
#include <string>
#include <string_view>

namespace spline {

constexpr int max_objective_texts = 8;             // MAX_OBJECTIVES in bg_public.h
constexpr std::size_t max_overview_text = 383;     // cg.objMapDescription_Axis in cg_local.h, without the end
constexpr std::size_t max_objective_text = 255;    // cg.objDescription_Axis

enum class Readers { axis, allies, spectators };
struct ObjectiveField {
    Readers team = Readers::axis;
    int number = 0; // 0 is the overview, which is all that spectators get
};
struct ObjectiveTexts {
    std::array<std::array<std::string, max_objective_texts + 1>, 3> text; // * begins a new line
    std::string& at(ObjectiveField f) { return text[static_cast<std::size_t>(f.team)][static_cast<std::size_t>(f.number)]; }
    const std::string& at(ObjectiveField f) const { return text[static_cast<std::size_t>(f.team)][static_cast<std::size_t>(f.number)]; }
};
Result<ObjectiveTexts> read_objdata(std::string_view file);
// Changes one text, and leaves all others, the comments and unknown words as they are.
Result<std::string> change_objdata(std::string_view file, ObjectiveField field, std::string_view text);

} // namespace spline
