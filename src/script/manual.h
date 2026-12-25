#pragma once
// Makes the manual that comes with the editor: plain HTML pages that need no
// network. The long texts are in docs/manual. Everything that can be known, such
// as the settings of a node, its script and what happens in its lesson, comes
// from the catalogue and the lessons, so it cannot differ from the editor.
#include "map/catalogue.h"
#include "script/graph.h"
#include "script/lesson.h"

#include <filesystem>
#include <string>
#include <vector>

namespace spline {

struct ManualPage {
    std::string id;    // its file without .html
    std::string title;
    std::string group; // in the list on the left
    std::string name;  // in a script, for the search. May be empty
    std::string text;  // one sentence
    std::string html;  // what stands in the page
    std::string words; // the whole text, for the search
};

struct Manual {
    std::vector<ManualPage> pages;
    std::vector<std::string> pictures; // that the pages show, below docs/manual/pictures
    std::vector<std::string> problems; // texts that are missing, links to nowhere
    const ManualPage* find(std::string_view id) const;
};

// texts: docs/manual, catalogue: data/catalogue
Result<Manual> make_manual(const std::filesystem::path& texts, const std::filesystem::path& catalogue);
// The pages, the style, the search and the pictures.
Status write_manual(const Manual& manual, const std::filesystem::path& texts, const std::filesystem::path& to);

// Which text of docs/manual/nodes belongs to a node. As lesson_key, but the event
// and the action called trigger are two.
std::string manual_key(const GraphNode& node, const ScriptCatalogue& catalogue);
std::string manual_page(std::string_view key); // the file of such a page, without .html

} // namespace spline
