#include "ui/lesson_panel.h"

#include "ui/message_text.h"

#include "core/platform.h"
#include "script/node_list.h"
#include "ui/theme.h"

#include <imgui_stdlib.h>

#include <algorithm>
#include <utility>

namespace spline {

using Do = LessonState::Do;

void LessonPanel::start(const Lesson& lesson) {
    lessons_ = editor_.lessons;
    // Also in the practice map: somebody may have built something in it.
    const auto go = [this, &lesson] { begin(lesson); };
    when_saved ? when_saved(go) : go();
}

void LessonPanel::begin(const Lesson& lesson) {
    if (!editor_.practicing()) home_ = editor_.path();
    if (!editor_.open_practice()) return;
    editor_.script.document().replace(lesson_start(lesson));
    editor_.script.changed();
    lesson_ = &lesson;
    choosing_ = tried_ = worked_ = false;
    seen_ = UINT64_MAX, shown_step_ = SIZE_MAX;
    script_.forget_test();
    script_.hide_bottom();
    script_.look(-60, -60, 1);
    if (on_script) on_script();
    look();
}

void LessonPanel::look() {
    const ScriptCatalogue& catalogue = *editor_.script.catalogue;
    seen_ = editor_.script.document().version();
    state_ = look_at(*lesson_, editor_.script.graph(), catalogue);
    if (state_.what != Do::tryout) tried_ = worked_ = false;
    ScriptPanel::Hint hint;
    hint.what = state_.what, hint.node = state_.node, hint.target = state_.target, hint.pin = state_.pin, hint.arg = state_.arg;
    hint.setting = state_.setting, hint.option = state_.option;
    if (state_.step < lesson_->steps.size()) {
        const GraphNode& node = lesson_->steps[state_.step].node;
        hint.kind = node.kind, hint.key = lesson_key(node, catalogue);
        // The first lessons teach how to choose whose script it is. Later it is set already.
        if (lesson_->chapter != lessons_->chapters().front()) hint.block = node.block;
    }
    script_.set_hint(hint);
}

void LessonPanel::update() {
    if (bring_ && !editor_.loading() && !editor_.practicing() && editor_.path() == home_) {
        const Graph part = *std::exchange(bring_, std::nullopt);
        NodeId first = 0;
        editor_.script.edit("Take over a lesson", [&](Graph& g) { first = add_graph(g, part); return Status{}; });
        if (first) script_.show_node(first);
        editor_.report(Severity::info, "The nodes of the lesson are in your script now. Where the editor marks a mistake, choose a thing of your own map.");
    }
    if (!lesson_) return;
    if (!editor_.practicing()) {
        // Another map was opened.
        lesson_ = nullptr;
        script_.set_hint(std::nullopt);
        return;
    }
    if (seen_ != editor_.script.document().version() && !editor_.script.document().previewing()) look();
    if (tried_ && !worked_ && !script_.testing() && script_.result() && lesson_worked(*lesson_, *script_.result())) {
        worked_ = true;
        if (editor_.settings.lessons_done.insert(lesson_->id).second) editor_.save_settings_soon();
    }
}

void LessonPanel::do_it() {
    if (!lesson_ || state_.what == Do::tryout) return;
    const Lesson& lesson = *lesson_;
    const LessonState state = state_;
    NodeId node = 0;
    editor_.script.edit("Step of the lesson", [&](Graph& g) -> Status {
        const auto done = do_step(lesson, state, g);
        if (!done) return done.error();
        node = *done;
        return {};
    });
    if (node) script_.select(node);
    look();
}

void LessonPanel::try_it() {
    if (!lesson_ || state_.what != Do::tryout) return;
    tried_ = true, worked_ = false;
    script_.test_when_checked(lesson_events(*lesson_, state_));
    script_.set_hint(std::nullopt);
    to_result_ = true;
}

void LessonPanel::open_home(std::optional<Graph> bring) {
    const auto go = [this, bring = std::move(bring)] {
        lesson_ = nullptr, choosing_ = true;
        bring_ = bring;
        script_.set_hint(std::nullopt);
        if (home_.empty()) editor_.new_map();
        else editor_.open(home_);
    };
    when_saved ? when_saved(go) : go();
}

void LessonPanel::leave() {
    if (editor_.practicing()) open_home(std::nullopt);
    else choosing_ = true;
}

void LessonPanel::use_in_map() {
    if (!lesson_ || !editor_.practicing()) return;
    open_home(editor_.script.graph());
}

std::size_t LessonPanel::done_in(const std::string& chapter) const {
    const auto& all = editor_.lessons->all();
    return static_cast<std::size_t>(std::count_if(all.begin(), all.end(), [&](const Lesson& l) { return l.chapter == chapter && editor_.settings.lessons_done.contains(l.id); }));
}

const Lesson* LessonPanel::next_open() const {
    for (const Lesson& l : editor_.lessons->all()) {
        if (!editor_.settings.lessons_done.contains(l.id)) return &l;
    }
    return nullptr;
}

void LessonPanel::draw() {
    if (!editor_.lessons || editor_.lessons->all().empty()) {
        ImGui::TextWrapped("The lessons could not be read. Install the editor again.");
        return;
    }
    if (lesson_ && !choosing_) draw_lesson();
    else draw_list();
}

void LessonPanel::draw_list() {
    const Lessons& lessons = *editor_.lessons;
    const float unit = ImGui::GetFontSize();
    const auto& done = editor_.settings.lessons_done;
    const Lesson* go = nullptr;
    if (lesson_) {
        if (ImGui::Button("Go on with this lesson")) choosing_ = false;
        ImGui::SameLine();
    }
    if (editor_.practicing() && ImGui::Button("Back to my map")) return leave();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted("Short lessons that you do yourself. The next place to click has an orange frame. They use a small practice map, so your own map stays as it is.");
    ImGui::PopTextWrapPos();
    if (const Lesson* next = next_open()) {
        if (ImGui::Button((done.empty() ? "Start: " + next->title : "Next: " + next->title).c_str(), {-FLT_MIN, unit * 2})) go = next;
    } else ImGui::TextColored(colors::good, "You have done all lessons.");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##search", "Search, such as: door, sound, wait", &search_);
    if (ImGui::BeginChild("##lessons")) {
        const std::vector<std::string> words = split_script_words(ascii_lower(search_));
        const auto fits = [&](const Lesson& l) {
            const std::string all = ascii_lower(l.title + " " + l.goal + " " + l.node + " " + l.chapter);
            return std::all_of(words.begin(), words.end(), [&](const std::string& w) { return all.find(w) != std::string::npos; });
        };
        bool any = false;
        for (std::size_t c = 0; c < lessons.chapters().size(); ++c) {
            const std::string& chapter = lessons.chapters()[c];
            std::vector<const Lesson*> found;
            std::size_t count = 0;
            for (const Lesson& l : lessons.all()) {
                if (l.chapter != chapter) continue;
                ++count;
                if (fits(l)) found.push_back(&l);
            }
            if (found.empty()) continue;
            any = true;
            ImGui::PushID(static_cast<int>(c));
            if (!words.empty()) ImGui::SetNextItemOpen(true);
            else ImGui::SetNextItemOpen(c == 0, ImGuiCond_FirstUseEver);
            const std::string name = chapter + "  (" + std::to_string(done_in(chapter)) + " of " + std::to_string(count) + ")###chapter";
            if (ImGui::CollapsingHeader(name.c_str())) {
                for (const Lesson* l : found) {
                    const bool ready = done.contains(l->id);
                    if (ready) ImGui::PushStyleColor(ImGuiCol_Text, colors::good);
                    if (ImGui::Selectable((l->title + (ready ? "  (done)" : "") + "##" + l->id).c_str(), l == lesson_)) go = l;
                    if (ready) ImGui::PopStyleColor();
                    tooltip(l->goal.c_str());
                }
            }
            ImGui::PopID();
        }
        if (!any) ImGui::TextDisabled("Nothing fits. Try another word.");
    }
    ImGui::EndChild();
    if (go) start(*go);
}

void LessonPanel::draw_lesson() {
    const Lesson& lesson = *lesson_;
    const ScriptCatalogue& catalogue = *editor_.script.catalogue;
    const float unit = ImGui::GetFontSize();
    const Lessons& lessons = *lessons_;
    const std::size_t place = lessons.place(lesson);
    const Lesson* next = place + 1 < lessons.all().size() ? &lessons.all()[place + 1] : nullptr;
    enum class Then { nothing, go_on, again, leave, use } then = Then::nothing;

    if (ImGui::SmallButton("All lessons")) choosing_ = true;
    ImGui::SameLine();
    if (ImGui::SmallButton("Start again")) then = Then::again;
    ImGui::SameLine();
    if (ImGui::SmallButton("Back to my map")) then = Then::leave;
    ImGui::PushTextWrapPos(0);
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.2f);
    ImGui::TextUnformatted(lesson.title.c_str());
    ImGui::PopFont();
    ImGui::TextUnformatted(lesson.goal.c_str());
    ImGui::Spacing();
    const std::size_t count = lesson.steps.size();
    for (std::size_t i = 0; i <= count; ++i) {
        const bool last = i == count, now = i == state_.step, ready = i < state_.step || (last && worked_);
        std::string title = "Try it";
        if (!last) {
            const LessonStep& s = lesson.steps[i];
            if (s.kind == LessonStep::Kind::number) title = "A number called " + s.number.name;
            else if (s.kind == LessonStep::Kind::wire) title = "Connect them";
            else title = s.node.kind == NodeKind::comment ? "A note" : s.node.kind == NodeKind::frame ? "A group" : node_title(s.node, catalogue);
        }
        ImGui::TextColored(ready ? colors::good : now ? colors::selected : colors::quiet, "%d. %s%s", static_cast<int>(i + 1), title.c_str(), ready ? "  (done)" : "");
        if (!now) continue;
        ImGui::Indent(unit);
        if (!last) {
            ImGui::PushStyleColor(ImGuiCol_Text, colors::quiet);
            ImGui::TextUnformatted(lesson.steps[i].why.c_str());
            ImGui::PopStyleColor();
        }
        if (!last || !tried_) ImGui::TextUnformatted(state_.text.c_str());
        if (last) {
            if (ImGui::Button(tried_ ? "Try it again" : "Try it", {unit * 9, unit * 2})) try_it();
        } else {
            if (ImGui::Button("Do it for me")) {
                do_it();
                ImGui::Unindent(unit);
                break;
            }
            tooltip("Does this step, and goes on to the next one.");
        }
        ImGui::Unindent(unit);
        // The step that is due stays in view.
        if (shown_step_ != i) shown_step_ = i, ImGui::SetScrollHereY(0.4f);
    }
    if (tried_ && !script_.testing() && script_.result()) {
        if (worked_) {
            ImGui::Spacing();
            ImGui::TextColored(colors::good, "Well done!");
            if (std::exchange(to_result_, false)) ImGui::SetScrollHereY(0);
            ImGui::TextUnformatted(lesson.see.c_str());
            ImGui::Spacing();
            ImGui::TextColored(colors::selected, "Good to know");
            ImGui::TextUnformatted(lesson.tip.c_str());
            ImGui::Spacing();
            if (next && ImGui::Button(("Next: " + next->title).c_str(), {-FLT_MIN, unit * 2})) then = Then::go_on;
            if (ImGui::Button("Use it in my map", {-FLT_MIN, 0})) then = Then::use;
            tooltip("Opens your map again and puts these nodes into its script. Then choose your own things in them.");
            if (on_play && ImGui::Button("Play the practice map", {-FLT_MIN, 0})) on_play();
            tooltip("Compiles the practice map with this script and starts the game in it.");
        } else {
            ImGui::TextColored(colors::warning, "This is not what the lesson expects.");
            if (std::exchange(to_result_, false)) ImGui::SetScrollHereY(0);
            ImGui::TextUnformatted("An extra node may be in the way. Press Start again for a clean beginning.");
        }
        ImGui::SeparatorText("What happened");
        const std::vector<std::string> lines = script_.plain_result();
        for (std::size_t i = 0; i < std::min<std::size_t>(lines.size(), 14); ++i) message_text(lines[i]);
        if (lines.size() > 14) ImGui::TextDisabled("%zu more lines are in the Script window, below Test run.", lines.size() - 14);
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("%s", "This is the practice map. Your own map is not touched, and nothing here is kept.");
    if (ImGui::TreeNode("Things in the practice map")) {
        for (const PracticeThing& t : practice_things()) ImGui::Text("%s: %s", t.name, t.text);
        ImGui::TreePop();
    }
    ImGui::PopTextWrapPos();
    switch (then) {
    case Then::nothing: break;
    case Then::go_on: start(*next); break;
    case Then::again: start(lesson); break;
    case Then::leave: leave(); break;
    case Then::use: use_in_map(); break;
    }
}

} // namespace spline
