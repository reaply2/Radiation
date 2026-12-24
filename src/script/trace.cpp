#include "script/trace.h"

#include "core/platform.h"

#include <charconv>

namespace spline {
namespace {

// The log has other spaces and quotes than the file.
std::string plain(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c != '"' && static_cast<unsigned char>(c) > ' ') out += c;
    }
    return ascii_lower(out);
}
std::string plain(const ScriptAction& action) {
    std::string out = plain(action.name);
    for (const std::string& a : action.args) out += plain(a);
    return out;
}

} // namespace

std::vector<TraceStep> ScriptTrace::add(std::string_view text) {
    std::vector<TraceStep> out;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        if (rest_.size() < 4096) rest_ += text.substr(0, std::min<std::size_t>(std::min(end, text.size()), 4096));
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
        if (auto step = read(rest_)) out.push_back(std::move(*step));
        rest_.clear();
    }
    return out;
}

std::optional<TraceStep> ScriptTrace::read(std::string_view raw) {
    std::string line;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '^' && i + 1 < raw.size()) ++i; // a colour
        else if (static_cast<unsigned char>(raw[i]) >= ' ') line += raw[i];
    }
    // "123 : (name) GScript Action: wm_announce "text"", and before that what
    // ET: Legacy adds, the time of the program.
    const std::size_t open = line.find(" : ("), mark = line.find(") GScript ");
    if (open == std::string::npos || mark == std::string::npos || mark < open + 4) return std::nullopt;
    TraceStep step;
    const std::size_t number = line.find_last_of(' ', open == 0 ? 0 : open - 1);
    std::from_chars(line.data() + (number == std::string::npos ? 0 : number + 1), line.data() + open, step.time);
    step.name = line.substr(open + 4, mark - open - 4);
    std::string_view what = std::string_view(line).substr(mark + 10);
    if (what.starts_with("Event Not Handled: ")) step.event = true, step.handled = false, what.remove_prefix(19);
    else if (what.starts_with("Event: ")) step.event = true, what.remove_prefix(7);
    else if (what.starts_with("Action: ")) what.remove_prefix(8);
    else return std::nullopt;
    while (what.ends_with(' ')) what.remove_suffix(1);
    step.text = what;

    const ScriptBlock* block = script_.find(step.name);
    if (!block || !step.handled) return step;
    const auto number_of = static_cast<std::uint32_t>(block - script_.blocks.data());
    const std::string wanted = plain(what);
    ScriptPlace& now = at_[ascii_lower(step.name)];
    if (step.event) {
        // The same words, or else the first with this event: for some, such as
        // pain, the script has a limit and the log the value.
        std::optional<std::uint32_t> found, close;
        const std::string event = ascii_lower(what.substr(0, what.find(' ')));
        for (std::uint32_t h = 0; h < block->handlers.size() && !found; ++h) {
            const ScriptHandler& handler = block->handlers[h];
            if (!iequals(handler.event, event)) continue;
            if (plain(handler.event + handler.param()) == wanted) found = h;
            else if (!close) close = h;
        }
        if (!found) found = close;
        if (!found) return step;
        now = {number_of, *found, -1};
        step.place = now;
        return step;
    }
    // The next one of the same event is most likely. After an interruption it can be another event.
    const auto in_handler = [&](std::uint32_t h, std::int32_t from) -> std::optional<ScriptPlace> {
        const auto& actions = block->handlers[h].actions;
        for (std::size_t i = 0; i < actions.size(); ++i) {
            const std::size_t a = (i + static_cast<std::size_t>(std::max(from, 0))) % actions.size();
            if (plain(actions[a]) == wanted) return ScriptPlace{number_of, h, static_cast<std::int32_t>(a)};
        }
        return std::nullopt;
    };
    if (now.block == number_of && now.handler < block->handlers.size()) step.place = in_handler(now.handler, now.action + 1);
    for (std::uint32_t h = 0; h < block->handlers.size() && !step.place; ++h) step.place = in_handler(h, 0);
    if (step.place) now = *step.place;
    return step;
}

} // namespace spline
