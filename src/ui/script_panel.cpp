#include "ui/script_panel.h"

#include "ui/message_text.h"

#include "core/platform.h"
#include "ui/theme.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <utility>

namespace spline {
namespace {

constexpr float header = 26, pin_step = 64, pin_first = 24;

ImVec4 color_of(Severity severity) { return severity == Severity::error ? colors::bad : severity == Severity::warning ? colors::warning : colors::quiet; }

ImU32 node_color(const GraphNode& node, const ScriptCatalogue& catalogue) {
    switch (node.kind) {
    case NodeKind::event: return IM_COL32(150, 62, 52, 255);
    case NodeKind::flow: return IM_COL32(112, 78, 150, 255);
    case NodeKind::call:
    case NodeKind::entry: return IM_COL32(46, 120, 118, 255);
    case NodeKind::action: break;
    default: return IM_COL32(80, 84, 92, 255);
    }
    const ActionInfo* a = catalogue.action(node.name);
    if (!a) return IM_COL32(120, 104, 40, 255);
    if (a->group == "Flow") return IM_COL32(112, 78, 150, 255);
    if (a->group == "Variables") return IM_COL32(58, 118, 66, 255);
    if (a->group == "Movement" || a->group == "Tank") return IM_COL32(46, 92, 152, 255);
    if (a->group == "Match" || a->group == "Messages") return IM_COL32(150, 98, 38, 255);
    if (a->group == "Sound") return IM_COL32(140, 62, 112, 255);
    return IM_COL32(64, 84, 112, 255);
}

constexpr const char* group_colors[] = {"#4a7bd0", "#3f9d6a", "#c9822f", "#9a5fc4", "#c25555", "#2f9c9c", "#b8a23a", "#8a94a6"};

ImVec4 group_color(const GraphNode& node) {
    if (!is_color(node.color)) return {90 / 255.0f, 110 / 255.0f, 140 / 255.0f, 1};
    unsigned rgb = 0;
    std::from_chars(node.color.data() + 1, node.color.data() + node.color.size(), rgb, 16);
    return {static_cast<float>(rgb >> 16 & 255) / 255, static_cast<float>(rgb >> 8 & 255) / 255, static_cast<float>(rgb & 255) / 255, 1};
}

ImU32 with_alpha(ImVec4 c, float alpha) { return ImGui::ColorConvertFloat4ToU32({c.x, c.y, c.z, alpha}); }

float wire_bend(ImVec2 a, ImVec2 b, float zoom) { return std::clamp(std::abs(b.y - a.y) * 0.5f, 18.0f * zoom, 90.0f * zoom); }

// "1.5", "1.5 s" or "250 ms" as the script wants it. Anything else stays.
std::string milliseconds_of(std::string_view text) {
    while (text.starts_with(" ")) text.remove_prefix(1);
    double value = 0;
    const auto end = std::from_chars(text.data(), text.data() + text.size(), value);
    std::string_view rest = text.substr(static_cast<std::size_t>(end.ptr - text.data()));
    while (rest.starts_with(" ")) rest.remove_prefix(1);
    while (rest.ends_with(" ")) rest.remove_suffix(1);
    if (end.ec != std::errc() || value < 0 || value > 86400000 || !(rest.empty() || iequals(rest, "s") || iequals(rest, "ms") || iequals(rest, "sec") || iequals(rest, "seconds"))) return std::string(text);
    return std::to_string(std::llround(iequals(rest, "ms") ? value : value * 1000));
}

ImVec2 on_wire(ImVec2 a, ImVec2 b, float bend, float t) { return ImBezierCubicCalc(a, {a.x, a.y + bend}, {b.x, b.y - bend}, b, t); }

} // namespace

// ---- State

ScriptPanel::ScriptPanel(Editor& editor) : editor_(editor), text_view_(editor, editor.script.text) {
    text_view_.on_node = [this](NodeId node) { follow_text(node); };
    text_view_.on_repair = [this](const GraphProblem& problem) {
        const GraphProblem p = problem;
        if (!editor_.script.text.settle([this, p] { repair(p); })) repair(p);
    };
    text_view_.on_rename = [this](const std::string& name) {
        if (!on_rename) return;
        if (!editor_.script.text.settle([this, name] { on_rename(name); })) on_rename(name);
    };
    text_view_.on_thing = [this](const std::string& name) {
        const MapNames& names = *editor_.script.names;
        for (const auto* list : {&names.scriptnames, &names.targetnames}) {
            for (const MapNames::Named& n : *list) {
                if (iequals(n.name, name) && editor_.on_show) return editor_.on_show(n.object);
            }
        }
    };
}

ScriptPanel::View ScriptPanel::view() const {
    if (hint_) return View::nodes; // lessons are about nodes
    const std::string& v = editor_.settings.script_view;
    return v == "text" ? View::text : v == "both" ? View::both : View::nodes;
}

void ScriptPanel::set_view(View view) {
    const char* names[] = {"nodes", "both", "text"};
    std::string& now = editor_.settings.script_view;
    if (now == names[static_cast<int>(view)]) return;
    now = names[static_cast<int>(view)];
    editor_.save_settings_soon();
    text_jump_ = true;
    if (view == View::text) text_view_.take_keys();
}

void ScriptPanel::follow_text(NodeId id) {
    const GraphNode* node = editor_.script.graph().find(id);
    if (!node) return;
    if (function_ != node->function) function_ = node->function, seen_version_ = 0, refresh();
    const auto in = hidden_.find(id);
    selected_ = {in == hidden_.end() ? id : in->second};
    text_selected_ = selected_;
    text_marked_ = 0;
    reveal_ = id;
}

void ScriptPanel::refresh() {
    ScriptSession& script = editor_.script;
    if (seen_map_ != editor_.document_version) {
        // Another map: nothing of the old one counts any more.
        seen_map_ = editor_.document_version;
        function_.clear();
        selected_.clear();
        frame_ = Frame::all;
        text_selected_.clear(), text_marked_ = 0, reveal_ = 0;
        result_.reset();
        tested_.reset();
        events_.clear();
        breaks_.clear();
        drag_ = Drag::none;
        pick_.reset();
        search_open_ = false;
    }
    const std::uint64_t checked = script.checked().version;
    if (seen_version_ == script.document().version() && seen_checked_ == checked) return;
    const bool names_changed = offers_.empty() || seen_version_ != script.document().version();
    seen_version_ = script.document().version();
    seen_checked_ = checked;
    const Graph& graph = script.graph();
    if (!function_.empty() && !graph.function(function_)) function_.clear(), frame_ = Frame::all;
    std::unordered_map<NodeId, int> problems;
    for (const GraphProblem& p : script.checked().problems) {
        if (p.node) problems[p.node] = std::max(problems.contains(p.node) ? problems[p.node] : 0, static_cast<int>(p.severity));
    }
    shown_.clear();
    shown_.reserve(graph.nodes.size());
    index_.clear();
    hidden_.clear();
    frames_.clear();
    std::unordered_map<NodeId, const GraphNode*> groups;
    for (const Graph::NodePtr& n : graph.nodes) if (n->kind == NodeKind::frame) groups.emplace(n->id, n.get());
    std::unordered_map<NodeId, std::pair<int, int>> held; // nodes in a group, and their worst problem
    if (!groups.empty()) for (const Graph::NodePtr& n : graph.nodes) {
        NodeId closed = 0;
        const auto worst = problems.find(n->id);
        for (auto up = groups.find(n->group); up != groups.end(); up = groups.find(up->second->group)) { // fit_groups keeps out rings
            if (up->second->closed) closed = up->first;
            auto& [count, problem] = held.try_emplace(up->first, 0, -1).first->second;
            count += n->kind != NodeKind::frame;
            if (worst != problems.end()) problem = std::max(problem, worst->second);
        }
        if (closed) hidden_.emplace(n->id, closed);
    }
    for (const Graph::NodePtr& n : graph.nodes) {
        if (!iequals(n->function, function_) || hidden_.contains(n->id)) continue;
        index_[n->id] = shown_.size();
        const auto p = problems.find(n->id);
        std::string missing;
        const auto look = [&](const ScriptArg& a, std::size_t i) {
            if (missing.empty() && !a.optional && a.type != ArgType::ignored && a.type != ArgType::word && (i >= n->args.size() || n->args[i].empty()) && !iequals(a.name, "tell them")) missing = "choose: " + a.name;
        };
        if (const ActionInfo* a = n->kind == NodeKind::action ? script.catalogue->action(n->name) : nullptr; a && !a->keys) {
            const ScriptForm& form = a->forms[a->form_of(n->args)];
            for (std::size_t i = 0; i < form.args.size(); ++i) look(form.args[i], i);
        } else if (const FlowNode* f = node_info(*n); f && n->name != "check") {
            for (std::size_t i = 0; i < f->settings.size(); ++i) look(f->settings[i], i);
        }
        shown_.push_back({n.get(), node_title(*n, *script.catalogue), n->kind == NodeKind::event ? (n->args.empty() ? "" : n->args[0]) : node_summary(*n, *script.catalogue), std::move(missing), node_size(*n), node_color(*n, *script.catalogue), input_count(*n), output_count(*n), p == problems.end() ? -1 : p->second});
        if (n->kind != NodeKind::frame) continue;
        frames_.push_back(shown_.size() - 1);
        if (const auto h = held.find(n->id); h != held.end()) {
            shown_.back().count = h->second.first;
            if (n->closed) shown_.back().problem = std::max(shown_.back().problem, h->second.second);
        }
    }
    std::stable_sort(frames_.begin(), frames_.end(), [&](std::size_t a, std::size_t b) { return shown_[a].size.w * shown_[a].size.h > shown_[b].size.w * shown_[b].size.h; });
    loose_.clear();
    for (const Shown& s : shown_) {
        for (int i = 0; i < s.outputs; ++i) loose_.insert({s.node->id, i});
    }
    for (const GraphWire& w : graph.wires) loose_.erase({w.from, w.pin});
    std::erase_if(selected_, [&](NodeId id) { return !index_.contains(id); });
    if (!script.document().previewing() && told_version_ != seen_version_) told_ = told_events(graph), told_version_ = seen_version_;
    if (names_changed && !script.document().previewing()) offers_.clear();
}

void ScriptPanel::update() {
    if (pick_) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            pick_.reset();
            if (on_open) on_open();
        } else if (editor_.selection_version != pick_->selection && !editor_.selection().empty()) {
            const Pick pick = *pick_;
            pick_.reset();
            const ObjectId id = editor_.whole(editor_.selection()[0]);
            const auto at = editor_.document().locate(id);
            if (!at.found() || at.is_primitive() || at.entity == 0) {
                editor_.report(Severity::error, "A plain brush has no name. Right-click it, choose \"Make it a...\", and then pick it.");
            } else {
                const Entity& entity = editor_.document().content().entities[at.entity];
                const char* key = pick.type == ArgType::scriptname ? "scriptname" : "targetname";
                std::string name;
                if (const std::string* has = entity.find(key)) name = *has;
                if (name.empty()) {
                    name = new_entity_name(entity, key);
                    editor_.edit("Name it for the script", [&](MapEdit& e) { return e.set_key(id, key, name); });
                }
                if (const GraphNode* node = editor_.script.graph().find(pick.node); node && node->kind == NodeKind::event && pick.type == ArgType::scriptname) {
                    editor_.script.edit("Choose whose script", [&](Graph& g) { g.change(pick.node)->block = name, g.change(pick.node)->copy = 0; return Status{}; });
                } else set_arg(pick.node, pick.place, name);
            }
            if (on_open) on_open();
        }
    }
    if (test_later_ && !editor_.script.checking() && editor_.script.checked().version == editor_.script.document().version()) test_later_ = false, run_test();
    if (test_due_ && !test_job_) run_test();
    if (tested_once_ && !test_job_ && tested_ != editor_.script.checked_ptr()) test_due_ = false, run_test();
}

std::string ScriptPanel::new_entity_name(const Entity& entity, const char* key) const {
    std::string base(entity.classname());
    if (const std::string* other = entity.find(std::string_view(key) == "scriptname" ? "targetname" : "scriptname"); other && !other->empty()) return *other;
    for (const char* start : {"func_", "script_", "misc_", "trigger_", "team_", "target_", "info_"}) {
        if (base.starts_with(start) && base.size() > std::string_view(start).size()) base = base.substr(std::string_view(start).size());
    }
    std::set<std::string> taken;
    for (const Entity& e : editor_.document().content().entities) {
        if (const std::string* name = e.find(key)) taken.insert(ascii_lower(*name));
    }
    for (int i = 1;; ++i) {
        const std::string name = base + "_" + std::to_string(i);
        if (!taken.contains(ascii_lower(name))) return name;
    }
}

void ScriptPanel::add_script(ObjectId object) {
    refresh();
    const ObjectId id = editor_.whole(object);
    const auto at = editor_.document().locate(id);
    if (!at.found() || at.is_primitive() || at.entity == 0) {
        editor_.report(Severity::error, "Only things in the map can have a script, not plain brushes. Choose \"Make it a...\" first, such as a thing that a script moves.");
        return;
    }
    const Entity& entity = editor_.document().content().entities[at.entity];
    std::string name;
    if (const std::string* has = entity.find("scriptname")) name = *has;
    if (name.empty()) {
        name = new_entity_name(entity, "scriptname");
        if (!editor_.edit("Give it a script name", [&](MapEdit& e) { return e.set_key(id, "scriptname", name); })) return;
    }
    if (on_open) on_open();
    function_.clear();
    seen_version_ = 0;
    const Graph& graph = editor_.script.graph();
    float bottom = 0;
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->kind == NodeKind::event && iequals(n->block, name)) return show_node(n->id);
        bottom = std::max(bottom, n->y + node_size(*n).h);
    }
    Pending pending;
    pending.y = graph.nodes.empty() ? 0 : bottom + 90;
    pending.block = name;
    pending.events_only = true;
    pan_ = {pending.x - 60, pending.y - 60};
    frame_ = Frame::none;
    zoom_ = 1;
    open_pending(pending);
}

void ScriptPanel::show_node(NodeId id) {
    refresh();
    const GraphNode* node = editor_.script.graph().find(id);
    if (!node) return;
    if (function_ != node->function) function_ = node->function, seen_version_ = 0;
    if (hidden_.contains(id)) {
        // Out of its collapsed groups, the outer one first.
        editor_.script.edit("Expand group", [&](Graph& g) {
            std::vector<NodeId> up;
            for (const GraphNode* n = g.find(id); n && n->group; n = g.find(n->group)) up.push_back(n->group);
            for (std::size_t i = up.size(); i-- > 0;) set_group_open(g, up[i], true);
            return Status{};
        });
        refresh();
    }
    selected_ = {id};
    frame_ = Frame::selection;
    text_jump_ = true;
    if (on_open) on_open();
}

void ScriptPanel::set_arg(NodeId id, std::size_t place, const std::string& value) {
    editor_.script.edit("Change setting", [&](Graph& g) {
        GraphNode* node = g.change(id);
        if (!node) return Status{};
        if (node->args.size() <= place) node->args.resize(place + 1);
        node->args[place] = value;
        // Settings at the end that are empty would end the line for the game.
        while (!node->args.empty() && node->args.back().empty()) node->args.pop_back();
        return Status{};
    });
}

bool ScriptPanel::command(std::string_view id, bool only_ask) {
    ScriptSession& script = editor_.script;
    if (text_in_hand()) {
        if (id == "edit.group" || id == "edit.ungroup" || id == "view.frame" || id == "view.frame_all") return false;
        return text_view_.command(id, only_ask);
    }
    // A group stands for everything in it.
    const std::vector<NodeId> chosen = with_group_content(script.graph(), {selected_.begin(), selected_.end()});
    const auto run = [&](bool can, const auto& what) {
        if (can && !only_ask) what();
        return can;
    };
    const auto remove = [&](const char* label) {
        script.edit(label, [&](Graph& g) { remove_and_join(g, chosen); return Status{}; });
        selected_.clear();
    };
    const auto paste = [&](const std::string& text, ImVec2 at) {
        std::vector<NodeId> made;
        script.edit("Paste nodes", [&](Graph& g) -> Status {
            auto result = paste_nodes(g, text, at.x, at.y, function_);
            if (!result) return result.error();
            made = std::move(*result);
            return {};
        });
        selected_ = {made.begin(), made.end()};
        seen_version_ = 0;
    };
    if (id == "edit.undo") return run(script.document().history().can_undo(), [&] { editor_.undo_script(); });
    if (id == "edit.redo") return run(script.document().history().can_redo(), [&] { editor_.redo_script(); });
    if (id == "edit.delete") return run(!chosen.empty(), [&] { remove("Delete nodes"); });
    if (id == "edit.cut") return run(!chosen.empty(), [&] { ImGui::SetClipboardText(copy_nodes(script.graph(), chosen).c_str()); remove("Cut nodes"); });
    if (id == "edit.copy") return run(!chosen.empty(), [&] { ImGui::SetClipboardText(copy_nodes(script.graph(), chosen).c_str()); });
    if (id == "edit.paste") return run(true, [&] { const char* text = ImGui::GetClipboardText(); paste(text ? text : "", to_graph(ImGui::GetIO().MousePos)); });
    if (id == "edit.duplicate") return run(!chosen.empty(), [&] {
        float x = 1e9f, y = 1e9f;
        for (const NodeId n : chosen) x = std::min(x, script.graph().find(n)->x), y = std::min(y, script.graph().find(n)->y);
        paste(copy_nodes(script.graph(), chosen), {x + 40, y + 40});
    });
    if (id == "edit.select_all") return run(true, [&] { for (const Shown& s : shown_) selected_.insert(s.node->id); });
    if (id == "edit.deselect") return run(true, [&] { if (search_open_) search_open_ = false; else if (drag_ != Drag::none) script.document().drop_preview(), drag_ = Drag::none; else selected_.clear(); });
    if (id == "edit.group") return run(!chosen.empty(), [&] { group_selection(); });
    if (id == "edit.ungroup") return run(std::any_of(chosen.begin(), chosen.end(), [&](NodeId n) { return script.graph().find(n)->kind == NodeKind::frame; }), [&] {
        script.edit("Ungroup", [&](Graph& g) {
            for (const NodeId n : selected_) if (const GraphNode* f = g.find(n); f && f->kind == NodeKind::frame) ungroup(g, n);
            return Status{};
        });
    });
    if (id == "edit.replace") return run(true, [&] { find_focus_ = true; });
    if (id == "view.frame") return run(true, [&] { frame_ = selected_.empty() ? Frame::all : Frame::selection; });
    if (id == "view.frame_all") return run(true, [&] { frame_ = Frame::all; });
    return false;
}

// ---- Groups

void ScriptPanel::group_selection() {
    ScriptSession& script = editor_.script;
    std::vector<NodeId> list(selected_.begin(), selected_.end());
    if (list.empty()) return;
    const GraphNode* only = list.size() == 1 ? script.graph().find(list[0]) : nullptr;
    if (only && only->kind != NodeKind::frame) {
        if (only->group) {
            const GraphNode* in = script.graph().find(only->group);
            editor_.report(Severity::info, "This node is in the group \"" + (in ? in->text : std::string()) + "\" already. Select several nodes to make a smaller group of them.");
            return;
        }
        list = connected_nodes(script.graph(), only->id);
    }
    // The name of the thing says more than "Group".
    std::string name;
    for (const NodeId id : with_group_content(script.graph(), list)) {
        const GraphNode* n = script.graph().find(id);
        if (!n || n->kind != NodeKind::event) continue;
        if (name.empty()) name = n->block;
        else if (!iequals(name, n->block)) {
            name.clear();
            break;
        }
    }
    NodeId made = 0;
    script.edit("Group", [&](Graph& g) { made = add_group(g, list, name.empty() ? "Group" : name); return Status{}; });
    if (!made) return;
    refresh();
    selected_ = {made};
    name_focus_ = made;
}

void ScriptPanel::set_open(NodeId group, bool open) {
    editor_.script.edit(open ? "Expand group" : "Collapse group", [&](Graph& g) { set_group_open(g, group, open); return Status{}; });
}

void ScriptPanel::set_all_open(bool open) {
    editor_.script.edit(open ? "Expand all groups" : "Collapse all groups", [&](Graph& g) {
        std::vector<std::pair<std::size_t, NodeId>> all;
        for (const Graph::NodePtr& n : g.nodes) if (n->kind == NodeKind::frame && iequals(n->function, function_)) all.emplace_back(group_content(g, n->id).size(), n->id);
        std::sort(all.begin(), all.end()); // the inner ones first, and to open them last
        if (open) std::reverse(all.begin(), all.end());
        for (const auto& [count, id] : all) set_group_open(g, id, open);
        return Status{};
    });
}

void ScriptPanel::draw_frame_settings(const GraphNode& node) {
    ScriptSession& script = editor_.script;
    const float unit = ImGui::GetFontSize();
    const auto change = [&](const char* what, const std::function<void(GraphNode&)>& how) {
        script.edit(what, [&](Graph& g) { how(*g.change(node.id)); return Status{}; });
    };
    const auto it = index_.find(node.id);
    const int count = it == index_.end() ? 0 : shown_[it->second].count;
    ImGui::TextDisabled(count == 1 ? "1 node in it" : "%d nodes in it", count);
    if (count == 0) ImGui::TextWrapped("Drag nodes into it, or put it over them.");
    ImGui::SeparatorText("Name");
    std::string text = node.text;
    if (name_focus_ == node.id) ImGui::SetKeyboardFocusHere(), name_focus_ = 0;
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputText("##text", &text, ImGuiInputTextFlags_AutoSelectAll);
    if (ImGui::IsItemDeactivatedAfterEdit()) change("Rename group", [&](GraphNode& g) { g.text = text; });
    ImGui::Spacing();
    if (ImGui::Button(node.closed ? "Expand" : "Collapse")) set_open(node.id, node.closed);
    tooltip("A double click on its title does the same, and so does the small arrow in it.");
    ImGui::SameLine();
    if (ImGui::Button("Ungroup")) command("edit.ungroup", false);
    tooltip("Takes only the box away. The nodes in it stay.");
    ImGui::SeparatorText("Colour");
    for (std::size_t i = 0; i < std::size(group_colors); ++i) {
        GraphNode sample;
        sample.color = group_colors[i];
        if (i) ImGui::SameLine(0, unit * 0.3f);
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::ColorButton("##ready", group_color(sample), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {unit * 1.4f, unit * 1.4f})) change("Colour of the group", [&](GraphNode& g) { g.color = group_colors[i]; });
        ImGui::PopID();
    }
    ImVec4 color = group_color(node);
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, unit * 16));
    if (ImGui::ColorPicker3("##color", &color.x, ImGuiColorEditFlags_PickerHueWheel | ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoOptions)) {
        // One step of undo for the whole way of the mouse. draw() ends it.
        char hex[16];
        const auto part = [](float v) { return std::clamp(static_cast<int>(std::lround(v * 255)), 0, 255); };
        std::snprintf(hex, sizeof hex, "#%02x%02x%02x", static_cast<unsigned>(part(color.x)), static_cast<unsigned>(part(color.y)), static_cast<unsigned>(part(color.z)));
        Graph next = script.graph();
        if (GraphNode* n = next.change(node.id)) n->color = hex;
        script.document().preview(std::move(next));
        coloring_ = node.id;
    }
}

// ---- Adding nodes

void ScriptPanel::open_pending(Pending pending) {
    if (view() == View::text) set_view(View::both); // the search is on the canvas
    pending_ = std::move(pending);
    search_opening_ = search_open_ = true;
    search_.clear();
    searched_ = "\x01";
    search_row_ = 0;
}

// ---- What a lesson points at

void ScriptPanel::set_hint(std::optional<Hint> hint) {
    if (hint == hint_) return;
    hint_ = std::move(hint);
    hint_new_ = true, hint_at_ = {};
    searched_ = "\x01"; // its node comes first in the list
}

void ScriptPanel::frame_item() {
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    hint_at_ = {(a.x + b.x) / 2, (a.y + b.y) / 2};
    ImGui::GetWindowDrawList()->AddRect({a.x - 2, a.y - 2}, {b.x + 2, b.y + 2}, ImGui::GetColorU32(colors::selected), 4, 2.5f);
}

void ScriptPanel::point_at(ImDrawList* list, ImVec2 at, float radius, const char* text) {
    const ImU32 color = ImGui::GetColorU32(colors::selected);
    hint_at_ = at;
    list->AddCircle(at, radius, color, 0, 3);
    const ImVec2 size = ImGui::CalcTextSize(text), a{at.x + radius + 10, at.y - size.y / 2 - 4}, b{a.x + size.x + 14, a.y + size.y + 8};
    list->AddTriangleFilled({at.x + radius + 2, at.y}, {a.x + 1, at.y - 7}, {a.x + 1, at.y + 7}, color);
    list->AddRectFilled(a, b, color, 4);
    list->AddText({a.x + 7, a.y + 4}, IM_COL32(20, 20, 22, 255), text);
}

void ScriptPanel::draw_canvas_hint(ImDrawList* list, ImVec2 low, ImVec2 high) {
    using Do = LessonState::Do;
    if (!hint_ || search_open_ || drag_ == Drag::nodes) return;
    const auto at = index_.find(hint_->node);
    if (at == index_.end()) {
        if (const auto in = hidden_.find(hint_->node); in != hidden_.end()) if (const auto box = index_.find(in->second); box != index_.end()) {
            const GraphNode& n = *shown_[box->second].node;
            point_at(list, to_screen(n.x + 13, n.y + header / 2), 9, "Expand this group");
        }
        return;
    }
    const Shown& s = shown_[at->second];
    const bool dot = hint_->what == Do::node || hint_->what == Do::connect;
    const ImVec2 place = dot ? output_place(s, std::min(hint_->pin, s.outputs - 1)) : to_screen(s.node->x + s.size.w / 2, s.node->y + header / 2);
    // Bring it into view, once.
    const auto hidden = [&](ImVec2 p) { return p.x < low.x + 10 || p.y < low.y + 10 || p.x > high.x - 90 || p.y > high.y - 14; };
    const auto other = hint_->what == Do::connect ? index_.find(hint_->target) : index_.end();
    if (std::exchange(hint_new_, false) && drag_ == Drag::none && (hidden(place) || (other != index_.end() && hidden(input_place(shown_[other->second], std::max(hint_->arg, 0)))))) {
        frame_ = Frame::all;
        return;
    }
    if (dot) point_at(list, place, std::max(8.0f, 11 * zoom_), hint_->what == Do::connect ? "Drag from here" : "Click this dot");
    if (hint_->what == Do::connect) {
        if (const auto to = index_.find(hint_->target); to != index_.end()) point_at(list, input_place(shown_[to->second], std::max(hint_->arg, 0)), std::max(8.0f, 11 * zoom_), "to here");
    }
    const bool wrong = hint_->what == Do::other;
    if (wrong || ((hint_->what == Do::setting || hint_->what == Do::whose) && !selected_.contains(hint_->node))) {
        const ImVec2 a = to_screen(s.node->x, s.node->y), b = to_screen(s.node->x + s.size.w, s.node->y + s.size.h);
        list->AddRect({a.x - 4, a.y - 4}, {b.x + 4, b.y + 4}, ImGui::GetColorU32(colors::selected), 6, 3);
        point_at(list, {b.x - 6, place.y}, 5, wrong ? "Delete this one" : "Click this node");
        hint_at_ = place;
    }
}

void ScriptPanel::draw_empty(ImVec2 low, ImVec2 high) {
    const float unit = ImGui::GetFontSize(), wide = std::min(unit * 17, high.x - low.x - unit);
    float y = std::max(low.y + unit * 0.5f, (low.y + high.y) / 2 - unit * 6.5f);
    const ImVec2 back = ImGui::GetCursorScreenPos();
    const auto put = [&](const char* text) {
        ImGui::SetCursorScreenPos({(low.x + high.x - ImGui::CalcTextSize(text).x) / 2, y});
        ImGui::TextDisabled("%s", text);
        y += ImGui::GetTextLineHeightWithSpacing() * 1.2f;
    };
    const auto button = [&](const char* text, const char* help) {
        ImGui::SetCursorScreenPos({(low.x + high.x - wide) / 2, y});
        const bool pressed = ImGui::Button(text, {wide, unit * 2.1f});
        tooltip(help);
        y += unit * 2.6f;
        return pressed;
    };
    put("A script says what happens in your map, and when.");
    if (on_learn && button("Learn it step by step", "Guided lessons on a small practice map. They show you where to click. Your map is not touched.")) on_learn();
    if (on_objective && button("Add a ready-made objective...", "Blow up a wall, steal documents, build a bridge and more, with the whole script.")) on_objective();
    if (const std::size_t ideas = editor_.script.checked().ideas.size(); ideas && button(("Ideas for this map (" + std::to_string(ideas) + ")").c_str(), "Whole scripts that fit the things in your map. One click adds one.")) open_ideas();
    if (button("Add the first event", "Choose when something should happen.")) {
        Pending p;
        p.events_only = true;
        pan_ = {-60, -60};
        open_pending(std::move(p));
    }
    put("You can also right-click a thing in the map, and choose \"Add script\".");
    ImGui::SetCursorScreenPos(back);
    ImGui::Dummy({0, 0});
}

void ScriptPanel::draw_health() {
    ScriptSession& script = editor_.script;
    const auto& problems = script.checked().problems;
    const GraphProblem* worst = nullptr;
    int count = 0;
    for (const GraphProblem& p : problems) {
        if (p.severity < Severity::warning) continue;
        ++count;
        if (!worst || p.severity > worst->severity) worst = &p;
    }
    if (script.graph().nodes.empty()) return;
    if (!worst) {
        ImGui::TextColored(colors::good, "%s", script.checking() ? "Checking the script..." : "No mistakes found in the script.");
        return;
    }
    const GraphProblem p = *worst;
    ImGui::PushID("health");
    if (p.node && ImGui::Button("Show")) show_node(p.node);
    if (p.node) ImGui::SameLine();
    const bool repaired = fix_button(p);
    if (!repaired) {
        if (!fix_label(p).empty() && !script.checking()) ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, color_of(p.severity));
        ImGui::TextWrapped("%s%s", p.message.c_str(), count > 1 ? (" (" + std::to_string(count - 1) + " more, see Problems)").c_str() : "");
        ImGui::PopStyleColor();
        if (!p.hint.empty()) tooltip(p.hint.c_str());
    }
    ImGui::PopID();
}

void ScriptPanel::open_search(const std::string& text) {
    refresh();
    const ImVec2 at = to_graph({origin_.x + size_.x * 0.35f, origin_.y + size_.y * 0.15f});
    open_pending({at.x, at.y, 0, 0, 0, {}, false});
    search_ = text;
}

void ScriptPanel::add_node(const NodeOffer& offer) { add_nodes({offer}); }

AssistPlace ScriptPanel::assist_place() const {
    AssistPlace place{&editor_.script.graph(), editor_.script.catalogue.get(), editor_.script.names.get(), pending_.from, pending_.block};
    if (place.block.empty()) {
        for (const NodeId id : selected_) {
            if (const GraphNode* n = place.graph->find(id); n && n->kind == NodeKind::event) place.block = n->block;
        }
    }
    return place;
}

void ScriptPanel::repair(const GraphProblem& problem) {
    const GraphProblem p = problem; // the list changes with the script
    NodeId at = 0;
    const bool done = editor_.script.edit("Repair script", [&](Graph& g) -> Status {
        const auto made = apply_fix(g, p);
        if (!made) return made.error();
        at = *made;
        return {};
    });
    if (done && at) refresh(), show_node(at);
}

void ScriptPanel::repair_everything() {
    ScriptSession& script = editor_.script;
    std::size_t done = 0;
    if (!script.edit("Repair all", [&](Graph& g) -> Status {
            const ScriptCheck with = script.check_with(script.names.get());
            const auto start = std::chrono::steady_clock::now();
            done = repair_all(g, [&](const Graph& now) {
                // In a very large script the rest waits for the next press.
                if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(400)) return std::vector<GraphProblem>();
                return check_graph(now, compile_graph(now, *script.catalogue, editor_.game()), with);
            });
            return {};
        }) || !done) return;
    seen_version_ = 0;
    editor_.report(Severity::info, done == 1 ? "Repaired one mistake." : "Repaired " + std::to_string(done) + " mistakes.");
}

void ScriptPanel::repair_all_button() {
    const auto& problems = editor_.script.checked().problems;
    const auto count = std::count_if(problems.begin(), problems.end(), fix_is_safe);
    if (count < 2 || editor_.script.checking()) return;
    if (ImGui::Button(("Repair all (" + std::to_string(count) + ")").c_str())) repair_everything();
    tooltip("Does every repair that takes nothing away, in one step that can be undone.");
}

void ScriptPanel::use_idea(const ScriptIdea& given) {
    const ScriptIdea idea = given; // the list changes with the script
    if (!idea.names.empty() && !editor_.edit("Name it for the script", [&](MapEdit& e) -> Status {
            for (const ScriptIdea::Name& n : idea.names) if (auto s = e.set_key(n.id, n.key, n.value); !s) return s;
            return {};
        })) return;
    function_.clear();
    NodeId first = 0;
    if (!editor_.script.edit("Add an idea", [&](Graph& g) -> Status {
            const auto made = add_idea(g, idea);
            if (!made) return made.error();
            if (!made->empty()) first = made->front();
            return {};
        })) return;
    seen_version_ = 0;
    refresh();
    if (first) show_node(first);
}

void ScriptPanel::draw_ideas() {
    const auto ideas = editor_.script.checked_ptr(); // stays while the list is drawn
    const float unit = ImGui::GetFontSize();
    if (on_recipes && ImGui::Button("Ready-made scripts...")) on_recipes(), ImGui::CloseCurrentPopup();
    tooltip("An alarm, a lift with two buttons, an ambush and more. You only say which things they are for.");
    ImGui::TextUnformatted("Whole scripts that fit the things in your map");
    if (ideas->ideas.empty()) ImGui::TextDisabled("Nothing more to suggest. Place doors, things to move, objectives or flags, and look again.");
    ImGui::PushTextWrapPos(unit * 30);
    for (std::size_t i = 0; i < ideas->ideas.size(); ++i) {
        const ScriptIdea& idea = ideas->ideas[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Separator();
        ImGui::BeginDisabled(editor_.script.checking());
        const bool add = ImGui::Button("Add", {unit * 4, 0});
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(idea.title.c_str());
        ImGui::TextDisabled("%s", idea.why.c_str());
        ImGui::EndGroup();
        ImGui::PopID();
        if (add) {
            use_idea(idea);
            break;
        }
    }
    ImGui::PopTextWrapPos();
}

// ---- The next node, before anybody asks for it

void ScriptPanel::find_ghost() {
    const std::uint64_t version = editor_.script.document().version();
    const NodeId id = selected_.size() == 1 ? *selected_.begin() : 0;
    if (ghost_for_ == std::pair{id, version}) return;
    ghost_for_ = {id, version};
    ghosts_.clear();
    ghost_ = 0;
    if (!id || !index_.contains(id) || editor_.script.document().previewing()) return;
    const Shown& s = shown_[index_[id]];
    if (s.node->kind != NodeKind::event && s.node->kind != NodeKind::action && s.node->kind != NodeKind::flow) return;
    for (int pin = 0; pin < s.outputs; ++pin) {
        if (!loose_.contains({id, pin})) continue;
        ghost_from_ = {id, pin};
        if (offers_.empty()) offers_ = node_offers(*editor_.script.catalogue, &editor_.script.graph()), searched_ = "\x01";
        const AssistPlace place{&editor_.script.graph(), editor_.script.catalogue.get(), editor_.script.names.get(), id, {}};
        for (const NodeOffer* o : usually_next(offers_, place, false)) {
            if (!o->in(editor_.game()) || o->never) continue;
            ghosts_.push_back(*o);
            fill_in(ghosts_.back(), place);
        }
        return;
    }
}

void ScriptPanel::take_ghost() {
    if (ghost_ >= ghosts_.size()) return;
    const NodeOffer offer = ghosts_[ghost_];
    const Shown& s = shown_[index_[ghost_from_.first]];
    Pending p;
    p.x = s.node->x + (s.size.w + 40) * static_cast<float>(ghost_from_.second), p.y = s.node->y + s.size.h + 22;
    p.from = ghost_from_.first, p.pin = ghost_from_.second;
    pending_ = p;
    add_nodes({offer});
    refresh();
    // The view follows, so that one can go on.
    if (selected_.size() == 1 && index_.contains(*selected_.begin())) {
        const Shown& made = shown_[index_[*selected_.begin()]];
        const float over = to_screen(0, made.node->y + made.size.h * 2 + 60).y - (origin_.y + size_.y);
        if (over > 0) pan_.y += over / zoom_;
    }
}

void ScriptPanel::draw_ghost(ImDrawList* list) {
    ghost_shown_ = false;
    if (hint_ || search_open_ || search_opening_ || drag_ != Drag::none || zoom_ < 0.55f || pick_) return;
    find_ghost();
    if (ghost_ >= ghosts_.size() || !index_.contains(ghost_from_.first)) return;
    const Shown& s = shown_[index_[ghost_from_.first]];
    const GraphNode node = ghosts_[ghost_].make();
    const float wide = node_size(node).w, high = 62, x = s.node->x + (s.size.w + 40) * static_cast<float>(ghost_from_.second), y = s.node->y + s.size.h + 22;
    for (const Shown& o : shown_) {
        if (!o.open_frame() && o.node->x < x + wide && x < o.node->x + o.size.w && o.node->y < y + high && y < o.node->y + o.size.h) return; // no room
    }
    const ImVec2 a = to_screen(x, y), b = to_screen(x + wide, y + high);
    if (b.x < origin_.x || a.x > origin_.x + size_.x || b.y < origin_.y || a.y > origin_.y + size_.y) return;
    ghost_low_ = a, ghost_high_ = b, ghost_shown_ = true;
    const bool over = ImGui::IsMouseHoveringRect(a, b);
    const ImU32 edge = ImGui::GetColorU32(over ? colors::selected : colors::accent), ink = IM_COL32(225, 230, 238, over ? 255 : 170), quiet = IM_COL32(160, 168, 180, over ? 255 : 150);
    list->AddRectFilled(a, b, IM_COL32(46, 52, 62, over ? 230 : 120), 5 * zoom_);
    list->AddRect(a, b, edge, 5 * zoom_, 0, over ? 2.0f : 1.0f);
    ImFont* font = ImGui::GetFont();
    const float size = ImGui::GetFontSize() * zoom_, small = size * 0.85f, left = a.x + 10 * zoom_;
    const ImVec4 clip{a.x, a.y, b.x - 4 * zoom_, b.y};
    list->AddText(font, size, {left, a.y + 5 * zoom_}, ink, node_title(node, *editor_.script.catalogue).c_str(), nullptr, 0, &clip);
    list->AddText(font, small, {left, a.y + 24 * zoom_}, quiet, node_summary(node, *editor_.script.catalogue).c_str(), nullptr, 0, &clip);
    const std::string help = "Tab adds it" + (ghosts_.size() > 1 ? ", Right shows another (" + std::to_string(ghost_ + 1) + " of " + std::to_string(ghosts_.size()) + ")" : std::string());
    list->AddText(font, small, {left, a.y + 42 * zoom_}, ImGui::GetColorU32(over ? colors::selected : colors::accent), help.c_str(), nullptr, 0, &clip);
}

bool ScriptPanel::fix_button(const GraphProblem& problem) {
    const std::string label = fix_label(problem);
    if (label.empty() || editor_.script.checking()) return false;
    if (!ImGui::SmallButton(label.c_str())) return false;
    repair(problem);
    return true;
}

void ScriptPanel::add_nodes(const std::vector<NodeOffer>& offers) {
    if (offers.empty()) return;
    const NodeOffer& offer = offers[0];
    if (offer.kind == NodeKind::frame && !selected_.empty()) {
        search_open_ = false;
        return group_selection();
    }
    Pending p = pending_;
    NodeId made = 0;
    const Graph& before = editor_.script.graph();
    if (!p.from || !before.next(p.from, p.pin)) {
        // Never on top of another node, where it would hide one: beside it.
        NodeSize size{0, 0};
        for (const NodeOffer& o : offers) {
            const NodeSize s = node_size(o.make());
            size.w = std::max(size.w, s.w), size.h += s.h + 22;
        }
        for (int turn = 0; turn < 50; ++turn) {
            const auto covers = std::find_if(before.nodes.begin(), before.nodes.end(), [&](const Graph::NodePtr& n) {
                const NodeSize s = node_size(*n);
                return (n->kind != NodeKind::frame || n->closed) && !hidden_.contains(n->id) && iequals(n->function, function_) && n->x < p.x + size.w && p.x < n->x + s.w && n->y < p.y + size.h - 22 && p.y < n->y + s.h;
            });
            if (covers == before.nodes.end()) break;
            p.x = (*covers)->x + node_size(**covers).w + 40;
        }
    }
    // It joins the group of the node before it, or the one that it is placed in.
    NodeId group = 0;
    if (const GraphNode* n = before.find(p.from ? p.from : p.to)) group = n->group;
    else for (const std::size_t i : frames_) {
        const Shown& f = shown_[i];
        if (f.open_frame() && p.x >= f.node->x && p.y >= f.node->y && p.x <= f.node->x + f.size.w && p.y <= f.node->y + f.size.h) group = f.node->id;
    }
    editor_.script.edit("Add node", [&](Graph& g) -> Status {
        GraphNode node = offer.make();
        node.function = function_, node.group = group;
        node.x = p.x, node.y = p.y;
        if (node.kind == NodeKind::event && !map_event(node.name)) {
            node.block = iequals(p.block, map_event_block) ? "" : p.block;
            if (node.block.empty()) {
                // The event it was drawn from, or the one that is selected, or the script of the match.
                for (const NodeId id : selected_) {
                    if (const GraphNode* n = before.find(id); n && n->kind == NodeKind::event && !map_event(n->name)) node.block = n->block;
                }
            }
            if (node.block.empty()) node.block = "game_manager";
        }
        const int inputs = input_count(node), outputs = output_count(node);
        made = g.add(std::move(node));
        NodeId last = made;
        float bottom = p.y + node_size(*g.find(made)).h;
        for (std::size_t i = 1; i < offers.size(); ++i) {
            GraphNode more = offers[i].make();
            more.function = function_, more.group = group;
            more.x = p.x, more.y = bottom + 22;
            bottom = more.y + node_size(more).h;
            const NodeId id = g.add(std::move(more));
            if (auto s = g.connect({last, id, 0, 0}); !s) return s;
            last = id;
        }
        const bool open_end = output_count(*g.find(last)) > 0;
        if (p.from && inputs > 0) {
            const NodeId after = g.next(p.from, p.pin);
            int after_pin = 0;
            for (const GraphWire& w : g.wires) {
                if (w.from == p.from && w.pin == p.pin) after_pin = w.to_pin;
            }
            if (auto s = g.connect({p.from, made, static_cast<std::uint8_t>(p.pin), 0}); !s) return s;
            // What came next still comes next.
            if (after && open_end) {
                if (auto s = g.connect({last, after, 0, static_cast<std::uint8_t>(after_pin)}); !s) return s;
                const float need = bottom + 22 - g.find(after)->y;
                if (need > 0 && need < 400 * static_cast<float>(offers.size())) {
                    for (const NodeId id : g.chain(after)) {
                        if (id < made && id != p.from) g.change(id)->y += need;
                    }
                }
            }
        } else if (p.to && outputs > 0) {
            if (auto s = g.connect({last, p.to, 0, static_cast<std::uint8_t>(p.pin)}); !s) return s;
        }
        return {};
    });
    if (made) selected_ = {made};
    seen_version_ = 0;
    search_open_ = false;
}

void ScriptPanel::draw_search() {
    // A list that opens while the window still comes to the front would close again.
    if (search_opening_ && focus_frames_ < 3 && ++search_waited_ < 20) return;
    search_waited_ = 0;
    if (search_opening_) {
        search_opening_ = false;
        ImGui::OpenPopup("##search");
        ImVec2 at = to_screen(pending_.x, pending_.y);
        at.x = std::clamp(at.x, origin_.x, std::max(origin_.x, origin_.x + size_.x - ImGui::GetFontSize() * 26));
        at.y = std::clamp(at.y, origin_.y, std::max(origin_.y, origin_.y + size_.y - ImGui::GetFontSize() * 14));
        ImGui::SetNextWindowPos(at);
    }
    const float unit = ImGui::GetFontSize();
    if (!ImGui::BeginPopup("##search")) {
        search_open_ = false;
        return;
    }
    if (offers_.empty()) {
        offers_ = node_offers(*editor_.script.catalogue, &editor_.script.graph());
        searched_ = "\x01";
    }
    if (searched_ != search_) {
        searched_ = search_;
        found_ = search_nodes(offers_, search_);
        const auto unfit = [&](const NodeOffer* o) {
            const bool event = o->kind == NodeKind::event;
            if (!o->in(editor_.game())) return true;
            if (o->never && search_.empty()) return true;
            if (event && (pending_.from || !function_.empty())) return true;
            if (pending_.events_only && !event) return true;
            if (pending_.to && (o->kind == NodeKind::comment || o->kind == NodeKind::frame)) return true;
            return o->kind == NodeKind::call && iequals(o->name, function_);
        };
        std::erase_if(found_, unfit);
        const AssistPlace place = assist_place();
        const bool events = pending_.events_only || (!pending_.from && !pending_.to && function_.empty());
        usual_.clear();
        if (search_.empty() && !pending_.to) usual_ = usually_next(offers_, place, events);
        std::erase_if(usual_, unfit);
        typed_ = pending_.to ? std::vector<NodeOffer>() : understand(offers_, search_, place);
        if (std::any_of(typed_.begin(), typed_.end(), [&](const NodeOffer& o) { return unfit(&o); })) typed_.clear();
        typed_text_.clear();
        for (const NodeOffer& o : typed_) {
            const GraphNode node = o.make();
            const std::string detail = node.kind == NodeKind::event ? (node.args.empty() ? "" : node.args[0]) : node_summary(node, *editor_.script.catalogue);
            typed_text_ += (typed_text_.empty() ? "" : "\n") + node_title(node, *editor_.script.catalogue) + (detail.empty() ? "" : "  " + detail);
        }
        if (hint_ && (hint_->what == LessonState::Do::node || hint_->what == LessonState::Do::event)) {
            const auto wanted = std::find_if(offers_.begin(), offers_.end(), [&](const NodeOffer& o) { return o.kind == hint_->kind && lesson_key(o.make(), *editor_.script.catalogue) == hint_->key; });
            if (wanted != offers_.end() && (search_.empty() || std::find(found_.begin(), found_.end(), &*wanted) != found_.end())) {
                std::erase(usual_, &*wanted);
                usual_.insert(usual_.begin(), &*wanted);
                typed_.clear(), typed_text_.clear();
            }
        }
        search_row_ = 0;
    }
    if (pending_.events_only) ImGui::TextDisabled("%s: when should something happen?", pending_.block.empty() ? "New event" : pending_.block.c_str());
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(unit * 26);
    const bool enter = ImGui::InputTextWithHint("##text", pending_.events_only ? "Such as: dynamite is planted" : "Such as: wait 2 s, then play a sound", &search_, ImGuiInputTextFlags_EnterReturnsTrue);
    const int extra = (typed_.empty() ? 0 : 1) + static_cast<int>(usual_.size()), rows = extra + static_cast<int>(found_.size());
    const int before = search_row_;
    if (rows > 0) {
        // Rows of closed groups are left out.
        const auto at = std::lower_bound(rows_.begin(), rows_.end(), search_row_);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) search_row_ = at != rows_.end() && at + 1 != rows_.end() ? *(at + 1) : search_row_;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) search_row_ = at != rows_.begin() && at != rows_.end() ? *(at - 1) : search_row_;
    }
    search_row_ = std::clamp(search_row_, 0, std::max(rows - 1, 0));
    rows_.clear();
    const bool taught = hint_ && !usual_.empty() && typed_.empty() && (hint_->what == LessonState::Do::node || hint_->what == LessonState::Do::event) && usual_[0]->kind == hint_->kind && lesson_key(usual_[0]->make(), *editor_.script.catalogue) == hint_->key;
    const NodeOffer* chosen = nullptr;
    bool all_typed = false;
    if (ImGui::BeginChild("##found", {unit * 26, unit * 17})) {
        std::string group;
        bool folded = false;
        for (int i = 0; i < rows; ++i) {
            if (i == 0 && !typed_.empty()) {
                rows_.push_back(0);
                ImGui::SeparatorText(typed_.size() > 1 ? "As you wrote it, in one go" : "As you wrote it");
                // The whole sentence.
                ImGui::PushStyleColor(ImGuiCol_Text, colors::good);
                if (ImGui::Selectable(typed_text_.c_str(), i == search_row_)) all_typed = true;
                ImGui::PopStyleColor();
                if (i == search_row_ && before != search_row_) ImGui::SetScrollHereY();
                tooltip((typed_text_ + "\n\nEnter adds it with these settings.").c_str());
                continue;
            }
            const bool usual = i < extra;
            const NodeOffer& o = usual ? *usual_[static_cast<std::size_t>(i - (typed_.empty() ? 0 : 1))] : *found_[static_cast<std::size_t>(i - extra)];
            const std::string part = taught && i == 0 ? "For this lesson" : usual ? "Often used here" : o.group;
            if ((search_.empty() || (taught && i < 2)) && part != group) {
                group = part;
                folded = false;
                if (usual || !search_.empty()) ImGui::SeparatorText(usual ? group.c_str() : "Others");
                else {
                    // Closed at first, so that the list can be taken in at a glance.
                    bool open = open_groups_.contains(group);
                    ImGui::SetNextItemOpen(open);
                    if (ImGui::CollapsingHeader(group.c_str()) != open) open = !open, open ? static_cast<void>(open_groups_.insert(group)) : static_cast<void>(open_groups_.erase(group));
                    folded = !open;
                }
            }
            if (folded) continue;
            rows_.push_back(i);
            ImGui::PushID(i);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable("##row", i == search_row_)) chosen = &o;
            if (i == search_row_ && before != search_row_) ImGui::SetScrollHereY();
            if (taught && i == 0) frame_item();
            std::string help = o.text + (o.original && o.legacy ? "" : o.original ? "\nOnly in the original game." : "\nOnly in ET: Legacy.");
            if (!o.example.empty()) help += "\n\n" + o.example;
            tooltip(help.c_str());
            ImDrawList* list = ImGui::GetWindowDrawList();
            list->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), o.title.c_str());
            const std::string name = o.kind == NodeKind::flow ? "" : o.kind == NodeKind::event && !o.args.empty() && o.name == "trigger" ? o.name + " " + o.args[0] : o.name;
            const float width = ImGui::CalcTextSize(name.c_str()).x, right = ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x;
            if (at.x + ImGui::CalcTextSize(o.title.c_str()).x + unit < right - width) list->AddText({right - width, at.y}, ImGui::GetColorU32(colors::quiet), name.c_str());
            ImGui::PopID();
        }
        if (rows == 0 && !search_.empty()) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextDisabled("Nothing fits. Try another word.");
            const std::vector<std::string> words = split_script_words(search_);
            if (!pending_.events_only && !words.empty() && ImGui::Button(("Add \"" + words[0] + "\" as it is").c_str())) {
                NodeOffer raw;
                raw.name = words[0];
                raw.args = {words.begin() + 1, words.end()};
                add_node(raw);
                ImGui::CloseCurrentPopup();
            }
            if (!pending_.events_only) tooltip("For actions of a mod that this editor does not know. They are written to the script unchanged.");
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndChild();
    if (enter && rows > 0) {
        const int i = search_row_ - (typed_.empty() ? 0 : 1);
        if (i < 0) all_typed = true;
        else chosen = i < static_cast<int>(usual_.size()) ? usual_[static_cast<std::size_t>(i)] : found_[static_cast<std::size_t>(search_row_ - extra)];
    }
    if (all_typed) {
        const std::vector<NodeOffer> steps = typed_;
        add_nodes(steps);
        ImGui::CloseCurrentPopup();
    } else if (chosen) {
        NodeOffer copy = *chosen;
        if (taught && chosen == usual_[0]) {
            // The lesson says itself what to set.
            if (pending_.block.empty()) pending_.block = hint_->block;
        } else fill_in(copy, assist_place());
        add_node(copy);
        ImGui::CloseCurrentPopup();
    }
    if (!search_open_) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ---- Canvas

ImVec2 ScriptPanel::output_place(const Shown& s, int pin) const {
    if (s.node->kind == NodeKind::reroute) return to_screen(s.node->x + s.size.w / 2, s.node->y + s.size.h);
    return to_screen(s.node->x + pin_first + pin_step * static_cast<float>(pin), s.node->y + s.size.h);
}

ImVec2 ScriptPanel::input_place(const Shown& s, int pin) const {
    if (s.node->kind == NodeKind::reroute) return to_screen(s.node->x + s.size.w / 2, s.node->y);
    return to_screen(s.node->x + pin_first + pin_step * 1.25f * static_cast<float>(pin), s.node->y);
}

const ScriptPanel::Shown* ScriptPanel::node_at(ImVec2 p) const {
    // The last one lies on top. Frames are below everything, and only their title counts.
    const Shown* frame = nullptr;
    float smallest = 1e30f;
    for (std::size_t i = shown_.size(); i-- > 0;) {
        const Shown& s = shown_[i];
        if (p.x < s.node->x || p.y < s.node->y || p.x > s.node->x + s.size.w || p.y > s.node->y + s.size.h) continue;
        if (!s.open_frame()) return &s;
        const bool corner = s.count == 0 && p.x > s.node->x + s.size.w - 16 && p.y > s.node->y + s.size.h - 16;
        if (s.size.w * s.size.h < smallest && (corner || p.y < s.node->y + header)) frame = &s, smallest = s.size.w * s.size.h;
    }
    return frame;
}

std::optional<std::pair<NodeId, int>> ScriptPanel::pin_at(ImVec2 p, bool output) const {
    const float reach = std::max(9.0f, 11 * zoom_);
    std::optional<std::pair<NodeId, int>> best;
    float nearest = reach;
    for (const Shown& s : shown_) {
        for (int i = 0; i < (output ? s.outputs : s.inputs); ++i) {
            const ImVec2 at = output ? output_place(s, i) : input_place(s, i);
            const float d = std::hypot(at.x - p.x, at.y - p.y);
            if (d < nearest) nearest = d, best = {s.node->id, i};
        }
    }
    return best;
}

const ScriptPanel::Shown* ScriptPanel::shown_for(NodeId id) const {
    if (const auto it = index_.find(id); it != index_.end()) return &shown_[it->second];
    const auto in = hidden_.find(id);
    if (in == hidden_.end()) return nullptr;
    const auto it = index_.find(in->second);
    return it == index_.end() ? nullptr : &shown_[it->second];
}

bool ScriptPanel::wire_ends(const GraphWire& w, ImVec2& a, ImVec2& b) const {
    const Shown *from = shown_for(w.from), *to = shown_for(w.to);
    if (!from || !to || (from == to && from->box())) return false;
    a = from->box() ? to_screen(from->node->x + pin_first, from->node->y + from->size.h) : output_place(*from, w.pin);
    b = to->box() ? to_screen(to->node->x + pin_first, to->node->y) : input_place(*to, w.to_pin);
    return true;
}

std::optional<GraphWire> ScriptPanel::wire_at(ImVec2 p) const {
    for (const GraphWire& w : editor_.script.graph().wires) {
        ImVec2 a, b;
        if (!wire_ends(w, a, b)) continue;
        const float bend = wire_bend(a, b, zoom_);
        if (p.x < std::min(a.x, b.x) - 6 || p.x > std::max(a.x, b.x) + 6 || p.y < std::min(a.y, b.y - bend) - 6 || p.y > std::max(b.y, a.y + bend) + 6) continue;
        ImVec2 last = a;
        for (int i = 1; i <= 16; ++i) {
            const ImVec2 next = on_wire(a, b, bend, static_cast<float>(i) / 16);
            const ImVec2 close = ImLineClosestPoint(last, next, p);
            if (std::hypot(close.x - p.x, close.y - p.y) < 5) return w;
            last = next;
        }
    }
    return std::nullopt;
}

ImVec2 ScriptPanel::node_place(NodeId id) const {
    const auto it = index_.find(id);
    return it == index_.end() ? ImVec2{-1, -1} : to_screen(shown_[it->second].node->x + shown_[it->second].size.w / 2, shown_[it->second].node->y + header / 2);
}

ImVec2 ScriptPanel::pin_place(NodeId id, int pin, bool output) const {
    const auto it = index_.find(id);
    return it == index_.end() ? ImVec2{-1, -1} : output ? output_place(shown_[it->second], pin) : input_place(shown_[it->second], pin);
}

ImVec2 ScriptPanel::empty_place() const {
    for (float y = 0.9f; y > 0.1f; y -= 0.1f) {
        for (float x = 0.9f; x > 0.1f; x -= 0.1f) {
            const ImVec2 at{origin_.x + size_.x * x, origin_.y + size_.y * y};
            if (ghost_shown_ && at.x > ghost_low_.x - 4 && at.x < ghost_high_.x + 4 && at.y > ghost_low_.y - 4 && at.y < ghost_high_.y + 4) continue;
            if (!node_at(to_graph(at)) && !wire_at(at) && !pin_at(at, true) && !pin_at(at, false)) return at;
        }
    }
    return middle();
}

void ScriptPanel::go_to(float x, float y, float w, float h) {
    zoom_ = std::clamp(std::min(size_.x / (w + 120), size_.y / (h + 120)), 0.08f, 1.0f);
    pan_ = {x + w / 2 - size_.x / zoom_ / 2, y + h / 2 - size_.y / zoom_ / 2};
}

void ScriptPanel::draw_links(ImDrawList* list, ImVec2 low, ImVec2 high) {
    // From a node that tells something, to the event that this starts.
    for (const auto& [from, to] : told_) {
        const Shown *a = shown_for(from), *b = shown_for(to);
        if (!a || !b || (a == b && a->box())) continue;
        const Shown &s = *a, &e = *b;
        const bool right = e.node->x >= s.node->x;
        const ImVec2 p = to_screen(s.node->x + (right ? s.size.w : 0), s.node->y + header / 2), q = to_screen(e.node->x + (right ? 0 : e.size.w), e.node->y + header / 2);
        const float bend = std::clamp(std::abs(q.x - p.x) * 0.5f, 30 * zoom_, 160 * zoom_) * (right ? 1.0f : -1.0f);
        if (std::max(p.x, q.x) < low.x || std::min(p.x, q.x) > high.x || std::max(p.y, q.y) < low.y || std::min(p.y, q.y) > high.y) continue;
        const bool on = selected_.contains(s.node->id) || selected_.contains(e.node->id);
        const ImU32 color = on ? IM_COL32(190, 140, 250, 255) : IM_COL32(150, 120, 210, 90);
        list->AddBezierCubic(p, {p.x + bend, p.y}, {q.x - bend, q.y}, q, color, on ? 2.2f : 1.4f, 20);
        const float tip = std::max(4.0f, 7 * zoom_) * (right ? -1.0f : 1.0f), half = std::abs(tip) * 0.6f;
        list->AddTriangleFilled(q, {q.x + tip, q.y - half}, {q.x + tip, q.y + half}, color);
    }
}

bool ScriptPanel::draw_overview(ImDrawList* list, ImVec2 low, ImVec2 high) {
    if (shown_.size() < 2 || shown_.size() > 4000 || size_.x < 420 || size_.y < 260) return on_overview_ = false;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (const Shown& s : shown_) x0 = std::min(x0, s.node->x), y0 = std::min(y0, s.node->y), x1 = std::max(x1, s.node->x + s.size.w), y1 = std::max(y1, s.node->y + s.size.h);
    const ImVec2 first = to_graph(low), last = to_graph(high);
    // Only when something is out of sight.
    if (!on_overview_ && x0 >= first.x && y0 >= first.y && x1 <= last.x && y1 <= last.y) return false;
    const float unit = ImGui::GetFontSize(), room = unit * 11, w = std::max(x1 - x0, 1.0f), h = std::max(y1 - y0, 1.0f), scale = std::min(room / w, room * 0.7f / h);
    const ImVec2 b{high.x - unit * 0.6f, high.y - unit * 0.6f}, a{b.x - w * scale - 8, b.y - h * scale - 8};
    list->AddRectFilled(a, b, IM_COL32(18, 20, 24, 215), 4);
    list->PushClipRect(a, b, true);
    const auto at = [&](float x, float y) { return ImVec2{a.x + 4 + (x - x0) * scale, a.y + 4 + (y - y0) * scale}; };
    for (const std::size_t i : frames_) {
        const Shown& s = shown_[i];
        list->AddRectFilled(at(s.node->x, s.node->y), at(s.node->x + s.size.w, s.node->y + s.size.h), with_alpha(group_color(*s.node), s.box() ? 1.0f : 0.35f));
    }
    for (const Shown& s : shown_) {
        if (s.node->kind == NodeKind::frame || s.node->kind == NodeKind::reroute) continue;
        const ImVec2 p = at(s.node->x, s.node->y), q = at(s.node->x + s.size.w, s.node->y + s.size.h);
        list->AddRectFilled(p, {std::max(q.x, p.x + 1.5f), std::max(q.y, p.y + 1.5f)}, selected_.contains(s.node->id) ? ImGui::GetColorU32(colors::selected) : s.color);
    }
    list->AddRect(at(first.x, first.y), at(last.x, last.y), IM_COL32(230, 235, 245, 220), 0, 1.5f);
    list->PopClipRect();
    list->AddRect(a, b, IM_COL32(80, 88, 100, 255), 4);
    const ImGuiIO& io = ImGui::GetIO();
    const bool over = io.MousePos.x >= a.x && io.MousePos.y >= a.y && io.MousePos.x <= b.x && io.MousePos.y <= b.y;
    if (over && drag_ == Drag::none && ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) on_overview_ = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) on_overview_ = false;
    if (on_overview_) pan_ = {x0 + (io.MousePos.x - a.x - 4) / scale - size_.x / zoom_ / 2, y0 + (io.MousePos.y - a.y - 4) / scale - size_.y / zoom_ / 2};
    return over || on_overview_;
}

void ScriptPanel::draw_nodes(ImDrawList* list, ImVec2 low, ImVec2 high) {
    ImFont* font = ImGui::GetFont();
    const float text = ImGui::GetStyle().FontSizeBase * zoom_, small = text * 0.86f;
    const bool readable = text > 4.5f;
    const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text), quiet = ImGui::GetColorU32(colors::quiet), chosen = ImGui::GetColorU32(colors::selected);
    const auto put = [&](ImVec2 at, float size, ImU32 color, const std::string& s, float room) {
        if (!readable || room <= 0) return;
        const ImVec4 clip{at.x, at.y, at.x + room, at.y + size * 1.4f};
        if (s.find('^') == std::string::npos) list->AddText(font, size, at, color, s.c_str(), s.c_str() + s.size(), 0, &clip);
        else draw_message(list, size, at, color, s, &clip);
    };
    // The node that the test run is at.
    std::set<NodeId> running, live; // the boxes of what is hidden too
    if (play) for (const auto& [id, when] : play->live().nodes) if (const auto in = hidden_.find(id); in != hidden_.end()) live.insert(in->second);
    if (result_ && tested_ && step_ < static_cast<int>(result_->steps.size())) {
        if (const NodeId now = tested_->compiled.node_at(result_->steps[static_cast<std::size_t>(step_)].place)) running.insert(hidden_.contains(now) ? hidden_.at(now) : now);
    }
    const auto draw_frame = [&](const Shown& s) {
        const ImVec2 a = to_screen(s.node->x, s.node->y), b = to_screen(s.node->x + s.size.w, s.node->y + s.size.h);
        if (b.x < low.x || b.y < low.y || a.x > high.x || a.y > high.y) return;
        const bool on = selected_.contains(s.node->id), closed = s.box();
        const ImVec4 color = group_color(*s.node);
        const float round = 6 * zoom_, top = a.y + header * zoom_, r = 5 * zoom_;
        // Dark letters on a light colour.
        const ImU32 letters = color.x * 0.299f + color.y * 0.587f + color.z * 0.114f > 0.6f ? IM_COL32(20, 22, 26, 255) : IM_COL32(245, 246, 248, 255);
        if (closed) {
            // The edge of a second sheet says that there is more below.
            list->AddRectFilled({a.x + 5 * zoom_, a.y + 5 * zoom_}, {b.x + 5 * zoom_, b.y + 5 * zoom_}, with_alpha({color.x * 0.5f, color.y * 0.5f, color.z * 0.5f, 1}, 1), round);
            list->AddRectFilled(a, b, IM_COL32(43, 47, 54, 255), round);
        }
        list->AddRectFilled(a, b, with_alpha(color, closed ? 0.3f : 0.12f), round);
        list->AddRectFilled(a, {b.x, top}, with_alpha(color, 0.95f), round, ImDrawFlags_RoundCornersTop);
        const ImU32 line = on ? chosen : closed && s.problem == static_cast<int>(Severity::error) ? ImGui::GetColorU32(colors::bad) : closed && s.problem == static_cast<int>(Severity::warning) ? ImGui::GetColorU32(colors::warning) : with_alpha(color, 0.9f);
        list->AddRect(a, b, line, round, on || (closed && s.problem >= static_cast<int>(Severity::warning)) ? 2.0f : 1.0f);
        if (!closed && s.count == 0) list->AddTriangleFilled({b.x - 12 * zoom_, b.y}, {b.x, b.y - 12 * zoom_}, b, with_alpha(color, 0.9f));
        const ImVec2 m{a.x + 13 * zoom_, (a.y + top) / 2};
        if (closed) list->AddTriangleFilled({m.x - r * 0.7f, m.y - r}, {m.x + r, m.y}, {m.x - r * 0.7f, m.y + r}, letters);
        else list->AddTriangleFilled({m.x - r, m.y - r * 0.7f}, {m.x + r, m.y - r * 0.7f}, {m.x, m.y + r}, letters);
        put({a.x + 24 * zoom_, a.y + 4 * zoom_}, text, letters, s.node->text, b.x - a.x - 28 * zoom_);
        if (!closed) return;
        put({a.x + 24 * zoom_, top + 5 * zoom_}, small, quiet, s.count == 1 ? "1 node" : std::to_string(s.count) + " nodes", b.x - a.x - 28 * zoom_);
        if (running.contains(s.node->id)) list->AddRect({a.x - 3, a.y - 3}, {b.x + 3, b.y + 3}, ImGui::GetColorU32(colors::good), round, 3);
        if (live.contains(s.node->id)) {
            const ImU32 lit = ImGui::GetColorU32(colors::accent);
            list->AddRect({a.x - 4, a.y - 4}, {b.x + 4, b.y + 4}, lit, round, 4);
            put({a.x, a.y - text * 1.3f}, text, lit, "Now in the game", b.x - a.x);
        }
    };
    for (const std::size_t i : frames_) if (!shown_[i].box()) draw_frame(shown_[i]);
    for (const GraphWire& w : editor_.script.graph().wires) {
        ImVec2 a, b;
        if (!wire_ends(w, a, b)) continue;
        const float bend = wire_bend(a, b, zoom_);
        if (std::max(a.x, b.x) < low.x || std::min(a.x, b.x) > high.x || std::max(a.y + bend, b.y) < low.y || std::min(a.y, b.y - bend) > high.y) continue;
        const bool on = selected_.contains(w.from) || selected_.contains(w.to);
        const ImU32 color = on ? IM_COL32(230, 160, 80, 255) : IM_COL32(150, 160, 175, 255);
        const float thick = std::max(1.0f, (on ? 2.6f : 2.0f) * zoom_);
        // Most wires go straight down. A line is much cheaper than a curve.
        if (std::abs(a.x - b.x) < 1 && b.y >= a.y) list->AddLine(a, b, color, thick);
        else list->AddBezierCubic(a, {a.x, a.y + bend}, {b.x, b.y - bend}, b, color, thick, 16);
    }
    draw_links(list, low, high);
    for (const std::size_t i : frames_) if (shown_[i].box()) draw_frame(shown_[i]);
    for (const Shown& s : shown_) {
        const GraphNode& n = *s.node;
        if (n.kind == NodeKind::frame) continue;
        const ImVec2 a = to_screen(n.x, n.y), b = to_screen(n.x + s.size.w, n.y + s.size.h);
        if (b.x < low.x || b.y < low.y - 12 || a.x > high.x || a.y > high.y + 12) continue;
        const bool on = selected_.contains(n.id);
        const float round = 5 * zoom_, edge = 8 * zoom_;
        if (n.kind == NodeKind::reroute) {
            list->AddCircleFilled({(a.x + b.x) / 2, (a.y + b.y) / 2}, 7 * zoom_, on ? chosen : IM_COL32(150, 160, 175, 255));
            continue;
        }
        if (n.kind == NodeKind::comment) {
            list->AddRectFilled(a, b, IM_COL32(88, 82, 44, 235), round);
            list->AddRect(a, b, on ? chosen : IM_COL32(140, 130, 70, 255), round, on ? 2.0f : 1.0f);
            list->AddTriangleFilled({b.x - 12 * zoom_, b.y}, {b.x, b.y - 12 * zoom_}, b, IM_COL32(170, 160, 90, 200));
            if (readable) {
                const ImVec4 clip{a.x, a.y, b.x, b.y};
                list->AddText(font, text, {a.x + edge, a.y + edge}, ink, n.text.c_str(), nullptr, b.x - a.x - edge * 2, &clip);
            }
            continue;
        }
        list->AddRectFilled(a, b, IM_COL32(43, 47, 54, 250), round);
        list->AddRectFilled(a, {b.x, a.y + header * zoom_}, s.color, round, ImDrawFlags_RoundCornersTop);
        if (running.contains(n.id)) list->AddRect({a.x - 3, a.y - 3}, {b.x + 3, b.y + 3}, ImGui::GetColorU32(colors::good), round, 3);
        if (play && play->live().nodes.contains(n.id)) {
            const ImU32 lit = ImGui::GetColorU32(colors::accent);
            list->AddRect({a.x - 4, a.y - 4}, {b.x + 4, b.y + 4}, lit, round, 4);
            put({a.x, a.y - text * 1.3f}, text, lit, "Now in the game", b.x - a.x);
        }
        const ImU32 line = on ? chosen : s.problem == static_cast<int>(Severity::error) ? ImGui::GetColorU32(colors::bad) : s.problem == static_cast<int>(Severity::warning) ? ImGui::GetColorU32(colors::warning) : IM_COL32(20, 22, 26, 255);
        list->AddRect(a, b, line, round, on || s.problem >= static_cast<int>(Severity::warning) ? 2.0f : 1.0f);
        if (!s.missing.empty() && n.kind != NodeKind::event) put({a.x + edge, b.y - 19 * zoom_}, small, ImGui::GetColorU32(colors::warning), s.missing, b.x - a.x - edge * 2);
        put({a.x + edge, a.y + 5 * zoom_}, text, IM_COL32(245, 246, 248, 255), s.title, b.x - a.x - edge * (breaks_.contains(n.id) ? 4 : 2));
        if (breaks_.contains(n.id)) list->AddCircleFilled({b.x - 12 * zoom_, a.y + header * zoom_ / 2}, 5 * zoom_, ImGui::GetColorU32(colors::bad));
        float y = a.y + (header + 4) * zoom_;
        const float room = b.x - a.x - edge * 2;
        if (n.kind == NodeKind::event) {
            put({a.x + edge, y}, small, IM_COL32(236, 170, 150, 255), n.block, room);
            y += 18 * zoom_;
        }
        if (n.kind == NodeKind::action && takes_keys(n.name)) {
            for (std::size_t i = 0; i < std::min<std::size_t>(n.args.size(), 12); i += 2) {
                put({a.x + edge, y}, small, ink, n.args[i] + "  " + (i + 1 < n.args.size() ? n.args[i + 1] : ""), room);
                y += 18 * zoom_;
            }
        } else if (!n.args.empty()) {
            if (s.missing.empty() || n.kind == NodeKind::event) put({a.x + edge, y}, small, ink, s.detail, room);
            y += 18 * zoom_;
        }
        if (!n.comments.empty() || !n.side_comment.empty()) put({a.x + edge, y}, small, IM_COL32(130, 160, 120, 255), n.comments.empty() ? n.side_comment : n.comments[0], room);
        const float r = std::max(2.0f, 5 * zoom_);
        const FlowNode* flow = n.kind == NodeKind::flow ? flow_node(n.name) : nullptr;
        for (int i = 0; i < s.inputs; ++i) {
            const ImVec2 at = input_place(s, i);
            list->AddCircleFilled(at, r, IM_COL32(190, 198, 210, 255), 12);
            if (s.inputs > 1 && flow) put({at.x + 7 * zoom_, at.y - 17 * zoom_}, small, quiet, input_name(n, i), 72 * zoom_);
        }
        for (int i = 0; i < s.outputs; ++i) {
            const ImVec2 at = output_place(s, i);
            if (zoom_ > 0.45f && !loose_.contains({n.id, i})) list->AddCircleFilled(at, r, IM_COL32(190, 198, 210, 255), 12);
            else if (zoom_ > 0.45f) {
                // Nothing comes next yet. A plus says that something can.
                const float wide = 8 * zoom_, arm = 4.2f * zoom_, thick = std::max(1.5f, 2 * zoom_), low_y = at.y + 5 * zoom_; // below the text
                list->AddCircleFilled({at.x, low_y}, wide, ImGui::GetColorU32(colors::accent), 16);
                list->AddLine({at.x - arm, low_y}, {at.x + arm, low_y}, IM_COL32(255, 255, 255, 255), thick);
                list->AddLine({at.x, low_y - arm}, {at.x, low_y + arm}, IM_COL32(255, 255, 255, 255), thick);
            } else list->AddCircleFilled(at, r, IM_COL32(190, 198, 210, 255), 12);
            if (s.outputs > 1) put({at.x - 12 * zoom_, at.y - 20 * zoom_}, small, quiet, output_name(n, i), 60 * zoom_);
        }
    }
}

void ScriptPanel::draw_canvas(ImVec2 size) {
    ScriptSession& script = editor_.script;
    const ImGuiIO& io = ImGui::GetIO();
    origin_ = ImGui::GetCursorScreenPos();
    size_ = {std::max(size.x, 50.0f), std::max(size.y, 50.0f)};
    const ImVec2 low = origin_, high{origin_.x + size_.x, origin_.y + size_.y};
    if (frame_ != Frame::none && size.x > 60 && size.y > 60) {
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const Shown& s : shown_) {
            if (frame_ == Frame::selection && !selected_.contains(s.node->id)) continue;
            x0 = std::min(x0, s.node->x), y0 = std::min(y0, s.node->y), x1 = std::max(x1, s.node->x + s.size.w), y1 = std::max(y1, s.node->y + s.size.h);
        }
        if (x1 >= x0) {
            const float zoom = zoom_;
            go_to(x0, y0, x1 - x0, y1 - y0);
            if (frame_ == Frame::all && zoom_ < 0.35f) {
                // Too much to read. Begin at the top left instead.
                zoom_ = 0.75f;
                pan_ = {x0 - 40, y0 - 40};
            } else if (frame_ == Frame::selection && zoom < 1 && zoom > 0.4f && zoom < zoom_) {
                go_to(x0, y0, size_.x / zoom - 120, 0);
                zoom_ = zoom;
                pan_ = {(x0 + x1) / 2 - size_.x / zoom_ / 2, (y0 + y1) / 2 - size_.y / zoom_ / 2};
            }
        }
        frame_ = Frame::none, reveal_ = 0;
    }
    if (reveal_ && size.x > 60) {
        // The text went there. The canvas moves only when the node is out of sight.
        if (const Shown* s = shown_for(reveal_)) {
            const ImVec2 a = to_screen(s->node->x, s->node->y), b = to_screen(s->node->x + s->size.w, s->node->y + s->size.h);
            if (a.x < low.x || a.y < low.y || b.x > high.x || b.y > high.y) {
                if (zoom_ < 0.4f) zoom_ = 0.7f;
                pan_ = {s->node->x + s->size.w / 2 - size_.x / zoom_ / 2, s->node->y + s->size.h / 2 - size_.y / zoom_ / 2};
            }
        }
        reveal_ = 0;
    }
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##canvas", size_, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered() && !over_overview_ && !on_overview_;
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const ImVec2 mouse = io.MousePos, at = to_graph(mouse);
    if (hovered && io.MouseWheel != 0) {
        zoom_ = std::clamp(zoom_ * std::pow(1.18f, io.MouseWheel), 0.08f, 2.0f);
        const ImVec2 now = to_graph(mouse);
        pan_.x += at.x - now.x, pan_.y += at.y - now.y;
    }
    if (ImGui::IsItemActivated()) ImGui::SetWindowFocus(), text_view_.let_go();

    ImDrawList* list = ImGui::GetWindowDrawList();
    list->PushClipRect(low, high, true);
    list->AddRectFilled(low, high, IM_COL32(28, 31, 36, 255));
    float step = 40 * zoom_;
    while (step < 18) step *= 4;
    for (float x = low.x - std::fmod(pan_.x * zoom_, step) - step; x < high.x; x += step) list->AddLine({x, low.y}, {x, high.y}, IM_COL32(40, 44, 50, 255));
    for (float y = low.y - std::fmod(pan_.y * zoom_, step) - step; y < high.y; y += step) list->AddLine({low.x, y}, {high.x, y}, IM_COL32(40, 44, 50, 255));

    // ---- Mouse
    const auto over = hovered && drag_ == Drag::none ? node_at(at) : nullptr;
    const auto output = hovered && drag_ == Drag::none ? pin_at(mouse, true) : std::nullopt;
    const auto input = hovered && drag_ == Drag::none && !output ? pin_at(mouse, false) : std::nullopt;
    const bool on_ghost = ghost_shown_ && hovered && drag_ == Drag::none && !output && !over && mouse.x >= ghost_low_.x && mouse.x <= ghost_high_.x && mouse.y >= ghost_low_.y && mouse.y <= ghost_high_.y;
    if (on_ghost && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::GetIO().MouseClickedCount[ImGuiMouseButton_Left] == 1) take_ghost();
    else if (on_ghost && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        // The second click of a double click belongs to the first.
    } else if (hovered && drag_ == Drag::none && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        drag_start_ = at;
        const auto cut = [&](const GraphWire& w) { script.edit("Disconnect", [&](Graph& g) { g.disconnect(w.from, w.pin); return Status{}; }); };
        if (output) {
            drag_ = Drag::wire;
            wire_node_ = output->first, wire_pin_ = output->second, wire_from_output_ = true;
        } else if (input) {
            drag_ = Drag::wire;
            wire_node_ = input->first, wire_pin_ = input->second, wire_from_output_ = false;
            const auto& wires = script.graph().wires;
            const auto w = std::find_if(wires.begin(), wires.end(), [&](const GraphWire& x) { return x.to == input->first && x.to_pin == input->second; });
            if (w != wires.end()) {
                // Takes the end of the wire off, to put it somewhere else.
                const GraphWire old = *w;
                wire_node_ = old.from, wire_pin_ = old.pin, wire_from_output_ = true;
                cut(old);
            }
        } else if (over) {
            const NodeId id = over->node->id;
            const bool arrow = over->node->kind == NodeKind::frame && at.x < over->node->x + 24 && at.y < over->node->y + header;
            const bool corner = ((over->open_frame() && over->count == 0) || over->node->kind == NodeKind::comment) && at.x > over->node->x + over->size.w - 16 && at.y > over->node->y + over->size.h - 16;
            if (arrow) {
                // The second click of a double click would turn it back.
                selected_ = {id};
                if (io.MouseClickedCount[ImGuiMouseButton_Left] == 1) set_open(id, over->node->closed);
            } else if (io.KeyShift || io.KeyCtrl) {
                if (!selected_.erase(id)) selected_.insert(id);
            } else if (!selected_.contains(id)) selected_ = {id};
            else pressed_ = id;
            if (!arrow && selected_.contains(id)) {
                drag_ = corner ? Drag::size : Drag::nodes;
                // A group takes along what is in it.
                const std::vector<NodeId> all = with_group_content(script.graph(), corner ? std::vector<NodeId>{id} : std::vector<NodeId>(selected_.begin(), selected_.end()));
                dragged_ = {all.begin(), all.end()};
            }
        } else {
            drag_ = Drag::box;
            if (!io.KeyShift && !io.KeyCtrl) selected_.clear();
        }
    }
    if (hovered && drag_ == Drag::none && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) drag_ = Drag::none;
    if (hovered && !on_ghost && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        const auto told = over ? std::find_if(told_.begin(), told_.end(), [&](const auto& t) { return t.first == over->node->id; }) : told_.end();
        if (told != told_.end()) {
            drag_ = Drag::none, pressed_ = 0;
            show_node(told->second);
        } else if (over && over->node->kind == NodeKind::call && script.graph().function(over->node->name)) {
            function_ = script.graph().function(over->node->name)->name;
            seen_version_ = 0, frame_ = Frame::all, drag_ = Drag::none;
        } else if (over && over->node->kind == NodeKind::frame) {
            drag_ = Drag::none, pressed_ = 0;
            if (at.x >= over->node->x + 24 || at.y >= over->node->y + header) set_open(over->node->id, over->node->closed);
        } else if (!over && !output && !input) {
            drag_ = Drag::none;
            if (const auto w = wire_at(mouse)) {
                script.edit("Add bend", [&](Graph& g) {
                    GraphNode bend;
                    bend.kind = NodeKind::reroute, bend.function = function_, bend.x = at.x - 8, bend.y = at.y - 8;
                    if (const GraphNode *from = g.find(w->from), *to = g.find(w->to); from && to && from->group == to->group) bend.group = from->group;
                    const NodeId id = g.add(std::move(bend));
                    if (auto s = g.connect({w->from, id, w->pin, 0}); !s) return s;
                    return g.connect({id, w->to, 0, w->to_pin});
                });
            } else open_pending({at.x, at.y, 0, 0, 0, {}, false});
        }
    }
    const float moved = std::hypot(at.x - drag_start_.x, at.y - drag_start_.y) * zoom_;
    if (hovered && drag_ == Drag::none && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        drag_ = Drag::pan;
        drag_start_ = mouse, drag_pan_ = pan_;
    }
    switch (drag_) {
    case Drag::pan: {
        pan_ = {drag_pan_.x - (mouse.x - drag_start_.x) / zoom_, drag_pan_.y - (mouse.y - drag_start_.y) / zoom_};
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) break;
        drag_ = Drag::none;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) && std::hypot(mouse.x - drag_start_.x, mouse.y - drag_start_.y) < 4) {
            const Shown* below = node_at(at);
            if (below && !selected_.contains(below->node->id)) selected_ = {below->node->id};
            menu_place_ = at;
            menu_wire_ = below ? std::nullopt : wire_at(mouse);
            if (!below) selected_.clear();
            menu_opening_ = true;
        }
        break;
    }
    case Drag::nodes:
    case Drag::size: {
        const bool resize = drag_ == Drag::size;
        const bool ends = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (moved > 3 || script.document().previewing()) {
            const float dx = std::round((at.x - drag_start_.x) / 10) * 10, dy = std::round((at.y - drag_start_.y) / 10) * 10;
            script.document().drop_preview();
            Graph next = script.graph();
            for (Graph::NodePtr& n : next.nodes) {
                if (!dragged_.contains(n->id)) continue;
                auto copy = std::make_shared<GraphNode>(*n);
                if (resize) copy->w = std::max(80.0f, copy->w + dx), copy->h = std::max(40.0f, copy->h + dy);
                else copy->x += dx, copy->y += dy;
                n = std::move(copy);
            }
            script.document().preview(std::move(next));
            pressed_ = 0;
        }
        if (ends) {
            if (script.document().previewing()) {
                Graph next = script.graph();
                drop_in_groups(next, {dragged_.begin(), dragged_.end()});
                script.document().preview(std::move(next));
                script.document().keep_preview(resize ? "Resize" : "Move nodes");
                script.changed();
            }
            if (pressed_) selected_ = {pressed_};
            pressed_ = 0;
            drag_ = Drag::none;
        }
        refresh();
        break;
    }
    case Drag::box: {
        const float x0 = std::min(at.x, drag_start_.x), x1 = std::max(at.x, drag_start_.x), y0 = std::min(at.y, drag_start_.y), y1 = std::max(at.y, drag_start_.y);
        if (moved > 3) {
            for (const Shown& s : shown_) {
                const bool inside = s.open_frame() ? s.node->x >= x0 && s.node->y >= y0 && s.node->x + s.size.w <= x1 && s.node->y + s.size.h <= y1 : s.node->x < x1 && s.node->y < y1 && s.node->x + s.size.w > x0 && s.node->y + s.size.h > y0;
                if (inside) selected_.insert(s.node->id);
                else if (!io.KeyShift && !io.KeyCtrl) selected_.erase(s.node->id);
            }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) drag_ = Drag::none;
        break;
    }
    case Drag::wire: {
        const auto from = index_.find(wire_node_);
        if (from == index_.end()) {
            drag_ = Drag::none;
            break;
        }
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) break;
        drag_ = Drag::none;
        auto target = pin_at(mouse, !wire_from_output_);
        if (!target) {
            // Anywhere on a node is good enough when it has only one place for it.
            if (const Shown* below = node_at(at); below && below->node->id != wire_node_ && (wire_from_output_ ? below->inputs : below->outputs) >= 1) target = {below->node->id, 0};
        }
        if (target) {
            const GraphWire wire = wire_from_output_ ? GraphWire{wire_node_, target->first, static_cast<std::uint8_t>(wire_pin_), static_cast<std::uint8_t>(target->second)} : GraphWire{target->first, wire_node_, static_cast<std::uint8_t>(target->second), static_cast<std::uint8_t>(wire_pin_)};
            script.edit("Connect", [&](Graph& g) { return g.connect(wire); });
        } else if (const Shown* below = node_at(at); below && below->box()) {
            editor_.report(Severity::info, "Expand the group first, to connect a node in it.");
        } else if (hovered || ImGui::IsMouseHoveringRect(low, high)) {
            Pending p;
            const bool click = moved < 6;
            const Shown& s = shown_[from->second];
            p.x = click ? s.node->x : at.x - pin_first, p.y = click ? (wire_from_output_ ? s.node->y + s.size.h + 22 : s.node->y - 90) : at.y;
            (wire_from_output_ ? p.from : p.to) = wire_node_;
            p.pin = wire_pin_;
            open_pending(std::move(p));
        }
        break;
    }
    case Drag::none: break;
    }

    draw_nodes(list, low, high);
    draw_ghost(list);
    over_overview_ = draw_overview(list, low, high);
    draw_canvas_hint(list, low, high);

    if (drag_ == Drag::wire) {
        const Shown& s = shown_[index_[wire_node_]];
        const ImVec2 a = wire_from_output_ ? output_place(s, wire_pin_) : mouse, b = wire_from_output_ ? mouse : input_place(s, wire_pin_);
        const float bend = wire_bend(a, b, zoom_);
        list->AddBezierCubic(a, {a.x, a.y + bend}, {b.x, b.y - bend}, b, ImGui::GetColorU32(colors::selected), 2.5f * std::max(zoom_, 0.6f));
    }
    if (drag_ == Drag::box) {
        const ImVec2 a = to_screen(drag_start_.x, drag_start_.y);
        list->AddRectFilled(a, mouse, IM_COL32(240, 150, 60, 30));
        list->AddRect(a, mouse, ImGui::GetColorU32(colors::selected));
    }
    if (drag_ == Drag::none && (output || input)) {
        const Shown& s = shown_[index_[output ? output->first : input->first]];
        list->AddCircle(output ? output_place(s, output->second) : input_place(s, input->second), std::max(6.0f, 9 * zoom_), ImGui::GetColorU32(colors::selected), 0, 2);
    }
    if (over && !output && !input && drag_ == Drag::none && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        std::string tip;
        for (const GraphProblem& p : script.checked().problems) {
            if (p.node == over->node->id || (over->box() && hidden_.contains(p.node) && hidden_.at(p.node) == over->node->id)) tip += p.message + (p.hint.empty() ? "" : " " + p.hint) + "\n";
        }
        if (!tip.empty()) tip.pop_back();
        if (tip.empty() && over->node->kind == NodeKind::action) {
            if (const ActionInfo* a = script.catalogue->action(over->node->name)) tip = over->node->name + ": " + a->text;
        }
        if (!tip.empty()) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
            ImGui::TextUnformatted(tip.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
    if (shown_.empty() && !search_open_ && !search_opening_ && !hint_ && function_.empty()) draw_empty(low, high);
    list->PopClipRect();
    // Tab takes the node that is shown as the next one, and Right shows another.
    const bool keys = focused_ && !io.WantTextInput && !search_open_ && drag_ == Drag::none && ghost_shown_;
    if (keys && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) ghost_ = (ghost_ + 1) % ghosts_.size();
    if (keys && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) ghost_ = (ghost_ + ghosts_.size() - 1) % ghosts_.size();
    if (keys && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) take_ghost();
    else
    // Space or Tab adds a node under the mouse, after the one that is selected.
    if (focused_ && hovered && !io.WantTextInput && !search_open_ && drag_ == Drag::none && (ImGui::IsKeyPressed(ImGuiKey_Space, false) || ImGui::IsKeyPressed(ImGuiKey_Tab, false))) {
        Pending p{at.x, at.y, 0, 0, 0, {}, false};
        if (selected_.size() == 1) {
            const Shown& s = shown_[index_[*selected_.begin()]];
            if (s.outputs > 0) p = {s.node->x, s.node->y + s.size.h + 22, s.node->id, 0, 0, {}, false};
        }
        open_pending(std::move(p));
    }
    draw_canvas_menu();
    draw_search();
}

void ScriptPanel::draw_canvas_menu() {
    ScriptSession& script = editor_.script;
    if (menu_opening_) {
        menu_opening_ = false;
        ImGui::OpenPopup("##menu");
    }
    if (!ImGui::BeginPopup("##menu")) return;
    if (ImGui::MenuItem("Add node...", "Space")) {
        Pending p{menu_place_.x, menu_place_.y, 0, 0, 0, {}, false};
        if (menu_wire_) p.from = menu_wire_->from, p.pin = menu_wire_->pin;
        ImGui::CloseCurrentPopup();
        open_pending(std::move(p));
    }
    if (menu_wire_ && ImGui::MenuItem("Cut this wire")) script.edit("Disconnect", [&](Graph& g) { g.disconnect(menu_wire_->from, menu_wire_->pin); return Status{}; });
    if (selected_.size() == 1 && on_lesson) {
        if (const GraphNode* n = script.graph().find(*selected_.begin()); n && on_lesson(*n, true) && ImGui::MenuItem("Learn this node")) on_lesson(*n, false);
    }
    if (selected_.size() == 1 && on_manual) {
        if (const GraphNode* n = script.graph().find(*selected_.begin()); n && ImGui::MenuItem("Read about it in the manual", "F1")) on_manual(*n);
    }
    if (ImGui::MenuItem("Add note")) {
        script.edit("Add note", [&](Graph& g) {
            GraphNode n;
            n.kind = NodeKind::comment, n.name = "comment", n.function = function_, n.text = "Note", n.x = menu_place_.x, n.y = menu_place_.y, n.w = 220, n.h = 90;
            selected_ = {g.add(std::move(n))};
            return Status{};
        });
    }
    const bool some = !selected_.empty();
    if (some) {
        ImGui::Separator();
        if (ImGui::MenuItem("Copy", "Ctrl+C")) command("edit.copy", false);
        if (ImGui::MenuItem("Cut", "Ctrl+X")) command("edit.cut", false);
        if (ImGui::MenuItem("Duplicate", "Ctrl+D")) command("edit.duplicate", false);
        if (ImGui::MenuItem("Delete", "Del")) command("edit.delete", false);
        ImGui::Separator();
        const GraphNode* one = selected_.size() == 1 ? script.graph().find(*selected_.begin()) : nullptr;
        if (one && one->kind == NodeKind::frame) {
            if (ImGui::MenuItem(one->closed ? "Expand" : "Collapse")) set_open(one->id, one->closed);
        } else {
            if (ImGui::MenuItem("Group", "Ctrl+G")) command("edit.group", false);
            tooltip("A box with a name and a colour around them, that can be collapsed. One node alone takes along everything that is connected with it.");
        }
        if (command("edit.ungroup", true) && ImGui::MenuItem("Ungroup", "Ctrl+Shift+G")) command("edit.ungroup", false);
        const bool grouped = std::any_of(selected_.begin(), selected_.end(), [&](NodeId id) { const GraphNode* n = script.graph().find(id); return n && n->group; });
        if (grouped && ImGui::MenuItem("Take out of the group")) {
            script.edit("Take out of the group", [&](Graph& g) {
                std::map<NodeId, NodeId> to; // the group around the group
                for (const NodeId id : selected_) if (const GraphNode* n = g.find(id); n && n->group && !selected_.contains(n->group)) if (const GraphNode* f = g.find(n->group)) to[id] = f->group;
                for (const auto& [id, group] : to) g.change(id)->group = group;
                return Status{};
            });
        }
        if (ImGui::MenuItem("Make a function of them...")) dialog_ = "make", name_.clear();
        if (ImGui::MenuItem("Arrange")) {
            const std::vector<NodeId> list = with_group_content(script.graph(), {selected_.begin(), selected_.end()});
            script.edit("Arrange nodes", [&](Graph& g) { arrange(g, &list); return Status{}; });
        }
        const bool stop = std::all_of(selected_.begin(), selected_.end(), [&](NodeId id) { return breaks_.contains(id); });
        if (ImGui::MenuItem("Stop here in a test run", nullptr, stop)) {
            for (const NodeId id : selected_) stop ? static_cast<void>(breaks_.erase(id)) : static_cast<void>(breaks_.insert(id));
            test_due_ = tested_once_;
        }
    } else {
        if (ImGui::MenuItem("Paste", "Ctrl+V")) command("edit.paste", false);
        ImGui::Separator();
        if (ImGui::MenuItem("Show everything", "Home")) frame_ = Frame::all;
    }
    ImGui::EndPopup();
}

// ---- Settings of a node

bool ScriptPanel::choose_from(const char* id, std::string& value, const std::vector<std::pair<std::string, std::string>>& choices) {
    // A text field with a list to choose from. Everything can still be typed.
    ImGui::PushID(id);
    bool done = false;
    const float arrow = ImGui::GetFrameHeight();
    ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - arrow, arrow * 3));
    ImGui::InputText("##value", &value);
    done |= ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SameLine(0, 0);
    if (ImGui::ArrowButton("##list", ImGuiDir_Down)) {
        ImGui::OpenPopup("##choices");
        name_problem_.clear();
    }
    if (ImGui::BeginPopup("##choices")) {
        static std::string filter;
        if (ImGui::IsWindowAppearing()) filter.clear(), ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 22);
        ImGui::InputTextWithHint("##filter", "Search", &filter);
        const std::string wanted = ascii_lower(filter);
        std::vector<int> rows;
        for (std::size_t i = 0; i < choices.size(); ++i) {
            if (wanted.empty() || ascii_lower(choices[i].first + " " + choices[i].second).find(wanted) != std::string::npos) rows.push_back(static_cast<int>(i));
        }
        if (ImGui::BeginChild("##rows", {ImGui::GetFontSize() * 22, ImGui::GetFontSize() * 13})) {
            if (choices.empty()) ImGui::TextWrapped("There is nothing like this in the map yet.");
            ImGuiListClipper clip;
            clip.Begin(static_cast<int>(rows.size()));
            while (clip.Step()) {
                for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
                    const auto& [name, note] = choices[static_cast<std::size_t>(rows[static_cast<std::size_t>(r)])];
                    ImGui::PushID(r);
                    if (ImGui::Selectable(name.c_str(), name == value)) {
                        value = name;
                        done = true;
                        ImGui::CloseCurrentPopup();
                    }
                    if (!note.empty()) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("%s", note.c_str());
                    }
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return done;
}

bool ScriptPanel::field(const char* id, const ScriptArg& arg, std::string& value, const GraphNode& node, std::size_t place) {
    const MapNames& names = *editor_.script.names;
    const Graph& graph = editor_.script.graph();
    using Choices = std::vector<std::pair<std::string, std::string>>;
    const auto named = [](const std::vector<MapNames::Named>& list) {
        Choices out;
        for (const MapNames::Named& n : list) {
            if (out.empty() || out.back().first != n.name) out.emplace_back(n.name, n.classname);
        }
        return out;
    };
    const auto combo = [&](const Choices& choices) { // a fixed set, with words for people first
        const auto now = std::find_if(choices.begin(), choices.end(), [&](const auto& c) { return iequals(c.first, value); });
        bool done = false;
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo(id, now == choices.end() ? (value.empty() ? "choose" : value.c_str()) : now->second.c_str())) {
            for (const auto& [word, shown] : choices) {
                if (ImGui::Selectable(shown.c_str(), iequals(word, value))) value = word, done = true;
            }
            ImGui::EndCombo();
        }
        return done;
    };
    const auto with_pick = [&](const Choices& choices) {
        const float button = ImGui::CalcTextSize("Pick").x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
        ImGui::BeginGroup();
        ImGui::PushItemWidth(-button);
        ImGui::BeginChild(id, {ImGui::GetContentRegionAvail().x - button, ImGui::GetFrameHeight()}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
        const bool done = choose_from("##choose", value, choices);
        ImGui::EndChild();
        ImGui::PopItemWidth();
        ImGui::SameLine();
        ImGui::PushID(id);
        if (ImGui::Button("Pick")) {
            pick_ = Pick{node.id, place, arg.type, editor_.selection_version};
            if (on_pick) on_pick();
        }
        ImGui::PopID();
        tooltip("Then click the thing in the map. It gets a name if it has none.");
        ImGui::EndGroup();
        return done;
    };
    const auto files = [&](AssetKind kind) {
        Choices out;
        const std::string wanted;
        for (const AssetItem& a : *editor_.asset_list) {
            if (a.kind == kind) out.emplace_back(a.name, "");
        }
        return out;
    };
    const auto numbers = [&](bool shared, bool flow) {
        Choices out;
        for (const GraphVariable& v : graph.variables) {
            if (flow || v.owner.empty() == shared) out.emplace_back(v.name, v.owner.empty() ? "shared by all scripts" : "of " + v.owner);
        }
        return out;
    };
    // A number with a name begins with $ in the node. Nobody has to know that.
    const auto number_field = [&](const Choices& choices) {
        std::string shown = value.starts_with("$") ? value.substr(1) : value;
        if (!choose_from(id, shown, choices)) return false;
        value = graph.variable(shown) ? "$" + graph.variable(shown)->name : shown;
        return true;
    };
    switch (arg.type) {
    case ArgType::choice: {
        Choices choices;
        for (const std::string& w : arg.words) {
            if (node.kind != NodeKind::action || word_in(editor_.game(), node.name, w)) choices.emplace_back(w, value_words(&arg, w));
        }
        return combo(choices);
    }
    case ArgType::milliseconds: {
        // People think in seconds. The script gets milliseconds.
        std::string shown = value_words(&arg, value);
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText(id, &shown);
        tooltip("In seconds, such as 1.5. For milliseconds write ms behind the number, such as 250 ms.");
        if (!ImGui::IsItemDeactivatedAfterEdit()) return false;
        value = milliseconds_of(shown);
        return true;
    }
    case ArgType::team: return combo({{"0", "Axis"}, {"1", "Allies"}});
    case ArgType::boolean: return combo({{"0", "no"}, {"1", "yes"}});
    case ArgType::entity:
    case ArgType::marker: {
        Choices all = named(names.targetnames);
        // Only what works with this action.
        if (node.kind == NodeKind::action) std::erase_if(all, [&](const auto& c) { return unfit(*editor_.script.catalogue, names, node.name, c.first).has_value(); });
        return with_pick(all);
    }
    case ArgType::goal: return choose_from(id, value, named(names.objectives));
    case ArgType::scriptname: {
        Choices all{{"self", "this one"}};
        for (auto& c : named(names.scriptnames)) all.push_back(std::move(c));
        return with_pick(all);
    }
    case ArgType::spline: return with_pick(named(names.splines));
    case ArgType::spawnarea: return choose_from(id, value, named(names.spawn_areas));
    case ArgType::speaker: return choose_from(id, value, named(names.speakers));
    case ArgType::trigger: {
        // What the script that is told listens for.
        std::string who = node.kind == NodeKind::action && !node.args.empty() ? node.args[0] : "";
        std::set<std::string> self;
        if (iequals(who, "self")) {
            for (const Graph::NodePtr& n : graph.nodes) {
                if (n->kind != NodeKind::event) continue;
                const auto chain = graph.chain(n->id);
                if (std::find(chain.begin(), chain.end(), node.id) != chain.end()) self.insert(ascii_lower(n->block));
            }
        }
        std::set<std::string> found;
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->kind != NodeKind::event || !iequals(n->name, "trigger") || n->args.empty()) continue;
            if (node.kind == NodeKind::event || iequals(n->block, who) || self.contains(ascii_lower(n->block))) found.insert(n->args[0]);
        }
        Choices all;
        for (const std::string& f : found) all.emplace_back(f, "");
        return choose_from(id, value, all);
    }
    case ArgType::sound: return choose_from(id, value, ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ? files(AssetKind::sound) : Choices{}); // the list is long
    case ArgType::model: return choose_from(id, value, ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ? files(AssetKind::model) : Choices{});
    case ArgType::shader: return choose_from(id, value, ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ? files(AssetKind::shader) : Choices{});
    case ArgType::accum:
    case ArgType::globalaccum: return number_field(numbers(arg.type == ArgType::globalaccum, false));
    case ArgType::variable: {
        Choices all = numbers(false, true);
        all.emplace_back("cvar g_gametype", "setting of the server");
        return number_field(all);
    }
    case ArgType::message: {
        ImGui::BeginGroup();
        const bool changed = message_field(id, value);
        ImGui::EndGroup();
        return changed;
    }
    default: {
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText(id, &value);
        return ImGui::IsItemDeactivatedAfterEdit();
    }
    }
}

void ScriptPanel::draw_related(const GraphNode& node) {
    const Graph& graph = editor_.script.graph();
    NodeId go = 0;
    if (node.kind == NodeKind::event) {
        if (words_node_ != node.id || words_version_ != editor_.script.document().version()) {
            words_node_ = node.id, words_version_ = editor_.script.document().version();
            words_ = in_words(graph, node.id, *editor_.script.catalogue);
            started_by_.clear();
            for (const auto& [from, to] : told_) {
                if (to != node.id || started_by_.size() >= 20) continue;
                // The event that the other node stands in says more than the node.
                std::string name = "a function";
                for (const Graph::NodePtr& e : graph.nodes) {
                    if (e->kind != NodeKind::event) continue;
                    const auto chain = graph.chain(e->id);
                    if (std::find(chain.begin(), chain.end(), from) == chain.end()) continue;
                    name = e->block + ": " + node_title(*e, *editor_.script.catalogue) + (e->args.empty() ? "" : " (" + e->args[0] + ")");
                    break;
                }
                started_by_.emplace_back(from, std::move(name));
            }
        }
        if (!started_by_.empty()) ImGui::SeparatorText("Started by");
        for (const auto& [from, name] : started_by_) {
            ImGui::PushID(static_cast<int>(from));
            if (ImGui::Selectable(name.c_str())) go = from;
            ImGui::PopID();
        }
        if (ImGui::TreeNode("In words")) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(words_.c_str());
            ImGui::PopTextWrapPos();
            ImGui::TreePop();
        }
    } else {
        for (const auto& [from, to] : told_) {
            if (from != node.id) continue;
            ImGui::PushID(static_cast<int>(to));
            if (ImGui::Button("Go to the event it starts")) go = to;
            tooltip("A double click on the node does the same.");
            ImGui::PopID();
        }
    }
    if (go) show_node(go);
}

void ScriptPanel::draw_node_settings(const GraphNode& n) {
    ScriptSession& script = editor_.script;
    const ScriptCatalogue& catalogue = *script.catalogue;
    const GraphNode node = n; // an edit replaces the original
    const float unit = ImGui::GetFontSize();
    ImGui::PushID(static_cast<int>(node.id));
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(node_title(node, catalogue).c_str());
    if (node.kind == NodeKind::action || node.kind == NodeKind::event) ImGui::TextDisabled("%s", node.name.c_str());
    ImGui::PopTextWrapPos();
    using Do = LessonState::Do;
    const auto hinted_row = [&](const std::string& name) { return hint_ && hint_->node == node.id && (hint_->what == Do::setting || hint_->what == Do::whose) && hint_->setting == name; };
    const auto label = [&](const std::string& name, const std::string& help, bool needed = false) {
        ImGui::AlignTextToFramePadding();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (needed) ImGui::PushStyleColor(ImGuiCol_Text, colors::warning);
        ImGui::TextUnformatted(name.c_str());
        if (needed) ImGui::PopStyleColor();
        if (!help.empty() || needed) tooltip((needed ? "This is still empty. " + help : help).c_str());
        if (hinted_row(name)) {
            const ImVec2 end{at.x + ImGui::GetContentRegionAvail().x, at.y + ImGui::GetFrameHeight()};
            ImGui::GetWindowDrawList()->AddRect({at.x - 3, at.y - 2}, {end.x + 3, end.y + 2}, ImGui::GetColorU32(colors::selected), 4, 2.5f);
            hint_at_ = {at.x + unit * 6.5f + (end.x - at.x - unit * 6.5f) / 2, (at.y + end.y) / 2};
        }
        ImGui::SameLine(unit * 6.5f);
    };
    const auto change = [&](const char* what, const std::function<void(GraphNode&)>& how) {
        script.edit(what, [&](Graph& g) { how(*g.change(node.id)); return Status{}; });
    };
    const auto args_at = [&](std::size_t i) { return i < node.args.size() ? node.args[i] : std::string(); };

    if (node.kind == NodeKind::frame) {
        draw_frame_settings(node);
        ImGui::PopID();
        return;
    }
    if (node.kind == NodeKind::comment) {
        std::string text = node.text;
        ImGui::InputTextMultiline("##text", &text, {-FLT_MIN, unit * 9});
        if (ImGui::IsItemDeactivatedAfterEdit()) change("Change text", [&](GraphNode& g) { g.text = text; });
        ImGui::PopID();
        return;
    }
    if (node.kind == NodeKind::event) {
        if (const auto e = event_of(node); e && ImGui::Button("Try it")) {
            test_when_checked({*e});
            want_tab_ = 1;
        } else if (e) {
            tooltip("Lets this happen in a test run, and shows what your script does. Nothing here needs the game.");
            ImGui::SameLine();
        }
    }
    if (on_lesson && on_lesson(node, true)) {
        if (ImGui::Button("Learn this node")) on_lesson(node, false);
        tooltip("A short guided lesson about it, on a practice map.");
        ImGui::SameLine();
    }
    if (on_manual) {
        if (ImGui::Button("Manual")) on_manual(node);
        tooltip("Its page in the manual, with all settings, an example and what to look out for. F1 opens it as well.");
    } else ImGui::NewLine();
    ImGui::Spacing();
    if (node.kind == NodeKind::event && !map_event(node.name)) {
        label("Whose", "The script name of the thing in the map that this belongs to.");
        ScriptArg arg;
        arg.name = "whose", arg.type = ArgType::scriptname;
        std::string whose = node.block;
        if (field("##whose", arg, whose, node, 0) && whose != node.block) change("Choose whose script", [&](GraphNode& g) { g.block = whose, g.copy = 0; });
        if (const EventInfo* e = catalogue.event(node.name); e && e->has_param) {
            label(e->param.name, e->param.text);
            std::string value = node.args.empty() ? "" : node.args[0];
            for (std::size_t i = 1; i < node.args.size(); ++i) value += " " + node.args[i];
            if (field("##param", e->param, value, node, 0)) change("Change setting", [&](GraphNode& g) { g.args = value.empty() ? std::vector<std::string>{} : std::vector<std::string>{value}; });
            if (e->param.optional && !value.empty()) {
                if (ImGui::SmallButton("For all")) change("Change setting", [&](GraphNode& g) { g.args.clear(); });
                tooltip("Then it runs whatever the game sends along.");
            }
        }
    } else if (node.kind == NodeKind::flow || node.kind == NodeKind::event) {
        const FlowNode* f = node_info(node);
        const bool several = node.name == "check";
        const std::size_t count = !f ? 0 : several ? std::max<std::size_t>(4, 1 + (node.args.empty() ? 0 : (node.args.size() - 1) / 3) * 3) : f->settings.size();
        for (std::size_t i = 0; i < count; ++i) {
            const ScriptArg& s = f->settings[several && i > 0 ? 1 + (i - 1) % 3 : i];
            if (several && i % 3 == 1) ImGui::SeparatorText(i == 1 ? "First" : args_at(0) == "any" ? "or" : "and");
            std::string value = args_at(i);
            label(s.name, s.text, value.empty() && !s.optional && s.name != "tell them");
            if (field(("##f" + std::to_string(i)).c_str(), s, value, node, i)) set_arg(node.id, i, value);
        }
        if (several) {
            if (count < 25 && ImGui::Button("Compare one more")) change("Add comparison", [&](GraphNode& g) { g.args.resize(count); g.args.insert(g.args.end(), {g.args[count - 3], "==", "1"}); });
            if (count > 4) {
                ImGui::SameLine();
                if (ImGui::Button("Remove the last")) change("Remove comparison", [&](GraphNode& g) { g.args.resize(count - 3); });
            }
        }
        if ((node.name == "branch" || several || node.name == "switch" || node.name == "until" || node.name == "calc" || node.name == "compare" || node.name == "number_becomes") && script.graph().variables.empty()) {
            if (ImGui::Button("New number...")) dialog_ = "number", name_.clear();
            tooltip("A number with a name, that nodes can change and compare.");
        }
    } else if (node.kind == NodeKind::call) {
        if (const GraphFunction* f = script.graph().function(node.name)) {
            for (std::size_t i = 0; i < f->params.size(); ++i) {
                label(f->params[i], "Used inside of the function as $" + f->params[i] + ".");
                std::string value = args_at(i);
                ScriptArg arg;
                if (field(("##c" + std::to_string(i)).c_str(), arg, value, node, i)) set_arg(node.id, i, value);
            }
            if (ImGui::Button("Open the function")) function_ = f->name, seen_version_ = 0, frame_ = Frame::all;
        }
    } else if (node.kind == NodeKind::action) {
        const ActionInfo* a = catalogue.action(node.name);
        if (a && a->keys) {
            for (std::size_t i = 0; i < node.args.size(); i += 2) {
                std::string key = node.args[i], value = args_at(i + 1);
                ImGui::PushID(static_cast<int>(i));
                ImGui::SetNextItemWidth(unit * 6);
                ImGui::InputText("##key", &key);
                if (ImGui::IsItemDeactivatedAfterEdit()) change("Change key", [&](GraphNode& g) { g.args[i] = key; });
                ImGui::SameLine();
                // What the map or the game has, for the keys that need a name.
                std::vector<std::pair<std::string, std::string>> known;
                if (iequals(key, "classname") && editor_.catalogue) {
                    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
                        for (const auto& [name, c] : editor_.catalogue->classes()) {
                            if (c.in(editor_.game()) && !catalogue.is(ClassTrait::gone, name)) known.emplace_back(c.name, "");
                        }
                    }
                } else if (iequals(key, "targetname") || iequals(key, "target") || iequals(key, "scriptname")) {
                    for (const auto& thing : iequals(key, "scriptname") ? editor_.script.names->scriptnames : editor_.script.names->targetnames) {
                        if (known.empty() || known.back().first != thing.name) known.emplace_back(thing.name, thing.classname);
                    }
                }
                bool changed = false;
                if (!known.empty() || iequals(key, "classname")) {
                    ImGui::BeginChild("##known", {-unit * 2, ImGui::GetFrameHeight()}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
                    changed = choose_from("##value", value, known);
                    ImGui::EndChild();
                } else {
                    ImGui::SetNextItemWidth(-unit * 2);
                    ImGui::InputText("##value", &value);
                    changed = ImGui::IsItemDeactivatedAfterEdit();
                }
                if (changed) change("Change key", [&](GraphNode& g) { g.args.resize(std::max(g.args.size(), i + 2)); g.args[i + 1] = value; });
                ImGui::SameLine();
                if (ImGui::SmallButton("x")) change("Remove key", [&](GraphNode& g) { g.args.erase(g.args.begin() + static_cast<std::ptrdiff_t>(i), g.args.begin() + static_cast<std::ptrdiff_t>(std::min(g.args.size(), i + 2))); });
                ImGui::PopID();
            }
            if (ImGui::Button("Add key")) change("Add key", [&](GraphNode& g) { g.args.insert(g.args.end(), {"key", "0"}); });
            if (hint_ && hint_->node == node.id && hint_->what == Do::setting) frame_item();
        } else if (a) {
            // Another way to use the same action.
            const std::size_t form = a->form_of(node.args);
            if (a->forms.size() > 1) {
                label("What", "");
                const auto title = [&](std::size_t i) {
                    GraphNode as = node;
                    as.args.clear();
                    for (const ScriptArg& p : a->forms[i].args) as.args.push_back(p.type == ArgType::word && !p.words.empty() ? p.words[0] : p.preset);
                    if (!as.args.empty() && !node.args.empty()) as.args[0] = a->forms[i].args[0].type == ArgType::word ? as.args[0] : node.args[0];
                    return as;
                };
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##form", node_title(node, catalogue).c_str())) {
                    for (std::size_t i = 0; i < a->forms.size(); ++i) {
                        const GraphNode as = title(i);
                        ImGui::PushID(static_cast<int>(i));
                        if (ImGui::Selectable(node_title(as, catalogue).c_str(), i == form) && i != form) change("Change node", [&](GraphNode& g) {
                            // Keep what fits: the first setting and a last number.
                            std::vector<std::string> args = as.args;
                            if (args.size() == g.args.size() && !args.empty() && a->forms[i].args.back().type == a->forms[form].args.back().type) args.back() = g.args.back();
                            while (!args.empty() && args.back().empty()) args.pop_back();
                            g.args = args;
                        });
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }
            const ScriptForm& now = a->forms[form];
            for (std::size_t i = 0; i < now.args.size(); ++i) {
                if (now.args[i].type == ArgType::word) continue;
                std::string value = args_at(i);
                label(now.args[i].name, now.args[i].text, value.empty() && !now.args[i].optional);
                const bool rest = now.args[i].type == ArgType::rest || a->whole;
                if (rest) {
                    for (std::size_t k = i + 1; k < node.args.size(); ++k) value += " " + node.args[k];
                }
                if (field(("##a" + std::to_string(i)).c_str(), now.args[i], value, node, i)) {
                    if (rest) change("Change setting", [&](GraphNode& g) { g.args.resize(i); if (!value.empty()) g.args.push_back(value); });
                    else set_arg(node.id, i, value);
                }
                if (rest) break;
            }
            // Options, each a word that is there or not.
            const ReadArgs read = ScriptCatalogue::read_args(*a, node.args);
            for (const ScriptOption& o : a->options) {
                std::size_t at = SIZE_MAX, count = 0;
                for (const ReadArgs::Part& p : read.parts) {
                    if (p.option != &o) continue;
                    if (!p.arg) at = p.place;
                    ++count;
                }
                bool on = at != SIZE_MAX;
                ImGui::PushID(o.word.c_str());
                if (ImGui::Checkbox(o.text.c_str(), &on)) change("Change option", [&](GraphNode& g) {
                    if (at != SIZE_MAX) {
                        g.args.erase(g.args.begin() + static_cast<std::ptrdiff_t>(at), g.args.begin() + static_cast<std::ptrdiff_t>(std::min(at + count, g.args.size())));
                        return;
                    }
                    std::vector<std::string> words{o.word};
                    for (const ScriptArg& p : o.args) words.push_back(p.preset);
                    // In the order that the game wants.
                    std::size_t place = g.args.size();
                    for (const ReadArgs::Part& p : read.parts) {
                        if (p.option && !p.arg && p.option > &o) {
                            place = p.place;
                            break;
                        }
                    }
                    if (place == g.args.size()) {
                        for (std::size_t k = g.args.size(); k < now.args.size(); ++k) {
                            if (!now.args[k].optional) g.args.push_back(now.args[k].preset);
                        }
                        place = g.args.size();
                    }
                    g.args.insert(g.args.begin() + static_cast<std::ptrdiff_t>(place), words.begin(), words.end());
                });
                if (hint_ && hint_->option && hinted_row(o.text)) frame_item();
                if (on && at != SIZE_MAX) {
                    for (std::size_t k = 0; k < o.args.size(); ++k) {
                        label("  " + o.args[k].name, o.args[k].text);
                        std::string value = args_at(at + 1 + k);
                        if (field(("##o" + std::to_string(k)).c_str(), o.args[k], value, node, at + 1 + k)) set_arg(node.id, at + 1 + k, value);
                    }
                }
                ImGui::PopID();
            }
            for (const ReadArgs::Part& p : read.parts) {
                if (p.arg || p.option || p.place >= node.args.size() || a->whole) continue;
                ImGui::PushStyleColor(ImGuiCol_Text, colors::warning);
                ImGui::TextWrapped("The game ignores or refuses \"%s\".", node.args[p.place].c_str());
                ImGui::PopStyleColor();
                if (ImGui::SmallButton(("Remove##" + std::to_string(p.place)).c_str())) change("Change setting", [&](GraphNode& g) { g.args.erase(g.args.begin() + static_cast<std::ptrdiff_t>(p.place)); });
            }
        } else {
            ImGui::TextWrapped("This editor does not know this action. It is written to the script as it is.");
            GraphNode as = node;
            ScriptAction raw;
            raw.name = as.name, raw.args = as.args;
            std::string text = action_text(raw);
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputText("##raw", &text);
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                const std::vector<std::string> words = split_script_words(text);
                if (!words.empty()) change("Change action", [&](GraphNode& g) { g.name = words[0], g.args = {words.begin() + 1, words.end()}; });
            }
        }
        std::string comment = node.side_comment;
        label("Comment", "Goes into the script file at the end of the line.");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##comment", &comment);
        if (ImGui::IsItemDeactivatedAfterEdit()) change("Change comment", [&](GraphNode& g) {
            std::erase_if(comment, [](char c) { return c == '\n' || c == '\r'; });
            if (!comment.empty() && !comment.starts_with("//") && !comment.starts_with("/*")) comment = "// " + comment;
            g.side_comment = comment;
        });
    }
    for (const GraphProblem& p : script.checked().problems) {
        if (p.node != node.id) continue;
        ImGui::PushStyleColor(ImGuiCol_Text, color_of(p.severity));
        ImGui::TextWrapped("%s", p.message.c_str());
        ImGui::PopStyleColor();
        if (!p.hint.empty()) ImGui::TextWrapped("%s", p.hint.c_str());
        ImGui::PushID(&p);
        const bool repaired = fix_button(p);
        ImGui::PopID();
        if (repaired) break; // the list is another one now
    }
    draw_related(node);
    ImGui::Spacing();
    ImGui::Separator();
    std::string text, example;
    bool original = true, legacy = true;
    if (const EventInfo* e = node.kind == NodeKind::event ? catalogue.event(node.name) : nullptr) text = e->text, example = e->example, original = e->original, legacy = e->legacy;
    if (const ActionInfo* a = node.kind == NodeKind::action ? catalogue.action(node.name) : nullptr) text = a->text, example = a->example, original = a->original, legacy = a->legacy;
    if (const FlowNode* f = node_info(node)) text = f->text, example = f->example;
    ImGui::PushStyleColor(ImGuiCol_Text, colors::quiet);
    if (!text.empty()) ImGui::TextWrapped("%s", text.c_str());
    if (!example.empty()) ImGui::TextWrapped("For example:\n%s", example.c_str());
    if (original != legacy) ImGui::TextWrapped("%s", original ? "Only the original game has this." : "Only ET: Legacy has this.");
    else if (node.kind == NodeKind::action || node.kind == NodeKind::event) ImGui::TextWrapped("%s", original ? "Both games have this." : "");
    ImGui::PopStyleColor();
    ImGui::PopID();
}

void ScriptPanel::draw_settings() {
    if (selected_.size() == 1) {
        if (const auto it = index_.find(*selected_.begin()); it != index_.end()) return draw_node_settings(*shown_[it->second].node);
    }
    if (selected_.size() > 1) {
        ImGui::Text("%zu nodes", selected_.size());
        if (ImGui::Button("Group")) command("edit.group", false);
        tooltip("Puts a box around them, with a name and a colour. It can be collapsed.");
        ImGui::SameLine();
        if (ImGui::Button("Make a function of them...")) dialog_ = "make", name_.clear();
        return;
    }
    if (!function_.empty()) {
        const GraphFunction* f = editor_.script.graph().function(function_);
        if (!f) return;
        const GraphFunction now = *f;
        const auto change = [&](const std::function<void(GraphFunction&)>& how) {
            editor_.script.edit("Change function", [&](Graph& g) {
                for (GraphFunction& x : g.functions) {
                    if (iequals(x.name, now.name)) how(x);
                }
                return Status{};
            });
        };
        ImGui::Text("Function %s", now.name.c_str());
        std::string note = now.note;
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##note", "What it does", &note);
        if (ImGui::IsItemDeactivatedAfterEdit()) change([&](GraphFunction& x) { x.note = note; });
        ImGui::SeparatorText("Settings");
        for (std::size_t i = 0; i < now.params.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            std::string name = now.params[i];
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
            ImGui::InputText("##param", &name);
            if (ImGui::IsItemDeactivatedAfterEdit() && !name.empty()) change([&](GraphFunction& x) { x.params[i] = name; });
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) change([&](GraphFunction& x) { x.params.erase(x.params.begin() + static_cast<std::ptrdiff_t>(i)); });
            ImGui::PopID();
        }
        if (ImGui::Button("Add setting")) change([&](GraphFunction& x) { x.params.push_back("value" + std::to_string(x.params.size() + 1)); });
        ImGui::TextWrapped("Write $name in a node of this function to use a setting, or ${name} in the middle of a text.");
        return;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, colors::quiet);
    ImGui::TextWrapped("Each red node is an event. When it happens, the nodes below it run from top to bottom.");
    ImGui::Spacing();
    ImGui::TextWrapped("Double-click the empty canvas to add an event. Click the blue plus below a node to add what comes next.");
    ImGui::Spacing();
    ImGui::TextWrapped("Drag with the right mouse button to move around, and turn the wheel to zoom.");
    ImGui::PopStyleColor();
}

// ---- Left side

void ScriptPanel::find(const std::string& text) { find_ = text, find_focus_ = true; }

void ScriptPanel::draw_names(float width) {
    ScriptSession& script = editor_.script;
    const Graph& graph = script.graph();
    static_cast<void>(width);
    if (std::exchange(find_focus_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##find", "Find in the script", &find_);
    tooltip("Any words of a node: what it does, a name in it, a message or a note. Ctrl+F comes here.");
    if (!find_.empty()) {
        if (found_text_ != find_ || found_version_ != script.document().version()) found_text_ = find_, found_version_ = script.document().version(), found_nodes_ = find_nodes(graph, *script.catalogue, find_);
        ImGui::TextDisabled(found_nodes_.empty() ? "Nothing like this" : found_nodes_.size() == 1 ? "1 node" : found_nodes_.size() >= 200 ? "The first %zu nodes" : "%zu nodes", found_nodes_.size());
        const NodeId before = selected_.size() == 1 ? *selected_.begin() : 0;
        for (const FoundNode& f : found_nodes_) {
            ImGui::PushID(static_cast<int>(f.node));
            if (ImGui::Selectable("##found", f.node == before, 0, {0, ImGui::GetTextLineHeight() * 2})) show_node(f.node);
            const ImVec2 low = ImGui::GetItemRectMin();
            ImDrawList* list = ImGui::GetWindowDrawList();
            list->AddText({low.x + 2, low.y}, ImGui::GetColorU32(ImGuiCol_Text), f.title.c_str());
            list->AddText({low.x + 2, low.y + ImGui::GetTextLineHeight()}, ImGui::GetColorU32(ImGuiCol_TextDisabled), f.detail.c_str());
            ImGui::PopID();
        }
        if (ImGui::Button("Clear")) find_.clear();
        return;
    }
    ImGui::SeparatorText("Scripts");
    std::vector<std::pair<std::string, std::vector<const GraphNode*>>> blocks;
    std::unordered_map<std::string, std::size_t> known;
    for (const Graph::NodePtr& n : graph.nodes) {
        if (n->kind != NodeKind::event) continue;
        const auto [it, fresh] = known.try_emplace(block_key(n->block, n->copy), blocks.size());
        if (fresh) blocks.push_back({n->block, {}});
        blocks[it->second].second.push_back(n.get());
    }
    for (const auto& [name, events] : blocks) {
        ImGui::PushID(static_cast<int>(events[0]->id));
        const bool open = ImGui::TreeNodeEx("##block", ImGuiTreeNodeFlags_SpanAvailWidth | (blocks.size() < 12 ? ImGuiTreeNodeFlags_DefaultOpen : 0), "%s", name.empty() ? "(no name)" : name.c_str());
        if (ImGui::BeginPopupContextItem("##block")) {
            if (ImGui::MenuItem("Add event...")) {
                Pending p;
                float right = events[0]->x;
                for (const GraphNode* e : events) right = std::max(right, e->x + 330);
                p.x = right, p.y = events[0]->y, p.block = name, p.events_only = true;
                function_.clear();
                pan_ = {p.x - 60, p.y - 60};
                open_pending(std::move(p));
            }
            if (on_rename && !name.empty() && ImGui::MenuItem("Rename everywhere...")) on_rename(name);
            if (ImGui::MenuItem("Show in the map")) {
                for (const MapNames::Named& n : script.names->scriptnames) {
                    if (iequals(n.name, name) && editor_.on_show) {
                        editor_.on_show(n.object);
                        break;
                    }
                }
            }
            ImGui::EndPopup();
        }
        if (open) {
            for (const GraphNode* e : events) {
                ImGui::PushID(static_cast<int>(e->id));
                std::string text = node_title(*e, *script.catalogue);
                if (!e->args.empty() && !text.starts_with("When: ")) text = iequals(e->name, "trigger") ? e->args[0] : text + ": " + e->args[0];
                if (ImGui::Selectable(text.c_str(), selected_.contains(e->id))) show_node(e->id);
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    const bool add_event = ImGui::Button("Add event...");
    if (hint_ && hint_->what == LessonState::Do::event && !search_open_) frame_item();
    if (add_event) {
        float bottom = -90;
        for (const Graph::NodePtr& n : graph.nodes) bottom = std::max(bottom, n->y + node_size(*n).h);
        Pending p;
        p.y = bottom + 90, p.events_only = true;
        function_.clear();
        seen_version_ = 0;
        pan_ = {p.x - 60, p.y - 60};
        open_pending(std::move(p));
    }

    if (std::any_of(graph.nodes.begin(), graph.nodes.end(), [](const Graph::NodePtr& n) { return n->kind == NodeKind::frame; })) {
        ImGui::SeparatorText("Groups");
        NodeId go = 0;
        for (const Graph::NodePtr& n : graph.nodes) {
            if (n->kind != NodeKind::frame) continue;
            ImGui::PushID(static_cast<int>(n->id));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float tall = ImGui::GetTextLineHeight();
            if (ImGui::Selectable("##group", selected_.contains(n->id), 0, {0, tall})) go = n->id;
            ImGui::GetWindowDrawList()->AddRectFilled({at.x + 2, at.y + 2}, {at.x + tall - 2, at.y + tall - 2}, with_alpha(group_color(*n), 1), 3);
            ImGui::GetWindowDrawList()->AddText({at.x + tall + 4, at.y}, ImGui::GetColorU32(ImGuiCol_Text), n->text.c_str());
            ImGui::PopID();
        }
        if (go) show_node(go);
    }

    ImGui::SeparatorText("Numbers");
    const std::vector<GraphVariable> variables = graph.variables;
    const auto& given = script.checked().compiled.numbers;
    for (const GraphVariable& v : variables) {
        ImGui::PushID(v.name.c_str());
        if (ImGui::TreeNodeEx("##number", ImGuiTreeNodeFlags_SpanAvailWidth, "%s", v.name.c_str())) {
            const auto change = [&](const std::function<void(GraphVariable&)>& how) {
                script.edit("Change number", [&](Graph& g) {
                    for (GraphVariable& x : g.variables) {
                        if (iequals(x.name, v.name)) how(x);
                    }
                    return Status{};
                });
            };
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##owner", v.owner.empty() ? "shared by all scripts" : ("only " + v.owner).c_str())) {
                if (ImGui::Selectable("shared by all scripts", v.owner.empty())) change([&](GraphVariable& x) { x.owner.clear(); });
                std::set<std::string> owners;
                for (const auto& [name, events] : blocks) {
                    if (!name.empty() && owners.insert(ascii_lower(name)).second && ImGui::Selectable(name.c_str(), iequals(name, v.owner))) change([&, owner = name](GraphVariable& x) { x.owner = owner; });
                }
                ImGui::EndCombo();
            }
            int start = v.start;
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
            ImGui::InputInt("at the start", &start, 0);
            if (ImGui::IsItemDeactivatedAfterEdit()) change([&](GraphVariable& x) { x.start = start; });
            for (const auto& [name, place] : given) {
                if (iequals(name, v.name) && place >= 0) ImGui::TextDisabled("%s %d in the script", v.owner.empty() ? "globalaccum" : "accum", place);
            }
            if (ImGui::SmallButton("Delete")) {
                script.edit("Delete number", [&](Graph& g) { std::erase_if(g.variables, [&](const GraphVariable& x) { return iequals(x.name, v.name); }); return Status{}; });
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    if (ImGui::Button("New number...")) dialog_ = "number", name_.clear();
    tooltip("A number with a name. Nodes can add to it and compare it.");
    if (hint_ && hint_->what == LessonState::Do::number && dialog_.empty()) frame_item();
    if (!script.checked().compiled.numbers.empty() || !blocks.empty()) {
        ImGui::TextDisabled("%d shared ones left", script.checked().compiled.free_global);
        std::string help = "The game has a fixed count of numbers. Left for each script:";
        for (const auto& [name, left] : script.checked().compiled.free_accum) help += "\n" + name + ": " + std::to_string(left);
        tooltip(help.c_str());
    }

    ImGui::SeparatorText("Functions");
    if (!function_.empty() && ImGui::Button("Back to the script")) function_.clear(), seen_version_ = 0, frame_ = Frame::all;
    for (const GraphFunction& f : graph.functions) {
        if (ImGui::Selectable(f.name.c_str(), iequals(f.name, function_))) {
            function_ = f.name;
            seen_version_ = 0, frame_ = Frame::all;
            break;
        }
    }
    if (ImGui::Button("New function...")) dialog_ = "function", name_.clear();
    tooltip("Nodes that you can use in many places, with settings of their own.");
}

void ScriptPanel::draw_name_dialog() {
    if (!dialog_.empty() && !ImGui::IsPopupOpen("##name")) ImGui::OpenPopup("##name"), name_problem_.clear();
    if (!ImGui::BeginPopup("##name")) return;
    ScriptSession& script = editor_.script;
    ImGui::TextUnformatted(dialog_ == "number" ? "Name of the number" : "Name of the function");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("##text", &name_, ImGuiInputTextFlags_EnterReturnsTrue);
    const std::string bad = bad_name(script.graph(), name_);
    if (!bad.empty()) ImGui::TextDisabled("%s", bad.c_str());
    if (dialog_ == "number") {
        if (ImGui::IsWindowAppearing()) number_owner_.clear();
        std::set<std::string> owners;
        for (const Graph::NodePtr& n : script.graph().nodes) {
            if (n->kind == NodeKind::event && !n->block.empty() && !map_event(n->name)) owners.insert(ascii_lower(n->block));
        }
        for (const MapNames::Named& n : script.names->scriptnames) owners.insert(ascii_lower(n.name));
        if (ImGui::BeginCombo("who can use it", number_owner_.empty() ? "shared by all scripts" : ("only " + number_owner_).c_str())) {
            if (ImGui::Selectable("shared by all scripts", number_owner_.empty())) number_owner_.clear();
            for (const std::string& name : owners) {
                if (ImGui::Selectable(("only " + name).c_str(), name == number_owner_)) number_owner_ = name;
            }
            ImGui::EndCombo();
        }
    }
    ImGui::BeginDisabled(!bad.empty());
    const bool go = ImGui::Button("Create") || (enter && bad.empty());
    ImGui::EndDisabled();
    ImGui::SameLine();
    bool close = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (go) {
        close = true;
        if (dialog_ == "number") {
            const std::string what = selected_.size() == 1 ? "$" + name_ : "";
            script.edit("New number", [&](Graph& g) {
                g.variables.push_back({name_, number_owner_, 0, ""});
                // The If that asked for it.
                if (!what.empty()) {
                    if (const GraphNode* n = g.find(*selected_.begin()); n && n->kind == NodeKind::flow && n->name == "branch" && (n->args.empty() || n->args[0].empty())) {
                        GraphNode* c = g.change(n->id);
                        if (c->args.empty()) c->args.resize(1);
                        c->args[0] = what;
                    }
                }
                return Status{};
            });
        } else if (dialog_ == "function") {
            script.edit("New function", [&](Graph& g) {
                GraphNode entry;
                entry.kind = NodeKind::entry, entry.name = name_, entry.function = name_;
                g.add(std::move(entry));
                g.functions.push_back({name_, "", {}});
                return Status{};
            });
            function_ = name_, seen_version_ = 0, frame_ = Frame::all;
        } else {
            const std::vector<NodeId> list = with_group_content(script.graph(), {selected_.begin(), selected_.end()});
            NodeId made = 0;
            script.edit("Make function", [&](Graph& g) -> Status {
                const auto call = make_function(g, list, name_);
                if (!call) return call.error();
                made = *call;
                return {};
            });
            if (made) selected_ = {made};
        }
    }
    if (close) {
        dialog_.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// ---- The script as text

void ScriptPanel::draw_text(ImVec2 size) {
    ScriptSession& script = editor_.script;
    ScriptText& text = script.text;
    if (selected_ != text_selected_) text_jump_ = !selected_.empty(), text_marked_ = 0, text_selected_ = selected_;
    if (text_marked_ != script.document().version()) {
        text_marked_ = script.document().version();
        const std::vector<NodeId> all = with_group_content(script.graph(), {selected_.begin(), selected_.end()});
        text_view_.marked = {all.begin(), all.end()};
    }
    if (text.lines_known()) {
        if (text_view_.active() && followed_ != text.buffer.version()) {
            // The line at the caret may be a node now.
            const NodeId node = text.line_info(text.buffer.line_of(text.caret.at)).node;
            if (node && !text_view_.marked.contains(node)) follow_text(node);
            text_jump_ = false;
        } else if (text_jump_ && !selected_.empty() && !text_view_.active()) {
            for (std::size_t i = 0; i < text.buffer.lines(); ++i) {
                if (!text_view_.marked.contains(text.line_info(i).node)) continue;
                text_view_.go_to_line(i);
                break;
            }
        }
        followed_ = text.buffer.version();
        text_jump_ = false;
    }
    glow_.clear();
    if (play) {
        const auto now = std::chrono::steady_clock::now();
        for (const auto& [id, when] : play->live().nodes) glow_[id] = std::clamp(1 - std::chrono::duration<float>(now - when).count() / std::chrono::duration<float>(Play::glow).count(), 0.0f, 1.0f);
    }
    if (result_ && tested_ && step_ < static_cast<int>(result_->steps.size())) {
        if (const NodeId now = tested_->compiled.node_at(result_->steps[static_cast<std::size_t>(step_)].place)) glow_[now] = 1;
    }
    text_view_.glow = glow_.empty() ? nullptr : &glow_;
    text_view_.draw(size);
}

void ScriptPanel::draw_live() {
    const Play::Live& live = play->live();
    if (live.steps.empty()) return ImGui::TextDisabled("Waiting for the script in the game to do something.");
    ImGui::BeginChild("##live");
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(live.steps.size()));
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
            const TraceStep& s = live.steps[static_cast<std::size_t>(i)];
            ImGui::PushID(i);
            char time[32];
            std::snprintf(time, sizeof time, "%7.1f s", s.time / 1000.0);
            const std::string line = std::string(time) + "  " + s.name + (s.event ? s.handled ? "  event  " : "  nothing listens to  " : "      ") + s.text;
            if (!s.handled) ImGui::PushStyleColor(ImGuiCol_Text, colors::quiet);
            if (ImGui::Selectable(line.c_str()) && live.step_nodes[static_cast<std::size_t>(i)]) show_node(live.step_nodes[static_cast<std::size_t>(i)]);
            if (!s.handled) ImGui::PopStyleColor();
            ImGui::PopID();
        }
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - ImGui::GetFontSize()) ImGui::SetScrollHereY(1);
    ImGui::EndChild();
}

void ScriptPanel::draw_problems() {
    const std::vector<GraphProblem> problems = editor_.script.checked().problems;
    if (problems.empty()) ImGui::TextDisabled("%s", editor_.script.checking() ? "Checking..." : "No mistakes found.");
    repair_all_button();
    if (!ImGui::BeginChild("##list")) {
        ImGui::EndChild();
        return;
    }
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(problems.size()));
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
            const GraphProblem& p = problems[static_cast<std::size_t>(i)];
            ImGui::PushID(i);
            if (fix_button(p)) {
                ImGui::PopID();
                clip.End();
                ImGui::EndChild();
                return;
            }
            if (!fix_label(p).empty() && !editor_.script.checking()) ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Text, color_of(p.severity));
            const std::string text = (p.line ? "Line " + std::to_string(p.line) + ": " : "") + p.message + (p.hint.empty() ? "" : " " + p.hint);
            if (ImGui::Selectable(text.c_str()) && p.node) show_node(p.node);
            ImGui::PopStyleColor();
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
}

void ScriptPanel::test_run(std::vector<SimEvent> events) {
    events_ = std::move(events);
    step_ = 0, skip_ = 0;
    run_test();
}

void ScriptPanel::test_when_checked(std::vector<SimEvent> events) {
    events_ = std::move(events);
    step_ = 0, skip_ = 0;
    result_.reset();
    test_later_ = true;
}

void ScriptPanel::forget_test() {
    events_.clear();
    result_.reset();
    test_later_ = test_due_ = tested_once_ = false;
}

void ScriptPanel::run_test() {
    if (test_job_) {
        test_due_ = true;
        return;
    }
    test_due_ = false;
    tested_once_ = true;
    test_wanted_ = editor_.script.checked_ptr();
    struct Work {
        std::shared_ptr<const ScriptSession::Checked> script;
        std::shared_ptr<const ScriptCatalogue> catalogue;
        std::shared_ptr<const MapNames> names;
        SimOptions options;
        std::shared_ptr<SimResult> result = std::make_shared<SimResult>();
    };
    const auto work = std::make_shared<Work>();
    work->script = test_wanted_;
    work->catalogue = editor_.script.catalogue;
    work->names = editor_.script.names;
    work->options.with.catalogue = work->catalogue.get();
    work->options.with.game = editor_.game();
    work->options.with.map = work->names.get();
    work->options.events = events_;
    work->options.warmup = warmup_;
    work->options.seed = static_cast<std::uint32_t>(std::max(seed_, 1));
    work->options.skip_breaks = skip_;
    int last = 0;
    for (const SimEvent& e : events_) last = std::max(last, e.time);
    work->options.end = last + 60000;
    work->options.cvars = {{"g_gametype", 2}}; // objectives, as most servers have it
    const CompiledGraph& c = work->script->compiled;
    for (std::uint32_t b = 0; b < c.nodes.size(); ++b) {
        for (std::uint32_t h = 0; h < c.nodes[b].size(); ++h) {
            for (std::size_t a = 0; a < c.nodes[b][h].size(); ++a) {
                if (breaks_.contains(c.nodes[b][h][a])) work->options.breakpoints.push_back({b, h, std::max(static_cast<std::int32_t>(a) - 1, 0)});
            }
        }
    }
    test_job_ = editor_.jobs.submit("Test run", [this, work, &back = editor_.jobs](Job&) {
        *work->result = simulate_script(work->script->compiled.script, work->options);
        back.post_to_main([this, work] {
            test_job_.reset();
            result_ = work->result;
            tested_ = work->script;
            step_ = std::clamp(step_, 0, std::max(0, static_cast<int>(result_->steps.size()) - 1));
            if (result_->at_break) step_ = std::max(0, static_cast<int>(result_->steps.size()) - 1);
            scroll_step_ = true;
        });
    });
}

std::optional<SimEvent> ScriptPanel::event_of(const GraphNode& n) const {
    if (n.kind != NodeKind::event) return std::nullopt;
    if (map_event(n.name)) return SimEvent{1000, holder_name(n.id), "trigger", holder_trigger};
    SimEvent e{1000, n.block, n.name, n.args.empty() ? "" : n.args[0]};
    if (iequals(n.name, "pain")) e.param = std::to_string(std::max(0, std::atoi(e.param.c_str()) - 1)) + " " + e.param;
    return e;
}

const GraphNode* ScriptPanel::selected_node() const { return selected_.size() == 1 ? editor_.script.graph().find(*selected_.begin()) : nullptr; }

std::string ScriptPanel::plain_step(const SimStep& s) const { return tested_ ? step_words(s, tested_->graph, tested_->compiled, *editor_.script.catalogue) : std::string(); }

std::vector<std::string> ScriptPanel::plain_result() const {
    std::vector<std::string> out;
    if (!result_) return out;
    std::string last;
    for (const SimStep& s : result_->steps) {
        const std::string text = plain_step(s);
        // A node can be several actions in the script.
        if (text.empty() || text == last) continue;
        last = text;
        char time[32];
        std::snprintf(time, sizeof time, "%5.1f s  ", s.time / 1000.0);
        out.push_back(time + text);
    }
    return out;
}

void ScriptPanel::draw_test() {
    ScriptSession& script = editor_.script;
    const float unit = ImGui::GetFontSize();
    if (ImGui::Button(result_ ? "Run again" : "Run")) step_ = 0, skip_ = 0, run_test();
    tooltip("Starts the map and runs the script. Nothing here needs the game.");
    if (result_ && result_->at_break) {
        ImGui::SameLine();
        if (ImGui::Button("Go on")) ++skip_, run_test();
        tooltip("To the next node with a red dot.");
    }
    ImGui::SameLine();
    // What happens, and when.
    std::vector<std::pair<std::string, SimEvent>> choices;
    for (const Graph::NodePtr& n : script.graph().nodes) {
        const auto e = n->kind == NodeKind::event && !iequals(n->name, "spawn") ? event_of(*n) : std::nullopt;
        if (e) choices.emplace_back((map_event(n->name) ? "" : n->block + ": ") + node_title(*n, *script.catalogue) + (n->args.empty() || map_event(n->name) ? "" : " " + n->args[0]), *e);
    }
    ImGui::SetNextItemWidth(unit * 16);
    if (ImGui::BeginCombo("##event", "Let something happen...")) {
        const int now = result_ && !result_->steps.empty() ? result_->steps[static_cast<std::size_t>(step_)].time : 0;
        if (choices.empty()) ImGui::TextDisabled("The script has no events besides the start of the map.");
        for (std::size_t i = 0; i < choices.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(choices[i].first.c_str())) {
                SimEvent e = choices[i].second;
                e.time = std::max(1000, (now / 1000 + 1) * 1000);
                events_.push_back(e);
                run_test();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Warmup", &warmup_)) run_test();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(unit * 5);
    if (ImGui::InputInt("Luck", &seed_)) run_test();
    tooltip("Another number gives other random numbers. The same one repeats the run.");
    ImGui::SameLine();
    ImGui::TextDisabled("A simulation of the script only, without players and physics.");
    for (std::size_t i = 0; i < events_.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        float seconds = static_cast<float>(events_[i].time) / 1000;
        ImGui::SetNextItemWidth(unit * 5);
        if (ImGui::DragFloat("##time", &seconds, 0.05f, 0, 3600, "%.2f s")) events_[i].time = static_cast<int>(seconds * 1000), run_test();
        ImGui::SameLine();
        ImGui::Text("%s: %s %s", events_[i].block.c_str(), events_[i].event.c_str(), events_[i].param.c_str());
        ImGui::SameLine();
        const bool gone = ImGui::SmallButton("x");
        ImGui::PopID();
        if (gone) {
            events_.erase(events_.begin() + static_cast<std::ptrdiff_t>(i));
            run_test();
            break;
        }
        if (i % 3 != 2 && i + 1 < events_.size()) ImGui::SameLine(0, unit * 1.5f);
    }
    if (!result_) return;
    const std::shared_ptr<const SimResult> result = result_;
    const int count = static_cast<int>(result->steps.size());
    if (count == 0) {
        ImGui::TextDisabled("Nothing happened.");
        return;
    }
    step_ = std::clamp(step_, 0, count - 1);
    ImGui::SetNextItemWidth(-FLT_MIN);
    char shown[64];
    std::snprintf(shown, sizeof shown, "%.2f s, step %d of %d", result->steps[static_cast<std::size_t>(step_)].time / 1000.0, step_ + 1, count);
    if (ImGui::SliderInt("##step", &step_, 0, count - 1, shown)) scroll_step_ = true;
    const float side = unit * 15;
    if (ImGui::BeginChild("##steps", {-side, 0}, ImGuiChildFlags_Borders)) {
        ImGuiListClipper clip;
        clip.Begin(count);
        if (scroll_step_) clip.IncludeItemByIndex(step_);
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const SimStep& s = result->steps[static_cast<std::size_t>(i)];
                ImGui::PushID(i);
                const ImVec4 color = s.kind == SimStep::Kind::error ? colors::bad : s.kind == SimStep::Kind::discarded || s.kind == SimStep::Kind::unheard ? colors::warning : s.kind == SimStep::Kind::note ? colors::good : s.kind == SimStep::Kind::event ? colors::accent : colors::text;
                ImGui::PushStyleColor(ImGuiCol_Text, color);
                char time[32];
                std::snprintf(time, sizeof time, "%7.2f  ", s.time / 1000.0);
                const std::string who = s.entity < tested_->compiled.script.blocks.size() ? tested_->compiled.script.blocks[s.entity].name + ": " : "";
                const std::string plain = plain_step(s);
                const std::string dull = s.text.empty() ? s.kind == SimStep::Kind::waiting ? "waits" : s.kind == SimStep::Kind::finished ? "done" : s.kind == SimStep::Kind::stopped ? "stops here" : "goes on" : s.text;
                const std::string whole = time + (plain.empty() ? who + dull : plain);
                const bool colored = whole.find('^') != std::string::npos;
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const bool clicked = ImGui::Selectable(colored ? "##colored" : whole.c_str(), i == step_);
                if (colored) draw_message(ImGui::GetWindowDrawList(), unit, at, ImGui::GetColorU32(ImGuiCol_Text), whole);
                if (clicked) {
                    step_ = i;
                    if (const NodeId id = tested_->compiled.node_at(s.place)) show_node(id);
                }
                if (i == step_ && scroll_step_) ImGui::SetScrollHereY();
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
        scroll_step_ = false;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##numbers", {0, 0}, ImGuiChildFlags_Borders)) {
        const SimNumbers& now = result->at(static_cast<std::size_t>(step_));
        const auto& given = tested_->compiled.numbers;
        const Graph& graph = tested_->graph;
        ImGui::TextDisabled("Numbers now");
        const auto line = [&](const std::string& name, int value) {
            ImGui::TextUnformatted(name.c_str());
            ImGui::SameLine(unit * 10);
            ImGui::Text("%d", value);
        };
        std::set<std::pair<std::string, int>> told;
        for (std::size_t i = 0; i < given.size() && i < graph.variables.size(); ++i) {
            const GraphVariable& v = graph.variables[i];
            const int place = given[i].second;
            if (place < 0 || place > 9) continue;
            told.insert({ascii_lower(v.owner), place});
            if (v.owner.empty()) line(v.name, now.global[static_cast<std::size_t>(place)]);
            for (std::size_t b = 0; b < now.accum.size() && !v.owner.empty(); ++b) {
                if (iequals(tested_->compiled.script.blocks[b].name, v.owner)) {
                    line(v.name, now.accum[b][static_cast<std::size_t>(place)]);
                    break;
                }
            }
        }
        for (std::size_t i = 0; i < now.global.size(); ++i) {
            if (now.global[i] && !told.contains({"", static_cast<int>(i)})) line("globalaccum " + std::to_string(i), now.global[i]);
        }
        for (std::size_t b = 0; b < now.accum.size(); ++b) {
            const std::string& name = tested_->compiled.script.blocks[b].name;
            for (std::size_t i = 0; i < now.accum[b].size(); ++i) {
                if (now.accum[b][i] && !told.contains({ascii_lower(name), static_cast<int>(i)})) line(name + " " + std::to_string(i), now.accum[b][i]);
            }
        }
        for (const auto& [name, value] : now.cvars) line(name, value);
    }
    ImGui::EndChild();
}

void ScriptPanel::draw_bottom() {
    const std::size_t found = editor_.script.checked().problems.size();
    if (!bottom_open_) {
        // Closed, so that the nodes have more room.
        const std::string problems = "Problems" + (found ? " (" + std::to_string(found) + ")" : std::string());
        const char* names[] = {"Test run", problems.c_str(), "In the game"};
        const char* help[] = {"Lets things happen and shows what the script does, step by step, without the game.", "Everything that is wrong or unusual in the script.", "What the script does in the running game."};
        const int count = play && (play->live().on || !play->live().steps.empty()) ? 3 : 2;
        for (int i = 0; i < count; ++i) {
            if (i) ImGui::SameLine();
            if (ImGui::Button(names[i])) show_tab(i + 1);
            tooltip(help[i]);
        }
        return;
    }
    if (!ImGui::BeginTabBar("##bottom")) return;
    if (ImGui::TabItemButton("Hide", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip)) bottom_open_ = false;
    tooltip("More room for the nodes. The buttons below them bring this back.");
    const auto tab = [&](const char* name, int number, auto draw_it) {
        if (ImGui::BeginTabItem(name, nullptr, want_tab_ == number ? ImGuiTabItemFlags_SetSelected : 0)) {
            draw_it();
            ImGui::EndTabItem();
        }
    };
    tab("Test run", 1, [&] { draw_test(); });
    tab(("Problems" + (found ? " (" + std::to_string(found) + ")" : std::string()) + "###problems").c_str(), 2, [&] { draw_problems(); });
    if (play && (play->live().on || !play->live().steps.empty())) tab("In the game", 3, [&] { draw_live(); });
    want_tab_ = -1;
    ImGui::EndTabBar();
}

// ---- The window

void ScriptPanel::draw_outside() {
    ScriptSession& script = editor_.script;
    if (!script.outside()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, colors::warning);
    ImGui::TextWrapped("Another program changed the script file.%s", script.outside()->both.empty() ? "" : " Some events were changed on both sides. Merging takes those from the file.");
    ImGui::PopStyleColor();
    if (ImGui::Button("Merge")) script.take_merged();
    tooltip("Takes over the events that changed there, and keeps your nodes for the rest.");
    ImGui::SameLine();
    if (ImGui::Button("Use the file")) script.take_file();
    tooltip("Makes the graph again from the file alone. Undo brings yours back.");
    ImGui::SameLine();
    if (ImGui::Button("Keep mine")) script.keep_mine();
    tooltip("The next save replaces the file. The other version goes to the .spline-backup folder.");
    ImGui::Separator();
}

// How one wants to work, always at the same place.
void ScriptPanel::draw_views() {
    const View now = view();
    const char* names[] = {"Nodes", "Nodes and text", "Text"};
    const char* help[] = {"Build the script from nodes and wires.", "Nodes and text side by side. What you change in one shows in the other.", "Write the script yourself, with colours, suggestions and help. The nodes follow."};
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {ImGui::GetStyle().FramePadding.x * 2, ImGui::GetStyle().FramePadding.y * 1.3f});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {2, ImGui::GetStyle().ItemSpacing.y});
    ImGui::BeginDisabled(hint_.has_value());
    for (int i = 0; i < 3; ++i) {
        const bool on = static_cast<int>(now) == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive)), ImGui::PushStyleColor(ImGuiCol_Border, colors::accent), ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
        if (ImGui::Button(names[i])) set_view(static_cast<View>(i));
        if (on) ImGui::PopStyleVar(), ImGui::PopStyleColor(2);
        tooltip(help[i]);
        ImGui::SameLine();
    }
    ImGui::EndDisabled();
    ImGui::PopStyleVar(2);
    ImGui::Dummy({ImGui::GetFontSize() * 0.6f, 0});
    ImGui::SameLine();
    if (editor_.script.graph().nodes.empty()) ImGui::AlignTextToFramePadding(), ImGui::TextDisabled("This script is empty.");
    else if (now != View::text) draw_health();
    else if (const std::size_t found = editor_.script.checked().problems.size()) ImGui::AlignTextToFramePadding(), ImGui::TextDisabled("%zu found in the script, see Problems below.", found);
    else ImGui::AlignTextToFramePadding(), ImGui::TextDisabled("The nodes change along with the text.");
}

void ScriptPanel::draw_bar() {
    ScriptSession& script = editor_.script;
    const bool nodes = view() != View::text;
    if (nodes) {
    if (ImGui::Button("Add")) {
        const ImVec2 at = to_graph({origin_.x + size_.x * 0.4f, origin_.y + size_.y * 0.2f});
        Pending p{at.x, at.y, 0, 0, 0, {}, false};
        if (selected_.size() == 1) {
            const Shown& s = shown_[index_[*selected_.begin()]];
            if (s.outputs > 0) p = {s.node->x, s.node->y + s.size.h + 22, s.node->id, 0, 0, {}, false};
        }
        open_pending(std::move(p));
    }
    tooltip("Adds a node after the selected one. Space does the same at the mouse.");
    ImGui::SameLine();
    }
    const std::size_t ideas = script.checked().ideas.size();
    if (ImGui::Button((ideas ? "Ideas (" + std::to_string(ideas) + ")###ideas" : std::string("Ideas###ideas")).c_str()) || std::exchange(ideas_opening_, false)) ImGui::OpenPopup("##ideas");
    tooltip("Whole scripts that fit the things in your map, such as a door that nothing opens yet. One click adds one.");
    ImGui::SetNextWindowPos({ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4});
    ImGui::SetNextWindowSizeConstraints({0, 0}, {ImGui::GetFontSize() * 34, ImGui::GetFontSize() * 34});
    if (ImGui::BeginPopup("##ideas")) {
        draw_ideas();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!command("edit.undo", true));
    if (ImGui::Button("Undo")) command("edit.undo", false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!command("edit.redo", true));
    if (ImGui::Button("Redo")) command("edit.redo", false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (nodes) {
    if (ImGui::Button("Arrange")) script.edit("Arrange nodes", [&](Graph& g) { arrange(g); return Status{}; }), frame_ = Frame::all;
    tooltip("Puts all nodes into tidy columns.");
    ImGui::SameLine();
    ImGui::BeginDisabled(selected_.empty());
    if (ImGui::Button("Group")) command("edit.group", false);
    ImGui::EndDisabled();
    tooltip("Puts a box with a name and a colour around the selected nodes. With one node selected, it takes everything that is connected with it. Ctrl+G does the same.");
    if (!frames_.empty()) {
        const bool open = std::none_of(frames_.begin(), frames_.end(), [&](std::size_t i) { return shown_[i].open_frame(); });
        ImGui::SameLine();
        if (ImGui::Button(open ? "Expand all" : "Collapse all")) set_all_open(open), frame_ = Frame::all;
        tooltip(open ? "Shows the nodes in all groups." : "Shows only the names of the groups.");
    }
    ImGui::SameLine();
    }
    if (ImGui::Checkbox("Watch in the game", &editor_.settings.play.watch_script)) editor_.save_settings_soon();
    tooltip("The next time you press Play, the nodes light up here while the game runs them. The game shows its messages about it in its console.");
    ImGui::SameLine();
    if (nodes) {
        if (ImGui::Button("Show all")) frame_ = Frame::all;
        ImGui::SameLine();
    }
    if (on_learn) {
        if (ImGui::Button("Learn")) on_learn();
        tooltip("Guided lessons for every node, on a small practice map. They show you where to click.");
        ImGui::SameLine();
    }
    ImGui::AlignTextToFramePadding();
    if (function_.empty()) ImGui::TextDisabled("%s", script.document().history().modified() ? "Saved together with the map. It has changes." : "Saved together with the map.");
    else ImGui::TextColored(colors::accent, "Inside the function %s", function_.c_str());
}

void ScriptPanel::draw() {
    focused_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    focus_frames_ = focused_ ? std::min(focus_frames_ + 1, 100) : 0;
    if (coloring_ && !ImGui::IsAnyItemActive()) {
        coloring_ = 0;
        editor_.script.document().keep_preview("Colour of the group");
        editor_.script.changed();
    }
    refresh();
    const View view = this->view();
    if (view != View::nodes) editor_.script.text.show_now(), refresh();
    draw_outside();
    draw_views();
    draw_bar();
    const float unit = ImGui::GetFontSize();
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const bool narrow = room.x < unit * (view == View::both ? 85.0f : 48.0f) && !(hint_ && (hint_->what == LessonState::Do::event || hint_->what == LessonState::Do::number));
    if (!narrow) {
        if (ImGui::BeginChild("##names", {unit * 13, 0}, ImGuiChildFlags_ResizeX)) draw_names(unit * 13);
        ImGui::EndChild();
        ImGui::SameLine();
    }
    const float right = view == View::both ? std::min(unit * 20, room.x * 0.25f) : std::min(unit * 20, room.x * 0.4f);
    if (ImGui::BeginChild("##middle", {-right - ImGui::GetStyle().ItemSpacing.x, 0}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (want_tab_ >= 0) bottom_open_ = true;
        const float bar = unit * 0.45f, height = std::max(ImGui::GetContentRegionAvail().y - bar, unit * 4);
        const float tall = bottom_open_ ? height * share_ : height - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.y * 2;
        if (ImGui::BeginChild("##canvas", {0, std::floor(std::max(tall, unit * 2))}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav)) {
            const ImVec2 all = ImGui::GetContentRegionAvail();
            if (view == View::nodes) draw_canvas(all);
            else if (view == View::text) draw_text(all);
            else {
                const float left = std::floor((all.x - bar) * split_);
                if (ImGui::BeginChild("##left", {left, 0}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav)) draw_canvas(ImGui::GetContentRegionAvail());
                ImGui::EndChild();
                ImGui::SameLine(0, 0);
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##split", {bar, std::max(all.y, 1.0f)});
                if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                    ImGui::GetWindowDrawList()->AddRectFilled({at.x + bar * 0.3f, at.y}, {at.x + bar * 0.7f, at.y + all.y}, ImGui::GetColorU32(colors::accent));
                }
                if (ImGui::IsItemActive()) split_ = std::clamp(split_ + ImGui::GetIO().MouseDelta.x / std::max(all.x, 1.0f), 0.15f, 0.8f);
                ImGui::SameLine(0, 0);
                if (ImGui::BeginChild("##right", {0, 0}, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) draw_text(ImGui::GetContentRegionAvail());
                ImGui::EndChild();
            }
        }
        ImGui::EndChild();
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##divide", {std::max(ImGui::GetContentRegionAvail().x, 1.0f), bar});
        if (bottom_open_ && (ImGui::IsItemHovered() || ImGui::IsItemActive())) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            ImGui::GetWindowDrawList()->AddRectFilled({at.x, at.y + bar * 0.3f}, {at.x + ImGui::GetItemRectSize().x, at.y + bar * 0.7f}, ImGui::GetColorU32(colors::accent));
        }
        if (bottom_open_ && ImGui::IsItemActive()) share_ = std::clamp(share_ + ImGui::GetIO().MouseDelta.y / height, 0.15f, 0.9f);
        ImGui::PopStyleVar();
        if (ImGui::BeginChild("##bottom", {0, 0}, 0, bottom_open_ ? 0 : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) draw_bottom();
        ImGui::EndChild();
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##settings", {0, 0}, ImGuiChildFlags_Borders)) draw_settings();
    ImGui::EndChild();
    draw_name_dialog();
}

} // namespace spline
