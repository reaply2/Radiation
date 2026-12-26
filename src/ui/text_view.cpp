#include "ui/text_view.h"

#include "core/platform.h"
#include "script/assist.h"
#include "ui/editor.h"
#include "ui/message_text.h"
#include "ui/theme.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>

namespace spline {

namespace {

constexpr int tab_size = 4;
constexpr std::size_t shown_offers = 9;

ImU32 faded(const ImVec4& c, float alpha) { return ImGui::GetColorU32(ImVec4{c.x, c.y, c.z, c.w * alpha}); }
ImVec4 color_of(Severity s) { return s >= Severity::error ? colors::bad : s == Severity::warning ? colors::warning : colors::quiet; }
bool is_letter(char c) { return static_cast<unsigned char>(c) >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

void squiggle(ImDrawList* list, float x0, float x1, float y, ImU32 color) {
    const float step = 3;
    float x = x0;
    for (bool up = true; x < x1; x += step, up = !up) list->AddLine({x, y + (up ? 0 : 2)}, {std::min(x + step, x1), y + (up ? 2 : 0)}, color, 1.2f);
}

// Text that ends where there is no more room.
void put(ImDrawList* list, ImVec2 at, ImU32 color, std::string_view text, float room) {
    const ImVec4 clip{at.x, at.y - 2, at.x + std::max(room, 0.0f), at.y + ImGui::GetFontSize() * 1.5f};
    list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), at, color, text.data(), text.data() + text.size(), 0, &clip);
}

} // namespace

ImU32 TextView::color(Ink ink) const {
    if (editor_.settings.high_contrast && ink != Ink::unknown) return ImGui::GetColorU32(ink == Ink::comment ? colors::quiet : ink == Ink::action || ink == Ink::event || ink == Ink::script ? colors::accent : colors::text);
    switch (ink) {
    case Ink::comment: return IM_COL32(122, 153, 108, 255);
    case Ink::brace: return IM_COL32(160, 166, 178, 255);
    case Ink::script: return IM_COL32(240, 198, 116, 255);
    case Ink::event: return IM_COL32(198, 146, 233, 255);
    case Ink::param: return IM_COL32(122, 210, 200, 255);
    case Ink::action: return IM_COL32(110, 178, 250, 255);
    case Ink::unknown: return ImGui::GetColorU32(colors::bad);
    case Ink::elsewhere: return ImGui::GetColorU32(colors::warning);
    case Ink::option: return IM_COL32(214, 160, 200, 255);
    case Ink::number: return IM_COL32(240, 165, 110, 255);
    case Ink::name: return IM_COL32(122, 210, 200, 255);
    case Ink::file:
    case Ink::text: return IM_COL32(163, 205, 125, 255);
    case Ink::key: return IM_COL32(214, 160, 200, 255);
    case Ink::value: return IM_COL32(163, 205, 125, 255);
    case Ink::plain: break;
    }
    return ImGui::GetColorU32(colors::text);
}

// ---- What is known

TextHelp TextView::help() {
    ScriptSession& script = editor_.script;
    if (outline_for_ != text_.buffer.version()) outline_for_ = text_.buffer.version(), outline_ = text_outline(text_.buffer);
    TextHelp h;
    h.catalogue = script.catalogue.get(), h.game = editor_.game(), h.names = script.names.get(), h.outline = &outline_;
    const CompiledGraph& compiled = script.checked().compiled;
    for (const auto& [name, at] : compiled.numbers) {
        const GraphVariable* v = script.graph().variable(name);
        if (v && at >= 0) h.numbers.emplace_back(name, std::to_string(at) + (v->owner.empty() ? " shared" : ""));
    }
    h.files = [this](ArgType type) -> const std::vector<std::string>* {
        if (files_for_ != editor_.asset_list.get()) files_.clear(), files_for_ = editor_.asset_list.get();
        const auto [it, fresh] = files_.try_emplace(type);
        if (fresh && editor_.asset_list) {
            const AssetKind kind = type == ArgType::sound ? AssetKind::sound : type == ArgType::model ? AssetKind::model : AssetKind::shader;
            for (const AssetItem& a : *editor_.asset_list) if (a.kind == kind) it->second.push_back(a.name);
        }
        return &it->second;
    };
    return h;
}

void TextView::find_marks() {
    ScriptSession& script = editor_.script;
    const std::pair now{text_.buffer.version(), script.version};
    if (marks_for_ == now) return;
    // Those from before stay where they are until the text was read.
    if (text_.state() == ScriptText::State::waiting && !text_.lines_known()) return;
    if (text_.state() == ScriptText::State::in_step && script.checked().version != script.document().version()) return;
    marks_for_ = now;
    marks_.clear();
    const TextBuffer& b = text_.buffer;
    // From the first letter of the line to its last, without a comment.
    const auto whole = [&](std::size_t line, Mark& m) {
        std::vector<TextPiece> pieces;
        read_text_line(b.line(line), b.place(line), &pieces);
        for (const TextPiece& p : pieces) if (p.ink != Ink::comment) {
            if (m.end == 0) m.begin = p.begin;
            m.end = p.end;
        }
        m.end = std::max(m.end, m.begin + 1);
        return pieces;
    };
    for (const Diagnostic& d : text_.problems()) {
        if (d.line == 0) continue;
        Mark m;
        m.line = static_cast<std::uint32_t>(std::min<std::size_t>(d.line - 1, b.lines() - 1)), m.severity = d.severity, m.message = d.message;
        static_cast<void>(whole(m.line, m));
        marks_.push_back(std::move(m));
    }
    if (text_.state() == ScriptText::State::owned && text_.line() > 0) {
        Mark m;
        m.line = static_cast<std::uint32_t>(std::min<std::size_t>(text_.line() - 1, b.lines() - 1)), m.severity = Severity::warning;
        m.message = "A node writes these lines by itself.", m.hint = "Choose below what to do with your change.";
        static_cast<void>(whole(m.line, m));
        marks_.push_back(std::move(m));
    }
    const ScriptSession::Checked& checked = script.checked();
    if (checked.version == script.document().version() && text_.lines_known()) {
        std::map<std::uint32_t, std::uint32_t> lines;
        for (std::uint32_t i = 0; i < b.lines(); ++i) if (const auto info = text_.line_info(i); info.written) lines.try_emplace(info.written, i);
        for (const GraphProblem& p : checked.problems) {
            const auto it = lines.find(p.line);
            if (p.line == 0 || it == lines.end()) continue;
            Mark m;
            m.line = it->second, m.severity = p.severity, m.message = p.message, m.hint = p.hint, m.fix = fix_label(p), m.problem = p;
            const std::vector<TextPiece> pieces = whole(m.line, m);
            // Only the word it is about, when that is known.
            const std::string_view line = b.line(m.line);
            std::string word = p.fix.from;
            for (const TextPiece& piece : pieces) {
                const std::string_view here = line.substr(piece.begin, piece.end - piece.begin);
                const bool named = word.empty() && here.size() > 1 && piece.level != TextPlace::Level::action && piece.level != TextPlace::Level::event && piece.ink != Ink::brace && p.message.find("'" + std::string(here) + "'") != std::string::npos;
                if ((!word.empty() && iequals(here, word)) || named) {
                    m.begin = piece.begin, m.end = piece.end;
                    break;
                }
            }
            marks_.push_back(std::move(m));
        }
    }
    std::stable_sort(marks_.begin(), marks_.end(), [](const Mark& x, const Mark& y) { return x.line < y.line; });
}

void TextView::find_hits() {
    const std::string key = find_ + (exact_ ? "\n1" : "\n0");
    if (hits_for_ == text_.buffer.version() && hits_of_ == key) return;
    hits_for_ = text_.buffer.version(), hits_of_ = key;
    hits_.clear();
    if (find_.empty()) return;
    const std::string text = exact_ ? text_.buffer.text() : ascii_lower(text_.buffer.text()), what = exact_ ? find_ : ascii_lower(find_);
    for (std::size_t at = 0; (at = text.find(what, at)) != std::string::npos && hits_.size() < 100000; at += what.size()) hits_.push_back({at, at + what.size()});
}

// ---- Places

float TextView::width_of(std::string_view line, std::size_t columns) const {
    float x = 0;
    int column = 0;
    for (std::size_t i = 0; i < columns && i < line.size();) {
        const auto c = static_cast<unsigned char>(line[i]);
        if (c == '\t') {
            const int to = (column / tab_size + 1) * tab_size;
            x += static_cast<float>(to - column) * letter_, column = to, ++i;
        } else if (c < 0x80) {
            x += letter_, ++column, ++i;
        } else {
            const std::size_t size = std::min<std::size_t>(text_.buffer.next(static_cast<std::size_t>(line.data() - text_.buffer.text().data()) + i) - static_cast<std::size_t>(line.data() - text_.buffer.text().data()) - i, line.size() - i);
            x += ImGui::CalcTextSize(line.data() + i, line.data() + i + size).x, ++column, i += size;
        }
    }
    return x;
}

ImVec2 TextView::place_of(std::size_t at) const {
    const std::size_t line = text_.buffer.line_of(at);
    if (code_font) ImGui::PushFont(code_font, 0);
    const float x = width_of(text_.buffer.line(line), at - text_.buffer.begin(line));
    if (code_font) ImGui::PopFont();
    return {origin_.x + x, origin_.y + (static_cast<float>(line) + 0.5f) * line_};
}

std::size_t TextView::place_at(ImVec2 screen) const {
    const TextBuffer& b = text_.buffer;
    const float row = std::floor((screen.y - origin_.y) / line_);
    const std::size_t line = row <= 0 ? 0 : std::min(static_cast<std::size_t>(row), b.lines() - 1);
    const std::string_view text = b.line(line);
    const float x = screen.x - origin_.x;
    std::size_t at = 0;
    float before = 0;
    while (at < text.size()) {
        const std::size_t next = std::max(std::min(b.next(b.begin(line) + at) - b.begin(line), text.size()), at + 1);
        const float width = width_of(text, next);
        if ((before + width) / 2 > x) break;
        before = width, at = next;
    }
    return b.begin(line) + at;
}

// ---- Changes

void TextView::change(const std::function<void(TextBuffer&, TextCaret&)>& what) {
    const TextBuffer& b = text_.buffer;
    const std::size_t count = b.lines(), from = b.line_of(text_.caret.low());
    if (text_.edit(what)) {
        const std::size_t at = std::min(from, b.line_of(std::min(text_.caret.low(), b.size())));
        for (Mark& m : marks_) if (m.line > at) m.line = static_cast<std::uint32_t>(std::clamp<std::size_t>(m.line + b.lines() - count, at, b.lines() - 1));
    }
    wanted_x_ = -1;
    reveal_ = true;
    blink_ = ImGui::GetTime();
}

void TextView::moved() {
    blink_ = ImGui::GetTime();
    const NodeId node = text_.line_info(text_.buffer.line_of(text_.caret.at)).node;
    if (node && !marked.contains(node) && on_node) on_node(node);
}

void TextView::move(std::size_t to, bool select) {
    text_.caret.at = std::min(to, text_.buffer.size());
    if (!select) text_.caret.anchor = text_.caret.at;
    text_.buffer.end_row();
    reveal_ = true;
    moved();
}

void TextView::go_to_line(std::size_t line, bool caret) {
    const TextBuffer& b = text_.buffer;
    line = std::min(line, b.lines() - 1);
    if (caret) {
        const std::string_view text = b.line(line);
        const std::size_t lead = std::min(text.find_first_not_of(" \t"), text.size());
        text_.caret.at = text_.caret.anchor = b.begin(line) + lead;
        text_.buffer.end_row();
        moved();
    }
    reveal_ = center_ = true;
}

void TextView::go_to_meaning(std::size_t at) {
    const TextTarget to = find_meaning(text_.buffer, at, help());
    if (to.line) go_to_line(*to.line), take_keys();
    else if (!to.thing.empty() && on_thing) on_thing(to.thing);
}

void TextView::next_problem(bool back) {
    find_marks();
    if (marks_.empty()) return;
    const auto now = static_cast<std::uint32_t>(text_.buffer.line_of(text_.caret.at));
    const Mark* to = nullptr;
    if (back) {
        for (const Mark& m : marks_) if (m.line < now) to = &m;
        if (!to) to = &marks_.back();
    } else {
        for (const Mark& m : marks_) if (m.line > now && !to) to = &m;
        if (!to) to = &marks_.front();
    }
    go_to_line(to->line);
}

void TextView::repair_here() {
    find_marks();
    const std::size_t line = text_.buffer.line_of(text_.caret.at);
    for (const Mark& m : marks_) {
        if (m.line != line || m.fix.empty() || !m.problem || !on_repair) continue;
        return on_repair(*m.problem);
    }
}

void TextView::tidy() {
    const std::string now = tidy_script(text_.buffer.text());
    if (now == text_.buffer.text()) return;
    const std::size_t line = text_.buffer.line_of(text_.caret.at);
    change([&](TextBuffer& b, TextCaret& c) {
        b.end_row();
        b.replace(0, b.size(), now, c.at, 0);
        b.end_row();
        c.at = c.anchor = b.begin(std::min(line, b.lines() - 1));
    });
}

bool TextView::command(std::string_view id, bool only_ask) {
    const auto run = [&](bool can, const auto& what) {
        if (can && !only_ask) what(), take_keys();
        return can;
    };
    const auto copy = [&](bool cut) {
        // Without a selection it is the whole line, as in other editors.
        TextCaret& c = text_.caret;
        const TextBuffer& b = text_.buffer;
        if (c.any()) {
            ImGui::SetClipboardText(b.text().substr(c.low(), c.high() - c.low()).c_str());
            if (cut) change([](TextBuffer& t, TextCaret& k) { t.end_row(), erase_text(t, k, true, false), t.end_row(); });
        } else {
            ImGui::SetClipboardText((std::string(b.line(b.line_of(c.at))) + "\n").c_str());
            if (cut) change([](TextBuffer& t, TextCaret& k) { delete_lines(t, k); });
        }
    };
    if (id == "edit.undo") return run(text_.can_undo(), [&] { text_.undo(), reveal_ = true, offers_open_ = false; });
    if (id == "edit.redo") return run(text_.can_redo(), [&] { text_.redo(), reveal_ = true, offers_open_ = false; });
    if (id == "edit.cut") return run(true, [&] { copy(true); });
    if (id == "edit.copy") return run(true, [&] { copy(false); });
    if (id == "edit.paste") return run(true, [&] {
        if (const char* text = ImGui::GetClipboardText()) change([&](TextBuffer& b, TextCaret& c) { paste_text(b, c, text); });
    });
    if (id == "edit.duplicate") return run(true, [&] { change([](TextBuffer& b, TextCaret& c) { copy_lines(b, c); }); });
    // From a menu, or while something else has the keys, only what is selected.
    if (id == "edit.delete") return run(active_ || text_.caret.any(), [&] { change([](TextBuffer& b, TextCaret& c) { erase_text(b, c, true, false); }); });
    if (id == "edit.select_all") return run(true, [&] { text_.caret = {text_.buffer.size(), 0}; });
    if (id == "edit.deselect") return run(true, [&] {
        if (offers_open_) offers_open_ = false;
        else if (args_open_) args_open_ = false;
        else if (find_open_) find_open_ = false;
        else text_.caret.anchor = text_.caret.at;
    });
    if (id == "edit.replace") {
        if (!only_ask) open_find(true);
        return true;
    }
    return false;
}

void TextView::open_find(bool replace) {
    const TextCaret& c = text_.caret;
    if (c.any() && c.high() - c.low() < 200) {
        const std::string text = text_.buffer.text().substr(c.low(), c.high() - c.low());
        if (text.find('\n') == std::string::npos) find_ = text;
    }
    find_open_ = want_find_ = true;
    replace_open_ |= replace;
    offers_open_ = false;
}

void TextView::replace_hits(bool all) {
    find_hits();
    if (hits_.empty()) return;
    const std::vector<Hit> hits = hits_;
    TextCaret& caret = text_.caret;
    if (!all) {
        // The one that is selected, or else the next one is shown first.
        const auto it = std::find_if(hits.begin(), hits.end(), [&](const Hit& h) { return h.begin == caret.low() && h.end == caret.high(); });
        if (it != hits.end()) change([&](TextBuffer& b, TextCaret& c) {
            b.end_row();
            b.replace(it->begin, it->end, with_, c.at, it->begin + with_.size());
            b.end_row();
            c.at = c.anchor = it->begin + with_.size();
        });
        find_hits();
        for (const Hit& h : hits_) if (h.begin >= caret.at) {
            caret = {h.end, h.begin}, reveal_ = true;
            return;
        }
        if (!hits_.empty()) caret = {hits_[0].end, hits_[0].begin}, reveal_ = true;
        return;
    }
    change([&](TextBuffer& b, TextCaret& c) {
        b.end_row();
        std::string out;
        std::size_t from = 0;
        const std::string& text = b.text();
        for (const Hit& h : hits) out.append(text, from, h.begin - from), out += with_, from = h.end;
        out.append(text, from);
        const std::size_t at = std::min(c.at, out.size());
        b.replace(0, b.size(), out, c.at, at);
        b.end_row();
        c.at = c.anchor = at;
    });
    editor_.report(Severity::info, "Replaced " + std::to_string(hits.size()) + (hits.size() == 1 ? " place." : " places."));
}

// ---- Suggestions

void TextView::open_offers() {
    take_keys();
    look_for_offers(true);
}

void TextView::look_for_offers(bool asked) {
    const TextBuffer& b = text_.buffer;
    TextHelp h = help();
    const TextSpot spot = text_spot(b, text_.caret.at);
    using Level = TextPlace::Level;
    offers_open_ = false;
    if (text_.caret.any() || spot.comment) return;
    if (!asked) {
        // Only where a list helps, and never in the middle of a text or a number.
        if (spot.level == Level::script || spot.level == Level::event || spot.level == Level::action) {
            if (spot.typed.empty() || text_.caret.at != spot.end) return;
        }
        if (spot.level == Level::key && spot.typed.empty()) return;
    }
    if (spot.level == Level::action) {
        // What often follows the action above, or the event when it is the first.
        std::string above;
        std::vector<TextPiece> pieces;
        for (std::size_t line = b.line_of(text_.caret.at); line > 0 && above.empty();) {
            --line;
            read_text_line(b.line(line), b.place(line), &pieces);
            for (const TextPiece& p : pieces) {
                if (p.level == Level::event || p.level == Level::event_open) {
                    above = spot.event;
                    break;
                }
                if (p.level == Level::action && p.ink != Ink::brace && p.ink != Ink::comment) above = b.line(line).substr(p.begin, p.end - p.begin);
            }
        }
        h.usual = usual_actions(above);
    }
    offers_ = suggest(b, text_.caret.at, h);
    if (offers_.empty()) return;
    offers_open_ = true, offers_asked_ = asked, chosen_ = false;
    offer_ = offers_first_ = 0;
    offers_begin_ = spot.begin;
}

void TextView::take_offer(std::size_t which) {
    if (which >= offers_.size()) return;
    const TextOffer o = offers_[which];
    offers_open_ = false;
    change([&](TextBuffer& b, TextCaret& c) {
        const TextSpot spot = text_spot(b, c.at);
        std::string after = o.after;
        std::size_t caret = after.find('|');
        if (caret != std::string::npos) after.erase(caret, 1);
        else caret = after.size();
        // A space that is there already is not written twice.
        if (after == " " && spot.end < b.size() && b.text()[spot.end] == ' ') after.clear(), caret = 1;
        const std::string text = o.before + o.word + after;
        const std::size_t at = spot.begin + o.before.size() + o.word.size() + caret;
        b.end_row();
        b.replace(spot.begin, spot.end, text, c.at, at);
        b.end_row();
        c.at = c.anchor = at;
    });
    args_open_ = true;
    if (!o.more) return;
    look_for_offers(true);
    offers_asked_ = false; // Enter still ends the line when nothing was chosen in it
}

// ---- Input

void TextView::letters() {
    ImGuiIO& io = ImGui::GetIO();
    const bool chord = (io.KeyCtrl && !io.KeyAlt) || io.KeySuper;
    if (!chord) {
        for (const ImWchar c : io.InputQueueCharacters) {
            if (c < 32 || c == 127 || c == 0xFFFD) continue;
            char text[5] = {};
            ImTextCharToUtf8(text, c);
            change([&](TextBuffer& b, TextCaret& k) { type_text(b, k, text); });
            args_open_ = true;
            if (is_letter(text[0]) || text[0] == '/' || text[0] == '"' || text[0] == ' ') look_for_offers(false);
            else offers_open_ = false;
        }
    }
    io.InputQueueCharacters.resize(0);
}

void TextView::keys() {
    const auto pressed = [&](ImGuiKeyChord chord) { return ImGui::Shortcut(chord, ImGuiInputFlags_Repeat | ImGuiInputFlags_RouteFocused, id_); };
    const auto once = [&](ImGuiKeyChord chord) { return ImGui::Shortcut(chord, ImGuiInputFlags_RouteFocused, id_); };
    for (const ImGuiKey key : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Tab, ImGuiKey_Backspace, ImGuiKey_Delete, ImGuiKey_Escape}) ImGui::SetKeyOwner(key, id_);
    ImGuiIO& io = ImGui::GetIO();
    const auto key = [&](ImGuiKey k) { return ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, id_); };
    const bool ctrl = io.KeyCtrl, shift = io.KeyShift, alt = io.KeyAlt;
    TextBuffer& b = text_.buffer;
    TextCaret& c = text_.caret;
    const std::size_t line = b.line_of(c.at);

    // The list of suggestions has the first word.
    if (offers_open_ && !ctrl && !alt) {
        const auto to = [&](std::size_t n) {
            offer_ = n, chosen_ = true;
            offers_first_ = std::clamp(offers_first_, offer_ + 1 > shown_offers ? offer_ + 1 - shown_offers : 0, offer_);
        };
        if (key(ImGuiKey_DownArrow)) return to((offer_ + 1) % offers_.size());
        if (key(ImGuiKey_UpArrow)) return to((offer_ + offers_.size() - 1) % offers_.size());
        if (key(ImGuiKey_PageDown)) return to(std::min(offer_ + shown_offers, offers_.size() - 1));
        if (key(ImGuiKey_PageUp)) return to(offer_ > shown_offers ? offer_ - shown_offers : 0);
        if (key(ImGuiKey_Escape)) {
            offers_open_ = false;
            return;
        }
        if (key(ImGuiKey_Tab) && !shift) return take_offer(offer_);
        if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter)) {
            // Enter takes what was begun or chosen. Otherwise it is a new line.
            const TextSpot spot = text_spot(b, c.at);
            const TextOffer& o = offers_[offer_];
            const bool number = o.ink == Ink::number && !spot.typed.empty();
            if (chosen_ || (offers_asked_ && spot.typed.empty()) || (!spot.typed.empty() && !number && !iequals(o.word, spot.word))) return take_offer(offer_);
            offers_open_ = false;
            return change([](TextBuffer& t, TextCaret& k) { type_enter(t, k); });
        }
    }

    // Keys that other editors have too.
    for (const auto& [chord, id] : {std::pair<ImGuiKeyChord, const char*>{ImGuiMod_Ctrl | ImGuiKey_Z, "edit.undo"}, {ImGuiMod_Ctrl | ImGuiKey_Y, "edit.redo"}, {ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, "edit.redo"}, {ImGuiMod_Ctrl | ImGuiKey_X, "edit.cut"}, {ImGuiMod_Ctrl | ImGuiKey_C, "edit.copy"}, {ImGuiMod_Ctrl | ImGuiKey_V, "edit.paste"}, {ImGuiMod_Ctrl | ImGuiKey_A, "edit.select_all"}, {ImGuiMod_Ctrl | ImGuiKey_D, "edit.duplicate"}}) {
        if (pressed(chord)) {
            command(id, false);
            offers_open_ = false;
            return;
        }
    }
    if (once(ImGuiMod_Ctrl | ImGuiKey_Space)) return look_for_offers(true);
    if (once(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Space)) return void(args_open_ = true);
    if (once(ImGuiMod_Ctrl | ImGuiKey_F)) return open_find(false);
    if (once(ImGuiMod_Ctrl | ImGuiKey_H)) return open_find(true);
    if (once(ImGuiMod_Ctrl | ImGuiKey_G)) return static_cast<void>(ImGui::OpenPopup("##line"));
    if (once(ImGuiMod_Ctrl | ImGuiKey_Slash)) return change([](TextBuffer& t, TextCaret& k) { comment_lines(t, k); });
    if (once(ImGuiMod_Ctrl | ImGuiKey_Period)) return repair_here();
    if (pressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_K)) return change([](TextBuffer& t, TextCaret& k) { delete_lines(t, k); });
    if (once(ImGuiMod_Alt | ImGuiMod_Shift | ImGuiKey_F)) return tidy();
    if (once(ImGuiKey_F12)) return go_to_meaning(c.at);
    if (once(ImGuiKey_F8)) return next_problem(false);
    if (once(ImGuiMod_Shift | ImGuiKey_F8)) return next_problem(true);
    if (once(ImGuiKey_F2)) {
        const TextSpot spot = text_spot(b, c.at);
        if (!spot.word.empty() && on_rename) on_rename(spot.word);
        return;
    }

    if (alt && !ctrl) {
        if (key(ImGuiKey_UpArrow)) return change([](TextBuffer& t, TextCaret& k) { move_lines(t, k, false); });
        if (key(ImGuiKey_DownArrow)) return change([](TextBuffer& t, TextCaret& k) { move_lines(t, k, true); });
        return;
    }
    const auto vertical = [&](std::ptrdiff_t by) {
        if (wanted_x_ < 0) wanted_x_ = width_of(b.line(line), c.at - b.begin(line));
        const auto to = std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(line) + by, 0, static_cast<std::ptrdiff_t>(b.lines()) - 1);
        const float keep = wanted_x_;
        move(place_at({origin_.x + keep, origin_.y + (static_cast<float>(to) + 0.5f) * line_}), shift);
        wanted_x_ = keep;
        offers_open_ = args_open_ = false;
    };
    const auto sideways = [&](std::size_t to) {
        wanted_x_ = -1;
        move(to, shift);
        offers_open_ = false;
    };
    const auto page = static_cast<std::ptrdiff_t>(std::max((high_.y - low_.y) / line_ - 2, 1.0f));
    if (key(ImGuiKey_UpArrow)) return ctrl ? ImGui::SetScrollY(ImGui::GetScrollY() - line_) : vertical(-1);
    if (key(ImGuiKey_DownArrow)) return ctrl ? ImGui::SetScrollY(ImGui::GetScrollY() + line_) : vertical(1);
    if (key(ImGuiKey_PageUp)) return vertical(-page);
    if (key(ImGuiKey_PageDown)) return vertical(page);
    if (key(ImGuiKey_LeftArrow)) return sideways(c.any() && !shift && !ctrl ? c.low() : ctrl ? b.word_begin(c.at) : b.before(c.at));
    if (key(ImGuiKey_RightArrow)) return sideways(c.any() && !shift && !ctrl ? c.high() : ctrl ? b.word_end(c.at) : b.next(c.at));
    if (key(ImGuiKey_Home)) {
        if (ctrl) return sideways(0);
        const std::string_view text = b.line(line);
        const std::size_t lead = b.begin(line) + std::min(text.find_first_not_of(" \t"), text.size());
        return sideways(c.at == lead ? b.begin(line) : lead);
    }
    if (key(ImGuiKey_End)) return sideways(ctrl ? b.size() : b.begin(line) + b.line(line).size());
    if (key(ImGuiKey_Backspace)) {
        change([&](TextBuffer& t, TextCaret& k) { erase_text(t, k, false, ctrl); });
        if (offers_open_) look_for_offers(offers_asked_);
        return;
    }
    if (key(ImGuiKey_Delete)) {
        offers_open_ = false;
        if (shift) return static_cast<void>(command("edit.cut", false));
        return change([&](TextBuffer& t, TextCaret& k) { erase_text(t, k, true, ctrl); });
    }
    if (key(ImGuiKey_Enter) || key(ImGuiKey_KeypadEnter)) {
        offers_open_ = args_open_ = false;
        return change([](TextBuffer& t, TextCaret& k) { type_enter(t, k); });
    }
    if (key(ImGuiKey_Tab) && !ctrl) return change([&](TextBuffer& t, TextCaret& k) { indent_lines(t, k, shift); });
    if (key(ImGuiKey_Escape)) return static_cast<void>(command("edit.deselect", false));
}

void TextView::mouse(bool hovered) {
    ImGuiIO& io = ImGui::GetIO();
    TextBuffer& b = text_.buffer;
    TextCaret& c = text_.caret;
    if (offers_open_ && io.MousePos.x >= offers_low_.x && io.MousePos.x < offers_high_.x && io.MousePos.y >= offers_low_.y && io.MousePos.y < offers_high_.y) return;
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && io.MousePos.x < low_.x + gutter_) {
        // The numbers select whole lines, or repair a mistake.
        const std::size_t line = b.line_of(place_at({origin_.x, io.MousePos.y}));
        c = {b.begin(line), b.begin(line)};
        for (const Mark& m : marks_) if (m.line == line && !m.fix.empty()) return repair_here();
        c.at = line + 1 < b.lines() ? b.begin(line + 1) : b.size();
        moved();
        return;
    }
    if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        const std::size_t at = place_at(io.MousePos);
        offers_open_ = args_open_ = false;
        wanted_x_ = -1;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            if (!c.any() || at < c.low() || at > c.high()) move(at, false);
            reveal_ = false;
            ImGui::OpenPopup("##menu");
            return;
        }
        if (io.KeyCtrl) {
            move(at, false);
            return go_to_meaning(at);
        }
        const int clicks = ImGui::GetMouseClickedCount(ImGuiMouseButton_Left);
        drag_ = clicks >= 3 ? 3 : clicks;
        move(at, io.KeyShift);
        reveal_ = false;
        if (drag_ == 2) {
            const TextSpot spot = text_spot(b, at);
            std::size_t begin = at, end = at;
            while (begin > b.begin(b.line_of(at)) && is_letter(b.text()[begin - 1])) --begin;
            while (end < b.size() && is_letter(b.text()[end])) ++end;
            if (begin == end && !spot.word.empty()) begin = spot.begin, end = spot.end;
            c = {end, begin};
        } else if (drag_ == 3) {
            const std::size_t line = b.line_of(at);
            c = {line + 1 < b.lines() ? b.begin(line + 1) : b.size(), b.begin(line)};
        }
        drag_from_ = c.low(), drag_to_ = c.high();
        return;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) drag_ = 0;
    if (!drag_ || !ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3)) return;
    const std::size_t at = place_at(io.MousePos);
    if (drag_ == 1) c.at = at;
    else {
        // Whole words or lines, on both sides of where it began.
        const std::size_t line = b.line_of(at);
        std::size_t begin = drag_ == 3 ? b.begin(line) : at, end = drag_ == 3 ? (line + 1 < b.lines() ? b.begin(line + 1) : b.size()) : at;
        if (drag_ == 2) {
            while (begin > b.begin(line) && is_letter(b.text()[begin - 1])) --begin;
            while (end < b.size() && is_letter(b.text()[end])) ++end;
        }
        if (at < drag_from_) c = {begin, drag_to_};
        else c = {std::max(end, drag_to_), drag_from_};
    }
    if (io.MousePos.y < low_.y) ImGui::SetScrollY(ImGui::GetScrollY() - line_ / 2);
    if (io.MousePos.y > high_.y) ImGui::SetScrollY(ImGui::GetScrollY() + line_ / 2);
}

// ---- Drawing

void TextView::draw_bar() {
    const auto button = [&](const char* name, const char* text) {
        const bool pressed = ImGui::Button(name);
        tooltip(text);
        ImGui::SameLine();
        return pressed;
    };
    if (button("Suggest", "Shows what can stand here, with help. Ctrl+Space does the same. The list also opens while you type.")) open_offers();
    if (button("Find", "Ctrl+F finds, and Ctrl+H replaces.")) open_find(false);
    if (button("Comment", "Turns the selected lines into comments, which the game does not run, and back. Ctrl+/ does the same.")) change([](TextBuffer& b, TextCaret& c) { comment_lines(b, c); }), take_keys();
    if (button("Tidy up", "Puts every line at its depth, and takes away empty lines that are too many. Shift+Alt+F does the same.")) tidy(), take_keys();
    // Where the caret is, and a way to everything else.
    static_cast<void>(help()); // brings the list up to date
    const std::uint32_t line = static_cast<std::uint32_t>(text_.buffer.line_of(text_.caret.at));
    const TextEntry* here = nullptr;
    for (const TextEntry& e : outline_) if (e.told.empty() && e.line <= line) here = &e;
    const auto name = [](const TextEntry& e) { return e.event.empty() ? e.block : e.block + " > " + e.event + (e.param.empty() ? "" : " " + e.param); };
    if (ImGui::GetContentRegionAvail().x < ImGui::GetFontSize() * 9) ImGui::NewLine();
    ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 6));
    if (ImGui::BeginCombo("##where", here ? name(*here).c_str() : "Go to an event...", ImGuiComboFlags_HeightLarge)) {
        if (ImGui::IsWindowAppearing()) filter_.clear(), ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##filter", "Type a name", &filter_);
        for (std::size_t i = 0; i < outline_.size(); ++i) {
            const TextEntry& e = outline_[i];
            if (!e.told.empty() || (!filter_.empty() && fuzzy_score(filter_, name(e)) < 0)) continue;
            ImGui::PushID(static_cast<int>(i));
            const std::string shown = e.event.empty() ? e.block : "     " + e.event + (e.param.empty() ? "" : " " + e.param);
            ImGui::PushStyleColor(ImGuiCol_Text, color(e.event.empty() ? Ink::script : Ink::event));
            const bool chosen = ImGui::Selectable(shown.c_str(), &e == here);
            ImGui::PopStyleColor();
            ImGui::PopID();
            if (chosen) {
                go_to_line(e.line), take_keys();
                break;
            }
        }
        ImGui::EndCombo();
    }
    tooltip("The event that the caret is in. Choose another one to go there.");
}

void TextView::draw_find() {
    if (!find_open_) return;
    find_hits();
    TextCaret& c = text_.caret;
    const auto go = [&](bool back) {
        if (hits_.empty()) return;
        const Hit* to = nullptr;
        if (back) {
            for (const Hit& h : hits_) if (h.end <= c.low() && h.begin < c.low()) to = &h;
            if (!to) to = &hits_.back();
        } else {
            for (const Hit& h : hits_) if (!to && h.begin >= c.high()) to = &h;
            if (!to) to = &hits_.front();
        }
        c = {to->end, to->begin};
        reveal_ = center_ = true;
        moved();
    };
    const float unit = ImGui::GetFontSize();
    if (std::exchange(want_find_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(unit * 14);
    const bool enter = ImGui::InputTextWithHint("##find", "Find", &find_, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    if (enter) go(ImGui::GetIO().KeyShift), want_find_ = true;
    if (ImGui::IsItemEdited()) {
        find_hits();
        const std::size_t from = c.low();
        const auto to = std::find_if(hits_.begin(), hits_.end(), [&](const Hit& h) { return h.begin >= from; });
        if (!hits_.empty()) c = to == hits_.end() ? TextCaret{hits_[0].end, hits_[0].begin} : TextCaret{to->end, to->begin}, reveal_ = center_ = true;
    }
    // On the next line when there is no room.
    const auto beside = [&](const char* label, float more = 0) {
        ImGui::SameLine();
        if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2 + more) ImGui::NewLine();
    };
    beside("Previous");
    if (ImGui::Button("Previous")) go(true);
    beside("Next");
    if (ImGui::Button("Next")) go(false);
    tooltip("Enter goes to the next one, and Shift+Enter back.");
    beside("Aa", unit * 2);
    ImGui::Checkbox("Aa", &exact_);
    tooltip("Capital letters count.");
    if (!replace_open_) {
        beside("Replace...");
        if (ImGui::Button("Replace...")) replace_open_ = true;
    }
    std::size_t which = 0;
    for (std::size_t i = 0; i < hits_.size(); ++i) if (hits_[i].begin == c.low() && hits_[i].end == c.high()) which = i + 1;
    if (!find_.empty()) {
        const std::string count = hits_.empty() ? "not found" : which ? std::to_string(which) + " of " + std::to_string(hits_.size()) : std::to_string(hits_.size()) + " places";
        beside(count.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", count.c_str());
    }
    beside("Close");
    if (ImGui::Button("Close") || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !active_ && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) find_open_ = replace_open_ = false, take_keys();
    if (replace_open_) {
        ImGui::SetNextItemWidth(unit * 14);
        ImGui::InputTextWithHint("##with", "Replace with", &with_);
        beside("Replace");
        ImGui::BeginDisabled(hits_.empty());
        if (ImGui::Button("Replace")) replace_hits(false);
        beside("Replace all");
        if (ImGui::Button("Replace all")) replace_hits(true);
        ImGui::EndDisabled();
    }
}

void TextView::draw_offers(ImVec2 below, float line) {
    const float unit = ImGui::GetFontSize();
    float words = 0, notes = 0;
    const std::size_t last = std::min(offers_first_ + shown_offers, offers_.size());
    for (std::size_t i = offers_first_; i < last; ++i) {
        words = std::max(words, ImGui::CalcTextSize(offers_[i].shown.c_str()).x);
        notes = std::max(notes, ImGui::CalcTextSize(offers_[i].note.c_str()).x);
    }
    words = std::clamp(words, unit * 9, unit * 24), notes = std::min(notes, unit * 19);
    const float row = std::floor(line * 1.1f), wide = words + notes + unit * 2.6f, tall = row * static_cast<float>(last - offers_first_) + 8;
    const ImVec2 view = ImGui::GetMainViewport()->Pos, room = ImGui::GetMainViewport()->Size;
    ImVec2 at{std::min(below.x - unit * 0.4f, view.x + room.x - wide - 4), below.y + 3};
    if (at.y + tall > view.y + room.y) at.y = below.y - line - tall - 3;
    at.x = std::max(at.x, view.x);
    offers_low_ = at, offers_high_ = {at.x + wide, at.y + tall};
    ImDrawList* list = ImGui::GetForegroundDrawList();
    list->AddRectFilled({at.x + 3, at.y + 3}, {offers_high_.x + 3, offers_high_.y + 3}, IM_COL32(0, 0, 0, 90), 5);
    list->AddRectFilled(at, offers_high_, ImGui::GetColorU32(ImGuiCol_PopupBg, 1.02f), 5);
    list->AddRect(at, offers_high_, faded(colors::accent, 0.55f), 5);
    ImGuiIO& io = ImGui::GetIO();
    const bool over = io.MousePos.x >= at.x && io.MousePos.x < offers_high_.x && io.MousePos.y >= at.y && io.MousePos.y < offers_high_.y;
    if (over && io.MouseWheel != 0) {
        const std::size_t most = offers_.size() > shown_offers ? offers_.size() - shown_offers : 0;
        offers_first_ = io.MouseWheel > 0 ? (offers_first_ > 3 ? offers_first_ - 3 : 0) : std::min(offers_first_ + 3, most);
        io.MouseWheel = 0;
    }
    for (std::size_t i = offers_first_; i < last; ++i) {
        const TextOffer& o = offers_[i];
        const float y = at.y + 4 + static_cast<float>(i - offers_first_) * row;
        const bool mine = over && io.MousePos.y >= y && io.MousePos.y < y + row;
        if (i == offer_ || mine) list->AddRectFilled({at.x + 3, y}, {offers_high_.x - 3, y + row}, faded(colors::accent, i == offer_ ? 0.38f : 0.16f), 3);
        const float x = at.x + unit * 1.3f, text = y + (row - unit) / 2;
        list->AddCircleFilled({at.x + unit * 0.7f, y + row / 2}, unit * 0.2f, color(o.ink));
        put(list, {x, text}, color(o.ink), o.shown, words);
        // The letters that were typed stand out.
        for (const std::uint32_t h : o.hits) {
            if (h >= o.shown.size()) continue;
            const float from = ImGui::CalcTextSize(o.shown.c_str(), o.shown.c_str() + h).x;
            if (from < words) list->AddLine({x + from, text + unit}, {x + from + letter_ - 1, text + unit}, faded(colors::text, 0.8f), 1);
        }
        put(list, {x + words + unit * 0.8f, text}, ImGui::GetColorU32(colors::quiet), o.note, notes);
        if (mine && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            take_offer(i);
            return;
        }
    }
    if (offers_.size() > shown_offers) {
        const float all = static_cast<float>(offers_.size()), top = at.y + 4 + (tall - 8) * static_cast<float>(offers_first_) / all, size = (tall - 8) * static_cast<float>(shown_offers) / all;
        list->AddRectFilled({offers_high_.x - 4, top}, {offers_high_.x - 2, top + std::max(size, 6.0f)}, faded(colors::quiet, 0.8f), 1);
    }
    // What the chosen one does, beside it.
    if (offer_ >= offers_.size()) return;
    const TextOffer& o = offers_[offer_];
    if (o.title.empty() && o.text.empty()) return;
    ImGui::PushFont(ImGui::GetIO().Fonts->Fonts[0], 0);
    const float side = ImGui::GetFontSize() * 21, inner = side - 20;
    const ImVec2 title = ImGui::CalcTextSize(o.title.c_str(), nullptr, false, inner), text = ImGui::CalcTextSize(o.text.c_str(), nullptr, false, inner);
    const std::string example = o.example.empty() ? "" : "Example: " + o.example;
    const ImVec2 more = example.empty() ? ImVec2{0, 0} : ImGui::CalcTextSize(example.c_str(), nullptr, false, inner);
    const float height = title.y + text.y + (example.empty() ? 0 : more.y + 6) + 22;
    ImVec2 box{offers_high_.x + 4, at.y};
    if (box.x + side > view.x + room.x) box.x = at.x - side - 4;
    if (box.x >= view.x) {
        box.y = std::min(box.y, view.y + room.y - height);
        list->AddRectFilled(box, {box.x + side, box.y + height}, ImGui::GetColorU32(ImGuiCol_PopupBg, 1.02f), 5);
        list->AddRect(box, {box.x + side, box.y + height}, faded(colors::accent, 0.55f), 5);
        list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {box.x + 10, box.y + 8}, ImGui::GetColorU32(colors::accent), o.title.c_str(), nullptr, inner);
        list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {box.x + 10, box.y + 13 + title.y}, ImGui::GetColorU32(colors::text), o.text.c_str(), nullptr, inner);
        if (!example.empty()) list->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {box.x + 10, box.y + 19 + title.y + text.y}, ImGui::GetColorU32(colors::quiet), example.c_str(), nullptr, inner);
    }
    ImGui::PopFont();
}

void TextView::draw_args(ImVec2 above, float line) {
    args_ = arg_help(text_.buffer, text_.caret.at, help());
    if (!args_ || args_->now == 0) return;
    // One line with the settings, and what the one at the caret means.
    const float unit = ImGui::GetFontSize();
    float wide = 0;
    for (const std::string& p : args_->parts) wide += ImGui::CalcTextSize(p.c_str()).x + letter_;
    const std::string& text = args_->now_text;
    ImFont* plain = ImGui::GetIO().Fonts->Fonts[0];
    ImGui::PushFont(plain, 0);
    const ImVec2 size = text.empty() ? ImVec2{0, 0} : ImGui::CalcTextSize(text.c_str(), nullptr, false, unit * 30);
    ImGui::PopFont();
    const ImVec2 view = ImGui::GetMainViewport()->Pos, room = ImGui::GetMainViewport()->Size;
    const float width = std::max(wide, size.x) + 20, height = unit + 14 + (text.empty() ? 0 : size.y + 4);
    ImVec2 at{std::clamp(above.x - unit, view.x, std::max(view.x, view.x + room.x - width)), above.y - height - 4};
    if (at.y < view.y) at.y = above.y + line + 4;
    ImDrawList* list = ImGui::GetForegroundDrawList();
    list->AddRectFilled(at, {at.x + width, at.y + height}, ImGui::GetColorU32(ImGuiCol_PopupBg, 1.02f), 5);
    list->AddRect(at, {at.x + width, at.y + height}, ImGui::GetColorU32(ImGuiCol_Border), 5);
    float x = at.x + 10;
    for (std::size_t i = 0; i < args_->parts.size(); ++i) {
        const std::string& p = args_->parts[i];
        const float w = ImGui::CalcTextSize(p.c_str()).x;
        if (i == args_->now) list->AddRectFilled({x - 3, at.y + 4}, {x + w + 3, at.y + unit + 9}, faded(colors::accent, 0.35f), 3);
        list->AddText({x, at.y + 6}, i == 0 ? color(Ink::action) : ImGui::GetColorU32(i == args_->now ? colors::text : colors::quiet), p.c_str());
        x += w + letter_;
    }
    if (!text.empty()) list->AddText(plain, ImGui::GetFontSize(), {at.x + 10, at.y + unit + 13}, ImGui::GetColorU32(colors::text), text.c_str(), nullptr, unit * 30);
}

void TextView::draw_hover() {
    ImGuiIO& io = ImGui::GetIO();
    const std::size_t at = place_at(io.MousePos);
    const std::size_t line = text_.buffer.line_of(at), column = at - text_.buffer.begin(line);
    const bool gutter = io.MousePos.x < low_.x + gutter_;
    // Only over letters, and not over the empty room behind them.
    if (!gutter && (io.MousePos.x > place_of(text_.buffer.begin(line) + text_.buffer.line(line).size()).x + letter_ || io.MousePos.y > origin_.y + static_cast<float>(text_.buffer.lines()) * line_)) return;
    std::vector<const Mark*> marks;
    for (const Mark& m : marks_) if (m.line == line && (gutter || (column >= m.begin && column <= m.end))) marks.push_back(&m);
    const auto word = gutter ? std::nullopt : word_help(text_.buffer, at, help());
    const TextSync::Line info = text_.line_info(line);
    if (marks.empty() && !word && !(gutter && info.made)) return;
    if (!ImGui::BeginTooltip()) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30);
    for (const Mark* m : marks) {
        ImGui::PushStyleColor(ImGuiCol_Text, color_of(m->severity));
        ImGui::TextUnformatted(m->message.c_str());
        ImGui::PopStyleColor();
        if (!m->hint.empty()) ImGui::TextUnformatted(m->hint.c_str());
        if (!m->fix.empty()) ImGui::TextColored(colors::accent, "%s: click the mark beside the line, or press Ctrl+. there", m->fix.c_str());
    }
    if (word && (marks.empty() || marks[0]->message.find(word->text) == std::string::npos)) {
        if (!marks.empty()) ImGui::Separator();
        ImGui::TextColored(colors::accent, "%s", word->title.c_str());
        if (!word->message.empty()) message_text(word->message);
        if (!word->text.empty()) ImGui::TextUnformatted(word->text.c_str());
        if (!word->example.empty()) ImGui::TextDisabled("Example: %s", word->example.c_str());
    }
    if (info.made && info.node) {
        const GraphNode* n = editor_.script.graph().find(info.node);
        if (n) ImGui::TextDisabled("The node '%s' writes this line. Change it there.", node_title(*n, *editor_.script.catalogue).c_str());
    }
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void TextView::draw_code(ImVec2 size) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiIO& io = ImGui::GetIO();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, editor_.settings.high_contrast ? ImVec4{0, 0, 0, 1} : ImVec4{0.075f, 0.082f, 0.098f, 1});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    const bool open = ImGui::BeginChild("##code", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (!open) {
        ImGui::EndChild();
        return;
    }
    if (code_font) ImGui::PushFont(code_font, 0);
    TextBuffer& b = text_.buffer;
    const float unit = ImGui::GetFontSize();
    line_ = std::floor(unit * 1.35f);
    letter_ = ImGui::CalcTextSize("0").x;
    gutter_ = letter_ * static_cast<float>(std::max<std::size_t>(std::to_string(b.lines()).size(), 3) + 3) + 4;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (widest_for_ != b.version()) {
        widest_for_ = b.version();
        std::size_t most = 0;
        for (std::size_t i = 0; i < b.lines(); ++i) {
            const std::string_view l = b.line(i);
            most = std::max(most, l.size() + static_cast<std::size_t>(std::count(l.begin(), l.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(l.size(), 16)), '\t')) * (tab_size - 1));
        }
        widest_ = static_cast<float>(std::min<std::size_t>(most, 4000) + 6);
    }
    low_ = window->InnerRect.Min, high_ = window->InnerRect.Max;
    const ImVec2 start = ImGui::GetCursorScreenPos();
    origin_ = {start.x + gutter_, start.y + 4};
    const ImVec2 full{std::max(gutter_ + widest_ * letter_, high_.x - low_.x), std::max(static_cast<float>(b.lines()) * line_ + line_ * 3, high_.y - low_.y)};
    id_ = window->GetID("##text");
    ImGui::ItemSize(full);
    const ImRect box{start, {start.x + full.x, start.y + full.y}};
    ImGui::ItemAdd(box, id_);
    const bool hovered = ImGui::ItemHoverable(ImRect{low_, high_}, id_, 0);

    // As a text field does it: it keeps the keys until something else is clicked.
    active_ = g.ActiveId == id_;
    if ((hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) || (want_keys_ && (g.ActiveId == 0 || active_) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))) {
        ImGui::SetActiveID(id_, window);
        ImGui::SetFocusID(id_, window);
        ImGui::FocusWindow(window);
        active_ = in_hand_ = true, want_keys_ = false;
    } else if (active_ && !hovered && drag_ == 0 && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        const bool in_list = offers_open_ && io.MousePos.x >= offers_low_.x && io.MousePos.x < offers_high_.x && io.MousePos.y >= offers_low_.y && io.MousePos.y < offers_high_.y;
        if (!in_list) ImGui::ClearActiveID(), active_ = false, offers_open_ = args_open_ = false;
    }
    if (active_ && g.NavWindow && g.NavWindow->RootWindow != window->RootWindow) ImGui::ClearActiveID(), active_ = false, offers_open_ = false;
    find_marks();
    if (active_) {
        g.ActiveIdAllowOverlap = drag_ == 0;
        g.ActiveIdUsingNavDirMask |= (1 << ImGuiDir_Left) | (1 << ImGuiDir_Right) | (1 << ImGuiDir_Up) | (1 << ImGuiDir_Down);
        g.WantTextInputNextFrame = 1;
        g.PlatformImeData.WantVisible = g.PlatformImeData.WantTextInput = true;
        g.PlatformImeData.InputPos = place_of(std::min(text_.caret.at, b.size()));
        g.PlatformImeData.InputLineHeight = unit;
        g.PlatformImeData.ViewportId = window->Viewport->ID;
        keys();
        if (active_) letters();
        find_marks();
    }
    mouse(hovered);
    if (hovered) ImGui::SetMouseCursor(io.MousePos.x < low_.x + gutter_ ? ImGuiMouseCursor_Arrow : io.KeyCtrl ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_TextInput);

    TextCaret& c = text_.caret;
    c.at = std::min(c.at, b.size()), c.anchor = std::min(c.anchor, b.size());
    const std::size_t caret_line = b.line_of(c.at);
    if (std::exchange(reveal_, false)) {
        const float y = static_cast<float>(caret_line) * line_, view = high_.y - low_.y, now = ImGui::GetScrollY();
        const bool seen = y >= now + line_ && y + line_ * 2.5f <= now + view;
        if (center_ && !seen) ImGui::SetScrollY(std::max(y - view * 0.35f, 0.0f));
        else if (y < now) ImGui::SetScrollY(y);
        else if (y + line_ * 2 > now + view) ImGui::SetScrollY(y + line_ * 2 - view);
        const float x = width_of(b.line(caret_line), c.at - b.begin(caret_line)), left = ImGui::GetScrollX(), wide = high_.x - low_.x - gutter_;
        if (x + letter_ * 6 < wide) ImGui::SetScrollX(0);
        else if (x < left) ImGui::SetScrollX(std::max(x - letter_ * 4, 0.0f));
        else if (x + letter_ * 3 > left + wide) ImGui::SetScrollX(x + letter_ * 6 - wide);
        center_ = false;
    }

    ImDrawList* list = window->DrawList;
    const std::size_t first = std::min(static_cast<std::size_t>(std::max((low_.y - origin_.y) / line_, 0.0f)), b.lines() - 1);
    const std::size_t last = std::min(first + static_cast<std::size_t>((high_.y - low_.y) / line_) + 2, b.lines());
    if (pieces_for_ != b.version() * 2 + (editor_.game() == GameKind::et260b) || pieces_first_ != first || pieces_.size() != last - first) {
        pieces_for_ = b.version() * 2 + (editor_.game() == GameKind::et260b), pieces_first_ = first;
        pieces_.resize(last - first);
        for (std::size_t i = first; i < last; ++i) read_text_line(b.line(i), b.place(i), &pieces_[i - first], editor_.script.catalogue.get(), editor_.game());
    }
    std::size_t here = 0;
    const std::size_t there = active_ && !c.any() ? other_bracket(b, c.at, &here) : std::string::npos;
    // Other places of the word at the caret.
    std::string word;
    if (active_) {
        if (c.any() && c.high() - c.low() < 100) word = b.text().substr(c.low(), c.high() - c.low());
        else if (!c.any()) {
            std::size_t begin = c.at, end = c.at;
            while (begin > 0 && is_letter(b.text()[begin - 1])) --begin;
            while (end < b.size() && is_letter(b.text()[end])) ++end;
            word = b.text().substr(begin, end - begin);
        }
        if (word.size() < 2 || word.find('\n') != std::string::npos || word.find_first_not_of("0123456789 \t") == std::string::npos) word.clear();
    }
    list->PushClipRect({low_.x + gutter_ - 4, low_.y}, high_, true);
    const auto rect = [&](std::size_t line, std::size_t from, std::size_t to, ImU32 col, float more = 0) {
        const std::string_view t = b.line(line);
        const float y = origin_.y + static_cast<float>(line) * line_;
        list->AddRectFilled({origin_.x + width_of(t, from), y}, {origin_.x + width_of(t, to) + more, y + line_}, col, more > 0 ? 0.0f : 2.0f);
    };
    std::size_t mark = static_cast<std::size_t>(std::lower_bound(marks_.begin(), marks_.end(), first, [](const Mark& m, std::size_t l) { return m.line < l; }) - marks_.begin());
    std::size_t hit = static_cast<std::size_t>(std::lower_bound(hits_.begin(), hits_.end(), b.begin(first), [](const Hit& h, std::size_t at) { return h.end < at; }) - hits_.begin());
    if (find_open_) find_hits();
    for (std::size_t i = first; i < last; ++i) {
        const std::string_view t = b.line(i);
        const std::size_t begin = b.begin(i), end = begin + t.size();
        const float y = origin_.y + static_cast<float>(i) * line_, text = y + (line_ - unit) / 2;
        const TextSync::Line info = text_.line_shown(i);
        if (i == caret_line) list->AddRectFilled({low_.x, y}, {high_.x, y + line_}, faded(colors::text, active_ ? 0.05f : 0.025f));
        if (info.made && !t.empty()) list->AddRectFilled({low_.x, y}, {high_.x, y + line_}, faded(colors::quiet, 0.07f));
        if (glow && info.node) if (const auto it = glow->find(info.node); it != glow->end()) list->AddRectFilled({low_.x, y}, {high_.x, y + line_}, faded(colors::good, 0.30f * it->second));
        // Lines for the depth.
        int depth = depth_of(b.place(i).level);
        if (const std::size_t lead = t.find_first_not_of(" \t"); lead != std::string_view::npos && t[lead] == '}') --depth;
        for (int d = 0; d < depth; ++d) list->AddLine({origin_.x + static_cast<float>(d * tab_size) * letter_ + 1, y}, {origin_.x + static_cast<float>(d * tab_size) * letter_ + 1, y + line_}, faded(colors::text, 0.08f));
        if (find_open_) for (; hit < hits_.size() && hits_[hit].begin <= end; ++hit) if (hits_[hit].begin >= begin) rect(i, hits_[hit].begin - begin, std::min(hits_[hit].end, end) - begin, faded(colors::warning, 0.28f));
        if (!word.empty() && !find_open_) {
            for (std::size_t at = 0; (at = t.find(word, at)) != std::string_view::npos; at += word.size()) {
                const bool alone = (at == 0 || !is_letter(t[at - 1])) && (at + word.size() >= t.size() || !is_letter(t[at + word.size()]));
                if (alone || c.any()) rect(i, at, at + word.size(), faded(colors::text, 0.10f));
            }
        }
        if (c.any() && c.low() <= end && c.high() >= begin && c.high() > begin) rect(i, std::max(c.low(), begin) - begin, std::min(c.high(), end) - begin, ImGui::GetColorU32(ImGuiCol_TextSelectedBg), c.high() > end ? letter_ * 0.7f : 0.01f);
        if (there != std::string::npos) for (const std::size_t at : {here, there}) if (at >= begin && at < end) {
            const float x = origin_.x + width_of(t, at - begin);
            list->AddRect({x - 1, y + 1}, {x + letter_ + 1, y + line_ - 1}, ImGui::GetColorU32(colors::accent), 2);
        }
        for (const TextPiece& p : pieces_[i - first]) {
            const float x = origin_.x + width_of(t, p.begin);
            if (x > high_.x) break;
            // A word that is still being written is not wrong yet.
            const bool begun = active_ && i == caret_line && c.at == begin + p.end;
            ImU32 col = color(begun && p.ink == Ink::unknown ? Ink::plain : p.ink);
            if (info.made && p.ink != Ink::comment) col = (col & 0x00FFFFFFu) | (170u << 24);
            // A piece can hold a tab, which letters cannot draw.
            for (std::size_t from = p.begin; from < p.end;) {
                std::size_t to = t.find('\t', from);
                to = std::min<std::size_t>(to, p.end);
                if (to > from) list->AddText({origin_.x + width_of(t, from), text}, col, t.data() + from, t.data() + to);
                from = to + 1;
            }
        }
        for (; mark < marks_.size() && marks_[mark].line <= i; ++mark) {
            const Mark& m = marks_[mark];
            // Not while the word is still being written.
            if (active_ && i == caret_line && (text_.state() == ScriptText::State::waiting || offers_open_)) continue;
            squiggle(list, origin_.x + width_of(t, m.begin), origin_.x + std::max(width_of(t, m.end), width_of(t, m.begin) + letter_), y + line_ - 3, ImGui::GetColorU32(color_of(m.severity)));
        }
        if (active_ && i == caret_line && std::fmod(ImGui::GetTime() - blink_, 1.2) < 0.8) {
            const float x = origin_.x + width_of(t, c.at - begin);
            list->AddLine({x, y + 1}, {x, y + line_ - 1}, ImGui::GetColorU32(colors::text), 1.5f);
        }
    }
    if (b.size() == 0 && !active_) list->AddText({origin_.x, origin_.y + (line_ - unit) / 2}, ImGui::GetColorU32(colors::quiet), "Click here and write a script. Ctrl+Space shows what can stand here.");
    list->PopClipRect();

    // The numbers of the lines, and marks beside them.
    list->PushClipRect(low_, {low_.x + gutter_, high_.y}, true);
    list->AddRectFilled(low_, {low_.x + gutter_ - 5, high_.y}, editor_.settings.high_contrast ? IM_COL32_BLACK : IM_COL32(15, 17, 21, 255));
    for (std::size_t i = first; i < last; ++i) {
        const float y = origin_.y + static_cast<float>(i) * line_;
        char number[16];
        const int n = std::snprintf(number, sizeof number, "%zu", i + 1);
        list->AddText({low_.x + gutter_ - 9 - letter_ * static_cast<float>(n), y + (line_ - unit) / 2}, faded(i == caret_line ? colors::text : colors::quiet, i == caret_line ? 1.0f : 0.65f), number);
        if (const NodeId node = text_.line_shown(i).node; node && marked.contains(node)) list->AddRectFilled({low_.x + gutter_ - 7, y}, {low_.x + gutter_ - 5, y + line_}, ImGui::GetColorU32(colors::selected));
    }
    for (const Mark& m : marks_) {
        if (m.line < first || m.line >= last) continue;
        const ImVec2 at{low_.x + letter_ * 0.9f, origin_.y + (static_cast<float>(m.line) + 0.5f) * line_};
        const ImU32 col = ImGui::GetColorU32(color_of(m.severity));
        list->AddCircleFilled(at, unit * 0.27f, col);
        if (!m.fix.empty()) list->AddText({at.x - letter_ * 0.5f, at.y - unit * 0.5f}, IM_COL32(20, 20, 24, 255), "+");
    }
    list->PopClipRect();
    // Where mistakes and finds are in the whole script, at the right edge.
    const auto tick = [&](std::size_t line, ImU32 col) {
        const float y = low_.y + (high_.y - low_.y) * (static_cast<float>(line) + 0.5f) / static_cast<float>(std::max<std::size_t>(b.lines(), 40));
        list->AddRectFilled({high_.x - 5, y - 1}, {high_.x, y + 2}, col);
    };
    if (find_open_ && hits_.size() < 2000) for (const Hit& h : hits_) tick(b.line_of(h.begin), faded(colors::warning, 0.6f));
    for (const Mark& m : marks_) tick(m.line, ImGui::GetColorU32(color_of(m.severity)));

    const ImVec2 at = place_of(c.at);
    const bool visible = at.y > low_.y && at.y < high_.y && at.x >= low_.x + gutter_ - 4 && at.x < high_.x;
    if (offers_open_ && (!active_ || c.at < offers_begin_)) offers_open_ = false;
    if (active_ && visible && args_open_ && !c.any()) draw_args({std::max(place_of(b.begin(caret_line) + std::min(b.line(caret_line).find_first_not_of(" \t"), b.line(caret_line).size())).x, low_.x + gutter_) + unit, at.y - line_ / 2}, line_);
    if (active_ && visible && offers_open_) draw_offers({place_of(offers_begin_).x, at.y + line_ / 2}, line_);
    if (code_font) ImGui::PopFont();

    if (hovered && !offers_open_ && drag_ == 0 && ImGui::IsMouseHoveringRect(low_, high_) && g.HoverItemDelayTimer >= g.Style.HoverDelayNormal * 0.6f) draw_hover();
    if (hovered) g.HoverItemDelayId = id_;

    if (ImGui::BeginPopup("##menu")) {
        const TextSpot spot = text_spot(b, c.at);
        bool can_fix = false;
        for (const Mark& m : marks_) if (m.line == caret_line && !m.fix.empty()) {
            if (ImGui::MenuItem(m.fix.c_str(), "Ctrl+.")) repair_here();
            can_fix = true;
            break;
        }
        if (can_fix) ImGui::Separator();
        if (ImGui::MenuItem("Go to what it means", "F12", false, !spot.word.empty())) go_to_meaning(c.at);
        if (ImGui::MenuItem("Rename everywhere...", "F2", false, !spot.word.empty()) && on_rename) on_rename(spot.word);
        if (ImGui::MenuItem("Suggest", "Ctrl+Space")) open_offers();
        ImGui::Separator();
        for (const auto& [name, id, keys] : {std::tuple{"Cut", "edit.cut", "Ctrl+X"}, {"Copy", "edit.copy", "Ctrl+C"}, {"Paste", "edit.paste", "Ctrl+V"}, {"Select all", "edit.select_all", "Ctrl+A"}}) if (ImGui::MenuItem(name, keys)) command(id, false);
        ImGui::Separator();
        if (ImGui::MenuItem("Comment", "Ctrl+/")) change([](TextBuffer& t, TextCaret& k) { comment_lines(t, k); }), take_keys();
        if (ImGui::MenuItem("Tidy up", "Shift+Alt+F")) tidy(), take_keys();
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##line")) {
        if (ImGui::IsWindowAppearing()) go_line_.clear(), ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
        if (ImGui::InputTextWithHint("##number", "Line", &go_line_, ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue)) {
            const int n = std::atoi(go_line_.c_str());
            if (n > 0) go_to_line(static_cast<std::size_t>(n) - 1);
            take_keys();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::EndChild();
}

void TextView::draw_status() {
    using State = ScriptText::State;
    ImGui::AlignTextToFramePadding();
    switch (text_.state()) {
    case State::in_step: {
        std::size_t wrong = 0, strange = 0;
        for (const Mark& m : marks_) ++(m.severity >= Severity::error ? wrong : strange);
        if (wrong + strange == 0) ImGui::TextColored(colors::good, "In step with the nodes. No mistakes found.");
        else {
            ImGui::TextColored(wrong ? colors::bad : colors::warning, "In step with the nodes. %zu %s", wrong + strange, wrong + strange == 1 ? "line needs a look." : "lines need a look.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Next")) next_problem(false), take_keys();
            tooltip("Goes to the next mistake. F8 does the same.");
        }
        break;
    }
    case State::waiting: ImGui::TextDisabled("Reading..."); break;
    case State::broken:
        ImGui::PushStyleColor(ImGuiCol_Text, colors::warning);
        ImGui::TextWrapped("Not finished, so the nodes wait. %s", text_.why().c_str());
        ImGui::PopStyleColor();
        if (ImGui::Button("Show it") && !text_.problems().empty()) go_to_line(text_.problems().back().line ? text_.problems().back().line - 1 : 0), take_keys();
        ImGui::SameLine();
        if (ImGui::Button("Back to the nodes")) text_.use_nodes();
        tooltip("Writes the text again as the nodes say it. Undo brings yours back.");
        break;
    case State::owned: {
        const GraphNode* n = text_.owner() ? editor_.script.graph().find(text_.owner()) : nullptr;
        ImGui::PushStyleColor(ImGuiCol_Text, colors::warning);
        if (n) ImGui::TextWrapped("The node '%s' writes line %u by itself, so this change cannot go into it.", node_title(*n, *editor_.script.catalogue).c_str(), text_.line());
        else ImGui::TextWrapped("Nodes write these lines by themselves, so this change cannot go into them.");
        ImGui::PopStyleColor();
        if (text_.can_take_apart()) {
            if (ImGui::Button("Turn into plain nodes")) text_.take_apart(), take_keys();
            tooltip("Every line of this script becomes a node of its own, just as you wrote it. The node that made these lines goes. Undo brings it back.");
            ImGui::SameLine();
        }
        if (ImGui::Button("Back to the nodes")) text_.use_nodes(), take_keys();
        tooltip("Writes the text again as the nodes say it. Undo brings yours back.");
        if (n) {
            ImGui::SameLine();
            if (ImGui::Button("Show the node") && on_node) on_node(n->id);
        }
        break;
    }
    case State::clash:
        ImGui::PushStyleColor(ImGuiCol_Text, colors::warning);
        ImGui::TextWrapped("The nodes changed at the same place while this text was not finished.");
        ImGui::PopStyleColor();
        if (ImGui::Button("Use my text")) text_.use_text(), take_keys();
        ImGui::SameLine();
        if (ImGui::Button("Use the nodes")) text_.use_nodes(), take_keys();
        break;
    }
}

void TextView::draw(ImVec2 size) {
    ImGui::PushID("text");
    const float bottom = ImGui::GetCursorPosY() + size.y;
    draw_bar();
    draw_find();
    const float unit = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
    const float status = text_.unfinished() ? unit + ImGui::GetTextLineHeight() * 2 + ImGui::GetStyle().ItemSpacing.y * 2 : unit;
    draw_code({0, std::max(bottom - ImGui::GetCursorPosY() - status, unit * 3)});
    draw_status();
    ImGui::PopID();
}

} // namespace spline
