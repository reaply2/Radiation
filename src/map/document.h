#pragma once
// The editable form of a .map file.
//
// Everything that was read keeps a view of its original text. Saving copies
// that text for parts that were not edited, so an unedited map is written back
// byte for byte, and one edit changes one block.
//
// Primitives are immutable once they are in a document. An edit replaces them,
// which makes undo cheap and lets a background job save a snapshot.
#include "core/math.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace spline {

using ObjectId = std::uint32_t; // unique within one document, never reused
using ShaderId = std::uint32_t;

enum class FaceFormat : std::uint8_t {
    quake,            // shift, rotate, scale
    brush_primitives, // brushDef, a 2x3 texture matrix
    valve220,         // two texture axes
};

struct Face {
    std::array<Vec3, 3> points;
    // quake: shift x y, rotate, scale x y
    // brush_primitives: matrix, row by row
    // valve220: axis x y z shift, twice, then rotate, scale x y
    std::array<double, 11> tex{};
    ShaderId shader = 0;
    std::array<std::int32_t, 3> flags{}; // the compiler reads only the detail bit of the first one
    bool has_flags = true;

    Plane plane() const { return Plane::from_points(points[0], points[1], points[2]); }
    friend bool operator==(const Face&, const Face&) = default;
};

constexpr std::int32_t contents_detail = 0x8000000; // C_DETAIL in q3map2.h

struct Brush {
    FaceFormat format = FaceFormat::quake;
    std::vector<Face> faces;
    std::vector<std::pair<std::string, std::string>> keys; // brushDef blocks may have some
    // Comments inside the block, with the face each one stands before.
    std::vector<std::pair<std::uint32_t, std::string>> comments;
    friend bool operator==(const Brush&, const Brush&) = default;
};

struct PatchPoint {
    Vec3 position;
    double s = 0, t = 0;
    friend bool operator==(const PatchPoint&, const PatchPoint&) = default;
};

struct Patch {
    ShaderId shader = 0;
    int width = 0, height = 0;
    std::array<double, 3> extra{}; // three more header numbers that ET does not use
    std::vector<PatchPoint> points; // points[x * height + y], the order in the file
    std::vector<std::pair<std::string, std::string>> keys;
    std::vector<std::string> comments;

    const PatchPoint& at(int x, int y) const { return points[static_cast<std::size_t>(x) * static_cast<std::size_t>(height) + static_cast<std::size_t>(y)]; }
    friend bool operator==(const Patch&, const Patch&) = default;
};

// A block this program does not understand. It is kept and saved as it is.
struct RawBlock {
    std::string_view text;
    std::string reason;
};

struct Primitive {
    ObjectId id = 0;
    int layer = 0;
    std::optional<std::string_view> lead = {}; // text before the block. None for new blocks.
    std::string_view raw = {};                 // original text. Empty once edited.
    std::variant<Brush, Patch, RawBlock> data;

    const Brush* brush() const { return std::get_if<Brush>(&data); }
    const Patch* patch() const { return std::get_if<Patch>(&data); }
};
using PrimitivePtr = std::shared_ptr<const Primitive>;

struct KeyValue {
    std::string key, value;
    std::optional<std::string_view> lead = {};
    std::string_view raw = {}; // empty once edited
    std::string comment = {}; // a comment between key and value
    ObjectId after = 0;   // the block this key follows. 0 for the usual place, before all blocks.
};

struct Entity {
    ObjectId id = 0;
    int layer = 0;
    std::optional<std::string_view> lead = {};
    std::optional<std::string_view> tail; // text before the closing brace
    std::vector<KeyValue> keys;
    std::vector<PrimitivePtr> primitives;

    // The last one wins when a key is repeated, as in q3map2 and the game.
    const std::string* find(std::string_view key) const;
    std::string_view classname() const;
};

// NetRadiant-custom keeps layers in special comments (plugins/mapq3/write.cpp).
// The lines themselves stay in the text before each object.
struct Layer {
    std::string name;
    int parent = -1;
    std::array<int, 3> color{};
};

// Owns the text that all the views above point into.
struct MapText {
    std::string file;
    std::deque<std::string> pieces;
};

class ShaderTable {
public:
    ShaderId intern(std::string_view name);
    const std::string& name(ShaderId id) const { return names_[id]; }
    std::size_t size() const { return names_.size(); }

private:
    std::vector<std::string> names_;
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };
    std::unordered_map<std::string, ShaderId, Hash, std::equal_to<>> ids_;
};

// Copying one is a cheap snapshot, because primitives and text are shared.
struct MapContent {
    std::shared_ptr<MapText> text = std::make_shared<MapText>();
    ShaderTable shaders;
    std::vector<Layer> layers;
    std::vector<Entity> entities;
    std::string_view tail; // after the last entity
    std::string_view newline = "\n";
    FaceFormat brush_format = FaceFormat::quake; // used for new brushes
    bool renumber = false; // objects were added or removed, so "// brush 12" comments need new numbers
    bool layers_changed = false; // the definitions in the original text are out of date
    ObjectId next_id = 1;
};

struct MapStats {
    std::size_t entities = 0, brushes = 0, detail_brushes = 0, patches = 0, raw_blocks = 0, faces = 0, brush_models = 0;
};
MapStats count_objects(const MapContent& map);

// True when both maps mean the same: same objects, keys, layers and comments
// in the same order. Spacing, ids and "// brush 12" numbers are ignored.
// The reason, when given, names the first difference.
bool same_meaning(const MapContent& a, const MapContent& b, std::string* reason = nullptr);

// Is this comment one that editors number themselves: "// entity 3", "// brush 7"?
bool is_number_comment(std::string_view comment);

// The number in NetRadiant's "//@$& layer 3", or -1 when the comment is something else.
int layer_number(std::string_view comment);

enum class Severity { info, warning, error };
const char* to_string(Severity severity);

struct Diagnostic {
    Severity severity = Severity::warning;
    std::string message;
    std::uint32_t line = 0; // 0 when it does not come from the text
    ObjectId object = 0;
};

} // namespace spline
