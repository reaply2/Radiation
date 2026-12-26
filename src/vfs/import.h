#pragma once
// Files of the user that become assets for all maps: pictures, shader scripts,
// models and sounds. They are kept in one folder, laid out like a game folder,
// with names that no file of the game has. Input is hostile.
#include "vfs/model.h"
#include "vfs/shader_index.h"

#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace spline {

// The one archive in the game folder that holds what was imported. The editor
// does not read it, because it has the folder itself.
constexpr const char* imported_pk3 = "spline_imported.pk3";

struct ImportOptions {
    std::filesystem::path folder; // where they are kept
    const Vfs* game = nullptr;    // what is there already
    const ShaderIndex* shaders = nullptr;
    // A sound file as the games want it: WAV with one channel, 16 bits and 22050 Hz.
    std::function<Result<std::string>(const std::string&)> to_wav;
};
struct Imported {
    std::string name;   // what the asset is called, such as "textures/imported/wall"
    std::string source; // the file of the user
    std::vector<std::string> files; // in the folder. The first one is the asset itself
};
struct ImportReport {
    std::vector<Imported> added;
    std::vector<std::string> notes; // what is worth knowing, though it worked
    std::vector<Error> problems;    // files that could not be used
};

// Files and whole folders. A file that was imported before takes the place of
// its older copy, so maps that use it show the new one.
ImportReport import_files(const std::vector<std::filesystem::path>& paths, const ImportOptions& options, Job* job = nullptr);
bool can_import(const std::filesystem::path& file); // by its ending

std::vector<Imported> read_imported(const std::filesystem::path& folder);
// Takes everything out that came with this file, and keeps it in `aside`.
Status remove_imported(const std::filesystem::path& folder, std::string_view file, const std::filesystem::path& aside);

// Puts all of them into one archive for the game. Does nothing when it is up to
// date, and removes the archive when nothing is left.
Status write_imported_pk3(const std::filesystem::path& folder, const std::filesystem::path& game_folder);

// Wavefront OBJ, the format that every 3D program writes. Up is Y there. Models
// smaller than 20 units are taken for metres. `materials` has the text of its
// MTL file. The shaders of the surfaces are the names of the materials.
struct ObjMaterial {
    std::string name, picture;
    std::array<float, 3> color{0.7f, 0.7f, 0.7f};
};
std::vector<ObjMaterial> parse_mtl(std::string_view text);
Result<Model> parse_obj(std::string_view text, std::vector<std::string>* notes = nullptr);

} // namespace spline
