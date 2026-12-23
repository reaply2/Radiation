#pragma once
// Reads what q3map2 prints and finds the parts that a mapper should see.
#include "map/document.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct LogItem {
    Severity severity = Severity::warning;
    std::string text, hint;
    int entity = -1, brush = -1;  // numbers in the file that was compiled
    std::optional<Vec3> point;
    ObjectId object = 0;          // filled in by locate()
};

class CompileLog {
public:
    // Takes the output in pieces of any size. Input is hostile.
    void add(std::string_view text);
    void finish(); // takes the last line, when it had no end

    const std::vector<LogItem>& items() const { return items_; }
    bool leaked() const { return leaked_; }
    bool failed() const { return failed_; } // it printed an error
    const std::string& step() const { return step_; } // such as "IlluminateRawLightmap"
    // 0 to 1 for the stage that runs now. It never goes back.
    float progress() const { return progress_; }
    void begin_stage(); // another program run

private:
    void line(std::string_view text);
    void item(Severity severity, std::string text, std::string hint = {});

    std::string line_;
    std::vector<LogItem> items_;
    std::string step_;
    float progress_ = 0, step_from_ = 0, step_to_ = 0.05f;
    bool leaked_ = false, failed_ = false, error_follows_ = false;
};

// Finds the objects behind the numbers. The map must be the one that was compiled.
void locate(std::vector<LogItem>& items, const MapContent& map);

// The points of a .lin file, from the outside of the map to the entity.
std::vector<Vec3> read_leak_line(std::string_view text);

} // namespace spline
