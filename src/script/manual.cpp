#include "script/manual.h"

#include "core/color_text.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/edit.h"
#include "script/node_list.h"
#include "script/simulate.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <set>

namespace spline {

namespace {

using nlohmann::json;

std::string escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

// A text of the game with its colours.
std::string colored(std::string_view text) {
    if (text.find('^') == std::string_view::npos) return escape(text);
    std::string out = "<span class=\"game\">";
    for (const ColorRun& run : color_runs(text)) {
        if (!run.code) {
            out += escape(run.text);
            continue;
        }
        const auto c = text_color(run.code);
        char style[48];
        std::snprintf(style, sizeof style, "<span style=\"color:#%02x%02x%02x\">", c[0], c[1], c[2]);
        out += style + escape(run.text) + "</span>";
    }
    return out + "</span>";
}

std::string without_tags(std::string_view html) {
    std::string out;
    bool tag = false;
    for (const char c : html) {
        if (c == '<') tag = true, out += ' ';
        else if (c == '>') tag = false;
        else if (!tag) out += c == '\n' ? ' ' : c;
    }
    std::string tidy;
    for (const char c : out) {
        if (c != ' ' || (!tidy.empty() && tidy.back() != ' ')) tidy += c;
    }
    return tidy;
}

std::vector<std::string> lines_of(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string line(text.substr(0, end));
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(std::move(line));
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return out;
}

std::string trimmed(std::string text) {
    while (!text.empty() && text.back() == ' ') text.pop_back();
    text.erase(0, std::min(text.find_first_not_of(' '), text.size()));
    return text;
}

// Turns our own texts into HTML. Only what they use: headings, lists, tables,
// pictures, notes that begin with >, **names**, `code` and [links](page).
class Markdown {
public:
    std::map<std::string, std::string> pages; // of titles in small letters. A name in ** becomes a link
    std::set<std::string> known;              // all pages
    std::vector<std::string>& pictures;
    std::vector<std::string>& problems;
    std::filesystem::path picture_folder;
    std::string here; // the page that is being written

    Markdown(std::vector<std::string>& pictures_, std::vector<std::string>& problems_) : pictures(pictures_), problems(problems_) {}

    std::string link(const std::string& page, const std::string& html) {
        if (!known.contains(page.substr(0, page.find('#')))) problems.push_back(here + ": a link to '" + page + "', which does not exist.");
        const std::size_t mark = page.find('#');
        return "<a href=\"" + page.substr(0, mark) + ".html" + (mark == std::string::npos ? "" : page.substr(mark)) + "\">" + html + "</a>";
    }

    std::string figure(const std::string& file, const std::string& caption) {
        std::error_code ec;
        if (!std::filesystem::exists(picture_folder / path_from_utf8(file), ec)) problems.push_back(here + ": the picture '" + file + "' is missing.");
        if (std::find(pictures.begin(), pictures.end(), file) == pictures.end()) pictures.push_back(file);
        return "<figure><a href=\"pictures/" + escape(file) + "\"><img loading=\"lazy\" src=\"pictures/" + escape(file) + "\" alt=\"" + escape(caption) + "\"></a>" + (caption.empty() ? "" : "<figcaption>" + inline_text(caption) + "</figcaption>") + "</figure>\n";
    }

    std::string inline_text(std::string_view text) {
        std::string out;
        for (std::size_t i = 0; i < text.size();) {
            if (text[i] == '`') {
                if (const std::size_t end = text.find('`', i + 1); end != std::string_view::npos) {
                    out += "<code>" + escape(text.substr(i + 1, end - i - 1)) + "</code>";
                    i = end + 1;
                    continue;
                }
            }
            if (text.substr(i, 2) == "**") {
                if (const std::size_t end = text.find("**", i + 2); end != std::string_view::npos) {
                    const std::string name(text.substr(i + 2, end - i - 2));
                    const auto page = pages.find(ascii_lower(name));
                    const std::string html = "<b>" + escape(name) + "</b>";
                    out += page != pages.end() && page->second != here ? link(page->second, html) : html;
                    i = end + 2;
                    continue;
                }
            }
            if (text[i] == '[') {
                const std::size_t middle = text.find("](", i), end = middle == std::string_view::npos ? middle : text.find(')', middle);
                if (end != std::string_view::npos) {
                    out += link(std::string(text.substr(middle + 2, end - middle - 2)), inline_text(text.substr(i + 1, middle - i - 1)));
                    i = end + 1;
                    continue;
                }
            }
            out += escape(text.substr(i, 1));
            ++i;
        }
        return out;
    }

    std::string blocks(std::string_view text) {
        std::string out, paragraph;
        const auto flush = [&] {
            if (!paragraph.empty()) out += "<p>" + inline_text(paragraph) + "</p>\n";
            paragraph.clear();
        };
        const std::vector<std::string> lines = lines_of(text);
        const auto numbered = [](const std::string& l) { return l.find(". ") < 3 && l[0] >= '0' && l[0] <= '9'; };
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const std::string& line = lines[i];
            if (line.empty()) {
                flush();
            } else if (line.starts_with("#")) {
                flush();
                const std::size_t level = line.find_first_not_of('#');
                const std::string title = trimmed(line.substr(level)), tag = "h" + std::to_string(std::min<std::size_t>(level, 4));
                std::string id;
                for (const char c : ascii_lower(title)) id += (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? c : '-';
                out += "<" + tag + " id=\"" + id + "\">" + inline_text(title) + "</" + tag + ">\n";
            } else if (line.starts_with("![")) {
                flush();
                const std::size_t middle = line.find("](");
                if (middle == std::string::npos || line.back() != ')') problems.push_back(here + ": a picture is written wrongly: " + line);
                else out += figure(line.substr(middle + 2, line.size() - middle - 3), line.substr(2, middle - 2));
            } else if (line.starts_with("- ") || numbered(line)) {
                flush();
                const bool order = !line.starts_with("- ");
                out += order ? "<ol>\n" : "<ul>\n";
                for (; i < lines.size(); ++i) {
                    if (lines[i].starts_with("   ![")) { // a picture that belongs to a step
                        const std::string inner = blocks(trimmed(lines[i]));
                        if (out.ends_with("</li>\n")) out.erase(out.size() - 6);
                        out += inner + "</li>\n";
                    } else if (!lines[i].empty() && (order ? numbered(lines[i]) : lines[i].starts_with("- "))) {
                        out += "<li>" + inline_text(lines[i].substr(lines[i].find(' ') + 1)) + "</li>\n";
                    } else break;
                }
                --i;
                out += order ? "</ol>\n" : "</ul>\n";
            } else if (line.starts_with("> ")) {
                flush();
                out += "<aside>";
                for (; i < lines.size() && lines[i].starts_with("> "); ++i) out += "<p>" + inline_text(lines[i].substr(2)) + "</p>";
                --i;
                out += "</aside>\n";
            } else if (line.starts_with("|")) {
                flush();
                out += "<div class=\"wide\"><table>\n";
                for (std::size_t row = 0; i < lines.size() && lines[i].starts_with("|"); ++i, ++row) {
                    if (row == 1) continue;
                    out += "<tr>";
                    std::size_t at = 1;
                    while (at < lines[i].size()) {
                        std::size_t end = lines[i].find('|', at);
                        if (end == std::string::npos) end = lines[i].size();
                        const char* tag = row == 0 ? "th" : "td";
                        out += std::string("<") + tag + ">" + inline_text(trimmed(lines[i].substr(at, end - at))) + "</" + tag + ">";
                        at = end + 1;
                    }
                    out += "</tr>\n";
                }
                --i;
                out += "</table></div>\n";
            } else if (line.starts_with("```")) {
                flush();
                out += "<pre>";
                for (++i; i < lines.size() && !lines[i].starts_with("```"); ++i) out += escape(lines[i]) + "\n";
                out += "</pre>\n";
            } else {
                paragraph += (paragraph.empty() ? "" : " ") + line;
            }
        }
        flush();
        return out;
    }
};

struct NodeText {
    std::string body, tips; // tips: the lines that begin with -
    std::vector<std::string> see;
};

// "# name | other name", then the text. A line "see:" at the end names other nodes.
std::map<std::string, NodeText> read_node_texts(const std::string& text) {
    std::map<std::string, NodeText> out;
    std::vector<std::string> names;
    NodeText now;
    const auto finish = [&] {
        for (const std::string& name : names) out[name] = now;
        now = {}, names.clear();
    };
    for (const std::string& line : lines_of(text)) {
        if (line.starts_with("# ")) {
            finish();
            std::string rest = line.substr(2);
            for (std::size_t at = 0; at != std::string::npos;) {
                const std::size_t end = rest.find(" | ", at);
                names.push_back(rest.substr(at, end == std::string::npos ? end : end - at));
                at = end == std::string::npos ? end : end + 3;
            }
        } else if (line.starts_with("see: ")) {
            std::string rest = line.substr(5);
            while (!rest.empty()) {
                const std::size_t end = rest.find(',');
                now.see.push_back(trimmed(rest.substr(0, end)));
                rest = end == std::string::npos ? "" : rest.substr(end + 1);
            }
        } else if (line.starts_with("- ")) now.tips += line + "\n";
        else now.body += line + "\n";
    }
    finish();
    return out;
}

std::string kind_of(const ScriptArg& a) {
    switch (a.type) {
    case ArgType::integer: return "A whole number";
    case ArgType::number: return "A number";
    case ArgType::milliseconds: return "A time in seconds";
    case ArgType::boolean: return "Yes or no";
    case ArgType::bit: return "0 to 31";
    case ArgType::message: return "Text for players, also with colours";
    case ArgType::choice: return "One of a list";
    case ArgType::team: return "Axis or Allies";
    case ArgType::objective: return "An objective, 1 to 8";
    case ArgType::entity: return "A thing in the map";
    case ArgType::marker: return "A marker or another thing in the map";
    case ArgType::scriptname: return "A script name";
    case ArgType::trigger: return "A word that you choose";
    case ArgType::spline: return "The first point of a path";
    case ArgType::spawnarea: return "The name of a spawn area";
    case ArgType::speaker: return "A speaker of the speaker file";
    case ArgType::sound: return "A sound";
    case ArgType::model: return "A model";
    case ArgType::shader: return "A texture";
    case ArgType::goal: return "An objective in the map";
    case ArgType::accum: return "A number of this thing";
    case ArgType::globalaccum: return "A number that all scripts share";
    case ArgType::cvar: return "A setting of the server";
    case ArgType::variable: return "A number of the script, or a setting of the server";
    case ArgType::ignored: return "Nothing, the game ignores it";
    default: return "Text";
    }
}

std::string number_text(double value) {
    char text[32];
    std::snprintf(text, sizeof text, "%g", value);
    return text;
}

std::string range_of(const ScriptArg& a) {
    const bool low = a.least > -1e29, high = a.most < 1e29;
    if (!low && !high) return {};
    const bool time = a.type == ArgType::milliseconds;
    const auto say = [&](double v) { return number_text(time ? v / 1000 : v); };
    std::string out;
    if (low) out = (a.above ? "more than " : "at least ") + say(a.least);
    if (high) out += std::string(out.empty() ? "" : ", ") + (a.below ? "less than " : "at most ") + say(a.most);
    return out;
}

constexpr const char* event_group = "Events";

} // namespace

const ManualPage* Manual::find(std::string_view id) const {
    const auto it = std::find_if(pages.begin(), pages.end(), [&](const ManualPage& p) { return p.id == id; });
    return it == pages.end() ? nullptr : &*it;
}

std::string manual_key(const GraphNode& node, const ScriptCatalogue& catalogue) {
    if (node.kind == NodeKind::comment) return "comment";
    if (node.kind == NodeKind::frame) return "frame";
    if (node.kind == NodeKind::call || node.kind == NodeKind::entry) return "call";
    if (node.kind == NodeKind::reroute) return {};
    const std::string key = lesson_key(node, catalogue);
    return node.kind == NodeKind::action && key == "trigger" ? "trigger#action" : key;
}

std::string manual_page(std::string_view key) {
    if (key.empty()) return "script-window";
    if (key == "trigger#action") return "node-tell";
    std::string out = "node-";
    for (const char c : key) out += c == ' ' ? '-' : c;
    return out;
}

namespace {

class Maker {
public:
    Maker(Manual& out, const ScriptCatalogue& scripts, const Lessons& lessons, const Catalogue& entities, const MapDocument& practice) : out_(out), scripts_(scripts), lessons_(lessons), entities_(entities), names_(MapNames::from(practice.content())), md_(out.pictures, out.problems) {}

    Status make(const std::filesystem::path& texts) {
        namespace fs = std::filesystem;
        md_.picture_folder = texts / "pictures";
        std::string nodes;
        std::vector<std::pair<std::string, std::string>> features; // page and its text
        std::error_code ec;
        for (const char* folder : {"nodes", "features"}) {
            std::vector<fs::path> files;
            for (const auto& f : fs::directory_iterator(texts / folder, ec)) if (f.path().extension() == ".md") files.push_back(f.path());
            if (ec) return Error{ErrorCode::not_found, "The texts of the manual are missing.", path_to_utf8(texts / folder), ""};
            std::sort(files.begin(), files.end());
            for (const fs::path& file : files) {
                const auto text = read_file(file, 4 << 20);
                if (!text) return text.error();
                if (folder == std::string_view("nodes")) nodes += *text + "\n";
                else {
                    std::string name = path_to_utf8(file.stem());
                    features.emplace_back(name.substr(name.find('-') + 1), *text); // 07-room
                }
            }
        }
        texts_ = read_node_texts(nodes);
        // All names first, so that every page can link to every other.
        std::vector<ManualPage> pages;
        for (auto& [id, text] : features) {
            ManualPage p;
            p.id = id;
            std::vector<std::string> lines = lines_of(text);
            std::size_t at = 0;
            for (; at < lines.size() && !lines[at].empty(); ++at) {
                const std::string& l = lines[at];
                if (l.starts_with("# ")) p.title = l.substr(2);
                else if (l.starts_with("group: ")) p.group = l.substr(7);
                else if (l.starts_with("text: ")) p.text = l.substr(6);
                else if (l.starts_with("also: ")) { // other names that lead here
                    std::string rest = l.substr(6);
                    while (!rest.empty()) {
                        const std::size_t end = rest.find(',');
                        md_.pages.emplace(ascii_lower(trimmed(rest.substr(0, end))), id);
                        rest = end == std::string::npos ? "" : rest.substr(end + 1);
                    }
                }
            }
            if (p.title.empty() || p.group.empty() || p.text.empty()) out_.problems.push_back(id + ": the title, the group or the text at the top is missing.");
            for (; at < lines.size(); ++at) p.words += lines[at] + "\n"; // for a moment the text itself
            md_.known.insert(id);
            md_.pages.emplace(ascii_lower(p.title), id);
            pages.push_back(std::move(p));
        }
        for (const char* id : {"commands", "all-nodes", "entities"}) md_.known.insert(id);
        std::vector<NodeOffer> offers = node_offers(scripts_);
        const auto offer = [&](NodeKind kind, const char* name, const char* title, const char* text, const char* example) {
            NodeOffer o;
            o.kind = kind, o.name = name, o.title = title, o.group = "Order", o.text = text, o.example = example;
            offers.push_back(std::move(o));
        };
        offer(NodeKind::call, "call", "A function of your own", "Runs a group of nodes that you made once and use in many places, with settings of its own.", "Open the door north_door in 2 seconds.");
        offer(NodeKind::comment, "comment", "A note", "A text on the canvas, for you and for others who work on the script.", "0 closed, 1 open, 2 moving");
        offer(NodeKind::frame, "frame", "A group", "A coloured box with a name around nodes that belong together. It can be collapsed.", "Everything about the gate.");
        for (const NodeOffer& o : offers) {
            const std::string key = manual_key(o.make(), scripts_);
            if (!md_.known.insert(manual_page(key)).second) continue;
            nodes_.push_back({key, &o});
        }
        // A title of a node wins over one of a feature only where the names differ.
        for (const auto& [key, o] : nodes_) md_.pages.emplace(ascii_lower(o->title), manual_page(key));

        for (ManualPage& p : pages) {
            md_.here = p.id;
            p.html = md_.blocks(p.words);
            add(std::move(p));
        }
        for (const auto& [key, o] : nodes_) node_page(key, *o);
        all_nodes();
        entity_pages();
        if (auto s = commands(texts / "commands.json"); !s) return s;
        for (const auto& [key, text] : texts_) {
            if (!key.starts_with("about ") && !key.starts_with("counter ") && !md_.known.contains(manual_page(key))) out_.problems.push_back("The text of the node '" + key + "' belongs to no node.");
        }
        return {};
    }

private:
    void add(ManualPage p) {
        p.words = without_tags(p.html);
        out_.pages.push_back(std::move(p));
    }

    const NodeText* text_of(const std::string& key) const {
        if (const auto it = texts_.find(key); it != texts_.end()) return &it->second;
        for (const char* owner : {"accum ", "globalaccum "}) {
            if (!key.starts_with(owner)) continue;
            if (const auto it = texts_.find("counter " + key.substr(std::string_view(owner).size())); it != texts_.end()) return &it->second;
        }
        return nullptr;
    }

    const NodeOffer* offer_of(const std::string& key) const {
        const auto it = std::find_if(nodes_.begin(), nodes_.end(), [&](const auto& n) { return n.first == key; });
        return it == nodes_.end() ? nullptr : it->second;
    }

    void setting_row(std::string& html, const ScriptArg& a, bool option) const {
        std::string what = escape(kind_of(a));
        if (const std::string range = range_of(a); !range.empty()) what += ", " + escape(range);
        if (a.optional) what += ". It may be left out";
        std::string choices;
        for (std::size_t i = 0; i < a.words.size(); ++i) {
            const std::string label = i < a.labels.size() && !a.labels[i].empty() ? a.labels[i] : std::string();
            choices += (i ? ", " : "") + (label.empty() || label == a.words[i] ? "<b>" + escape(a.words[i]) + "</b>" : "<b>" + escape(label) + "</b> <code>" + escape(a.words[i]) + "</code>");
        }
        if (!choices.empty()) what += ": " + choices;
        html += "<tr><td><b>" + escape(a.name) + "</b></td><td>" + escape(a.text) + (option ? "" : "") + "</td><td>" + what + "</td><td>" + (a.preset.empty() ? "<span class=\"quiet\">empty</span>" : colored(value_words(&a, a.preset))) + "</td></tr>\n";
    }

    std::string settings(const NodeOffer& o) const {
        std::string rows;
        const auto row = [&](const ScriptArg& a) {
            if (a.type != ArgType::word) setting_row(rows, a, false);
        };
        const ActionInfo* action = o.kind == NodeKind::action ? scripts_.action(o.name) : nullptr;
        if (action) {
            const GraphNode node = o.make();
            for (const ScriptArg& a : action->forms[action->form_of(node.args)].args) row(a);
        } else if (o.kind == NodeKind::event) {
            const FlowNode* made = map_event(o.name);
            const EventInfo* event = scripts_.event(o.name);
            if (made) for (const ScriptArg& a : made->settings) row(a);
            else rows += "<tr><td><b>Whose</b></td><td>The script name of the thing that this belongs to</td><td>A script name</td><td><span class=\"quiet\">what you selected</span></td></tr>\n";
            if (!made && event && event->has_param && o.args.empty()) row(event->param);
        } else if (const FlowNode* f = flow_node(o.name); f && o.kind == NodeKind::flow) {
            for (const ScriptArg& a : f->settings) row(a);
        }
        std::string html = "<h2 id=\"settings\">Its settings</h2>\n";
        if (action && action->keys) html += "<p>It has a list of keys and values, as in the Inspector. <b>Add key</b> makes a new line.</p>\n";
        else if (rows.empty()) html += "<p>It has no settings.</p>\n";
        if (!rows.empty()) html += "<div class=\"wide\"><table class=\"settings\"><tr><th>Setting</th><th>What it is</th><th>What it takes</th><th>At the beginning</th></tr>\n" + rows + "</table></div>\n";
        if (action && !action->options.empty()) {
            html += "<h3>Things to tick</h3>\n<p>" + std::string(action->one_option ? "Only one of them works at a time." : "Each can be on or off.") + "</p>\n<div class=\"wide\"><table class=\"settings\"><tr><th>Name</th><th>In the script</th><th>With</th></tr>\n";
            for (const ScriptOption& option : action->options) {
                std::string with;
                for (const ScriptArg& a : option.args) with += (with.empty() ? "" : "<br>") + ("<b>" + escape(a.name) + "</b>: " + escape(a.text)) + (a.preset.empty() ? "" : " (at the beginning " + escape(value_words(&a, a.preset)) + ")");
                html += "<tr><td><b>" + escape(option.text) + "</b></td><td><code>" + escape(option.word) + "</code></td><td>" + (with.empty() ? "<span class=\"quiet\">nothing more</span>" : with) + "</td></tr>\n";
            }
            html += "</table></div>\n";
        }
        if (const FlowNode* f = o.kind == NodeKind::flow ? flow_node(o.name) : nullptr) {
            std::string in, to;
            for (const std::string& pin : f->inputs) if (!pin.empty()) in += (in.empty() ? "" : ", ") + ("<b>" + escape(pin) + "</b>");
            for (const std::string& pin : f->outputs) if (!pin.empty()) to += (to.empty() ? "" : ", ") + ("<b>" + escape(pin) + "</b>");
            if (!in.empty()) html += "<p>Its inputs, above the node: " + in + ".</p>\n";
            if (!to.empty()) html += "<p>Its outputs, below the node: " + to + ".</p>\n";
        }
        return html;
    }

    // What nobody has to guess: does the script wait here, and may it end here?
    std::string behaviour(const NodeOffer& o) const {
        std::string html;
        const auto say = [&](const std::string& what, const std::string& text) { html += "<tr><th>" + what + "</th><td>" + text + "</td></tr>\n"; };
        const ActionInfo* action = o.kind == NodeKind::action ? scripts_.action(o.name) : nullptr;
        if (action) {
            const GraphNode node = o.make();
            const ScriptForm& form = action->forms[action->form_of(node.args)];
            const std::string& w = form.waits;
            say("Does the script wait here?", w.empty() ? "No. The next node runs in the same moment." : w == "always" ? "Yes, always. The next node runs when this is over." : w == "option" ? "Only with the tick <b>Wait until it arrives</b>. Otherwise the next node runs at once." : w == "frame" ? "For one frame, which is 0.05 seconds." : w == "anim" ? "Yes, until the last picture. Not when it repeats forever." : "Until the spawn area is ready, which takes a moment after the start of the map.");
            if (form.stops) say("Can the event end here?", "Yes. When it does, nothing below this node runs any more.");
        }
        if (const EventInfo* event = o.kind == NodeKind::event && !map_event(o.name) ? scripts_.event(o.name) : nullptr) {
            std::string who;
            for (const std::string& c : event->only) who += (who.empty() ? "" : ", ") + ("<code>" + escape(c) + "</code>");
            if (event->never) say("Who gets it?", "Nobody. The game never sends it in a match.");
            else say("Who gets it?", who.empty() ? "Every thing to which it can happen." : "Only " + who + ".");
        }
        if (map_event(o.name) && o.kind == NodeKind::event) say("Who gets it?", "Nobody in the map. It belongs to the whole map, so there is no script name to choose.");
        if (o.kind != NodeKind::comment && o.kind != NodeKind::frame) say("Which games?", o.original && o.legacy ? "The original game (2.60b) and ET: Legacy." : o.legacy ? "Only ET: Legacy. The original game refuses a map that uses it." : "Only the original game. ET: Legacy refuses a map that uses it.");
        else say("Which games?", "None. It is only in the editor.");
        return "<table class=\"facts\">\n" + html + "</table>\n";
    }

    std::string in_script(const std::string& text) {
        return "<details><summary>The same as script text</summary><p>This is what the editor writes for the game.</p><pre>" + escape(text) + "</pre></details>\n";
    }

    std::string example(const std::string& key, const NodeOffer& o) {
        const Lesson* lesson = nullptr;
        const std::string wanted = key == "trigger#action" ? "trigger" : key;
        for (const Lesson& l : lessons_.all()) if (l.node == wanted) lesson = &l;
        if (!lesson) {
            out_.problems.push_back("The node '" + key + "' has no lesson.");
            return {};
        }
        std::string html = "<h2 id=\"example\">An example, step by step</h2>\n<p>" + escape(lesson->goal) + "</p>\n<ol class=\"steps\">\n";
        for (const LessonStep& s : lesson->steps) {
            html += "<li>";
            if (s.kind == LessonStep::Kind::number) html += "Make the number <b>" + escape(s.number.name) + "</b> in <b>Variables</b>" + (s.number.owner.empty() ? ", shared by all scripts." : ", which belongs to <b>" + escape(s.number.owner) + "</b>.");
            else if (s.kind == LessonStep::Kind::wire) html += "Connect the two nodes.";
            else {
                const std::string other = manual_key(s.node, scripts_), title = title_of(s.node), detail = node_summary(s.node, scripts_);
                html += (s.node.kind == NodeKind::event ? "Event " : "") + (md_.known.contains(manual_page(other)) && other != key ? md_.link(manual_page(other), "<b>" + escape(title) + "</b>") : "<b>" + escape(title) + "</b>");
                if (s.node.kind == NodeKind::event && !map_event(s.node.name)) html += " of <b>" + escape(s.node.block) + "</b>";
                if (!detail.empty()) html += " <span class=\"value\">" + colored(detail) + "</span>";
            }
            html += "<br><span class=\"why\">" + escape(s.why) + "</span></li>\n";
        }
        html += "</ol>\n";
        const auto graph = lesson_end(*lesson, scripts_);
        if (!graph) {
            out_.problems.push_back(lesson->id + ": " + graph.error().text());
            return html;
        }
        const GameKind game = o.legacy ? GameKind::etlegacy : GameKind::et260b;
        const CompiledGraph compiled = compile_graph(*graph, scripts_, game);
        SimOptions options;
        options.with.catalogue = &scripts_, options.with.map = &names_, options.with.game = game;
        options.events = lesson_events(*lesson, look_at(*lesson, *graph, scripts_));
        for (const SimEvent& e : options.events) options.end = std::max(options.end, e.time + 60000);
        options.cvars = {{"g_gametype", 2}};
        const SimResult result = simulate_script(compiled.script, options);
        std::string rows, last;
        int count = 0;
        for (const SimStep& s : result.steps) {
            const std::string text = step_words(s, *graph, compiled, scripts_);
            if (text.empty() || text == last) continue;
            last = text;
            if (++count > 24) {
                rows += "<tr><td></td><td class=\"quiet\">and so on</td></tr>\n";
                break;
            }
            char time[32];
            std::snprintf(time, sizeof time, "%.1f s", s.time / 1000.0);
            rows += std::string("<tr") + (s.kind == SimStep::Kind::event ? " class=\"begin\"" : "") + "><td>" + time + "</td><td>" + colored(trimmed(text)) + "</td></tr>\n";
        }
        if (!rows.empty()) html += "<h3>What happens</h3>\n<p>" + escape(lesson->see) + " This is the test run of these nodes:</p>\n<div class=\"wide\"><table class=\"run\"><tr><th>Time</th><th>What the script does</th></tr>\n" + rows + "</table></div>\n";
        html += in_script(compiled.text);
        html += "<p class=\"try\">Build it yourself: " + md_.link("lessons", "<b>Help &gt; Learn scripting</b>") + ", chapter <b>" + escape(lesson->chapter) + "</b>, lesson <b>" + escape(lesson->title) + "</b>. The editor shows you where to click.</p>\n";
        return html;
    }

    std::string title_of(const GraphNode& node) const {
        if (node.kind == NodeKind::comment) return "A note";
        if (node.kind == NodeKind::frame) return "A group";
        return node_title(node, scripts_);
    }

    void node_page(const std::string& key, const NodeOffer& o) {
        ManualPage p;
        p.id = manual_page(key);
        md_.here = p.id;
        p.title = o.title;
        p.group = o.kind == NodeKind::event && !map_event(o.name) && !o.group.starts_with("Event") ? event_group : o.group;
        p.name = o.kind == NodeKind::flow || o.kind == NodeKind::call || o.kind == NodeKind::comment || o.kind == NodeKind::frame || map_event(o.name) ? "" : o.name;
        p.text = o.text;
        const NodeText* text = text_of(key);
        if (!text || text->body.size() + text->tips.size() < 120) out_.problems.push_back("The node '" + key + "' needs a longer text.");
        const char* kind = o.kind == NodeKind::event ? "Event" : o.kind == NodeKind::flow ? "Flow" : o.kind == NodeKind::action ? "Action" : "Canvas";
        std::string html = "<p class=\"marks\"><span class=\"mark " + ascii_lower(kind) + "\">" + kind + "</span><span class=\"mark\">" + escape(p.group) + "</span>";
        if (!p.name.empty()) html += "<span class=\"mark\">In the script: <code>" + escape(key == "trigger#action" ? "trigger" : key.starts_with("event ") ? key.substr(6) : key) + "</code></span>";
        if (!(o.original && o.legacy)) html += std::string("<span class=\"mark only\">") + (o.legacy ? "Only ET: Legacy" : "Only the original game") + "</span>";
        if (o.never) html += "<span class=\"mark only\">Never runs in a match</span>";
        html += "</p>\n<p class=\"lead\">" + escape(o.text) + "</p>\n";
        if (!o.example.empty()) html += "<p class=\"for\">For example: " + colored(o.example) + "</p>\n";
        const std::string wanted = key == "trigger#action" ? "trigger" : key;
        if (std::error_code ec; std::filesystem::exists(md_.picture_folder / "effects" / (manual_page(key) + ".png"), ec)) html += md_.figure("effects/" + manual_page(key) + ".png", key == "construct" ? "Before, and after it: the bridge stands at once." : "Before, and after it.");
        for (const Lesson& l : lessons_.all()) {
            if (l.node == wanted || (key == "branch" && l.node == "cvar")) html += md_.figure("nodes/" + l.id + (key == "trigger#action" ? "_tell" : "") + ".png", "The node in a small script. On the right are its settings.");
        }
        html += "<h2 id=\"about\">What it does</h2>\n";
        for (const char* owner : {"accum", "globalaccum", "cvar"}) {
            if (key.starts_with(std::string(owner) + " ")) if (const auto it = texts_.find("about " + std::string(owner)); it != texts_.end()) html += md_.blocks(it->second.body);
        }
        if (text) html += md_.blocks(text->body);
        html += behaviour(o);
        html += settings(o);
        html += example(key, o);
        std::string tips = text ? text->tips : "";
        for (const Lesson& l : lessons_.all()) if (l.node == wanted && !l.tip.empty()) tips += "- " + l.tip + "\n";
        if (!tips.empty()) html += "<h2 id=\"good-to-know\">Good to know</h2>\n" + md_.blocks(tips);
        if (text && !text->see.empty()) {
            html += "<h2 id=\"see-also\">See also</h2>\n<ul class=\"see\">\n";
            for (std::string other : text->see) {
                if (key.starts_with("globalaccum ") && other.starts_with("accum ") && other != "accum set_to_dynamitecount") other = "global" + other;
                if (other == key) continue;
                const NodeOffer* to = offer_of(other);
                if (!to) out_.problems.push_back("The node '" + key + "' names '" + other + "', which does not exist.");
                else html += "<li>" + md_.link(manual_page(other), "<b>" + escape(to->title) + "</b>") + "<br>" + escape(to->text) + "</li>\n";
            }
            html += "</ul>\n";
        }
        p.html = std::move(html);
        add(std::move(p));
    }

    void all_nodes() {
        ManualPage p;
        p.id = md_.here = "all-nodes", p.title = "All nodes", p.group = "Reference";
        p.text = "Every node of the editor in one table, with the name that it has in the script.";
        p.html = "<p class=\"lead\">" + p.text + " There are " + std::to_string(nodes_.size()) + " of them.</p>\n";
        std::vector<std::string> groups;
        for (const ManualPage& page : out_.pages) if (page.id.starts_with("node-") && std::find(groups.begin(), groups.end(), page.group) == groups.end()) groups.push_back(page.group);
        for (const std::string& group : groups) {
            p.html += "<h2>" + escape(group) + "</h2>\n<div class=\"wide\"><table><tr><th>Node</th><th>In the script</th><th>What it does</th></tr>\n";
            for (const ManualPage& page : out_.pages) {
                if (page.id.starts_with("node-") && page.group == group) p.html += "<tr><td>" + md_.link(page.id, "<b>" + escape(page.title) + "</b>") + "</td><td>" + (page.name.empty() ? "" : "<code>" + escape(page.name) + "</code>") + "</td><td>" + escape(page.text) + "</td></tr>\n";
            }
            p.html += "</table></div>\n";
        }
        add(std::move(p));
    }

    void entity_pages() {
        struct Part {
            const char *id, *title, *text;
            std::vector<const char*> begins;
        };
        const std::vector<Part> parts{
            {"entities-team", "Spawn points, flags and objectives", "Everything that belongs to one of the teams.", {"team_", "info_"}},
            {"entities-func", "Doors, lifts, walls and machines", "Things made from brushes that move, break or can be used.", {"func_"}},
            {"entities-trigger", "Areas that notice players", "Invisible boxes that do something when somebody is inside.", {"trigger_"}},
            {"entities-target", "Effects and helpers", "Things that do something when they are used: sounds, smoke, texts, delays.", {"target_"}},
            {"entities-script", "Things for scripts, and paths", "Vehicles, moving things, and the points that they follow.", {"script_", "path_", "train_"}},
            {"entities-items", "Weapons, ammunition and supplies", "What players can pick up.", {"weapon_", "ammo_", "item_", "holdable_", "key_"}},
            {"entities-misc", "Lights, models, guns and all others", "Lights, models, machine guns, effects and what fits nowhere else.", {""}},
        };
        std::set<const EntityClass*> done;
        std::string index = "<p class=\"lead\">Every kind of thing that you can put into a map, with all of its settings. The texts come from the source of the two games. There are " + std::to_string(entities_.classes().size()) + " of them.</p>\n<p>In the editor you find them in <b>More things</b>, and their settings in the <b>Inspector</b>.</p>\n";
        for (const Part& part : parts) md_.known.insert(part.id);
        std::vector<ManualPage> made;
        for (const Part& part : parts) {
            ManualPage p;
            p.id = md_.here = part.id, p.title = part.title, p.group = "Reference", p.text = part.text;
            index += "<h2>" + md_.link(part.id, escape(part.title)) + "</h2>\n<p>" + part.text + "</p>\n<p class=\"names\">";
            std::string contents, html;
            for (const auto& [lower, c] : entities_.classes()) {
                if (done.contains(&c) || std::none_of(part.begins.begin(), part.begins.end(), [&](const char* b) { return lower.starts_with(b); })) continue;
                done.insert(&c);
                index += md_.link(std::string(part.id) + "#" + lower, "<code>" + escape(c.name) + "</code>") + " ";
                contents += "<a href=\"#" + lower + "\"><code>" + escape(c.name) + "</code></a> ";
                html += "<h2 id=\"" + lower + "\"><code>" + escape(c.name) + "</code></h2>\n<p class=\"marks\"><span class=\"mark\">" + (c.brush ? "Made from brushes" : "Placed at a point") + "</span>" + (c.original && c.legacy ? "" : std::string("<span class=\"mark only\">") + (c.legacy ? "Only ET: Legacy" : "Only the original game") + "</span>") + "</p>\n";
                std::string about;
                for (const std::string& line : lines_of(c.text)) about += line.empty() ? "<br>" : escape(line) + "<br>";
                html += "<p>" + (about.empty() ? "The game source says nothing about it." : about) + "</p>\n";
                std::string rows;
                for (std::size_t i = 0; i < c.flags.size(); ++i) if (!c.flags[i].empty()) rows += "<tr><td><b>" + escape(c.flags[i]) + "</b></td><td>To tick. It is worth " + std::to_string(1ULL << i) + " in <code>spawnflags</code></td></tr>\n";
                for (const EntityKey& k : c.keys) rows += "<tr><td><code>" + escape(k.name) + "</code></td><td>" + escape(k.text) + "</td></tr>\n";
                if (!rows.empty()) html += "<div class=\"wide\"><table class=\"settings\"><tr><th>Setting</th><th>What it does</th></tr>\n" + rows + "</table></div>\n";
            }
            index += "</p>\n";
            p.html = "<p class=\"lead\">" + p.text + "</p>\n<p class=\"names\">" + contents + "</p>\n" + html;
            made.push_back(std::move(p));
        }
        ManualPage p;
        p.id = md_.here = "entities", p.title = "All things for a map", p.group = "Reference", p.text = "Every entity of the two games with its settings.", p.html = std::move(index);
        add(std::move(p));
        for (ManualPage& page : made) add(std::move(page));
    }

    // A test writes this file, because only the editor itself knows its commands.
    Status commands(const std::filesystem::path& file) {
        const auto text = read_file(file, 1 << 20);
        if (!text) return text.error();
        const json list = json::parse(*text, nullptr, false);
        if (!list.is_array()) return Error{ErrorCode::corrupt, "The list of commands cannot be read.", path_to_utf8(file), "Make it again."};
        const std::vector<std::pair<const char*, const char*>> parts{{"file.", "File"}, {"edit.", "Edit"}, {"tool.", "Tools"}, {"place.", "Place things"}, {"change.", "Change"}, {"view.", "View"}, {"play.", "Play"}, {"script.", "Script"}, {"bots.", "Bots"}, {"window.", "Windows"}, {"help.", "Help"}, {"", "Others"}};
        ManualPage p;
        p.id = md_.here = "commands", p.title = "All commands and keys", p.group = "Reference", p.text = "Every command of the editor with its keys.";
        p.html = "<p class=\"lead\">" + p.text + " You can change all keys under <b>Edit &gt; Keyboard shortcuts...</b>, and run every command by its name with Ctrl+P.</p>\n<p>The keys without Ctrl work while the mouse was last used in the map.</p>\n";
        std::set<std::string> done;
        for (const auto& [begin, title] : parts) {
            std::string rows;
            for (const json& c : list) {
                const std::string id = c.value("id", "");
                if (!id.starts_with(begin) || !done.insert(id).second) continue;
                const std::string name = c.value("name", ""), keys = c.value("keys", "");
                const auto page = md_.pages.find(ascii_lower(name.ends_with("...") ? name.substr(0, name.size() - 3) : name));
                rows += "<tr><td>" + (page == md_.pages.end() ? "<b>" + escape(name) + "</b>" : md_.link(page->second, "<b>" + escape(name) + "</b>")) + "</td><td>" + (keys.empty() ? "" : "<kbd>" + escape(keys) + "</kbd>") + "</td><td>" + escape(c.value("help", "")) + "</td></tr>\n";
            }
            if (!rows.empty()) p.html += std::string("<h2>") + title + "</h2>\n<div class=\"wide\"><table><tr><th>Command</th><th>Keys</th><th>What it does</th></tr>\n" + rows + "</table></div>\n";
        }
        add(std::move(p));
        return {};
    }

    Manual& out_;
    const ScriptCatalogue& scripts_;
    const Lessons& lessons_;
    const Catalogue& entities_;
    MapNames names_;
    Markdown md_;
    std::map<std::string, NodeText> texts_;
    std::vector<std::pair<std::string, const NodeOffer*>> nodes_; // in the order of the list in the editor
};

} // namespace

Result<Manual> make_manual(const std::filesystem::path& texts, const std::filesystem::path& catalogue) {
    const auto scripts = ScriptCatalogue::load(catalogue);
    if (!scripts) return scripts.error();
    const auto lessons = Lessons::load(catalogue, *scripts);
    if (!lessons) return lessons.error();
    const auto entities = Catalogue::load(catalogue / "entities.json");
    if (!entities) return entities.error();
    MapDocument practice;
    MapEdit edit(practice, "Practice");
    if (auto s = add_practice_map(practice, edit, *entities, {"stone/wall", "stone/floor", "stone/ceiling"}, "stone/brick"); !s) return s.error();
    edit.commit();
    Manual out;
    Maker maker(out, *scripts, *lessons, *entities, practice);
    if (auto s = maker.make(texts); !s) return s.error();
    return out;
}

Status write_manual(const Manual& manual, const std::filesystem::path& texts, const std::filesystem::path& to) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(to / "pictures", ec);
    // Only what changed, so that building again is quick.
    const auto put = [](const fs::path& file, const std::string& text) -> Status {
        if (const auto old = read_file(file, 64 << 20); old && *old == text) return {};
        return save_file(file, text, {.backups = 0});
    };
    for (const char* file : {"manual.css", "manual.js"}) {
        const auto text = read_file(texts / file, 1 << 20);
        if (!text) return text.error();
        if (auto s = put(to / file, *text); !s) return s;
    }
    json list = json::array();
    for (const ManualPage& p : manual.pages) list.push_back({p.id, p.title, p.group, p.name, p.text, p.words});
    if (auto s = put(to / "pages.js", "window.pages = " + list.dump(-1, ' ', false, json::error_handler_t::replace) + ";\n"); !s) return s;
    for (std::size_t i = 0; i < manual.pages.size(); ++i) {
        const ManualPage& p = manual.pages[i];
        const auto other = [&](std::size_t at, const char* way, const char* mark) {
            return at < manual.pages.size() ? "<a class=\"" + std::string(way) + "\" href=\"" + manual.pages[at].id + ".html\"><small>" + mark + "</small>" + escape(manual.pages[at].title) + "</a>" : "<span></span>";
        };
        const std::string html = "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<title>" + escape(p.title) + " - SplineEditor manual</title>\n<link rel=\"stylesheet\" href=\"manual.css\">\n<script src=\"pages.js\" defer></script>\n<script src=\"manual.js\" defer></script>\n</head>\n<body data-page=\"" + p.id + "\">\n<nav id=\"side\"><a class=\"home\" href=\"index.html\">SplineEditor manual</a><input id=\"search\" type=\"search\" placeholder=\"Search\" aria-label=\"Search the manual\"><div id=\"list\"></div></nav>\n<main>\n<p class=\"group\">" + escape(p.group) + "</p>\n<h1>" + escape(p.title) + "</h1>\n" + p.html + "<footer>" + other(i == 0 ? SIZE_MAX : i - 1, "before", "Before") + other(i + 1, "after", "Next") + "</footer>\n</main>\n</body>\n</html>\n";
        if (auto s = put(to / path_from_utf8(p.id + ".html"), html); !s) return s;
    }
    for (const std::string& picture : manual.pictures) {
        const fs::path from = texts / "pictures" / path_from_utf8(picture), there = to / "pictures" / path_from_utf8(picture);
        if (!fs::exists(from, ec)) continue; // make_manual has said so
        fs::create_directories(there.parent_path(), ec);
        if (fs::exists(there, ec) && fs::file_size(there, ec) == fs::file_size(from, ec) && fs::last_write_time(there, ec) >= fs::last_write_time(from, ec)) continue;
        fs::copy_file(from, there, fs::copy_options::overwrite_existing, ec);
        if (ec) return Error{ErrorCode::io, "A picture of the manual cannot be copied.", path_to_utf8(from), "Close the pages of the manual, and try again."};
    }
    return {};
}

} // namespace spline
