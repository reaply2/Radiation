#pragma once
// The Learn window: guided lessons for scripts. It looks at what somebody does
// in the Script window, says what comes next, and has it marked there.
#include "script/lesson.h"
#include "ui/play.h"
#include "ui/script_panel.h"

namespace spline {

class LessonPanel {
public:
    LessonPanel(Editor& editor, ScriptPanel& script) : editor_(editor), script_(script) {}

    void draw(); // inside of its window
    void update(); // once per frame, also when the window is hidden
    void start(const Lesson& lesson); // asks about unsaved work first
    void list() { choosing_ = true; }
    void do_it(); // the step that comes next, for somebody
    void try_it();
    void leave(); // back to the map that was open before
    void use_in_map();
    const Lesson* lesson() const { return lesson_; }
    const LessonState& state() const { return state_; }
    bool worked() const { return worked_; }

    std::function<void(std::function<void()>)> when_saved; // asks, and goes on when it is fine
    std::function<void()> on_script, on_play;              // shows the Script window, starts the game

private:
    void begin(const Lesson& lesson);
    void open_home(std::optional<Graph> bring);
    void look();
    void draw_list();
    void draw_lesson();
    std::size_t done_in(const std::string& chapter) const;
    const Lesson* next_open() const; // the first one that is not done

    Editor& editor_;
    ScriptPanel& script_;
    const Lesson* lesson_ = nullptr;
    LessonState state_;
    std::uint64_t seen_ = UINT64_MAX;
    std::size_t shown_step_ = SIZE_MAX;
    bool choosing_ = false, tried_ = false, worked_ = false, to_result_ = false;
    std::shared_ptr<const Lessons> lessons_; // keeps lesson_ alive
    std::filesystem::path home_;
    std::optional<Graph> bring_; // into the own map, once it is open
    std::string search_;
};

} // namespace spline
