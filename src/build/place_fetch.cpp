#include "build/place_fetch.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "core/process.h"
#include "vfs/image.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <system_error>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace spline {
namespace {

constexpr std::uint64_t largest_answer = 64u << 20;

fs::path curl_program() {
#if defined(_WIN32)
    // Only the one of Windows itself, not another one that lies in the folder of a map.
    wchar_t folder[MAX_PATH];
    const UINT n = GetSystemDirectoryW(folder, MAX_PATH);
    return n && n < MAX_PATH ? fs::path(folder) / "curl.exe" : fs::path();
#else
    for (const char* p : {"/usr/bin/curl", "/usr/local/bin/curl", "/bin/curl"}) if (std::error_code e; fs::exists(p, e)) return p;
    return {};
#endif
}
std::string replaced(std::string text, std::string_view what, const std::string& with) {
    if (const auto at = text.find(what); at != std::string::npos) text.replace(at, what.size(), with);
    return text;
}
std::string escaped(std::string_view text) {
    std::string out;
    for (const char c : text) {
        const auto b = static_cast<unsigned char>(c);
        if ((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || c == '-' || c == '.' || c == '_') out += c;
        else { char hex[8]; std::snprintf(hex, sizeof hex, "%%%02X", static_cast<unsigned>(b)); out += hex; }
    }
    return out;
}
bool fresh(const fs::path& file) {
    std::error_code e;
    const auto size = fs::file_size(file, e);
    if (e || !size) return false;
    const auto time = fs::last_write_time(file, e);
    return !e && fs::file_time_type::clock::now() - time < std::chrono::hours(24 * 30);
}
std::string name_of(std::string_view question) {
    char text[32];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(hash64(question)));
    return text;
}

} // namespace

Result<PlaceServers> read_place_servers(const fs::path& data_folder) {
    const auto text = read_file(data_folder / "places.json", 1u << 16);
    if (!text) return text.error();
    const auto root = nlohmann::json::parse(*text, nullptr, false);
    const auto get = [&](const char* name) { return root.is_object() && root.contains(name) && root[name].is_string() ? root[name].get<std::string>() : std::string(); };
    PlaceServers s{get("client"), get("search"), get("map"), get("heights"), get("streets"), get("satellite")};
    for (const std::string* url : {&s.search, &s.map, &s.heights}) if (!url->starts_with("https://")) return Error{ErrorCode::corrupt, "an address in it does not begin with https.", "data/places.json", "Install the editor again to get the usual addresses back."};
    for (std::string* url : {&s.streets, &s.satellite}) if (!url->starts_with("https://")) url->clear();
    return s;
}

std::vector<std::string> curl_arguments(const std::vector<WebRequest>& requests, const std::string& client) {
    // -q comes first and ignores the settings of the user for curl.
    std::vector<std::string> out{"-q", "--parallel", "--parallel-max", "6"};
    bool first = true;
    for (const WebRequest& r : requests) {
        if (!std::exchange(first, false)) out.push_back("--next");
        out.insert(out.end(), {"--silent", "--show-error", "--fail", "--compressed", "--location", "--max-redirs", "3", "--proto", "=https", "--connect-timeout", "15", "--max-time", r.question.empty() ? "40" : "90", "--max-filesize", std::to_string(largest_answer), "--user-agent", client, "--output", path_to_utf8(r.file)});
        if (!r.question.empty()) out.insert(out.end(), {"--data-urlencode", "data=" + r.question});
        out.insert(out.end(), {"--url", r.url});
    }
    return out;
}

Status web_get(const std::vector<WebRequest>& requests, const std::string& client, const std::function<bool()>& stop) {
    if (requests.empty()) return {};
    ProcessOptions o;
    o.program = curl_program();
    if (std::error_code e; o.program.empty() || !fs::exists(o.program, e)) return Error{ErrorCode::not_found, "the program curl is missing, which gets files from the internet.", "", "Windows 10 and later have it. On Linux, install the package curl. Files from QGIS work without it."};
    for (const WebRequest& r : requests) if (!r.url.starts_with("https://")) return Error{ErrorCode::invalid_argument, "only addresses with https are possible.", r.url, ""};
    o.arguments = curl_arguments(requests, client);
    std::string said;
    const auto code = run_process(o, [&](std::string_view text) { if (said.size() < 4000) said += text; }, stop);
    if (!code) return code.error();
    if (*code == 0) return {};
    const auto has = [&](const char* text) { return said.find(text) != std::string::npos; };
    if (*code == 6 || *code == 7) return Error{ErrorCode::io, "the server cannot be reached.", "", "Look whether the computer is connected to the internet."};
    if (*code == 28 || has("504") || has("429") || has("503")) return Error{ErrorCode::io, "the free map server is busy.", "", "Try again in a minute, or choose a smaller area."};
    if (has("404")) return Error{ErrorCode::not_found, "the server has nothing for this part.", "", ""};
    if (has("403") || has("406")) return Error{ErrorCode::access_denied, "the server refuses this program.", "", "Its address is in data/places.json, and can be changed there. Files from QGIS always work."};
    return Error{ErrorCode::io, "the server did not send the data: " + said.substr(0, 200), "", "Try again in a minute."};
}

Result<std::vector<PlaceFound>> search_place(const PlaceFetch& fetch, const std::string& text, const std::function<bool()>& stop) {
    if (const auto p = read_coordinates(text)) {
        char name[64];
        std::snprintf(name, sizeof name, "%.5f, %.5f", p->lat, p->lon);
        return std::vector<PlaceFound>{{name, *p}};
    }
    if (text.size() < 2 || text.size() > 200) return Error{ErrorCode::invalid_argument, "type a town, a street or coordinates.", "", ""};
    std::error_code e;
    fs::create_directories(fetch.cache, e);
    const fs::path file = fetch.cache / ("search_" + name_of(text) + ".json");
    if (!fresh(file)) if (auto st = fetch.get({{replaced(fetch.servers.search, "{q}", escaped(text)), "", file}}, fetch.servers.client, stop); !st) return st.error();
    const auto answer = read_file(file, 1u << 22);
    if (!answer) return answer.error();
    auto names = read_place_names(*answer);
    if (!names) fs::remove(file, e);
    return names;
}

Result<PlaceData> fetch_place(const PlaceFetch& fetch, GeoPoint middle, double radius, std::string name, const std::function<void(float, const char*)>& progress, const std::function<bool()>& stop, std::string* note) {
    if (!(radius > 0) || radius > max_place_radius) return Error{ErrorCode::too_large, "the area is too large for the free servers.", "", "Choose at most " + std::to_string(static_cast<int>(max_place_radius * 2)) + " metres from one side to the other."};
    std::error_code e;
    fs::create_directories(fetch.cache, e);
    PlaceData out;
    out.middle = middle, out.radius = radius, out.name = std::move(name), out.from_osm = true;
    const std::string question = overpass_question(middle, radius);
    const fs::path map = fetch.cache / ("map_" + name_of(question) + ".json");
    const TileSpan span = tiles_around(middle, radius + 50);
    std::vector<fs::path> tiles;
    std::vector<WebRequest> wanted;
    if (!fresh(map)) wanted.push_back({fetch.servers.map, question, map});
    for (int y = span.y0; y <= span.y1; ++y) for (int x = span.x0; x <= span.x1; ++x) {
        const std::string z = std::to_string(span.zoom), sx = std::to_string(x), sy = std::to_string(y);
        tiles.push_back(fetch.cache / ("heights_" + z + "_" + sx + "_" + sy + ".png"));
        if (!fresh(tiles.back())) wanted.push_back({replaced(replaced(replaced(fetch.servers.heights, "{z}", z), "{x}", sx), "{y}", sy), "", tiles.back()});
    }
    if (progress) progress(0.1f, "Getting the map and the heights");
    Status got;
    if (!wanted.empty()) got = fetch.get(wanted, fetch.servers.client, stop);
    if (stop && stop()) return Error{ErrorCode::cancelled, "stopped.", "", ""};
    if (progress) progress(0.8f, "Reading them");
    const auto answer = read_file(map, largest_answer);
    if (!answer) return got ? answer.error() : got.error();
    auto things = read_overpass(*answer);
    if (!things) {
        fs::remove(map, e);
        return things.error();
    }
    out.things = std::move(*things);
    std::vector<std::optional<Image>> images;
    std::size_t missing = 0;
    for (const fs::path& t : tiles) {
        const auto data = read_file(t, 1u << 22);
        auto image = data ? decode_image(*data) : Result<Image>(data.error());
        if (image && image->width == 256 && image->height == 256) images.push_back(std::move(*image));
        else { images.push_back(std::nullopt), ++missing; if (data) fs::remove(t, e); }
    }
    if (auto heights = heights_from_tiles(span, images)) out.heights = std::move(*heights), fill_unknown(out.heights);
    if (note) *note = out.heights.values.empty() ? "The heights did not arrive, so the ground is level. Get the place again to try once more." : missing ? "A part of the heights did not arrive. Get the place again to try once more." : "";
    return out;
}

int finest_zoom(WorldLayer layer) { return layer == WorldLayer::streets ? 19 : layer == WorldLayer::satellite ? 14 : 15; }

Image shade_heights(const Image& heights, int zoom, int y) {
    const auto at = [&](int px, int py) {
        const std::uint8_t* c = &heights.rgba[static_cast<std::size_t>(std::clamp(py, 0, 255) * 256 + std::clamp(px, 0, 255)) * 4];
        return c[0] * 256.0 + c[1] + c[2] / 256.0 - 32768;
    };
    const double metres = metres_across(from_world({0, (y + 0.5) / std::exp2(zoom)}).lat) / (256 * std::exp2(zoom)); // of one pixel
    const double strong = 1.5 + 0.7 * std::max(0, 14 - zoom); // from far away, real slopes are too gentle to see
    Image out{256, 256, std::vector<std::uint8_t>(256 * 256 * 4), true};
    for (int py = 0; py < 256; ++py) for (int px = 0; px < 256; ++px) {
        const double dx = (at(px + 1, py) - at(px - 1, py)) / (2 * metres) * strong, dy = (at(px, py + 1) - at(px, py - 1)) / (2 * metres) * strong;
        const double light = (dx + dy + 1.2) / (std::sqrt(dx * dx + dy * dy + 1) * 1.7) - 1.2 / 1.7; // from the north-west, 0 on level ground
        std::uint8_t* c = &out.rgba[static_cast<std::size_t>(py * 256 + px) * 4];
        c[0] = c[1] = c[2] = light > 0 ? 255 : 0;
        c[3] = static_cast<std::uint8_t>(std::clamp(std::abs(light) * (light > 0 ? 260 : 330), 0.0, 170.0));
    }
    return out;
}

Status get_world_tiles(const PlaceFetch& fetch, const std::vector<WorldTile>& tiles, const std::function<void(const WorldTile&, std::optional<Image>)>& done, const std::function<bool()>& stop) {
    std::error_code e;
    fs::create_directories(fetch.cache / "world", e);
    const auto picture = [](const WorldTile& t, const fs::path& file) -> std::optional<Image> {
        const auto data = read_file(file, 1u << 22);
        if (!data) return {};
        auto image = decode_image(*data);
        if (!image || image->width != 256 || image->height != 256) return {};
        return t.layer == WorldLayer::hills ? shade_heights(*image, t.zoom, t.y) : std::move(*image);
    };
    struct Wanted { WorldTile tile; fs::path file, part; };
    std::vector<Wanted> wanted;
    std::vector<WebRequest> requests;
    for (const WorldTile& t : tiles) {
        const int across = t.zoom >= 0 && t.zoom <= finest_zoom(t.layer) ? 1 << t.zoom : 0;
        const std::string& address = t.layer == WorldLayer::streets ? fetch.servers.streets : t.layer == WorldLayer::satellite ? fetch.servers.satellite : fetch.servers.heights;
        if (t.x < 0 || t.y < 0 || t.x >= across || t.y >= across || address.empty()) { done(t, {}); continue; }
        const std::string z = std::to_string(t.zoom), x = std::to_string(t.x), y = std::to_string(t.y), end = z + "_" + x + "_" + y;
        // The heights are the same files that a real place is made of.
        const fs::path file = t.layer == WorldLayer::hills ? fetch.cache / ("heights_" + end + ".png") : fetch.cache / "world" / ((t.layer == WorldLayer::streets ? "streets_" : "satellite_") + end + ".tile");
        if (fresh(file)) if (auto image = picture(t, file)) { done(t, std::move(image)); continue; }
        fs::path part = file;
        part += ".part";
        fs::remove(part, e);
        requests.push_back({replaced(replaced(replaced(address, "{z}", z), "{x}", x), "{y}", y), "", part});
        wanted.push_back({t, file, part});
    }
    if (wanted.empty()) return {};
    const Status got = fetch.get ? fetch.get(requests, fetch.servers.client, stop) : Status(Error{ErrorCode::io, "there is no connection to the internet.", "", ""});
    bool any = false;
    for (const Wanted& w : wanted) {
        auto image = picture(w.tile, w.part);
        if (image) any = true, fs::rename(w.part, w.file, e);
        else fs::remove(w.part, e), image = picture(w.tile, w.file); // an old one is better than none
        done(w.tile, std::move(image));
    }
    return any ? Status{} : got; // a few that are missing are normal, such as those of the sea
}

void forget_old_tiles(const fs::path& cache) {
    std::error_code e;
    for (fs::directory_iterator it(cache / "world", e), end; !e && it != end; it.increment(e)) {
        const std::string name = path_to_utf8(it->path().filename());
        if (!(name.starts_with("streets_") || name.starts_with("satellite_")) || !(name.ends_with(".tile") || name.ends_with(".tile.part"))) continue;
        std::error_code one;
        const auto time = fs::last_write_time(it->path(), one);
        if (!one && fs::file_time_type::clock::now() - time > std::chrono::hours(24 * 60)) fs::remove(it->path(), one);
    }
}

Result<PlaceData> read_place_files(const std::vector<fs::path>& files) {
    PlaceData out;
    for (const fs::path& f : files) {
        const std::string name = path_to_utf8(f.filename()), end = ascii_lower(path_to_utf8(f.extension()));
        const auto data = read_file(f, 512u << 20);
        if (!data) return data.error();
        const auto named = [&](Error error) { error.message = name + ": " + error.message; return error; };
        if (end == ".geojson" || end == ".json") {
            auto things = read_geojson(*data);
            if (!things) things = data->find("\"elements\"") != std::string::npos ? read_overpass(*data) : things;
            if (!things) return named(things.error());
            if (out.things.size() + things->size() > max_place_things) return Error{ErrorCode::too_large, "the files have too many things in them.", "", "Save only the area of your map in QGIS."};
            out.from_osm |= data->find("\"osm_id\"") != std::string::npos || data->find("\"@id\"") != std::string::npos || data->find("\"elements\"") != std::string::npos;
            out.things.insert(out.things.end(), std::make_move_iterator(things->begin()), std::make_move_iterator(things->end()));
        } else if (end == ".tif" || end == ".tiff" || end == ".asc" || end == ".txt") {
            auto r = read_raster(*data);
            if (!r) return named(r.error());
            if (!r->epsg && std::abs(r->left) <= 180 && std::abs(r->top) <= 90 && r->step_x < 0.1) r->epsg = 4326;
            if (!knows_epsg(r->epsg)) return Error{ErrorCode::unsupported, name + ": the coordinate system " + (r->epsg ? "EPSG:" + std::to_string(r->epsg) + " is not known to the editor." : "is not written in the file."), "", "Save it again in QGIS as a GeoTIFF with EPSG:4326."};
            fill_unknown(*r);
            if (r->values.empty()) return Error{ErrorCode::corrupt, name + ": there are no heights in it.", "", ""};
            out.heights = std::move(*r);
        } else return Error{ErrorCode::unsupported, name + ": this kind of file is not known here.", "", "Use .geojson for buildings and roads, and .tif or .asc for heights."};
        if (out.name.empty()) out.name = path_to_utf8(f.stem());
    }
    if (const auto middle = middle_of(out.things, &out.radius)) {
        out.middle = *middle;
        if (!out.heights.values.empty() && !HeightField(out.heights).at(out.middle)) return Error{ErrorCode::invalid_argument, "the heights are of another place than the buildings and roads.", "", "Save both for the same area in QGIS."};
    } else if (!out.heights.values.empty()) {
        const Raster& r = out.heights;
        const double w = r.width * r.step_x, h = r.height * r.step_y;
        out.middle = to_degrees({r.left + w / 2, r.top - h / 2}, r.epsg);
        const GeoXY corner = LocalFrame(out.middle).to_metres(to_degrees({r.left + w, r.top}, r.epsg));
        out.radius = std::min(corner.x, corner.y);
    } else return Error{ErrorCode::invalid_argument, "no file was chosen.", "", ""};
    return out;
}

} // namespace spline
