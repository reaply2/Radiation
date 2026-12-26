// Tools that open, inspect, change and save maps.
#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/building.h"
#include "map/stairs.h"
#include "map/check.h"
#include "map/io.h"
#include "mcp/server.h"
#include "bots/way.h"
#include "script/graph.h"

#include <algorithm>
#include <chrono>
#include <set>
#include <thread>

namespace spline::mcp {
namespace {

using namespace schema;

constexpr std::size_t max_reported = 100;

json to_json(Vec3 v) { return json::array({v.x, v.y, v.z}); }
Vec3 to_vec(const json& v) { return {v[0].get<double>(), v[1].get<double>(), v[2].get<double>()}; }

json to_json(const Aabb& box) {
    if (box.empty()) return nullptr;
    return {{"min", to_json(box.min)}, {"max", to_json(box.max)}};
}

json to_json(const MapStats& s) {
    return {{"entities", s.entities}, {"brushes", s.brushes}, {"detail_brushes", s.detail_brushes}, {"patches", s.patches},
            {"unknown_blocks", s.raw_blocks}, {"faces", s.faces}, {"brush_models", s.brush_models}};
}

json to_json(const std::vector<Diagnostic>& list, std::size_t offset = 0, std::size_t limit = max_reported) {
    json out = json::array();
    for (std::size_t i = offset; i < list.size() && out.size() < limit; ++i) {
        json item{{"severity", to_string(list[i].severity)}, {"message", list[i].message}};
        if (list[i].line) item["line"] = list[i].line;
        if (list[i].object) item["object_id"] = list[i].object;
        out.push_back(std::move(item));
    }
    return out;
}

json stats_schema() {
    json fields;
    for (const char* name : {"entities", "brushes", "detail_brushes", "patches", "unknown_blocks", "faces", "brush_models"}) fields[name] = integer("", 0, INT64_MAX);
    return object(fields, {"entities", "brushes", "patches"}, "How many objects the map has");
}
json problems_schema() {
    return list("Problems, at most 100 at once",
                object({{"severity", choice("", {"info", "warning", "error"})}, {"message", text("")}, {"line", integer("Line in the file", 1, UINT32_MAX)}, {"object_id", integer("", 1, UINT32_MAX)}},
                       {"severity", "message"}));
}
json document_id() { return text("The id that open_map or create_map returned, or \"editor\" for the map in the editor's window when attached"); }
json object_id(const std::string& description) {
    return {{"type", {"integer", "string"}}, {"description", description + ". A number, or \"$name\" for an object made earlier in the same call with \"as\"."}};
}

json summary(const Document& doc) {
    return {{"document_id", doc.id},
            {"path", path_to_utf8(doc.path)},
            {"modified", doc.modified()},
            {"stats", to_json(count_objects(doc.map.content()))}};
}
json summary_fields() {
    return {{"document_id", document_id()}, {"path", text("The file, empty when it was never saved")}, {"modified", flag("Has changes that are not saved")}, {"stats", stats_schema()}};
}
json with(json fields, const json& more) {
    fields.update(more);
    return fields;
}

const char* format_name(FaceFormat format) {
    return format == FaceFormat::quake ? "quake" : format == FaceFormat::brush_primitives ? "brush_primitives" : "valve220";
}

// ---- open, create, save, close

Result<json> open_map(Workspace& ws, const json& args) {
    const auto path = ws.readable(args["path"].get<std::string>());
    if (!path) return path.error();
    if (args.value("in_editor", false)) {
        EditorLink* editor = ws.editor();
        if (!editor) return Error{ErrorCode::unsupported, "this server is not attached to an editor.", "", "Start spline-mcp with --attach."};
        Status opened;
        if (auto s = editor->on_main([&] { opened = editor->open(*path); }); !s || !opened) return s ? opened.error() : s.error();
        for (bool busy = true; busy;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (auto s = editor->on_main([&] { busy = editor->busy(); }); !s) return s.error();
        }
        if (auto s = ws.borrow_editor_map(false); !s) return s.error();
        Document& shown = **ws.document(editor_document);
        if (shown.path != *path) return Error{ErrorCode::io, "the editor could not open this file. Its Messages panel says why.", args["path"], ""};
        json out = summary(shown);
        out["problems"] = json::array();
        ws.return_editor_map();
        return out;
    }
    auto loaded = load_map_file(*path);
    if (!loaded) return loaded.error();
    auto doc = std::make_unique<Document>(std::move(loaded->parsed.map));
    doc->path = *path;
    doc->stamp = loaded->stamp;
    const auto added = ws.add_document(std::move(doc));
    if (!added) return added.error();
    json out = summary(**added);
    out["brush_format"] = format_name((*added)->map.content().brush_format);
    out["problems"] = to_json(loaded->parsed.diagnostics);
    out["problem_count"] = loaded->parsed.diagnostics.size();
    return out;
}

Result<json> create_map(Workspace& ws, const json& args) {
    MapContent content = MapDocument().content();
    const std::string format = args.value("brush_format", "quake");
    content.brush_format = format == "valve220" ? FaceFormat::valve220 : format == "brush_primitives" ? FaceFormat::brush_primitives : FaceFormat::quake;
    const auto added = ws.add_document(std::make_unique<Document>(std::move(content)));
    if (!added) return added.error();
    json out = summary(**added);
    out["world_id"] = (*added)->map.content().entities[0].id;
    return out;
}

Result<json> save_map(Workspace& ws, const json& args) {
    const auto doc = ws.document(args["document_id"]);
    if (!doc) return doc.error();
    Document& d = **doc;
    if (!args.contains("path") && d.path.empty()) return Error{ErrorCode::invalid_argument, "this map has no file yet.", d.id, "Give a path."};
    // The user opened the file of the editor, so it may be saved where it is.
    const auto path = d.id == editor_document && !args.contains("path") ? Result<std::filesystem::path>(d.path) : ws.writable(args.contains("path") ? args["path"].get<std::string>() : path_to_utf8(d.path), ".map");
    if (!path) return path.error();
    const bool same_file = *path == d.path;
    const FileStamp none;
    SaveMapOptions options;
    if (!args.value("overwrite", false)) options.file.expected = same_file ? &d.stamp : &none;
    std::error_code ec;
    const bool existed = std::filesystem::exists(*path, ec);
    const auto stamp = save_map_file(*path, d.map.content(), options);
    if (!stamp) {
        Error error = stamp.error();
        if (error.code == ErrorCode::conflict) error.hint = "Save to another path, or set \"overwrite\" to replace that file. A backup is kept.";
        return error;
    }
    d.path = *path;
    d.stamp = *stamp;
    d.map.history().mark_saved();
    d.shown_modified.reset();
    json out = summary(d);
    if (d.id == editor_document) {
        if (const auto s = ws.editor_map_saved(d, same_file, args.value("overwrite", false)); !s) out["script_problem"] = "The map is saved, but not its script: " + s.error().text();
    }
    out["bytes"] = stamp->size;
    if (existed) out["backup"] = path_to_utf8(backup_path(*path, 1));
    return out;
}

Result<json> close_map(Workspace& ws, const json& args) {
    const auto doc = ws.document(args["document_id"]);
    if (!doc) return doc.error();
    if ((*doc)->id == editor_document) return Error{ErrorCode::access_denied, "this map is open in the editor, and only the user closes it.", "", ""};
    if ((*doc)->map.history().modified() && !args.value("discard_changes", false)) {
        return Error{ErrorCode::conflict, "this map has changes that are not saved.", (*doc)->id, "Save it, or set \"discard_changes\"."};
    }
    ws.close_document((*doc)->id);
    return json{{"closed", true}};
}

// ---- query

bool matches(std::string_view text, const std::string& wanted) { return ascii_lower(text).find(wanted) != std::string::npos; }

json describe_primitive(const MapContent& map, const Entity& entity, const Primitive& p, bool detail) {
    json out{{"id", p.id}, {"entity_id", entity.id}, {"layer", p.layer}, {"bounds", to_json(bounds_of(p))}};
    std::set<std::string> textures;
    if (const Brush* brush = p.brush()) {
        const BrushShape shape = build_shape(*brush);
        out["type"] = "brush";
        out["shape"] = to_string(shape.problem);
        json sides = json::array();
        for (std::size_t i = 0; i < brush->faces.size(); ++i) {
            const Face& face = brush->faces[i];
            textures.insert(map.shaders.name(face.shader));
            if (!detail) continue;
            json polygon = json::array(), points = json::array();
            for (const Vec3& v : shape.sides[i]) polygon.push_back(to_json(v));
            for (const Vec3& v : face.points) points.push_back(to_json(v));
            sides.push_back({{"texture", map.shaders.name(face.shader)}, {"points", points}, {"polygon", polygon}, {"detail", (face.flags[0] & contents_detail) != 0}});
        }
        if (detail) out["sides"] = std::move(sides);
    } else if (const Patch* patch = p.patch()) {
        out["type"] = "patch";
        out["size"] = json::array({patch->width, patch->height});
        textures.insert(map.shaders.name(patch->shader));
        if (detail) {
            json points = json::array();
            for (const PatchPoint& v : patch->points) points.push_back({v.position.x, v.position.y, v.position.z, v.s, v.t});
            out["points"] = std::move(points);
        }
    } else {
        out["type"] = "unknown";
        out["reason"] = std::get<RawBlock>(p.data).reason;
    }
    out["textures"] = textures;
    return out;
}

bool uses_texture(const MapContent& map, const Primitive& p, const std::string& wanted) {
    if (const Brush* brush = p.brush()) {
        return std::any_of(brush->faces.begin(), brush->faces.end(), [&](const Face& f) { return matches(map.shaders.name(f.shader), wanted); });
    }
    return p.patch() && matches(map.shaders.name(p.patch()->shader), wanted);
}

Result<json> query_map(Workspace& ws, const json& args) {
    const auto doc = ws.document(args["document_id"]);
    if (!doc) return doc.error();
    const MapContent& map = (*doc)->map.content();
    const std::string kind = args["kind"];
    const std::size_t offset = args.value("offset", std::size_t{0}), limit = args.value("limit", std::size_t{50});
    json items = json::array();
    std::size_t total = 0;
    const auto wanted = [&] { return ++total > offset && items.size() < limit; };

    if (kind == "summary") {
        json classes = json::object();
        std::map<ShaderId, std::size_t> uses;
        Aabb bounds;
        for (const Entity& entity : map.entities) {
            const std::string name(entity.classname());
            classes[name] = classes.value(name, 0) + 1;
            for (const PrimitivePtr& p : entity.primitives) {
                bounds.add(bounds_of(*p));
                if (const Brush* brush = p->brush()) {
                    for (const Face& face : brush->faces) ++uses[face.shader];
                } else if (p->patch()) {
                    ++uses[p->patch()->shader];
                }
            }
        }
        json textures = json::object(), layers = json::array();
        for (const auto& [id, count] : uses) textures[map.shaders.name(id)] = count;
        for (const Layer& layer : map.layers) layers.push_back(layer.name);
        items.push_back({{"stats", to_json(count_objects(map))}, {"bounds", to_json(bounds)}, {"classes", classes}, {"textures", textures}, {"layers", layers}, {"brush_format", format_name(map.brush_format)}});
        total = 1;
    } else if (kind == "problems") {
        const auto problems = check_map(map);
        items = to_json(std::vector<Diagnostic>(problems.begin(), problems.end()), offset, limit);
        total = problems.size();
    } else if (kind == "history") {
        const UndoStack& history = (*doc)->map.history();
        for (std::size_t i = 0; i < history.size(); ++i) {
            if (wanted()) items.push_back({{"label", history.label(i)}, {"applied", i < history.position()}});
        }
    } else {
        std::set<ObjectId> ids;
        for (const json& id : args.value("ids", json::array())) ids.insert(id.get<ObjectId>());
        const std::string classname = ascii_lower(args.value("classname", "")), texture = ascii_lower(args.value("texture", ""));
        const std::string key = args.value("key", ""), value = args.value("value", "");
        const ObjectId owner = args.value("entity_id", ObjectId{0});
        Aabb box;
        if (args.contains("box")) {
            box.add(to_vec(args["box"]["min"]));
            box.add(to_vec(args["box"]["max"]));
        }
        for (const Entity& entity : map.entities) {
            if (!classname.empty() && !matches(entity.classname(), classname)) continue;
            if (owner && entity.id != owner) continue;
            if (!key.empty()) {
                const std::string* found = entity.find(key);
                if (!found || (args.contains("value") && *found != value)) continue;
            }
            if (kind == "entities") {
                if ((!ids.empty() && !ids.contains(entity.id)) || !wanted()) continue;
                json keys = json::object();
                for (const KeyValue& kv : entity.keys) keys[kv.key] = kv.value;
                std::size_t brushes = 0, patches = 0;
                for (const PrimitivePtr& p : entity.primitives) (p->brush() ? brushes : patches) += p->brush() || p->patch();
                items.push_back({{"id", entity.id}, {"classname", entity.classname()}, {"keys", keys}, {"layer", entity.layer}, {"brushes", brushes}, {"patches", patches}});
                continue;
            }
            for (const PrimitivePtr& p : entity.primitives) {
                if (!ids.empty() && !ids.contains(p->id)) continue;
                if (!texture.empty() && !uses_texture(map, *p, texture)) continue;
                if (!box.empty() && !box.intersects(bounds_of(*p))) continue;
                if (wanted()) items.push_back(describe_primitive(map, entity, *p, args.value("detail", false)));
            }
        }
    }
    return json{{"kind", kind}, {"total", total}, {"offset", offset}, {"items", std::move(items)}};
}

// ---- edits

// In the order of ShapeKind, CurveKind and Heading in map/shapes.h.
constexpr const char* shape_names[] = {"block", "room", "ramp", "stairs", "cylinder", "cone", "arch", "ball", "rock"};
constexpr const char* curve_names[] = {"curved_sheet", "curved_pipe", "curved_corner", "curved_half", "curved_cone"};
constexpr const char* heading_names[] = {"east", "north", "west", "south"};

class EditRunner {
public:
    EditRunner(MapDocument& map, MapEdit& edit) : map_(map), edit_(edit) {}

    Status run(const json& op) {
        const std::string name = op["op"];
        const auto need = [&](std::initializer_list<const char*> fields) -> Status {
            for (const char* field : fields) {
                if (!op.contains(field)) return Error{ErrorCode::invalid_argument, "\"" + name + "\" needs \"" + field + "\".", "", ""};
            }
            return {};
        };
        const auto status = [&]() -> Status {
            if (name == "add_entity") {
                if (auto s = need({"classname"}); !s) return s;
                const auto id = edit_.add_entity(op["classname"].get<std::string>());
                if (!id) return id.error();
                if (op.contains("keys")) {
                    for (const auto& [key, value] : op["keys"].items()) {
                        if (auto s = edit_.set_key(*id, key, value.get<std::string>()); !s) return s;
                    }
                }
                return made(op, *id);
            }
            if (name == "add_box" || name == "add_brush") {
                if (auto s = name == "add_box" ? need({"min", "max", "texture"}) : need({"sides"}); !s) return s;
                ObjectId entity = map_.content().entities[0].id;
                if (op.contains("entity_id")) {
                    const auto id = one(op["entity_id"]);
                    if (!id) return id.error();
                    entity = *id;
                }
                Brush brush;
                const FaceFormat format = map_.content().brush_format;
                if (name == "add_box") {
                    const Vec3 min = to_vec(op["min"]), max = to_vec(op["max"]);
                    if (!(min.x < max.x && min.y < max.y && min.z < max.z)) return Error{ErrorCode::invalid_argument, "\"min\" must be smaller than \"max\" on every axis.", "", ""};
                    brush = make_box(min, max, edit_.shader(op["texture"].get<std::string>()), format);
                } else {
                    brush.format = format;
                    for (const json& side : op["sides"]) {
                        const json& p = side["points"];
                        brush.faces.push_back(make_face(to_vec(p[0]), to_vec(p[1]), to_vec(p[2]), edit_.shader(side["texture"].get<std::string>()), format));
                    }
                }
                if (op.value("detail", false)) {
                    for (Face& face : brush.faces) face.flags[0] = contents_detail;
                }
                if (const BrushShape shape = build_shape(brush); !shape.usable()) {
                    return Error{ErrorCode::invalid_argument, std::string("these sides do not make a solid brush (") + to_string(shape.problem) + ").", "",
                                 "The three points of a side run clockwise when seen from outside."};
                }
                const auto id = edit_.add_primitive(entity, std::move(brush));
                return id ? made(op, *id) : Status(id.error());
            }
            if (name == "set_key" || name == "remove_key") {
                if (auto s = name == "set_key" ? need({"id", "key", "value"}) : need({"id", "key"}); !s) return s;
                const auto id = one(op["id"]);
                if (!id) return id.error();
                return name == "set_key" ? edit_.set_key(*id, op["key"].get<std::string>(), op["value"].get<std::string>()) : edit_.remove_key(*id, op["key"].get<std::string>());
            }
            if (name == "add_shape") {
                if (auto s = need({"shape", "min", "max", "texture"}); !s) return s;
                Aabb box;
                box.add(to_vec(op["min"]));
                box.add(to_vec(op["max"]));
                const std::string shape = op["shape"], texture = op["texture"];
                Heading heading = Heading::east;
                for (std::size_t i = 0; i < std::size(heading_names); ++i) {
                    if (op.value("heading", "") == heading_names[i]) heading = static_cast<Heading>(i);
                }
                Result<std::vector<ObjectId>> ids = std::vector<ObjectId>{};
                bool found = false;
                if (shape == "stairs" || shape == "spiral_stairs") {
                    Stairs stairs;
                    stairs.spiral = shape != "stairs", stairs.box = box, stairs.heading = heading;
                    stairs.step = std::clamp(op.value("step", stairs.step), 1.0, 64.0);
                    stairs.degrees = std::clamp(std::abs(op.value("degrees", stairs.degrees)), 45.0, 3600.0), stairs.right = op.value("degrees", 360.0) < 0;
                    const auto id = add_stairs(map_, edit_, stairs, texture);
                    return id ? made(op, *id) : Status(id.error());
                }
                for (std::size_t i = 0; i < std::size(shape_names); ++i) {
                    if (shape != shape_names[i]) continue;
                    ShapeSpec spec;
                    spec.kind = static_cast<ShapeKind>(i);
                    spec.box = box;
                    spec.heading = heading;
                    spec.sides = op.value("side_count", spec.sides);
                    spec.wall = op.value("thickness", spec.wall);
                    spec.step = op.value("step", spec.step);
                    ids = spline::add_shape(map_, edit_, spec, {texture, op.value("floor", texture), op.value("ceiling", texture)});
                    found = true;
                }
                for (std::size_t i = 0; i < std::size(curve_names); ++i) {
                    if (shape != curve_names[i]) continue;
                    ids = spline::add_curve(map_, edit_, static_cast<CurveKind>(i), box, heading, texture, op.value("caps", true));
                    found = true;
                }
                if (!found) return Error{ErrorCode::internal, "the shape \"" + shape + "\" has no code.", "", ""};
                return made(op, ids);
            }
            if (name == "connect") {
                if (auto s = need({"id", "entity_id"}); !s) return s;
                const auto from = one(op["id"]), to = one(op["entity_id"]);
                if (!from || !to) return from ? to.error() : from.error();
                return connect(map_, edit_, *from, *to);
            }
            // The rest work on a list of objects.
            if (auto s = need({"ids"}); !s) return s;
            std::vector<ObjectId> ids;
            for (const json& value : op["ids"]) {
                const auto id = one(value);
                if (!id) return id.error();
                ids.push_back(*id);
            }
            if (name == "translate") {
                if (auto s = need({"offset"}); !s) return s;
                return edit_.translate(ids, to_vec(op["offset"]));
            }
            if (name == "set_texture") {
                if (auto s = need({"texture"}); !s) return s;
                return edit_.set_shader(ids, op["texture"].get<std::string>());
            }
            if (name == "set_layer") {
                if (auto s = need({"layer"}); !s) return s;
                return edit_.set_layer(ids, op["layer"].get<int>());
            }
            if (name == "move_to_entity") {
                if (auto s = need({"entity_id"}); !s) return s;
                const auto entity = one(op["entity_id"]);
                return entity ? edit_.move_to_entity(ids, *entity) : Status(entity.error());
            }
            if (name == "remove") {
                std::vector<ObjectId> primitives;
                for (const ObjectId id : ids) {
                    if (map_.locate(id).found() && !map_.locate(id).is_primitive()) {
                        if (auto s = edit_.remove_entity(id); !s) return s;
                    } else {
                        primitives.push_back(id);
                    }
                }
                return edit_.remove_primitives(primitives);
            }
            const bool lock = op.value("lock_textures", true);
            const auto axis = [&] { return op["axis"] == "x" ? 0 : op["axis"] == "y" ? 1 : 2; };
            const auto center = [&] { return op.contains("center") ? to_vec(op["center"]) : spline::bounds_of(map_, ids).center(); };
            if (name == "duplicate") {
                if (auto s = need({"offset"}); !s) return s;
                for (const ObjectId id : ids) {
                    if (!map_.locate(id).found()) return Error{ErrorCode::not_found, "there is no object with this id.", "object " + std::to_string(id), "Query the map again."};
                }
                return made(op, edit_.insert(copy_objects(map_.content(), ids), to_vec(op["offset"])));
            }
            if (name == "turn" || name == "mirror") {
                if (auto s = name == "turn" ? need({"axis", "degrees"}) : need({"axis"}); !s) return s;
                Vec3 along, factor{1, 1, 1};
                along[axis()] = 1;
                factor[axis()] = -1;
                return edit_.transform(ids, name == "turn" ? Transform::rotate(along, op["degrees"].get<double>(), center()) : Transform::scale(factor, center()), lock);
            }
            if (name == "resize") {
                if (auto s = need({"axis", "end", "distance"}); !s) return s;
                return spline::resize(map_, edit_, ids, axis(), op["end"] == "high", op["distance"].get<double>(), lock);
            }
            if (name == "carve") {
                if (auto s = need({"min", "max"}); !s) return s;
                const Vec3 min = to_vec(op["min"]), max = to_vec(op["max"]);
                if (!(min.x < max.x && min.y < max.y && min.z < max.z)) return Error{ErrorCode::invalid_argument, "\"min\" must be smaller than \"max\" on every axis.", "", ""};
                const Brush hole = make_box(min, max, 0, map_.content().brush_format);
                const auto count = spline::carve(map_, edit_, std::span(&hole, 1), ids, op.value("texture", ""));
                if (!count) return count.error();
                return *count ? Status() : Status(Error{ErrorCode::invalid_argument, "none of these brushes lies in the box.", "", "Query objects with the same box."});
            }
            if (name == "split") {
                if (auto s = need({"normal", "distance"}); !s) return s;
                const Vec3 normal = to_vec(op["normal"]);
                if (length(normal) < 1e-6) return Error{ErrorCode::invalid_argument, "\"normal\" must have a length.", "", ""};
                const std::string keep = op.value("keep", "both");
                return made(op, spline::split(map_, edit_, ids, {normalized(normal), op["distance"].get<double>()}, keep == "front" ? Keep::front : keep == "back" ? Keep::back : Keep::both));
            }
            if (name == "hollow") return made(op, hollow_out(map_, edit_, ids, op.value("thickness", 16.0)));
            if (name == "join" || name == "make_entity") {
                if (name == "make_entity" && !op.contains("classname")) return need({"classname"});
                const auto id = name == "join" ? spline::join(map_, edit_, ids) : make_entity(map_, edit_, ids, op["classname"].get<std::string>());
                return id ? made(op, *id) : Status(id.error());
            }
            if (name == "set_detail") {
                if (auto s = need({"detail"}); !s) return s;
                return spline::set_detail(edit_, ids, op["detail"].get<bool>());
            }
            return Error{ErrorCode::internal, "the operation \"" + name + "\" has no code.", "", ""};
        }();
        return status;
    }

    const json& created() const { return created_; }

private:
    Status made(const json& op, const Result<std::vector<ObjectId>>& ids) {
        if (!ids) return ids.error();
        if (ids->empty()) return Error{ErrorCode::invalid_argument, "nothing would be left.", "", ""};
        // The name means the first one.
        for (std::size_t i = 0; i < ids->size(); ++i) {
            json item = op;
            if (i > 0) item.erase("as");
            if (auto s = made(item, (*ids)[i]); !s) return s;
        }
        return {};
    }
    Status made(const json& op, ObjectId id) {
        json item{{"id", id}, {"op", op["op"]}};
        if (op.contains("as")) {
            const std::string name = op["as"];
            if (!names_.emplace(name, id).second) return Error{ErrorCode::invalid_argument, "the name \"" + name + "\" is used twice.", "", ""};
            item["as"] = name;
        }
        created_.push_back(std::move(item));
        return {};
    }
    Result<ObjectId> one(const json& value) const {
        if (value.is_string()) {
            const std::string name = value;
            const auto it = name.starts_with("$") ? names_.find(name.substr(1)) : names_.end();
            if (it == names_.end()) return Error{ErrorCode::not_found, "no earlier edit in this call is named \"" + name + "\".", "", "Set \"as\" on the edit that makes the object."};
            return it->second;
        }
        const double id = value.get<double>();
        if (id < 1 || id > UINT32_MAX) return Error{ErrorCode::invalid_argument, "an id is out of range.", "", ""};
        return static_cast<ObjectId>(id);
    }

    MapDocument& map_;
    MapEdit& edit_;
    std::map<std::string, ObjectId> names_;
    json created_ = json::array();
};

json history_state(const MapDocument& map) {
    const UndoStack& history = map.history();
    return {{"can_undo", history.can_undo()}, {"can_redo", history.can_redo()}, {"modified", history.modified()}, {"stats", to_json(count_objects(map.content()))}};
}
json history_fields() {
    return {{"can_undo", flag("")}, {"can_redo", flag("")}, {"modified", flag("Has changes that are not saved")}, {"stats", stats_schema()}};
}

Result<json> apply_edits(Workspace& ws, const json& args) {
    const auto doc = ws.document(args["document_id"]);
    if (!doc) return doc.error();
    MapDocument& map = (*doc)->map;
    MapEdit edit(map, args.value("label", "Edit from MCP"));
    EditRunner runner(map, edit);
    const json& edits = args["edits"];
    for (std::size_t i = 0; i < edits.size(); ++i) {
        if (auto s = runner.run(edits[i]); !s) {
            Error error = s.error();
            error.message = "edit " + std::to_string(i) + " failed, so none were made: " + error.message;
            return error;
        }
    }
    const bool changed = edit.changed();
    edit.commit();
    json out = history_state(map);
    out["changed"] = changed;
    out["created"] = runner.created();
    return out;
}

Result<json> step(Workspace& ws, const json& args, bool undo) {
    const auto doc = ws.document(args["document_id"]);
    if (!doc) return doc.error();
    const Part part = args.value("script", false) ? Part::script : args.value("bots", false) ? Part::bots : Part::map;
    const bool in_editor = (*doc)->id == editor_document;
    if (part != Part::map && !in_editor) return Error{ErrorCode::invalid_argument, "only the script and the waypoints in the editor's window have undo steps.", (*doc)->id, ""};
    UndoStack& history = in_editor ? ws.editor()->history(part) : (*doc)->map.history();
    json labels = json::array();
    for (int steps = args.value("steps", 1); steps > 0; --steps) {
        const std::size_t at = history.position();
        if (undo ? !history.can_undo() : !history.can_redo()) break;
        if (in_editor) ws.editor()->step(undo, part);
        else static_cast<void>(undo ? history.undo() : history.redo());
        labels.push_back(history.label(undo ? at - 1 : at));
    }
    if (labels.empty()) return Error{ErrorCode::invalid_argument, undo ? "there is nothing to undo." : "there is nothing to redo.", (*doc)->id, ""};
    json out = history_state((*doc)->map);
    out["labels"] = std::move(labels);
    return out;
}

// ---- files

Result<json> roundtrip_script(const std::filesystem::path& path) {
    const auto original = read_file(path, max_script_size);
    if (!original) return original.error();
    const ParsedScript parsed = parse_script(*original);
    const Graph graph = import_script(parsed.script);
    // An empty catalogue will do, because nothing here is a flow node.
    const bool identical = write_script(parsed.script) == *original && compile_graph(graph, {}, GameKind::etlegacy).text == *original;
    Script anew = parsed.script;
    for (ScriptBlock& block : anew.blocks) {
        for (ScriptHandler& handler : block.handlers) handler.raw.clear();
    }
    std::string difference;
    const bool same = same_meaning(parsed.script, parse_script(write_script(anew)).script, &difference);
    json out{{"identical", identical}, {"same_meaning", same}, {"ok", identical && same}, {"bytes", original->size()}, {"problems", to_json(parsed.problems)}, {"problem_count", parsed.problems.size()}};
    if (!same) out["difference"] = difference;
    return out;
}

Result<json> roundtrip_way(const std::filesystem::path& path) {
    const auto original = read_file(path, max_way_size);
    if (!original) return original.error();
    const auto read = read_way(*original);
    if (!read) return read.error();
    const auto written = write_way(read->nav, std::max(read->nav.version, 8));
    if (!written) return written.error();
    const auto back = read_way(*written);
    if (!back) return back.error();
    std::string difference;
    const bool same = same_ways(read->nav, back->nav, &difference);
    json out{{"identical", *written == *original}, {"same_meaning", same}, {"ok", same}, {"bytes", original->size()}, {"problems", json::array()}, {"problem_count", read->notes.size()}};
    if (!same) out["difference"] = difference;
    return out;
}

Result<json> roundtrip_file(Workspace& ws, const json& args) {
    const auto path = ws.readable(args["path"].get<std::string>());
    if (!path) return path.error();
    if (iequals(path_to_utf8(path->extension()), ".script")) return roundtrip_script(*path);
    if (iequals(path_to_utf8(path->extension()), ".way")) return roundtrip_way(*path);
    if (!iequals(path_to_utf8(path->extension()), ".map")) {
        return Error{ErrorCode::unsupported, "only .map, .script and .way files are supported.", args["path"], ""};
    }
    const auto original = read_file(*path, max_map_file_size);
    if (!original) return original.error();
    const auto parsed = parse_map(*original, args["path"].get<std::string>());
    if (!parsed) return parsed.error();
    const bool identical = write_map(parsed->map) == *original;

    // Writes every block anew, as if all of them were edited.
    MapDocument edited(parsed->map);
    std::vector<ObjectId> blocks;
    for (const Entity& entity : parsed->map.entities) {
        for (const PrimitivePtr& p : entity.primitives) {
            if (p->brush() || p->patch()) blocks.push_back(p->id);
        }
    }
    std::string difference;
    bool same = false;
    MapEdit edit(edited, "Rewrite");
    if (auto s = edit.translate(blocks, {0, 0, 0}); !s) {
        difference = s.error().text();
    } else if (const auto again = parse_map(write_map(edited.content())); !again) {
        difference = again.error().text();
    } else {
        same = same_meaning(parsed->map, again->map, &difference);
    }
    json out{{"identical", identical}, {"same_meaning", same}, {"ok", identical && same}, {"bytes", original->size()},
             {"stats", to_json(count_objects(parsed->map))}, {"problems", to_json(parsed->diagnostics)}, {"problem_count", parsed->diagnostics.size()}};
    if (!same) out["difference"] = difference;
    return out;
}

} // namespace

const std::vector<std::string>& edit_operations() {
    static const std::vector<std::string> names{"add_entity", "add_box", "add_brush", "set_key", "remove_key", "translate", "set_texture", "set_layer", "move_to_entity", "remove",
                                                "add_shape", "duplicate", "turn", "mirror", "resize", "carve", "split", "hollow", "join", "make_entity", "set_detail", "connect"};
    return names;
}

std::vector<Tool> map_tools() {
    const json count = integer("", 0, INT64_MAX);
    json operation = text("add_entity: classname, keys. add_box: min, max, texture, entity_id, detail. add_brush: sides, entity_id, detail. set_key: id, key, value. "
                          "remove_key: id, key. translate: ids, offset. set_texture: ids, texture. set_layer: ids, layer. move_to_entity: ids, entity_id. remove: ids. "
                          "add_shape: shape, min, max, texture; also heading, side_count, thickness, step, floor, ceiling, caps. For a room, min and max are the space inside. "
                          "duplicate: ids, offset. turn: ids, axis, degrees, center. mirror: ids, axis, center. resize: ids, axis, end, distance. A room gets longer walls, not thicker ones. "
                          "carve: ids, min, max, texture. Cuts a box out of brushes, for doors and windows. split: ids, normal, distance, keep. hollow: ids, thickness. "
                          "join: ids. make_entity: ids, classname. set_detail: ids, detail. connect: id triggers entity_id.");
    operation["enum"] = edit_operations();
    json key_values = any_object("Keys and values of the new entity");
    key_values["additionalProperties"] = {{"type", "string"}};
    json as = text("A name for the new object, for later edits in this call");
    as["maxLength"] = 64;
    json sides = list("The sides of the brush",
                      object({{"points", {{"type", "array"}, {"items", vector("")}, {"minItems", 3}, {"maxItems", 3}, {"description", "Three points, clockwise when seen from outside"}}}, {"texture", text("")}},
                             {"points", "texture"}),
                      1024);
    std::vector<std::string> shapes(std::begin(shape_names), std::end(shape_names));
    shapes.insert(shapes.end(), std::begin(curve_names), std::end(curve_names));
    shapes.push_back("spiral_stairs");
    json shape = text("");
    shape["enum"] = shapes;
    json edits = list("Applied in order, all or nothing, as one undo step",
                      object({{"op", operation}, {"as", as}, {"id", object_id("An entity")}, {"ids", list("Brushes, patches or entities. An entity means everything in it", object_id("An object"))},
                              {"entity_id", object_id("An entity. The world when left out")}, {"classname", text("")}, {"keys", key_values}, {"key", text("")}, {"value", text("")},
                              {"min", vector("Lowest corner")}, {"max", vector("Highest corner")}, {"offset", vector("Distance to move")}, {"texture", text("Without \"textures/\", such as common/caulk")},
                              {"sides", sides}, {"detail", flag("Make a detail brush")}, {"layer", integer("0 is the base layer", 0, 100000)},
                              {"shape", shape}, {"heading", choice("Where ramps and stairs go up, or what an arch faces. East is +X, north is +Y", {"east", "north", "west", "south"})},
                              {"side_count", integer("Of round shapes, 16 when left out", 3, 64)}, {"thickness", number("Of walls, 16 when left out")}, {"step", number("Height of a stair. Players climb at most 18")},
                              {"floor", text("Texture")}, {"ceiling", text("Texture")}, {"caps", flag("Close the ends of a curve")}, {"axis", choice("", {"x", "y", "z"})}, {"degrees", number("Counterclockwise when the axis points at you. For spiral_stairs: how far they turn on the way up, 360 when left out, below 0 to the right")},
                              {"center", vector("The middle of the objects when left out")}, {"end", choice("Which end of the axis moves", {"low", "high"})}, {"distance", number("resize: how far that end moves along the axis. split: of the plane from the origin")},
                              {"normal", vector("Points to the front of the plane")}, {"keep", choice("both when left out", {"both", "front", "back"})}, {"lock_textures", flag("Textures move along. True when left out")}},
                             {"op"}),
                      10000);
    edits["minItems"] = 1;
    json label = text("Name of the undo step");
    label["maxLength"] = 100;
    json steps_input = object({{"document_id", document_id()}, {"steps", integer("How many steps, 1 when left out", 1, 1000)}, {"script", flag("Steps of the script in the editor, and not of the map")}, {"bots", flag("Steps of the waypoints and goals in the editor")}}, {"document_id"});
    json steps_output = object(with(history_fields(), {{"labels", list("The steps, in order", text(""))}}), {"labels", "modified"});

    std::vector<Tool> tools;
    tools.push_back({"open_map", "Open a map", "Reads a .map file and returns a document_id. The document stays open until close_map or until the server stops. The file is not changed.",
                     object({{"path", text("Path of the .map file")}, {"in_editor", flag("Open it in the editor's window instead. Refused while the map there has unsaved changes")}}, {"path"}),
                     object(with(summary_fields(), {{"brush_format", text("")}, {"problems", problems_schema()}, {"problem_count", count}}), {"document_id", "stats", "problems"}),
                     true, false, open_map});
    tools.push_back({"create_map", "Create a map", "Makes a new map with an empty worldspawn, in memory only.",
                     object({{"brush_format", choice("quake is what Radiant uses by default", {"quake", "brush_primitives", "valve220"})}}),
                     object(with(summary_fields(), {{"world_id", integer("The worldspawn entity", 1, UINT32_MAX)}}), {"document_id", "world_id"}),
                     false, false, create_map});
    tools.push_back({"save_map", "Save a map", "Writes the map safely: it is read back and compared first, the old version goes to a backup, and a file that another program changed is not replaced unless asked.",
                     object({{"document_id", document_id()}, {"path", text("Where to save. The file it came from when left out")}, {"overwrite", flag("Also replace a file that is not the one this document came from, or that changed on disk")}}, {"document_id"}),
                     object(with(summary_fields(), {{"bytes", count}, {"backup", text("Where the old version went")}, {"script_problem", text("The map was saved, but its script was not")}}), {"document_id", "path", "bytes"}),
                     false, true, save_map});
    tools.push_back({"close_map", "Close a map", "Forgets an open document. Refuses when it has unsaved changes, unless told to discard them.",
                     object({{"document_id", document_id()}, {"discard_changes", flag("")}}, {"document_id"}), object({{"closed", flag("")}}, {"closed"}), false, true, close_map});
    tools.push_back({"query_map", "Look at a map",
                     "summary: counts, bounds, classes and textures. entities and objects (brushes and patches): lists with filters. problems: mistakes in the map. history: undo steps.",
                     object({{"document_id", document_id()},
                             {"kind", choice("", {"summary", "entities", "objects", "problems", "history"})},
                             {"ids", list("Only these ids", integer("", 1, UINT32_MAX))},
                             {"classname", text("Part of the class name")},
                             {"key", text("Only entities with this key")},
                             {"value", text("and exactly this value")},
                             {"entity_id", integer("Only this entity or its objects", 1, UINT32_MAX)},
                             {"texture", text("Part of a texture name, for objects")},
                             {"box", object({{"min", vector("")}, {"max", vector("")}}, {"min", "max"}, "Only objects that touch this box")},
                             {"detail", flag("Also list the sides or points of each object")},
                             {"offset", integer("Skip this many", 0, INT32_MAX)},
                             {"limit", integer("50 when left out", 1, 1000)}},
                            {"document_id", "kind"}),
                     object({{"kind", text("")}, {"total", integer("Matches before offset and limit", 0, INT64_MAX)}, {"offset", count}, {"items", list("", any_object(""))}}, {"kind", "total", "items"}),
                     true, false, query_map});
    tools.push_back({"apply_edits", "Edit a map", "Changes an open map as one undo step. When one edit fails, none are made. The file changes only with save_map.",
                     object({{"document_id", document_id()}, {"label", label}, {"edits", edits}}, {"document_id", "edits"}),
                     object(with(history_fields(), {{"changed", flag("False when the edits had no effect")},
                                                    {"created", list("New objects", object({{"id", integer("", 1, UINT32_MAX)}, {"op", text("")}, {"as", text("")}}, {"id", "op"}))}}),
                            {"changed", "created", "stats"}),
                     false, false, apply_edits});
    tools.push_back({"undo", "Undo", "Takes back the last edits of a document.", steps_input, steps_output, false, false, [](Workspace& ws, const json& args) { return step(ws, args, true); }});
    tools.push_back({"redo", "Redo", "Makes undone edits again.", steps_input, steps_output, false, false, [](Workspace& ws, const json& args) { return step(ws, args, false); }});
    tools.push_back({"roundtrip_file", "Check that a file survives saving",
                     "Reads a file and writes it in memory, once unchanged and once with every block written anew. Reports whether the first is identical and the second means the same. The file is not changed.",
                     object({{"path", text("Path of the .map, .script or .way file")}}, {"path"}),
                     object({{"ok", flag("Both checks passed")}, {"identical", flag("")}, {"same_meaning", flag("")}, {"difference", text("")}, {"bytes", count}, {"stats", stats_schema()}, {"problems", problems_schema()}, {"problem_count", count}},
                            {"ok", "identical", "same_meaning"}),
                     true, false, roundtrip_file});
    return tools;
}

} // namespace spline::mcp
