#pragma once
// Gets the data of a real place from the free servers in data/places.json. The
// transfer is done by curl, which Windows and Linux bring along, so the editor
// needs no library for it. See docs/adr/0017-real-places.md.
#include "core/result.h"
#include "map/geo.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace spline {

struct WebRequest {
    std::string url;               // https only
    std::string question;          // sent as the field "data" when it is not empty
    std::filesystem::path file;    // where the answer goes
};
struct PlaceServers { std::string client, search, map, heights; };
Result<PlaceServers> read_place_servers(const std::filesystem::path& data_folder);

// Gets all of them at once. A file that is missing afterwards did not arrive.
using WebGet = std::function<Status(const std::vector<WebRequest>&, const std::string& client, const std::function<bool()>& stop)>;
Status web_get(const std::vector<WebRequest>& requests, const std::string& client, const std::function<bool()>& stop);
std::vector<std::string> curl_arguments(const std::vector<WebRequest>& requests, const std::string& client);

struct PlaceFetch {
    PlaceServers servers;
    std::filesystem::path cache;   // kept there for a month
    WebGet get = web_get;
};
Result<std::vector<PlaceFound>> search_place(const PlaceFetch& fetch, const std::string& text, const std::function<bool()>& stop);
// Heights that are not there are no error: the ground is level then, and `note` says so.
Result<PlaceData> fetch_place(const PlaceFetch& fetch, GeoPoint middle, double radius, std::string name, const std::function<void(float, const char*)>& progress, const std::function<bool()>& stop, std::string* note = nullptr);

// Files that QGIS or another program for maps saved: GeoJSON, GeoTIFF and ASCII grids, all of one place.
Result<PlaceData> read_place_files(const std::vector<std::filesystem::path>& files);
constexpr double max_place_radius = 2500; // metres, so that the free servers are not strained

} // namespace spline
