#pragma once
// The Script window: a canvas with nodes, the settings of the chosen one, the
// script as text, and a test run without the game.
#include "script/assist.h"
#include "script/names.h"
#include "script/lesson.h"
#include "ui/editor.h"
#include "ui/play.h"
#include "ui/text_view.h"

#include <imgui.h>

#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace spline {

class ScriptPanel {
public:
    explicit ScriptPanel(Editor& editor);

    enum class View { nodes, both, text };
    View view() const;
    void set_view(View view); // remembered
    TextView& text_view() { return text_view_; }

    void draw(); // inside of its window
    void update(); // once per frame, also when the window is hidden
    void hidden() { focused_ = false, focus_frames_ = 0; }
    bool needs_frames() const { return search_opening_ || text_view_.wants_keys(); }
    bool focused() const { return focused_; }
    bool picking() const { return pick_.has_value(); }
    std::function<void()> on_open, on_pick; // bring this window, or the map, to the front
    const Play* play = nullptr; // to show what the script does in the running game

    // From a right click in the map. Gives the thing a script name when it has none.
    void add_script(ObjectId object);
    void show_node(NodeId id); // selects it and moves there
    void frame_all() { frame_ = Frame::all; }
    // The commands of the Edit menu while this window has the focus.
    bool command(std::string_view id, bool only_ask);
    const std::vector<NodeId> selection() const { return {selected_.begin(), selected_.end()}; }
    void open_search(const std::string& text); // for tests and pictures
    void show_tab(int tab) { // 0 is the text, beside the nodes
        if (tab == 0) set_view(View::both);
        else want_tab_ = tab;
    }
    void test_run(std::vector<SimEvent> events);
    void test_when_checked(std::vector<SimEvent> events); // of the script as it is now
    void forget_test();
    void hide_bottom() { bottom_open_ = false; }
    void repair(const GraphProblem& problem);
    void repair_everything(); // that needs no decision
    void use_idea(const ScriptIdea& idea);
    void open_ideas() { ideas_opening_ = true; } // the list of them
    void select(NodeId id) { selected_ = {id}; }
    void group_selection();             // one node takes along everything that is connected with it
    void set_open(NodeId group, bool open);
    void set_all_open(bool open);
    bool hidden_node(NodeId id) const { return hidden_.contains(id); } // in a collapsed group
    std::string new_entity_name(const Entity& entity, const char* key) const; // for a thing without one
    void find(const std::string& text); // opens the search in the script
    std::function<void(const std::string&)> on_rename; // in the map and the script
    std::function<void()> on_recipes;

    // What a lesson wants next. The place to click gets a frame.
    struct Hint {
        LessonState::Do what = LessonState::Do::tryout;
        NodeId node = 0, target = 0;
        int pin = 0, arg = -1;
        std::string setting; // its name on the screen
        bool option = false;
        NodeKind kind = NodeKind::action; // of the new node
        std::string key, block; // see lesson_key
        friend bool operator==(const Hint&, const Hint&) = default;
    };
    void set_hint(std::optional<Hint> hint);
    std::string plain_step(const SimStep& step) const; // of the last test run. Empty when nobody needs to know
    std::vector<std::string> plain_result() const;
    std::optional<SimEvent> event_of(const GraphNode& node) const; // to let it happen in a test run
    std::function<void()> on_learn;                       // the list of lessons
    std::function<bool(const GraphNode&, bool)> on_lesson; // about this node. Only asks when the second one is true
    std::function<void(const GraphNode&)> on_manual;       // opens its page
    const GraphNode* selected_node() const; // null when not exactly one is
    std::function<void()> on_objective;

    // For tests: where these are on the screen.
    ImVec2 hint_place() const { return hint_at_; } // the middle of the last frame
    ImVec2 node_place(NodeId id) const; // the middle of its title
    ImVec2 pin_place(NodeId id, int pin, bool output) const;
    ImVec2 empty_place() const;         // a free spot on the canvas
    ImVec2 ghost_place() const { return ghost_shown_ ? ImVec2{(ghost_low_.x + ghost_high_.x) / 2, (ghost_low_.y + ghost_high_.y) / 2} : ImVec2{-1, -1}; }
    ImVec2 middle() const { return {origin_.x + size_.x / 2, origin_.y + size_.y / 2}; }
    void look(float x, float y, float zoom) { pan_ = {x, y}, zoom_ = zoom, frame_ = Frame::none; }
    bool testing() const { return test_job_ != nullptr || test_due_ || test_later_; }
    const SimResult* result() const { return result_.get(); }

private:
    enum class Frame { none, all, selection };
    enum class Drag { none, pan, box, nodes, wire, size };
    struct Shown { // a node, ready to draw
        const GraphNode* node;
        std::string title, detail, missing; // a setting that is still empty
        NodeSize size;
        ImU32 color;
        int inputs, outputs;
        int problem = -1; // the worst one, as a Severity. Of a collapsed group also of what is in it
        int count = 0;    // nodes in a group
        bool box() const { return node->kind == NodeKind::frame && node->closed; }
        bool open_frame() const { return node->kind == NodeKind::frame && !node->closed; }
    };
    struct Pending { // what to do with the node that the search gives
        float x = 0, y = 0;
        NodeId from = 0, to = 0;
        int pin = 0;
        std::string block; // for an event
        bool events_only = false;
    };

    void refresh();
    void draw_bar();
    void draw_outside();
    void draw_names(float width);
    void draw_canvas(ImVec2 size);
    void draw_nodes(ImDrawList* list, ImVec2 low, ImVec2 high);
    void draw_settings();
    void draw_node_settings(const GraphNode& node);
    void draw_bottom();
    void draw_text(ImVec2 size);
    void draw_views();
    bool text_in_hand() const { return view() == View::text || (view() == View::both && text_view_.in_hand()); }
    void follow_text(NodeId node); // the caret is on a line of it
    void draw_test();
    void draw_live();
    void draw_problems();
    void draw_search();
    void draw_canvas_menu();
    void draw_name_dialog();

    // A field with a value to choose or to type. True when it was changed.
    bool field(const char* id, const ScriptArg& arg, std::string& value, const GraphNode& node, std::size_t place);
    bool choose_from(const char* id, std::string& value, const std::vector<std::pair<std::string, std::string>>& choices);
    void set_arg(NodeId id, std::size_t place, const std::string& value);

    // Where a wire begins and ends on the screen. False when it cannot be seen.
    bool wire_ends(const GraphWire& wire, ImVec2& a, ImVec2& b) const;
    const Shown* shown_for(NodeId id) const; // the node, or the collapsed group that hides it
    void draw_frame_settings(const GraphNode& node);
    ImVec2 to_screen(float x, float y) const { return {origin_.x + (x - pan_.x) * zoom_, origin_.y + (y - pan_.y) * zoom_}; }
    ImVec2 to_graph(ImVec2 p) const { return {pan_.x + (p.x - origin_.x) / zoom_, pan_.y + (p.y - origin_.y) / zoom_}; }
    ImVec2 output_place(const Shown& s, int pin) const;
    ImVec2 input_place(const Shown& s, int pin) const;
    const Shown* node_at(ImVec2 graph_point) const;
    std::optional<std::pair<NodeId, int>> pin_at(ImVec2 screen, bool output) const;
    std::optional<GraphWire> wire_at(ImVec2 screen) const;
    void open_pending(Pending pending);
    void add_node(const NodeOffer& offer);
    void add_nodes(const std::vector<NodeOffer>& offers); // one below the other
    bool fix_button(const GraphProblem& problem);
    AssistPlace assist_place() const; // where the search puts its node
    void draw_links(ImDrawList* list, ImVec2 low, ImVec2 high);
    void draw_related(const GraphNode& node);
    bool draw_overview(ImDrawList* list, ImVec2 low, ImVec2 high); // true while the mouse is on it
    void go_to(float x, float y, float w, float h);
    void draw_health(); // the worst mistake, or that there is none
    void draw_ideas();
    void find_ghost();  // what probably comes after the selected node
    void draw_ghost(ImDrawList* list);
    void take_ghost();
    void repair_all_button();
    bool hinted(LessonState::Do what, NodeId node = 0) const { return hint_ && hint_->what == what && hint_->node == node; }
    void frame_item(); // around what was drawn last
    void point_at(ImDrawList* list, ImVec2 place, float radius, const char* text);
    void draw_canvas_hint(ImDrawList* list, ImVec2 low, ImVec2 high);
    void draw_empty(ImVec2 low, ImVec2 high);
    void run_test();

    Editor& editor_;
    std::string function_; // the one that is shown, empty for the script itself
    std::set<NodeId> selected_;
    std::string find_, found_text_;     // in the list on the left
    std::vector<FoundNode> found_nodes_;
    std::uint64_t found_version_ = 0;
    bool find_focus_ = false;
    ImVec2 pan_{-40, -40}, origin_{}, size_{};
    float zoom_ = 1;
    Frame frame_ = Frame::all;
    bool focused_ = false;
    int focus_frames_ = 0; // drawn this many times in a row with the focus
    int search_waited_ = 0;

    std::uint64_t seen_version_ = 0, seen_checked_ = 0;
    std::vector<Shown> shown_;
    std::set<std::pair<NodeId, int>> loose_; // outputs without a wire
    std::unordered_map<NodeId, std::size_t> index_;
    std::unordered_map<NodeId, NodeId> hidden_; // the collapsed group that is shown instead
    std::vector<std::size_t> frames_;           // in shown_, the large ones first
    NodeId coloring_ = 0, name_focus_ = 0;      // the group that gets a colour or a name now
    std::uint64_t seen_map_ = UINT64_MAX;

    Drag drag_ = Drag::none;
    ImVec2 drag_start_{}, drag_pan_{};
    std::set<NodeId> dragged_;
    NodeId wire_node_ = 0; // where the new wire hangs
    int wire_pin_ = 0;
    bool wire_from_output_ = true;
    NodeId pressed_ = 0; // selected alone when the mouse did not move

    std::vector<NodeOffer> offers_;
    std::vector<NodeOffer> ghosts_; // what may come next, with settings
    std::size_t ghost_ = 0;
    std::pair<NodeId, int> ghost_from_{};
    std::pair<NodeId, std::uint64_t> ghost_for_{}; // and the version of the script
    ImVec2 ghost_low_{}, ghost_high_{};
    bool ghost_shown_ = false, ideas_opening_ = false;
    std::vector<const NodeOffer*> found_;
    std::vector<const NodeOffer*> usual_; // often come next
    std::vector<NodeOffer> typed_;         // what the text means, with settings
    std::string typed_text_;
    std::vector<std::pair<NodeId, NodeId>> told_; // from what starts an event to that event
    std::uint64_t told_version_ = 0;
    NodeId words_node_ = 0;
    std::uint64_t words_version_ = 0;
    std::string words_;
    std::vector<std::pair<NodeId, std::string>> started_by_;
    bool on_overview_ = false, over_overview_ = false; // dragging in it, or only the mouse on it
    std::string search_, searched_ = "\x01";
    int search_row_ = 0;
    bool search_open_ = false, search_opening_ = false, menu_opening_ = false;
    Pending pending_;
    ImVec2 menu_place_{};
    std::optional<GraphWire> menu_wire_;

    struct Pick {
        NodeId node = 0;
        std::size_t place = 0;
        ArgType type = ArgType::entity;
        std::uint64_t selection = 0;
    };
    std::optional<Pick> pick_;

    // The script as text
    TextView text_view_;
    std::set<NodeId> text_selected_;    // that the text shows
    std::uint64_t text_marked_ = 0, followed_ = 0; // versions of the script, and of the text
    bool text_jump_ = false;
    NodeId reveal_ = 0;                 // to bring into the canvas
    std::map<NodeId, float> glow_;
    float split_ = 0.48f;               // of the canvas, beside the text
    int want_tab_ = -1;
    float share_ = 0.62f; // of the canvas, above the text

    // Test run
    std::vector<SimEvent> events_;
    std::shared_ptr<const SimResult> result_;
    std::shared_ptr<const ScriptSession::Checked> tested_;
    std::shared_ptr<const ScriptSession::Checked> test_wanted_;
    JobPtr test_job_;
    bool test_due_ = false, tested_once_ = false, warmup_ = false, test_later_ = false;
    std::set<NodeId> breaks_;
    std::size_t skip_ = 0;
    int step_ = 0, seed_ = 1;
    bool scroll_step_ = false;
    std::string event_text_;

    bool bottom_open_ = false; // the text, the test run and the problems
    std::optional<Hint> hint_;
    ImVec2 hint_at_{};
    bool hint_new_ = false; // not looked for yet
    std::set<std::string> open_groups_; // of the list of nodes
    std::vector<int> rows_;             // those that can be seen in it
    std::string number_owner_;
    std::string dialog_, name_, name_problem_; // "number" or "function"
    std::string new_name_;
};

} // namespace spline
