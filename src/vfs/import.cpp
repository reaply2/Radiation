#include "vfs/import.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "vfs/image.h"
#include "core/jobs.h"
#include "vfs/map_sets.h"
#include "vfs/pk3.h"
#include "vfs/pk3_writer.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <set>

namespace fs = std::filesystem;

namespace spline {
namespace {

constexpr const char* record_name = "imported.txt";
constexpr const char* stamp_name = "spline_imported.txt"; // inside the archive
constexpr std::uint64_t max_file = 256ull << 20;
constexpr std::size_t max_files = 5000;
constexpr int max_side = 2048; // of a picture
constexpr std::size_t max_name = 63; // MAX_QPATH in q_shared.h, with its end

enum class Type { none, picture, sound, model, shader };

Type type_of(const fs::path& file) {
    const std::string end = ascii_lower(path_to_utf8(file.extension()));
    if (end == ".tga" || end == ".jpg" || end == ".jpeg" || end == ".png") return Type::picture;
    if (end == ".wav" || end == ".ogg" || end == ".mp3" || end == ".flac") return Type::sound;
    if (end == ".md3" || end == ".mdc" || end == ".obj") return Type::model;
    if (end == ".shader") return Type::shader;
    return Type::none;
}

// Letters that work in scripts, in keys and on every system.
std::string plain_name(std::string_view text, std::size_t most) {
    std::string out;
    for (const char c : text) {
        const char l = ascii_lower(c);
        if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9') || l == '-') out += l;
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    if (out.size() > most) out.resize(most);
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out.empty() ? "file" : out;
}

// Whether a name from a file can be used as a path below the folder.
bool good_name(const std::string& name) {
    if (name.empty() || name.size() > max_name - 4 || name.find('/') == std::string::npos || name.find("..") != std::string::npos || name.find("//") != std::string::npos || name.front() == '/' || name.back() == '/') return false;
    return std::all_of(name.begin(), name.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '/' || c == '.' || c == '+'; });
}

bool see_through(const Image& image) { // such as glass, not a shape with holes
    if (!image.has_alpha || cut_out(image)) return false;
    std::uint64_t sum = 0;
    for (std::size_t i = 3; i < image.rgba.size(); i += 4) sum += image.rgba[i];
    const std::uint64_t mean = sum / std::max<std::size_t>(image.rgba.size() / 4, 1);
    return mean > 12 && mean < 235;
}

// Sizes of the games are 64, 128, 256 and so on. They stretch others themselves,
// badly (Upload32 in tr_image.c). A little larger is fine, and then no detail is lost.
Image fit_size(Image image) {
    const auto power = [](int v) {
        int p = 8;
        while (p < v && p < max_side) p *= 2;
        return p > 8 && v < p * 3 / 4 ? p / 2 : p;
    };
    const int w = power(image.width), h = power(image.height);
    if (w == image.width && h == image.height) return image;
    // First to the next larger size without steps, then down by averaging.
    const int wide = std::max(w, image.width), high = std::max(h, image.height);
    Image large;
    large.width = wide, large.height = high;
    if (wide == image.width && high == image.height) large.rgba = std::move(image.rgba);
    else {
        large.rgba.resize(static_cast<std::size_t>(wide) * static_cast<std::size_t>(high) * 4);
        const auto place = [](int i, int to, int from, int& a, int& b) {
            const double at = std::clamp((i + 0.5) * from / to - 0.5, 0.0, from - 1.0);
            a = static_cast<int>(at), b = std::min(a + 1, from - 1);
            return at - a;
        };
        std::uint8_t* out = large.rgba.data();
        for (int y = 0; y < high; ++y) {
            int y0 = 0, y1 = 0;
            const double fy = place(y, high, image.height, y0, y1);
            for (int x = 0; x < wide; ++x) {
                int x0 = 0, x1 = 0;
                const double fx = place(x, wide, image.width, x0, x1);
                const auto pixel = [&](int px, int py) { return image.rgba.data() + (static_cast<std::size_t>(py) * static_cast<std::size_t>(image.width) + static_cast<std::size_t>(px)) * 4; };
                const std::uint8_t *a = pixel(x0, y0), *b = pixel(x1, y0), *c = pixel(x0, y1), *d = pixel(x1, y1);
                for (int i = 0; i < 4; ++i) *out++ = static_cast<std::uint8_t>((a[i] * (1 - fx) + b[i] * fx) * (1 - fy) + (c[i] * (1 - fx) + d[i] * fx) * fy + 0.5);
            }
        }
    }
    Image out = w == wide && h == high ? std::move(large) : stretch(large, w, h);
    out.has_alpha = image.has_alpha;
    return out;
}

struct Importer {
    const ImportOptions& options;
    ImportReport report;
    std::vector<Imported> record;
    std::vector<fs::path> dropped;       // all files, for pictures of models and shaders
    std::set<fs::path> used;             // pictures that belong to something else
    std::vector<std::pair<std::string, std::string>> out; // files of the asset that is being made

    void problem(const fs::path& file, std::string message, std::string hint) {
        report.problems.push_back({ErrorCode::unsupported, std::move(message), path_to_utf8(file.filename()), std::move(hint)});
    }
    void note(const fs::path& file, const std::string& text) { report.notes.push_back(path_to_utf8(file.filename()) + ": " + text); }

    // The game has this already, and not from here.
    bool in_game(std::string_view name) const {
        if (!options.game || !options.shaders) return false;
        const auto elsewhere = [&](const std::string& file) {
            for (const AssetRef& r : options.game->find_all(file)) if (options.game->sources()[r.source].path != options.folder) return true;
            return false;
        };
        const std::string stem = asset_stem(name);
        if (const ShaderIndex::Entry* e = options.shaders->find(stem); e && elsewhere(options.shaders->files()[e->file])) return true;
        for (const char* end : {".tga", ".jpg", ".png"}) if (elsewhere(stem + end)) return true;
        return false;
    }

    // The same name again for the same file, else one that is free.
    std::string claim(const fs::path& source, const std::string& before, const std::string& stem, const std::string& after) {
        const std::string from = path_to_utf8(source);
        for (int n = 1;; ++n) {
            const std::string name = before + (n == 1 ? stem : stem + "_" + std::to_string(n)) + after;
            const auto it = std::find_if(record.begin(), record.end(), [&](const Imported& i) { return i.name == name; });
            if (it != record.end() ? it->source == from : true) return name;
        }
    }

    // Writes everything that was made for one asset, and remembers it.
    bool keep(const fs::path& source, const std::string& name) {
        Imported item{name, path_to_utf8(source), {}};
        for (const auto& [file, data] : out) {
            const fs::path to = options.folder / path_from_utf8(file);
            std::error_code ec;
            fs::create_directories(to.parent_path(), ec);
            if (const auto s = save_file(to, data, {.backups = 0}); !s) {
                report.problems.push_back(s.error());
                return false;
            }
            item.files.push_back(file);
        }
        std::erase_if(record, [&](const Imported& i) { return i.name == name; });
        record.push_back(item);
        report.added.push_back(std::move(item));
        return true;
    }

    // Beside the file, or where its path fits into a folder above, or among the files that came along.
    std::optional<fs::path> find_picture(const fs::path& owner, std::string reference) {
        std::replace(reference.begin(), reference.end(), '\\', '/');
        if (reference.empty() || reference.size() > 512 || reference.find('\0') != std::string::npos) return std::nullopt;
        const fs::path wanted = path_from_utf8(reference);
        const auto with_endings = [&](fs::path base) -> std::optional<fs::path> {
            std::error_code ec;
            if (type_of(base) == Type::picture && fs::is_regular_file(base, ec)) return base;
            for (const char* end : {".tga", ".png", ".jpg", ".jpeg"}) {
                if (type_of(base) == Type::picture) base.replace_extension(end);
                else base += end;
                if (fs::is_regular_file(base, ec)) return base;
                base.replace_extension();
            }
            return std::nullopt;
        };
        if (auto found = with_endings(owner.parent_path() / wanted.filename())) return found;
        for (const char* folder : {"textures", "texture", "maps"}) if (auto found = with_endings(owner.parent_path() / folder / wanted.filename())) return found;
        // Not outside of the folders above the file.
        if (wanted.is_relative() && !wanted.has_root_name() && reference.find("..") == std::string::npos) {
            fs::path folder = owner.parent_path();
            for (int i = 0; i < 8 && !folder.empty(); ++i) {
                if (auto found = with_endings(folder / wanted)) return found;
                if (folder == folder.parent_path()) break;
                folder = folder.parent_path();
            }
        }
        const std::string stem = ascii_lower(path_to_utf8(type_of(wanted) == Type::picture ? wanted.stem() : wanted.filename()));
        for (const fs::path& p : dropped) if (type_of(p) == Type::picture && ascii_lower(path_to_utf8(p.stem())) == stem) return p;
        return std::nullopt;
    }

    // Adds the picture under this name without an ending. The name decides nothing else.
    std::optional<Image> picture(const fs::path& file, const std::string& name, bool must_be_jpg = false) {
        const auto data = read_file(file, max_file);
        if (!data) {
            report.problems.push_back(data.error());
            return std::nullopt;
        }
        auto image = decode_image(*data);
        if (!image) {
            problem(file, image.error().message, "Save it again as TGA, PNG or JPG.");
            return std::nullopt;
        }
        const bool jpg = data->starts_with("\xff\xd8");
        const bool large = std::max(image->width, image->height) > max_side;
        if (jpg && !large) {
            out.emplace_back(name + ".jpg", *data);
            return std::move(*image);
        }
        if (large) note(file, "It was larger than " + std::to_string(max_side) + " pixels, which is too much for the game, so it was made smaller.");
        const Image fitted = fit_size(std::move(*image));
        if (must_be_jpg) out.emplace_back(name + ".jpg", encode_jpg(fitted));
        else out.emplace_back(name + ".tga", encode_tga(fitted, fitted.has_alpha));
        return fitted;
    }

    void wall(const fs::path& file, const std::string& folder) {
        const std::string name = claim(file, "textures/imported/" + folder, plain_name(path_to_utf8(file.stem()), 22), "");
        out.clear();
        const auto image = picture(file, name);
        if (!image) return;
        // Without a shader, the game shows no holes.
        const std::string map = out[0].first;
        std::string shader;
        if (cut_out(*image)) shader = "\tcull none\n\tsurfaceparm alphashadow\n\tsurfaceparm trans\n\tsurfaceparm nomarks\n\tnopicmip\n\t{\n\t\tmap " + map + "\n\t\talphaFunc GE128\n\t\tdepthWrite\n\t\trgbGen identity\n\t}\n\t{\n\t\tmap $lightmap\n\t\tblendFunc filter\n\t\tdepthFunc equal\n\t\trgbGen identity\n\t}\n";
        else if (see_through(*image)) shader = "\tcull none\n\tsurfaceparm trans\n\tsurfaceparm nomarks\n\tsurfaceparm nolightmap\n\tqer_trans 0.7\n\t{\n\t\tmap " + map + "\n\t\tblendFunc blend\n\t\trgbGen vertex\n\t}\n";
        if (!shader.empty()) {
            std::string flat = name.substr(std::string_view("textures/imported/").size());
            std::replace(flat.begin(), flat.end(), '/', '_');
            out.emplace_back("scripts/itex_" + flat + ".shader", name + "\n{\n\tqer_editorimage " + map + "\n" + shader + "}\n");
        }
        keep(file, name);
    }

    void sound(const fs::path& file, const std::string& folder) {
        const auto data = read_file(file, max_file);
        if (!data) return void(report.problems.push_back(data.error()));
        auto wav = options.to_wav ? options.to_wav(*data) : Result<std::string>(Error{ErrorCode::unsupported, "sounds cannot be read here.", "", ""});
        if (!wav) return problem(file, wav.error().message, "Save it again as WAV, OGG, MP3 or FLAC.");
        const std::string name = claim(file, "sound/imported/" + folder, plain_name(path_to_utf8(file.stem()), 26), ".wav");
        out.clear();
        out.emplace_back(name, std::move(*wav));
        keep(file, name);
    }

    void model(const fs::path& file) {
        const auto data = read_file(file, max_file);
        if (!data) return void(report.problems.push_back(data.error()));
        const bool obj = iequals(path_to_utf8(file.extension()), ".obj");
        std::vector<std::string> notes;
        auto parsed = obj ? parse_obj(*data, &notes) : parse_model(*data);
        if (!parsed) return problem(file, parsed.error().message, parsed.error().hint);
        if (parsed->surfaces.empty()) return problem(file, "this model has nothing to see.", "Export it again with its sides.");
        std::vector<ObjMaterial> materials;
        if (obj) {
            // Named in the file, or simply beside it.
            std::string_view text = *data;
            fs::path beside = file;
            beside.replace_extension(".mtl");
            const std::size_t at = text.substr(0, 1 << 20).find("mtllib ");
            if (at != std::string_view::npos && (at == 0 || text[at - 1] == '\n')) {
                std::string named(text.substr(at + 7, text.substr(at + 7, 512).find_first_of("\r\n")));
                std::replace(named.begin(), named.end(), '\\', '/');
                const fs::path own = file.parent_path() / path_from_utf8(named).filename();
                std::error_code ec;
                if (named.size() < 500 && fs::is_regular_file(own, ec)) beside = own;
            }
            if (const auto mtl = read_file(beside, 4 << 20)) materials = parse_mtl(*mtl);
        }
        const std::string end = ascii_lower(path_to_utf8(file.extension()));
        const std::string ending = end == ".mdc" ? ".mdc" : ".md3";
        // The folder and the file have the same name.
        const std::string stem = plain_name(path_to_utf8(file.stem()), 16);
        std::string folder = claim(file, "models/imported/", stem, "");
        folder = folder.substr(std::string_view("models/imported/").size());
        const std::string base = "models/imported/" + folder + "/";
        out.clear();
        out.emplace_back(base + folder + ending, "");
        std::map<std::string, std::string> renamed;
        std::string shader;
        std::vector<std::string> missing;
        // A model without pictures of its own gets them from the .skin file beside it.
        if (!obj && std::any_of(parsed->surfaces.begin(), parsed->surfaces.end(), [](const Model::Surface& s) { return s.shader.empty(); })) {
            fs::path skin = file;
            skin.replace_extension(".skin");
            if (const auto text = read_file(skin, 64 * 1024)) wear_skin(*parsed, *text);
        }
        for (const Model::Surface& s : parsed->surfaces) {
            if (renamed.contains(s.shader)) continue;
            std::string wanted = s.shader;
            const auto material = std::find_if(materials.begin(), materials.end(), [&](const ObjMaterial& m) { return m.name == s.shader; });
            if (material != materials.end() && !material->picture.empty()) wanted = material->picture;
            if (!obj && !wanted.empty() && in_game(wanted)) continue; // a texture of the game
            // Shaders that came along keep their names.
            if (!obj && std::any_of(shader_names.begin(), shader_names.end(), [&](const std::string& n) { return n == asset_stem(wanted); })) continue;
            const std::string own = plain_name(path_to_utf8(path_from_utf8(asset_stem(wanted.empty() ? s.name : wanted)).filename()), 18);
            std::string name = base + own;
            for (int n = 2; std::any_of(renamed.begin(), renamed.end(), [&](const auto& r) { return r.second == name; }); ++n) name = base + own + "_" + std::to_string(n);
            const auto from = find_picture(file, wanted);
            std::optional<Image> image;
            if (from) {
                image = picture(*from, name);
                used.insert(*from);
            }
            if (!image) {
                // One colour, so that it is not the sign for a missing picture.
                if (!obj && !wanted.empty()) missing.push_back(wanted);
                if (material != materials.end() && !material->picture.empty()) missing.push_back(material->picture);
                Image plain;
                plain.width = plain.height = 8;
                for (int i = 0; i < 64; ++i) {
                    for (const float c : material != materials.end() ? material->color : std::array<float, 3>{0.6f, 0.6f, 0.6f}) plain.rgba.push_back(static_cast<std::uint8_t>(c * 255));
                    plain.rgba.push_back(255);
                }
                out.emplace_back(name + ".tga", encode_tga(plain));
            } else if (cut_out(*image)) {
                const std::string map = out.back().first;
                shader += name + "\n{\n\tcull none\n\tsurfaceparm alphashadow\n\tsurfaceparm trans\n\tsurfaceparm nomarks\n\t{\n\t\tmap " + map + "\n\t\talphaFunc GE128\n\t\trgbGen lightingDiffuse\n\t}\n}\n";
            }
            renamed[s.shader] = name;
        }
        if (obj) {
            for (Model::Surface& s : parsed->surfaces) s.shader = renamed[s.shader];
            out[0].second = write_model(*parsed);
        } else {
            out[0].second = *data;
            std::size_t i = 0;
            rename_shaders(out[0].second, [&](const std::string&) -> std::optional<std::string> {
                const auto it = i < parsed->surfaces.size() ? renamed.find(parsed->surfaces[i].shader) : renamed.end();
                ++i;
                return it == renamed.end() ? std::nullopt : std::optional(it->second);
            });
        }
        if (!shader.empty()) out.emplace_back("scripts/imdl_" + folder + ".shader", shader);
        if (!keep(file, base.substr(0, base.size() - 1))) return;
        report.added.back().name = report.added.back().files[0];
        for (const std::string& n : notes) note(file, n);
        if (!missing.empty()) note(file, "Its picture " + missing[0] + (missing.size() > 1 ? " and " + std::to_string(missing.size() - 1) + " more were" : " was") + " not found, so it is grey there. Put the pictures beside the model, and import it again.");
    }

    std::vector<std::string> shader_names; // of the scripts in this drop

    void script(const fs::path& file) {
        const auto data = read_file(file, 4 << 20);
        if (!data) return void(report.problems.push_back(data.error()));
        const auto parsed = parse_shader_script(*data);
        if (!parsed) return problem(file, parsed.error().message + (parsed.error().where.empty() ? "" : " (" + parsed.error().where + ")"), parsed.error().hint);
        if (parsed->shaders.empty()) return problem(file, "this file has no shader.", "A shader is a name such as textures/my/wall, and then its settings between { and }.");
        const std::string name = claim(file, "scripts/imported_", plain_name(path_to_utf8(file.stem()), 30), ".shader");
        out.clear();
        out.emplace_back(name, *data);
        std::vector<std::string> missing, twice;
        std::set<std::string> seen;
        const auto need = [&](const std::string& reference, bool say = true) {
            const std::string wanted = normalize_asset_name(reference);
            if (wanted.empty() || wanted.front() == '$' || wanted.front() == '*' || wanted == "-" || !seen.insert(wanted).second) return;
            const std::string stem = asset_stem(wanted);
            if (in_game(stem)) return;
            const auto from = good_name(stem) ? find_picture(file, reference) : std::nullopt;
            if (!from) {
                if (say) missing.push_back(wanted);
                return;
            }
            used.insert(*from);
            // With .jpg in its name the original game looks for nothing else (R_LoadImage in tr_image.c).
            static_cast<void>(picture(*from, stem, wanted.ends_with(".jpg")));
        };
        for (const ShaderDef& def : parsed->shaders) {
            const std::string own = asset_stem(def.name);
            shader_names.push_back(own);
            if (in_game(own)) twice.push_back(own);
            if (!def.editor_image.empty()) need(def.editor_image);
            // Every picture, also those that a preview does not need.
            std::string_view text = def.text;
            while (!text.empty()) {
                std::string_view line = text.substr(0, text.find('\n'));
                text.remove_prefix(std::min(line.size() + 1, text.size()));
                line = line.substr(0, line.find("//"));
                std::vector<std::string> words;
                for (std::size_t at = 0; (at = line.find_first_not_of(" \t\r{}", at)) != std::string_view::npos && words.size() < 32;) {
                    const std::size_t stop = std::min(line.find_first_of(" \t\r{}", at), line.size());
                    words.emplace_back(line.substr(at, stop - at));
                    at = stop;
                }
                if (words.size() < 2) continue;
                const std::string key = ascii_lower(words[0]);
                if (key == "map" || key == "clampmap") need(words[1]);
                else if (key == "animmap" || key == "clampanimmap") for (std::size_t i = 2; i < words.size(); ++i) need(words[i]);
                else if (key == "implicitmap" || key == "implicitmask" || key == "implicitblend") need(words[1] == "-" ? def.name : words[1]);
                else if (key == "q3map_lightimage" || key == "q3map_normalimage") need(words[1]);
                else if (key == "skyparms" && words[1] != "-") for (const char* side : {"_rt", "_lf", "_bk", "_ft", "_up", "_dn"}) need(words[1] + side);
            }
        }
        if (!keep(file, name)) return;
        if (!missing.empty()) note(file, "The picture " + missing[0] + (missing.size() > 1 ? " and " + std::to_string(missing.size() - 1) + " more were" : " was") + " not found. Drop the shader file together with its pictures.");
        if (!twice.empty()) note(file, twice[0] + (twice.size() > 1 ? " and " + std::to_string(twice.size() - 1) + " more are" : " is") + " also in the game files, and only one of them counts. Give yours another name in the file.");
    }
};

std::string stamp_of_folder(const fs::path& folder, const std::vector<Imported>& all) {
    std::string out;
    for (const Imported& i : all) for (const std::string& f : i.files) {
        std::error_code ec;
        const fs::path file = folder / path_from_utf8(f);
        const auto size = fs::file_size(file, ec);
        if (ec) continue;
        const auto time = fs::last_write_time(file, ec);
        out += f + " " + std::to_string(size) + " " + std::to_string(time.time_since_epoch().count()) + "\n";
    }
    return out;
}

Status save_record(const fs::path& folder, const std::vector<Imported>& record) {
    std::string text = "// What was imported into SplineEditor: the name, the files here, and where it came from.\n";
    for (const Imported& i : record) {
        text += i.name + "\t";
        for (const std::string& f : i.files) text += (&f == i.files.data() ? "" : "|") + f;
        text += "\t" + i.source + "\n";
    }
    return save_file(folder / record_name, text, {.backups = 2});
}

} // namespace

bool can_import(const fs::path& file) { return type_of(file) != Type::none; }

std::vector<Imported> read_imported(const fs::path& folder) {
    std::vector<Imported> out;
    const auto text = read_file(folder / record_name, 16 << 20);
    if (!text) return out;
    for (std::string_view rest = *text; !rest.empty();) {
        std::string_view line = rest.substr(0, rest.find('\n'));
        rest.remove_prefix(std::min(line.size() + 1, rest.size()));
        if (line.ends_with('\r')) line.remove_suffix(1);
        const std::size_t a = line.find('\t'), b = a == std::string_view::npos ? a : line.find('\t', a + 1);
        if (b == std::string_view::npos || line.starts_with("//")) continue;
        Imported i{std::string(line.substr(0, a)), std::string(line.substr(b + 1)), {}};
        for (std::string_view files = line.substr(a + 1, b - a - 1); !files.empty();) {
            const std::string file(files.substr(0, files.find('|')));
            files.remove_prefix(std::min(file.size() + 1, files.size()));
            if (is_safe_asset_name(file)) i.files.push_back(file); // the list decides what is moved away
        }
        if (!i.files.empty()) out.push_back(std::move(i));
    }
    return out;
}

ImportReport import_files(const std::vector<fs::path>& paths, const ImportOptions& options, Job* job) {
    Importer in{options, {}, read_imported(options.folder), {}, {}, {}, {}};
    std::vector<std::pair<fs::path, std::string>> files; // with the folder they go into
    for (const fs::path& path : paths) {
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            const std::string folder = plain_name(path_to_utf8(path.filename()), 14) + "/";
            const std::size_t before = files.size();
            for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && files.size() < max_files; it.increment(ec)) {
                std::error_code own;
                if (it->is_regular_file(own) && can_import(it->path())) files.emplace_back(it->path(), folder);
            }
            if (files.size() == before) in.problem(path, "this folder has nothing that can be imported.", "Pictures (TGA, JPG, PNG), shader files, models (MD3, MDC, OBJ) and sounds (WAV, OGG, MP3, FLAC) can be.");
        } else if (!fs::is_regular_file(path, ec)) {
            in.problem(path, "this file cannot be read.", "Check that it is still there.");
        } else if (can_import(path)) {
            files.emplace_back(path, "");
        } else {
            const std::string end = ascii_lower(path_to_utf8(path.extension()));
            if (end == ".mtl" || end == ".skin") continue; // belongs to a model
            in.problem(path, end == ".pk3" ? "a pk3 is a whole archive." : "this kind of file cannot be imported.", end == ".pk3" ? "Copy it into the etmain folder of your game, and the editor shows what is in it." : "Pictures (TGA, JPG, PNG), shader files, models (MD3, MDC, OBJ) and sounds (WAV, OGG, MP3, FLAC) can be.");
        }
    }
    if (files.size() >= max_files) in.report.notes.push_back("Only the first " + std::to_string(max_files) + " files were read.");
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.first == b.first; }), files.end());
    for (const auto& [file, folder] : files) in.dropped.push_back(file);
    // Shaders and models first. They say which pictures are theirs.
    std::size_t done = 0;
    for (const Type now : {Type::shader, Type::model, Type::picture, Type::sound}) {
        for (const auto& [file, folder] : files) {
            if (type_of(file) != now) continue;
            if (job && job->cancel_requested()) break;
            if (job) job->report(static_cast<float>(done) / static_cast<float>(files.size()), path_to_utf8(file.filename()));
            ++done;
            if (now == Type::shader) in.script(file);
            else if (now == Type::model) in.model(file);
            else if (now == Type::sound) in.sound(file, folder);
            else if (!in.used.contains(file)) in.wall(file, folder);
        }
    }
    if (!in.report.added.empty()) {
        if (const auto s = save_record(options.folder, in.record); !s) in.report.problems.push_back(s.error());
    }
    return std::move(in.report);
}

Status remove_imported(const fs::path& folder, std::string_view file, const fs::path& aside) {
    std::vector<Imported> record = read_imported(folder);
    const auto it = std::find_if(record.begin(), record.end(), [&](const Imported& i) { return std::find(i.files.begin(), i.files.end(), file) != i.files.end(); });
    if (it == record.end()) return Error{ErrorCode::not_found, "this was not imported.", std::string(file), "Choose something in Imported Assets."};
    const Imported gone = *it;
    record.erase(it);
    for (const std::string& f : gone.files) {
        // Two shaders can share a picture.
        if (std::any_of(record.begin(), record.end(), [&](const Imported& i) { return std::find(i.files.begin(), i.files.end(), f) != i.files.end(); })) continue;
        std::error_code ec;
        const fs::path from = folder / path_from_utf8(f);
        if (!fs::exists(from, ec)) continue;
        fs::path to = aside / path_from_utf8(f);
        fs::create_directories(to.parent_path(), ec);
        for (int n = 2; fs::exists(to, ec); ++n) {
            to = aside / path_from_utf8(f);
            to.replace_filename(path_from_utf8(path_to_utf8(to.stem()) + " (" + std::to_string(n) + ")" + path_to_utf8(to.extension())));
        }
        fs::rename(from, to, ec);
        if (ec) return Error{ErrorCode::io, "a file could not be moved away: " + ec.message(), path_to_utf8(from), "Close programs that use it, and try again."};
    }
    return save_record(folder, record);
}

Status write_imported_pk3(const fs::path& folder, const fs::path& game_folder) {
    const fs::path to = game_folder / imported_pk3;
    const std::vector<Imported> all = read_imported(folder);
    const std::string stamp = stamp_of_folder(folder, all);
    std::error_code ec;
    if (stamp.empty()) {
        if (fs::exists(to, ec) && !fs::remove(to, ec)) return Error{ErrorCode::io, "the old imported assets could not be taken out of the game: " + ec.message(), path_to_utf8(to), "Close the game and try again."};
        return {};
    }
    if (fs::exists(to, ec)) {
        if (const auto old = Pk3::open(to)) {
            for (const Pk3Entry& e : (*old)->entries()) {
                if (e.name != stamp_name) continue;
                if (const auto text = (*old)->read(e); text && *text == stamp) return {};
            }
        }
    }
    Pk3Writer writer;
    if (auto s = writer.add(stamp_name, stamp); !s) return s;
    std::set<std::string> done;
    for (const Imported& i : all) for (const std::string& f : i.files) {
        if (!done.insert(f).second) continue;
        const auto data = read_file(folder / path_from_utf8(f), max_file);
        if (!data) continue; // the user took it away
        if (auto s = writer.add(f, *data); !s) return s;
    }
    fs::create_directories(game_folder, ec);
    return save_file(to, writer.finish(), {.backups = 0});
}

} // namespace spline
