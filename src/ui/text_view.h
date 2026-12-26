#pragma once
// Draws a script as text and takes the keys and the mouse: colours, a list of
// suggestions, help for settings, mistakes in place, find and replace.
#include "ui/script_session.h"

#include <imgui.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spline {

class TextView {
public:
    TextView(Editor& editor, ScriptText& text) : editor_(editor), text_(text) {}

    void draw(ImVec2 size);
    bool active() const { return active_; }   // it has the keys
    bool in_hand() const { return in_hand_; } // the last click was in it, so the Edit menu means it
    void let_go() { in_hand_ = false; }
    void take_keys() { want_keys_ = true; }
    bool wants_keys() const { return want_keys_ || want_find_; }

    bool command(std::string_view id, bool only_ask); // of the Edit menu
    void open_find(bool replace);
    void open_offers(); // the list of suggestions
    void tidy();
    void go_to_line(std::size_t line, bool caret = true); // from 0 on
    void go_to_meaning(std::size_t at);
    void next_problem(bool back);
    void repair_here();

    // Set by the window around it.
    std::set<NodeId> marked;                     // their lines have a bar
    const std::map<NodeId, float>* glow = nullptr; // nodes that run in the game now, 0 to 1
    std::function<void(NodeId)> on_node;         // the caret went to a line of this node
    std::function<void(const std::string&)> on_thing; // something in the map with this name
    std::function<void(const GraphProblem&)> on_repair;
    std::function<void(const std::string&)> on_rename;

    // For tests.
    ImVec2 place_of(std::size_t at) const; // on the screen
    const std::vector<TextOffer>& offers() const { return offers_; }
    bool offers_open() const { return offers_open_; }
    std::optional<ArgHelp> shown_args() const { return args_open_ ? args_ : std::nullopt; }

private:
    struct Mark { // a mistake
        std::uint32_t line = 0; // from 0 on
        std::uint32_t begin = 0, end = 0; // columns in bytes
        Severity severity = Severity::error;
        std::string message, hint, fix;
        std::optional<GraphProblem> problem;
    };
    struct Hit { std::size_t begin, end; };

    TextHelp help();
    void find_marks();
    void find_hits();
    void draw_bar();
    void draw_find();
    void draw_code(ImVec2 size);
    void draw_status();
    void draw_offers(ImVec2 below, float line);
    void draw_args(ImVec2 above, float line);
    void draw_hover();
    void keys();
    void letters();
    void mouse(bool hovered);
    void look_for_offers(bool asked);
    void take_offer(std::size_t which);
    void change(const std::function<void(TextBuffer&, TextCaret&)>& what);
    void move(std::size_t to, bool select);
    void moved();   // the caret is somewhere else
    void replace_hits(bool all);
    std::size_t place_at(ImVec2 screen) const;
    float width_of(std::string_view line, std::size_t columns) const;
    ImU32 color(Ink ink) const;

    Editor& editor_;
    ScriptText& text_;
    bool active_ = false, in_hand_ = false, want_keys_ = false, want_find_ = false;
    ImGuiID id_ = 0;
    ImVec2 origin_{}; // of the first letter of the first line
    ImVec2 low_{}, high_{};
    float line_ = 1, letter_ = 1, gutter_ = 0;
    bool reveal_ = false, center_ = false;
    float wanted_x_ = -1; // for up and down
    int drag_ = 0; // 1 letters, 2 words, 3 lines
    std::size_t drag_from_ = 0, drag_to_ = 0;
    double blink_ = 0;

    std::vector<TextEntry> outline_;
    std::uint64_t outline_for_ = 0;
    std::map<ArgType, std::vector<std::string>> files_;
    const void* files_for_ = nullptr;
    float widest_ = 0;
    std::uint64_t widest_for_ = 0;
    std::vector<std::vector<TextPiece>> pieces_; // of the lines on the screen
    std::size_t pieces_first_ = 0;
    std::uint64_t pieces_for_ = 0;

    std::vector<Mark> marks_;
    std::pair<std::uint64_t, std::uint64_t> marks_for_{};

    std::vector<TextOffer> offers_;
    bool offers_open_ = false, offers_asked_ = false, chosen_ = false; // moved in the list
    std::size_t offer_ = 0, offers_first_ = 0;
    std::size_t offers_begin_ = 0; // where the word starts
    ImVec2 offers_low_{}, offers_high_{};
    std::optional<ArgHelp> args_;
    bool args_open_ = false;
    std::size_t hover_at_ = 0;

    bool find_open_ = false, replace_open_ = false, exact_ = false;
    std::string find_, with_;
    std::vector<Hit> hits_;
    std::string hits_of_;
    std::uint64_t hits_for_ = 0;
    std::string go_line_;
    std::string filter_; // of the list of events
};

} // namespace spline
