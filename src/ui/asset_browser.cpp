#include "ui/asset_browser.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "ui/theme.h"
#include "ui/tools.h"
#include "vfs/asset_groups.h"
#include "vfs/thumbnail.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <tuple>

namespace spline {
namespace {

constexpr std::size_t max_loading = 48;

struct Kind {
    AssetKind kind;
    const char* name;
    const char* icon; // see draw_icon
};
constexpr Kind kinds[] = {
    {AssetKind::texture, "Textures", "1 1 9 1 9 9 1 9 1 1,1 5 9 5,5 1 5 5,3 5 3 9,7 5 7 9"},
    {AssetKind::shader, "Shaders", "5 1 6 4 9 5 6 6 5 9 4 6 1 5 4 4 5 1"},
    {AssetKind::model, "Models", "5 1 9 3 9 7 5 9 1 7 1 3 5 1,1 3 5 5 9 3,5 5 5 9"},
    {AssetKind::sound, "Sounds", "1 4 3 4 6 1 6 9 3 6 1 6 1 4,7 3 8 5 7 7,8 2 9 5 8 8"},
    {AssetKind::prefab, "Prefabs", "1 4 5 2 9 4 9 8 5 10 1 8 1 4,1 4 5 6 9 4,5 6 5 10"},
};

const char* name_of(AssetKind kind) {
    for (const Kind& k : kinds) if (k.kind == kind) return k.name;
    return "";
}

std::span<const AssetGroup> groups_of(AssetKind kind) {
    switch (kind) {
    case AssetKind::texture:
    case AssetKind::shader: return texture_groups();
    case AssetKind::model: return model_groups();
    case AssetKind::sound: return sound_groups();
    default: return {};
    }
}

bool is_sound(std::string_view name) { return name.ends_with(".wav") || name.ends_with(".ogg"); }

// The folder without what is the same for all: "textures/egypt_walls_sd/x" gives "egypt_walls_sd".
std::string_view folder_of(std::string_view name) {
    const std::size_t end = name.rfind('/');
    if (end == std::string_view::npos) return {};
    name = name.substr(0, end);
    const std::size_t first = name.find('/');
    return first == std::string_view::npos ? name : name.substr(first + 1);
}

std::string title_of(std::string_view folder) {
    std::string out;
    while (!folder.empty()) {
        const std::size_t end = std::min(folder.find('/'), folder.size());
        out += (out.empty() ? "" : " / ") + folder_title(folder.substr(0, end));
        folder.remove_prefix(std::min(end + 1, folder.size()));
    }
    return out;
}

// Takes letters out of the middle until it fits, because names often differ at the end.
void draw_name(ImDrawList* list, ImVec2 at, float width, std::string_view name, ImU32 color) {
    char text[96];
    if (ImGui::CalcTextSize(name.data(), name.data() + name.size()).x <= width) return list->AddText(at, color, name.data(), name.data() + name.size());
    int low = 1, high = static_cast<int>(std::min<std::size_t>(name.size(), 80));
    const auto make = [&](int letters) {
        const int head = (letters + 1) / 2, tail = letters / 2;
        std::snprintf(text, sizeof text, "%.*s..%.*s", head, name.data(), tail, name.data() + name.size() - static_cast<std::size_t>(tail));
    };
    while (low < high) {
        const int middle = (low + high + 1) / 2;
        make(middle);
        if (ImGui::CalcTextSize(text).x <= width) low = middle;
        else high = middle - 1;
    }
    make(low);
    list->AddText(at, color, text);
}

std::string_view short_name(std::string_view name) {
    const std::size_t slash = name.rfind('/');
    return slash == std::string_view::npos ? name : name.substr(slash + 1);
}

// The favourites and tags as they are for one search.
struct Marks {
    std::set<std::string> favourites;
    std::map<std::string, std::string> tags;
};

} // namespace

// ---- Thumbnails

Thumbnails::~Thumbnails() { clear(); }

void Thumbnails::clear() {
    for (auto& [name, entry] : entries_) {
        if (entry.picture.texture) gl::DeleteTextures(1, &entry.picture.texture);
    }
    entries_.clear();
    ++generation_;
    loading_ = 0;
}

void Thumbnails::next_frame() {
    ++frame_;
    // Pictures are as bright as the same thing is in the map.
    if (brightness_ != editor_.settings.brightness) {
        brightness_ = editor_.settings.brightness;
        clear();
    }
}

void Thumbnails::drop_oldest() {
    std::vector<std::pair<std::uint64_t, const std::string*>> ages;
    for (const auto& [name, entry] : entries_) {
        if (entry.ready && entry.used + 2 < frame_) ages.emplace_back(entry.used, &name);
    }
    std::sort(ages.begin(), ages.end());
    ages.resize(std::min(ages.size(), std::max(most_ / 4, std::size_t{1})));
    for (const auto& [age, name] : ages) {
        const auto it = entries_.find(*name);
        if (it->second.picture.texture) gl::DeleteTextures(1, &it->second.picture.texture);
        entries_.erase(it);
    }
}

const Thumbnails::Picture* Thumbnails::get(const std::string& name, int turn) {
    const std::string key = turn ? name + "@" + std::to_string(turn) : name;
    if (const auto it = entries_.find(key); it != entries_.end()) {
        it->second.used = frame_;
        return it->second.ready ? &it->second.picture : nullptr;
    }
    // While scrolling fast most requests would be out of sight before they are done.
    const bool prefab = name.starts_with("prefabs/");
    if ((!editor_.assets && !prefab) || loading_ >= max_loading) return nullptr;
    if (entries_.size() >= most_) drop_oldest();
    entries_[key].used = frame_;
    ++loading_;
    editor_.jobs.submit("Make thumbnail", [this, alive = std::weak_ptr<bool>(alive_), name, key, turn, side = side_, gain = brightness_, assets = editor_.assets, cache = editor_.data_folder.empty() ? std::filesystem::path() : editor_.data_folder / "thumbnails", generation = generation_, prefabs = editor_.prefab_folder(), prefab, &jobs = editor_.jobs](Job&) {
        auto image = std::make_shared<Image>();
        std::string facts;
        char text[96] = "";
        if (prefab) {
            if (const auto data = read_file(prefabs / (name.substr(8) + ".png"), 16u << 20)) {
                if (auto picture = decode_image(*data)) *image = std::move(*picture);
            }
        } else if (is_sound(name)) {
            const auto refs = assets->vfs->find_all(name);
            std::snprintf(text, sizeof text, "%016llxw.png", refs.empty() ? 0ull : static_cast<unsigned long long>(assets->vfs->stamp(refs.front())));
            const std::filesystem::path stored = side == 0 && !cache.empty() && !refs.empty() ? cache / text : std::filesystem::path();
            if (!stored.empty()) {
                if (const auto data = read_file(stored, 1 << 20)) {
                    if (auto picture = decode_image(*data)) *image = std::move(*picture);
                }
            }
            if (image->rgba.empty()) {
                const auto data = assets->vfs->read(name);
                const auto sound = data ? decode_sound(*data) : Result<Sound>(data.error());
                if (sound) {
                    *image = draw_wave(*sound, side ? side : thumbnail_side, side ? side / 3 : thumbnail_side);
                    std::snprintf(text, sizeof text, "%.1f seconds", sound->seconds());
                    facts = text;
                    if (!stored.empty()) {
                        std::error_code ec;
                        std::filesystem::create_directories(cache, ec);
                        static_cast<void>(save_file(stored, encode_png(*image), {.backups = 0})); // made again when this fails
                    }
                }
            }
        } else if (side > 0) {
            if (auto made = make_preview(*assets->vfs, assets->shaders, name, side, turn)) {
                *image = std::move(made->image);
                if (made->triangles > 0) std::snprintf(text, sizeof text, "%.0f x %.0f x %.0f units, %zu triangles", made->size.x, made->size.y, made->size.z, made->triangles);
                else if (made->width > 0) std::snprintf(text, sizeof text, "%d x %d", made->width, made->height);
                facts = text;
            }
        } else if (auto made = make_thumbnail(*assets->vfs, assets->shaders, name, cache)) *image = std::move(*made);
        if (!prefab && !is_sound(name)) {
            for (std::size_t i = 0; i < image->rgba.size(); ++i) if (i % 4 < 3) image->rgba[i] = static_cast<std::uint8_t>(std::min(image->rgba[i] * gain, 255.0));
        }
        bool see_through = false;
        for (std::size_t i = 3; i < image->rgba.size() && !see_through; i += 4) see_through = image->rgba[i] < 250;
        jobs.post_to_main([this, alive, key, image, generation, see_through, facts] {
            if (alive.expired() || generation != generation_) return;
            --loading_;
            const auto it = entries_.find(key);
            if (it == entries_.end()) return;
            it->second.ready = true;
            Picture& p = it->second.picture;
            p.failed = image->rgba.empty();
            if (p.failed) return;
            p.width = image->width;
            p.height = image->height;
            p.see_through = see_through;
            p.facts = facts;
            gl::CreateTextures(GL_TEXTURE_2D, 1, &p.texture);
            gl::TextureStorage2D(p.texture, 1, GL_RGBA8, p.width, p.height);
            gl::TextureSubImage2D(p.texture, 0, 0, 0, p.width, p.height, GL_RGBA, GL_UNSIGNED_BYTE, image->rgba.data());
            gl::TextureParameteri(p.texture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        });
    });
    return nullptr;
}

// ---- AssetBrowser

AssetBrowser::AssetBrowser(Editor& editor, SoundPlayer& sounds) : editor_(editor), sounds_(sounds), thumbnails_(editor), previews_(editor, 384, 48) { filter_.order = editor.settings.asset_order; }

void AssetBrowser::assets_changed() {
    thumbnails_.clear();
    previews_.clear();
    search();
}

void AssetBrowser::set_search(const std::string& text) {
    std::snprintf(text_, sizeof text_, "%s", text.c_str());
    filter_.text = text_;
    search();
}

void AssetBrowser::set_kind(AssetKind kind) {
    if (filter_.kind != kind) filter_.group = -1;
    filter_.kind = kind;
    filter_.imported = false;
    search();
}

void AssetBrowser::show_imported(const std::string& name) {
    filter_ = {};
    filter_.imported = true;
    filter_.order = editor_.settings.asset_order;
    text_[0] = 0;
    if (!name.empty()) choose(name, name.starts_with("sound/") ? AssetKind::sound : name.ends_with(".md3") || name.ends_with(".mdc") ? AssetKind::model : name.ends_with(".shader") ? AssetKind::prefab : AssetKind::texture);
    if (chosen_kind_ == AssetKind::prefab) chosen_.clear(); // a script is no asset itself
    search();
}

void AssetBrowser::set_map(const std::string& map) {
    filter_.map = map;
    search();
}

void AssetBrowser::set_folder(const std::string& folder) {
    filter_.group = -1;
    filter_.marked = Marked::all;
    filter_.imported = false;
    if (folder.starts_with("textures/") && filter_.kind != AssetKind::shader) filter_.kind = AssetKind::texture;
    filter_.folder = folder;
    search();
}

void AssetBrowser::set_group(int group) {
    filter_.group = group;
    filter_.folder.clear();
    search();
}

void AssetBrowser::set_order(const std::string& order) {
    filter_.order = order;
    search();
}

void AssetBrowser::choose(const std::string& name, AssetKind kind) {
    chosen_ = name;
    chosen_kind_ = kind;
    turn_ = 0;
}

void AssetBrowser::remember(const std::string& name) {
    editor_.settings.remember_asset(name);
    editor_.save_settings_soon();
}

void AssetBrowser::search() {
    // A folder that was asked for wins over a group that does not have it.
    if (filter_.group >= static_cast<int>(groups_of(filter_.kind).size())) filter_.group = -1;
    searched_sets_ = editor_.map_sets;
    searched_ = filter_;
    searched_used_ = editor_.used;
    searched_marks_ = editor_.settings.favourites.size();
    searching_ = true;
    editor_.jobs.submit("Search assets", [this, filter = filter_, list = editor_.asset_list, used = editor_.used, sets = editor_.map_sets, request = ++request_, lately = editor_.settings.used_assets,
                                           marks = std::make_shared<Marks>(Marks{editor_.settings.favourites, editor_.settings.tags}), &jobs = editor_.jobs](Job&) {
        std::vector<std::string> words;
        const std::string text = normalize_asset_name(filter.text);
        for (std::size_t at = 0; at < text.size();) {
            const std::size_t end = std::min(text.find(' ', at), text.size());
            if (end > at) words.push_back(text.substr(at, end - at));
            at = end + 1;
        }
        const bool open_map = filter.map == "*";
        const auto set = std::find_if(sets->begin(), sets->end(), [&](const MapSet& s) { return s.name == filter.map; });
        const std::string folder = filter.folder + "/";
        const std::span<const AssetGroup> names = groups_of(filter.kind);
        auto folders = std::make_shared<Folder>();
        auto groups = std::make_shared<std::vector<Group>>(names.size());
        std::vector<std::pair<int, std::uint32_t>> hits;
        for (std::uint32_t i = 0; i < list->size(); ++i) {
            const AssetItem& item = (*list)[i];
            const bool in_pak = item.name.starts_with(pak_folder);
            // A texture with a shader is in the list twice, and pictures of models are no walls.
            if (filter.imported && (!item.imported || in_pak || (item.kind == AssetKind::shader && item.name.starts_with("textures/")))) continue;
            if ((!filter.imported && item.kind != filter.kind) || (item.picture == AssetItem::Picture::lost && !filter.lost && !open_map) || (open_map && !used->contains(item.name)) || (set != sets->end() && !set->names.contains(asset_stem(in_pak ? item.name.substr(pak_folder.size()) : item.name))) || (filter.marked == Marked::favourites && !marks->favourites.contains(item.name))) continue;
            int score = in_pak ? 10 : 0; // after the real textures
            if (filter.marked == Marked::used) {
                const auto place = std::find(lately.begin(), lately.end(), item.name);
                if (place == lately.end()) continue;
                score = static_cast<int>(place - lately.begin()) * 100;
            }
            const std::string_view file = short_name(item.name);
            const auto tag = marks->tags.empty() ? marks->tags.end() : marks->tags.find(item.name);
            const std::string_view kind = filter.imported ? std::string_view(name_of(item.kind)) : item.group < names.size() ? names[item.group].name : "";
            bool all = true;
            for (const std::string& word : words) {
                if (file.starts_with(word)) continue;
                if (file.find(word) != std::string_view::npos) score += 1;
                else if (item.name.find(word) != std::string::npos) score += 2;
                else if (tag != marks->tags.end() && tag->second.find(word) != std::string::npos) score += 1;
                else if (word.size() > 2 && ascii_lower(kind).find(word) != std::string::npos) score += 3; // "brick" also finds what is sorted there
                else all = false;
            }
            if (!all) continue;
            if (!filter.imported && item.group < groups->size()) {
                Group& g = (*groups)[item.group];
                if (g.count++ == 0 || (g.sample.empty() && item.picture == AssetItem::Picture::found)) g.sample = item.picture == AssetItem::Picture::lost ? "" : item.name;
            }
            if (filter.group >= 0 && item.group != filter.group) continue;
            Folder* at = folders.get();
            ++at->count;
            for (std::size_t from = 0, slash = 0; (slash = item.name.find('/', from)) != std::string::npos; from = slash + 1) {
                at = &at->inside[item.name.substr(from, slash - from)];
                ++at->count;
            }
            if (filter.folder.empty() || item.name.starts_with(folder)) hits.emplace_back(score, i);
        }
        // What was searched for comes in the order of how well it fits, and everything else below headings.
        const bool ranked = !words.empty() || filter.marked == Marked::used || filter.order == "name";
        const bool by_group = filter.imported || (filter.order != "folder" && filter.group < 0 && !names.empty());
        if (ranked) {
            std::sort(hits.begin(), hits.end(), [&](const auto& a, const auto& b) {
                if (a.first != b.first) return a.first < b.first;
                if (filter.order == "name") {
                    const std::string_view x = short_name((*list)[a.second].name), y = short_name((*list)[b.second].name);
                    if (x != y) return x < y;
                }
                return a.second < b.second;
            });
        } else {
            std::sort(hits.begin(), hits.end(), [&](const auto& a, const auto& b) {
                const AssetItem &x = (*list)[a.second], &y = (*list)[b.second];
                if (filter.imported && x.kind != y.kind) return x.kind < y.kind;
                if (by_group && !filter.imported && x.group != y.group) return x.group < y.group;
                if (const bool p = x.name.starts_with(pak_folder), q = y.name.starts_with(pak_folder); p != q) return q;
                const std::string_view f = folder_of(x.name), g = folder_of(y.name);
                return f != g ? f < g : a.second < b.second;
            });
        }
        auto shown = std::make_shared<std::vector<std::uint32_t>>();
        auto sections = std::make_shared<std::vector<Section>>();
        shown->reserve(hits.size());
        std::string_view last;
        for (const auto& [score, i] : hits) {
            const AssetItem& item = (*list)[i];
            const std::string_view here = ranked ? std::string_view("all") : filter.imported ? std::string_view(name_of(item.kind)) : by_group ? std::string_view(names[std::min<std::size_t>(item.group, names.size() - 1)].name) : folder_of(item.name);
            if (sections->empty() || here != last) {
                sections->push_back({ranked ? std::string() : by_group ? std::string(here) : title_of(here), static_cast<std::uint32_t>(shown->size()), 0});
                last = here;
            }
            ++sections->back().count;
            shown->push_back(i);
        }
        jobs.post_to_main([this, shown, list, folders, groups, sections, request] {
            if (request != request_) return;
            shown_ = shown;
            if (rows_of_) rows_of_ = &rows_; // no list, so the rows are made again
            shown_list_ = list;
            folders_ = folders;
            groups_ = groups;
            sections_ = sections;
            searching_ = false;
        });
    });
}

// Two greys, so that holes are seen as holes.
void AssetBrowser::draw_backdrop(ImVec2 low, ImVec2 high) const {
    ImDrawList* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(low, high, IM_COL32(92, 95, 102, 255), 4);
    const float step = (high.x - low.x) / 6;
    for (int y = 0; low.y + step * static_cast<float>(y) < high.y - 1; ++y) {
        for (int x = y % 2; x < 6; x += 2) {
            const ImVec2 a{low.x + step * static_cast<float>(x), low.y + step * static_cast<float>(y)};
            list->AddRectFilled(a, {std::min(a.x + step, high.x), std::min(a.y + step, high.y)}, IM_COL32(112, 115, 122, 255));
        }
    }
}

void AssetBrowser::draw_item(std::size_t index, float side) {
    const AssetItem& item = (*shown_list_)[index];
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float line = ImGui::GetTextLineHeight(), edge = 3;
    ImDrawList* list = ImGui::GetWindowDrawList();
    ImGui::PushID(static_cast<int>(index));
    const bool chosen = chosen_ == item.name && chosen_kind_ == item.kind;
    // The card says by itself where the mouse is and what is chosen.
    for (const ImGuiCol c : {ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive}) ImGui::PushStyleColor(c, ImVec4(0, 0, 0, 0));
    const bool pressed = ImGui::Selectable("##item", chosen, ImGuiSelectableFlags_AllowDoubleClick, {side, side + line + edge * 2});
    ImGui::PopStyleColor(3);
    const bool hovered = ImGui::IsItemHovered(), twice = pressed && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (pressed) {
        choose(item.name, item.kind);
        if (item.kind == AssetKind::texture || item.kind == AssetKind::shader) {
            if (const std::string name = editor_.brush_name(item.name); !name.empty()) {
                editor_.use_texture(name);
                remember(item.name);
                if (twice) editor_.apply_texture(name);
            }
        } else if (twice && on_place) {
            remember(item.name);
            on_place(item.name, item.kind);
        } else if (item.kind == AssetKind::sound && editor_.assets) {
            sounds_.play(editor_.assets->vfs, item.name, [this](const Error& e) { editor_.report(e); });
        }
    }
    if (ImGui::BeginDragDropSource()) {
        AssetDrag drag{};
        std::snprintf(drag.name, sizeof drag.name, "%s", item.name.c_str());
        drag.kind = item.kind;
        ImGui::SetDragDropPayload(AssetDrag::type, &drag, sizeof drag);
        if (const auto* picture = thumbnails_.get(item.name); picture && picture->texture) ImGui::Image(static_cast<ImTextureID>(picture->texture), {side / 2, side / 2 * static_cast<float>(picture->height) / static_cast<float>(std::max(picture->width, 1))});
        ImGui::TextUnformatted(item.name.c_str());
        ImGui::EndDragDropSource();
        if (editor_.settings.used_assets.empty() || editor_.settings.used_assets.front() != item.name) remember(item.name);
    }
    const ImVec2 end{at.x + side, at.y + side};
    list->AddRectFilled(at, {end.x, end.y + line + edge * 2}, ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), 4);
    const bool sound = item.kind == AssetKind::sound;
    if (const auto* picture = thumbnails_.get(item.name); picture && !picture->failed) {
        const float scale = (side - edge * 2) / static_cast<float>(std::max(picture->width, picture->height));
        const float w = static_cast<float>(picture->width) * scale / 2, h = static_cast<float>(picture->height) * scale / 2;
        const ImVec2 mid{at.x + side / 2, at.y + side / 2};
        // Models stand on a plain ground, and what has holes shows them.
        if (item.kind == AssetKind::model) list->AddRectFilledMultiColor({at.x + edge, at.y + edge}, {end.x - edge, end.y - edge}, IM_COL32(84, 90, 100, 255), IM_COL32(84, 90, 100, 255), IM_COL32(46, 49, 55, 255), IM_COL32(46, 49, 55, 255));
        else if (picture->see_through && !sound) draw_backdrop({mid.x - w, mid.y - h}, {mid.x + w, mid.y + h});
        const ImU32 tint = !sound ? IM_COL32_WHITE : ImGui::GetColorU32(sounds_.playing() && sounds_.name() == item.name ? colors::selected : colors::accent);
        list->AddImage(static_cast<ImTextureID>(picture->texture), {mid.x - w, mid.y - h}, {mid.x + w, mid.y + h}, {0, 0}, {1, 1}, tint);
    } else if (picture) {
        const char* text = sound ? "cannot be read" : "no picture";
        const ImVec2 size = ImGui::CalcTextSize(text);
        list->AddText({at.x + (side - size.x) / 2, at.y + (side - size.y) / 2}, ImGui::GetColorU32(ImGuiCol_TextDisabled), text);
    }
    if (editor_.settings.favourites.contains(item.name)) list->AddCircleFilled({end.x - side * 0.1f, at.y + side * 0.1f}, side * 0.045f, ImGui::GetColorU32(colors::warning));
    draw_name(list, {at.x + edge + 1, end.y + edge * 0.5f}, side - edge * 2 - 2, short_name(item.name), ImGui::GetColorU32(ImGuiCol_Text));
    if (chosen || hovered) list->AddRect(at, {end.x, end.y + line + edge * 2}, ImGui::GetColorU32(chosen ? colors::selected : colors::accent), 4, 0, chosen ? 2.0f : 1.0f);
    // The same in large.
    if (hovered && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && ImGui::BeginTooltip()) {
        const auto* large = previews_.get(item.name);
        const auto* any = large && large->texture ? large : thumbnails_.get(item.name);
        if (any && any->texture) {
            const float box = ImGui::GetFontSize() * 15, scale = box / static_cast<float>(std::max(any->width, any->height));
            const ImVec2 size{static_cast<float>(any->width) * scale, static_cast<float>(any->height) * scale}, low = ImGui::GetCursorScreenPos();
            if (any->see_through && !sound && item.kind != AssetKind::model) draw_backdrop(low, {low.x + size.x, low.y + size.y});
            ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(any->texture), low, {low.x + size.x, low.y + size.y}, {0, 0}, {1, 1}, sound ? ImGui::GetColorU32(colors::accent) : IM_COL32_WHITE);
            ImGui::Dummy(size);
        }
        ImGui::TextUnformatted(item.name.c_str());
        const auto groups = groups_of(item.kind);
        const char* group = item.group < groups.size() ? groups[item.group].name : "";
        const bool facts = large && !large->facts.empty();
        ImGui::TextDisabled("%s%s%s", group, facts && group[0] ? ", " : "", facts ? large->facts.c_str() : "");
        ImGui::EndTooltip();
    }
    ImGui::PopID();
}

void AssetBrowser::draw_details() {
    if (chosen_kind_ == AssetKind::prefab && !chosen_.empty()) {
        ImGui::TextUnformatted(chosen_.c_str());
        ImGui::PushTextWrapPos(0);
        if (on_place && ImGui::Button("Place it")) on_place(chosen_, chosen_kind_);
        tooltip("In front of the camera. You can also drag it into the map.");
        ImGui::TextDisabled("To change it, change one copy in the map, then right-click it and choose Update prefab. All other copies follow.");
        ImGui::PopTextWrapPos();
        return;
    }
    if (chosen_.empty() || !editor_.assets) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("Choose something to see where it comes from.");
        ImGui::Spacing();
        ImGui::TextDisabled("Click a texture to build and paint with it. Double-click puts it on everything that is selected, and dragging puts it on one side. Double-click a model or a sound to place it, or drag it into the map.");
        ImGui::PopTextWrapPos();
        return;
    }
    const Assets& assets = *editor_.assets;
    const bool model = chosen_kind_ == AssetKind::model, sound = chosen_kind_ == AssetKind::sound;
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(std::string(short_name(chosen_)).c_str());
    ImGui::TextDisabled("%s", chosen_.c_str());
    const Thumbnails::Picture* picture = previews_.get(chosen_, turn_);
    if (picture) last_large_ = chosen_, last_turn_ = turn_;
    else if (last_large_ == chosen_) picture = previews_.get(chosen_, last_turn_); // until the turned one is ready
    if (!picture) picture = thumbnails_.get(chosen_);
    const float room = std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 16);
    if (picture && picture->texture) {
        const float scale = room / static_cast<float>(std::max(picture->width, picture->height));
        const ImVec2 size{static_cast<float>(picture->width) * scale, static_cast<float>(picture->height) * scale}, at = ImGui::GetCursorScreenPos(), end{at.x + size.x, at.y + size.y};
        ImGui::InvisibleButton("##large", size);
        ImDrawList* list = ImGui::GetWindowDrawList();
        if (model) list->AddRectFilledMultiColor(at, end, IM_COL32(84, 90, 100, 255), IM_COL32(84, 90, 100, 255), IM_COL32(46, 49, 55, 255), IM_COL32(46, 49, 55, 255));
        else if (sound) list->AddRectFilled(at, end, ImGui::GetColorU32(ImGuiCol_FrameBg), 4);
        else if (picture->see_through) draw_backdrop(at, end);
        list->AddImage(static_cast<ImTextureID>(picture->texture), at, end, {0, 0}, {1, 1}, sound ? ImGui::GetColorU32(sounds_.playing() && sounds_.name() == chosen_ ? colors::selected : colors::accent) : IM_COL32_WHITE);
        if (model) {
            tooltip("Drag to turn it.");
            if (ImGui::IsItemActive()) {
                turning_ += ImGui::GetIO().MouseDelta.x;
                const int step = 15; // degrees. Few pictures are made, and they stay
                while (std::abs(turning_) >= 10) {
                    turn_ = (turn_ + (turning_ > 0 ? step : 360 - step)) % 360;
                    turning_ -= turning_ > 0 ? 10.0f : -10.0f;
                }
            }
        }
        if (!picture->facts.empty()) ImGui::TextDisabled("%s", picture->facts.c_str());
    } else if (picture && picture->failed) {
        ImGui::TextDisabled(sound ? "This sound cannot be read." : "The game files have no picture for this.");
    }
    if (sound) {
        const bool plays = sounds_.playing() && sounds_.name() == chosen_;
        if (ImGui::Button(plays ? "Stop" : "Play")) {
            if (plays) sounds_.stop();
            else sounds_.play(assets.vfs, chosen_, [this](const Error& e) { editor_.report(e); });
        }
        ImGui::SameLine();
    }
    if ((model || sound) && on_place) {
        if (ImGui::Button("Place it")) remember(chosen_), on_place(chosen_, chosen_kind_);
        tooltip("In front of the camera. You can also drag it into the map.");
    }
    if (chosen_kind_ == AssetKind::texture || chosen_kind_ == AssetKind::shader) {
        const std::string name = editor_.brush_name(chosen_);
        ImGui::BeginDisabled(name.empty());
        if (ImGui::Button("Use on selection")) editor_.apply_texture(name);
        ImGui::EndDisabled();
        tooltip("Puts it on the selected sides or objects.");
    }
    bool favourite = editor_.settings.favourites.contains(chosen_);
    if (ImGui::Checkbox("Favourite", &favourite)) {
        if (favourite) editor_.settings.favourites.insert(chosen_);
        else editor_.settings.favourites.erase(chosen_);
        editor_.save_settings_soon();
    }
    if (tag_owner_ != chosen_) {
        tag_owner_ = chosen_;
        const auto it = editor_.settings.tags.find(chosen_);
        std::snprintf(tag_text_, sizeof tag_text_, "%s", it == editor_.settings.tags.end() ? "" : it->second.c_str());
    }
    if (const auto item = std::find_if(editor_.asset_list->begin(), editor_.asset_list->end(), [&](const AssetItem& i) { return i.name == chosen_ && i.kind == chosen_kind_; }); item != editor_.asset_list->end() && item->imported) {
        ImGui::BeginDisabled(editor_.importing());
        const bool gone = ImGui::Button("Remove from Imported Assets");
        ImGui::EndDisabled();
        tooltip("Takes it and its pictures out of the list and out of the game. Nothing is deleted: the files go to the folder \"removed\" of the editor.");
        if (gone) editor_.remove_imported_asset(item->file, item->name);
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##tags", "Your own words to find it by", tag_text_, sizeof tag_text_);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        if (tag_text_[0]) editor_.settings.tags[chosen_] = ascii_lower(tag_text_);
        else editor_.settings.tags.erase(chosen_);
        editor_.save_settings_soon();
        search();
    }
    const auto show_places = [&](const std::string& file) {
        const auto refs = assets.vfs->find_all(file);
        for (std::size_t i = 0; i < refs.size(); ++i) {
            const std::string source = path_to_utf8(assets.vfs->sources()[refs[i].source].path);
            ImGui::TextDisabled(i == 0 ? "from %s" : "hides the one in %s", source.c_str());
        }
    };
    if (chosen_kind_ == AssetKind::texture || chosen_kind_ == AssetKind::shader) {
        const Surface surface = resolve_surface(assets, chosen_);
        if (const auto* entry = assets.shaders.find(chosen_)) {
            const std::string& file = assets.shaders.files()[entry->file];
            ImGui::SeparatorText("Shader");
            ImGui::Text("%s, line %u", file.c_str(), entry->def.line);
            show_places(file);
            if (ImGui::TreeNode("Script")) {
                ImGui::TextUnformatted(entry->def.text.data(), entry->def.text.data() + entry->def.text.size());
                ImGui::TreePop();
            }
        }
        if (!surface.image.empty()) {
            ImGui::SeparatorText("Picture");
            ImGui::TextUnformatted(surface.image.c_str());
            show_places(surface.image);
        }
    } else {
        ImGui::SeparatorText("File");
        show_places(chosen_);
    }
    ImGui::PopTextWrapPos();
}

void AssetBrowser::draw_folder(const std::string& name, const Folder& folder, const std::string& path) {
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (folder.inside.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
    if (filter_.folder == path) flags |= ImGuiTreeNodeFlags_Selected;
    if (folder.count <= 200 && folder.inside.size() == 1) flags |= ImGuiTreeNodeFlags_DefaultOpen;
    const bool open = ImGui::TreeNodeEx(name.c_str(), flags, "%s  (%zu)", folder_title(name).c_str(), folder.count);
    // A second click on it shows everything again.
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) filter_.folder = filter_.folder == path ? "" : path;
    tooltip(path.c_str());
    if (!open) return;
    for (const auto& [inner, next] : folder.inside) draw_folder(inner, next, path + "/" + inner);
    ImGui::TreePop();
}

void AssetBrowser::draw_side() {
    ImGui::SetNextItemWidth(-1);
    const std::string shown = filter_.map.empty() ? "All maps" : filter_.map == "*" ? "The open map" : "Map: " + filter_.map;
    if (ImGui::BeginCombo("##map", shown.c_str(), ImGuiComboFlags_HeightLarge)) {
        const auto pick = [&](const char* text, const std::string& map) {
            if (ImGui::Selectable(text, filter_.map == map)) filter_.map = map, filter_.folder.clear();
        };
        pick("All maps", "");
        pick("The open map", "*");
        if (!editor_.map_sets->empty()) ImGui::SeparatorText("Used in");
        for (const MapSet& set : *editor_.map_sets) pick(set.name.c_str(), set.name);
        ImGui::EndCombo();
    }
    tooltip("Shows only what one map uses. The maps come from your game folder.");
    if (ImGui::BeginChild("##tree", {0, 0})) {
        const float high = ImGui::GetFontSize() * 1.7f, pad = ImGui::GetStyle().FramePadding.x;
        // One line with a small picture or a sign, a name, and how many there are.
        const auto entry = [&](const char* name, const char* help, std::size_t count, bool counted, bool on, const std::string& sample, const char* icon) {
            ImGui::PushID(name);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            const bool pressed = ImGui::Selectable("##entry", on, 0, {width, high});
            if (help[0]) tooltip(help);
            ImDrawList* list = ImGui::GetWindowDrawList();
            const ImVec2 low{at.x + pad, at.y + 2}, end{low.x + high - 4, low.y + high - 4};
            if (ImGui::IsItemVisible()) {
                if (icon) {
                    draw_icon(list, icon, {low.x + 2, low.y + 2}, high - 8, ImGui::GetColorU32(on ? colors::selected : colors::accent));
                } else {
                    list->AddRectFilled(low, end, ImGui::GetColorU32(ImGuiCol_FrameBg), 3);
                    const auto* picture = sample.empty() ? nullptr : thumbnails_.get(sample);
                    if (picture && picture->texture) {
                        // The middle of it, as a square.
                        const float w = static_cast<float>(picture->width), h = static_cast<float>(picture->height), side = std::min(w, h);
                        const bool whole = is_sound(sample) || sample.ends_with(".md3") || sample.ends_with(".mdc");
                        list->AddImageRounded(static_cast<ImTextureID>(picture->texture), low, end, {(1 - side / w) / 2, (1 - side / h) / 2}, {(1 + side / w) / 2, (1 + side / h) / 2}, is_sound(sample) ? ImGui::GetColorU32(colors::accent) : IM_COL32_WHITE, whole ? 0.0f : 3.0f);
                    }
                }
                char number[24] = "";
                if (counted) std::snprintf(number, sizeof number, "%zu", count);
                const float wide = ImGui::CalcTextSize(number).x, text = at.y + (high - ImGui::GetTextLineHeight()) / 2;
                draw_name(list, {end.x + pad * 2, text}, at.x + width - wide - pad * 3 - end.x - pad, name, ImGui::GetColorU32(ImGuiCol_Text));
                list->AddText({at.x + width - wide - pad, text}, ImGui::GetColorU32(ImGuiCol_TextDisabled), number);
            }
            ImGui::PopID();
            return pressed;
        };
        std::size_t all = 0;
        for (const Group& g : *groups_) all += g.count;
        if (filter_.kind == AssetKind::prefab || filter_.imported) all = folders_->count;
        const bool plain = filter_.marked == Marked::all && filter_.group < 0 && filter_.folder.empty();
        if (entry("Everything", "", all, true, plain, {}, "1 1 4 1 4 4 1 4 1 1,6 1 9 1 9 4 6 4 6 1,1 6 4 6 4 9 1 9 1 6,6 6 9 6 9 9 6 9 6 6")) filter_.marked = Marked::all, filter_.group = -1, filter_.folder.clear();
        for (const auto& [mark, name, help, icon] : {std::tuple(Marked::used, "Used lately", "What you chose or placed last, the newest first.", "5 1 9 5 5 9 1 5 5 1,5 3 5 5.4 6.6 6.4"), std::tuple(Marked::favourites, "Favourites", "Tick Favourite on the right to add something.", "5 1 6.2 4 9.4 4.2 7 6.3 7.8 9.4 5 7.6 2.2 9.4 3 6.3 0.6 4.2 3.8 4 5 1")}) {
            const bool on = filter_.marked == mark;
            if (entry(name, help, 0, false, on, {}, icon)) filter_.marked = on ? Marked::all : mark, filter_.group = -1, filter_.folder.clear();
        }
        const auto names = groups_of(filter_.kind);
        if (!filter_.imported && !names.empty() && groups_->size() == names.size()) {
            ImGui::SeparatorText("What it is");
            for (std::size_t i = 0; i < names.size(); ++i) {
                const Group& g = (*groups_)[i];
                const bool on = filter_.group == static_cast<int>(i);
                if (g.count == 0 && !on) continue;
                if (entry(names[i].name, names[i].help, g.count, true, on, g.sample, nullptr)) filter_.group = on ? -1 : static_cast<int>(i), filter_.folder.clear();
            }
        }
        if (!folders_->inside.empty() && !filter_.imported && filter_.kind != AssetKind::prefab) ImGui::SeparatorText("Folders of the game");
        for (const auto& [name, folder] : folders_->inside) {
            if (filter_.imported) break; // the headings are enough there
            // Nearly all names start with the same folder, which tells nothing.
            if (name == "textures" || name == "models" || name == "sound") {
                for (const auto& [inner, next] : folder.inside) {
                    if (inner != "pak") draw_folder(inner, next, name + "/" + inner);
                }
                // Pictures from the rest of the game files.
                if (const auto pak = folder.inside.find("pak"); pak != folder.inside.end()) {
                    ImGui::SeparatorText("Other pictures");
                    for (const auto& [inner, next] : pak->second.inside) draw_folder(inner, next, name + "/pak/" + inner);
                }
            } else if (filter_.kind != AssetKind::prefab) {
                draw_folder(name, folder, name);
            }
        }
    }
    ImGui::EndChild();
}

void AssetBrowser::draw_top() {
    const float unit = ImGui::GetFontSize(), pad = ImGui::GetStyle().FramePadding.x, high = ImGui::GetFrameHeight();
    for (const Kind& k : kinds) {
        const bool on = !filter_.imported && filter_.kind == k.kind;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::PushID(k.name);
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        if (ImGui::Button("##kind", {ImGui::CalcTextSize(k.name).x + high * 1.15f + pad, 0})) filter_.kind = k.kind, filter_.imported = false, filter_.folder.clear(), filter_.group = -1;
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
        ImDrawList* list = ImGui::GetWindowDrawList();
        const float side = high * 0.62f;
        draw_icon(list, k.icon, {at.x + pad, at.y + (high - side) / 2}, side, ImGui::GetColorU32(on ? colors::selected : colors::accent));
        list->AddText({at.x + high * 1.15f, at.y + ImGui::GetStyle().FramePadding.y}, ImGui::GetColorU32(ImGuiCol_Text), k.name);
        ImGui::SameLine(0, unit * 0.3f);
    }
    {
        const char* name = "Imported Assets";
        const bool on = filter_.imported;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        if (ImGui::Button("##imported", {ImGui::CalcTextSize(name).x + high * 1.15f + pad, 0})) show_imported();
        if (on) ImGui::PopStyleColor();
        tooltip("Your own pictures, shader files, models and sounds. Drag files from a folder of your computer into this window.");
        const float side = high * 0.62f;
        draw_icon(ImGui::GetWindowDrawList(), "5 0.5 5 6.2,2.8 4 5 6.2 7.2 4,1 6 1 9.5 9 9.5 9 6", {at.x + pad, at.y + (high - side) / 2}, side, ImGui::GetColorU32(on ? colors::selected : colors::accent));
        ImGui::GetWindowDrawList()->AddText({at.x + high * 1.15f, at.y + ImGui::GetStyle().FramePadding.y}, ImGui::GetColorU32(ImGuiCol_Text), name);
        ImGui::SameLine(0, unit * 0.3f);
        ImGui::BeginDisabled(editor_.importing());
        if (ImGui::Button(editor_.importing() ? "Importing...###import" : "Import...###import") && on_import) on_import();
        ImGui::EndDisabled();
        tooltip("Import assets: choose pictures (TGA, JPG, PNG), shader files, models (MD3, MDC, OBJ) or sounds (WAV, OGG, MP3, FLAC). You can also drag them into this window.");
    }
    ImGui::SameLine(0, unit);
    ImGui::SetNextItemWidth(unit * 14);
    if (ImGui::InputTextWithHint("##search", "Search names and tags", text_, sizeof text_)) filter_.text = text_;
    ImGui::SameLine();
    constexpr std::pair<const char*, const char*> orders[] = {{"kind", "By what it is"}, {"folder", "By folder"}, {"name", "By name"}};
    const auto now = std::find_if(std::begin(orders), std::end(orders), [&](const auto& o) { return filter_.order == o.first; });
    ImGui::SetNextItemWidth(unit * 8);
    if (ImGui::BeginCombo("##order", now == std::end(orders) ? orders[0].second : now->second)) {
        for (const auto& [id, name] : orders) {
            if (ImGui::Selectable(name, filter_.order == id)) filter_.order = editor_.settings.asset_order = id, editor_.save_settings_soon();
        }
        ImGui::EndCombo();
    }
    tooltip("How the pictures are sorted. A search shows first what fits best.");
    ImGui::SameLine();
    if (filter_.imported || filter_.kind == AssetKind::texture || filter_.kind == AssetKind::shader) {
        ImGui::Checkbox("Without picture", &filter_.lost);
        tooltip("Also shows what the game names but has no picture for. On a wall it looks broken in the game.");
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(unit * 6);
    auto size = static_cast<float>(editor_.settings.picture_size);
    if (ImGui::SliderFloat("##size", &size, 48, 192, "")) editor_.settings.picture_size = size;
    if (ImGui::IsItemDeactivatedAfterEdit()) editor_.save_settings_soon();
    tooltip("Size of the pictures");
    ImGui::SameLine();
    if (!editor_.assets) ImGui::TextDisabled(editor_.mounting() ? "Reading the game files..." : "No game folder yet");
    else ImGui::TextDisabled("%zu", shown_->size());
}

void AssetBrowser::draw_no_imports() {
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted("Nothing imported yet.");
    ImGui::Spacing();
    ImGui::TextUnformatted("Drag files or a whole folder from your computer into this window, or:");
    if (ImGui::Button("Import assets...") && on_import) on_import();
    ImGui::Spacing();
    ImGui::BulletText("Textures: TGA, JPG, PNG");
    ImGui::BulletText("Shaders: .shader files, together with their pictures");
    ImGui::BulletText("Models: MD3, MDC, OBJ, together with their pictures");
    ImGui::BulletText("Sounds: WAV, OGG, MP3, FLAC");
    ImGui::Spacing();
    ImGui::TextDisabled("The editor brings them into the form that the game needs. All your maps can use them, and a release of a map contains the ones it uses.");
    ImGui::PopTextWrapPos();
}

void AssetBrowser::draw_grid() {
    const ImGuiStyle& style = ImGui::GetStyle();
    const float side = static_cast<float>(editor_.settings.picture_size) * style.FontScaleDpi, gap = style.ItemSpacing.x, line = ImGui::GetTextLineHeight();
    const float width = ImGui::GetContentRegionAvail().x, card = side + line + 6 + gap, head = ImGui::GetFrameHeight() + style.ItemSpacing.y;
    const int columns = std::max(1, static_cast<int>((width + gap) / (side + gap)));
    if (rows_of_ != shown_.get() || rows_columns_ != columns || rows_side_ != side || rows_closed_ != closed_.size()) {
        if (rows_of_ != shown_.get()) ImGui::SetScrollY(0);
        rows_of_ = shown_.get(), rows_columns_ = columns, rows_side_ = side, rows_closed_ = closed_.size();
        rows_.clear();
        float y = 0;
        for (std::uint32_t s = 0; s < sections_->size(); ++s) {
            const Section& section = (*sections_)[s];
            if (!section.title.empty()) rows_.push_back({y, s, section.first, 0}), y += head;
            if (!section.title.empty() && closed_.contains(section.title)) continue;
            for (std::uint32_t i = 0; i < section.count; i += static_cast<std::uint32_t>(columns)) {
                rows_.push_back({y, s, section.first + i, std::min(section.count - i, static_cast<std::uint32_t>(columns))});
                y += card;
            }
        }
        rows_height_ = y;
    }
    const ImVec2 start = ImGui::GetCursorPos();
    const float top = ImGui::GetScrollY() - start.y, bottom = top + ImGui::GetWindowHeight();
    auto row = std::upper_bound(rows_.begin(), rows_.end(), top, [](float y, const Row& r) { return y < r.at; });
    if (row != rows_.begin()) --row;
    for (; row != rows_.end() && row->at < bottom; ++row) {
        ImGui::SetCursorPos({start.x, start.y + row->at});
        if (row->count == 0) {
            const Section& section = (*sections_)[row->section];
            const bool closed = closed_.contains(section.title);
            ImGui::PushID(static_cast<int>(row->section));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float high = ImGui::GetFrameHeight(), side_of = high * 0.42f;
            const bool pressed = ImGui::InvisibleButton("##section", {width, high});
            const ImU32 color = ImGui::GetColorU32(ImGui::IsItemHovered() ? colors::accent : colors::text);
            ImDrawList* list = ImGui::GetWindowDrawList();
            draw_icon(list, closed ? "3 1 7 5 3 9" : "1 3 5 7 9 3", {at.x + 2, at.y + (high - side_of) / 2}, side_of, color);
            const ImVec2 text{at.x + high, at.y + (high - line) / 2};
            list->AddText(text, color, section.title.c_str());
            char number[24];
            std::snprintf(number, sizeof number, "%u", section.count);
            const float after = text.x + ImGui::CalcTextSize(section.title.c_str()).x + gap;
            list->AddText({after, text.y}, ImGui::GetColorU32(ImGuiCol_TextDisabled), number);
            const float from = after + ImGui::CalcTextSize(number).x + gap;
            list->AddLine({from, at.y + high / 2}, {at.x + width, at.y + high / 2}, ImGui::GetColorU32(ImGuiCol_Separator));
            tooltip(closed ? "Click to show them." : "Click to fold them away.");
            ImGui::PopID();
            if (pressed && !closed_.erase(section.title)) closed_.insert(section.title);
            continue;
        }
        for (std::uint32_t i = 0; i < row->count; ++i) {
            ImGui::SetCursorPos({start.x + static_cast<float>(i) * (side + gap), start.y + row->at});
            draw_item((*shown_)[row->first + i], side);
        }
    }
    // So that the window knows how far it scrolls.
    ImGui::SetCursorPos({start.x, start.y + rows_height_});
    ImGui::Dummy({1, 1});
}

void AssetBrowser::draw() {
    draw_top();
    const bool marks = filter_.marked == Marked::favourites && searched_marks_ != editor_.settings.favourites.size();
    if (!(filter_ == searched_) || marks || (filter_.map == "*" && searched_used_ != editor_.used) || searched_sets_ != editor_.map_sets) search();

    const float unit = ImGui::GetFontSize(), details = unit * 18;
    const bool wide = ImGui::GetContentRegionAvail().x > details * 3;
    if (ImGui::BeginChild("##folders", {unit * 15, 0}, ImGuiChildFlags_ResizeX)) draw_side();
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##grid", {wide ? -details : 0, 0})) {
        if (!shown_->empty()) draw_grid();
        else if (!searching_ && filter_.imported && filter_.text.empty() && filter_.marked == Marked::all && filter_.map.empty()) draw_no_imports();
        else if (!searching_ && filter_.marked == Marked::used) ImGui::TextDisabled("Nothing yet. What you choose or place comes here.");
        else if (!searching_ && filter_.marked == Marked::favourites) ImGui::TextDisabled("No favourites yet. Click something, and tick Favourite on the right.");
        else if (!searching_ && filter_.kind == AssetKind::prefab) ImGui::TextDisabled("No prefabs yet. Select some things in the map and choose Change, Make prefab.");
        else if (editor_.assets && !searching_) ImGui::TextDisabled("Nothing matches.");
    }
    ImGui::EndChild();
    if (wide) {
        ImGui::SameLine();
        if (ImGui::BeginChild("##details", {0, 0})) draw_details();
        ImGui::EndChild();
    }
    if (dropping) {
        ImDrawList* list = ImGui::GetForegroundDrawList();
        const ImVec2 low = ImGui::GetWindowPos(), size = ImGui::GetWindowSize(), high{low.x + size.x, low.y + size.y};
        const char* text = "Drop the files here to import them";
        const ImVec2 words = ImGui::CalcTextSize(text);
        list->AddRectFilled(low, high, IM_COL32(20, 22, 26, 190));
        list->AddRect({low.x + 3, low.y + 3}, {high.x - 3, high.y - 3}, ImGui::GetColorU32(colors::accent), 6, 0, 3.0f);
        list->AddText({low.x + (size.x - words.x) / 2, low.y + (size.y - words.y) / 2}, ImGui::GetColorU32(ImGuiCol_Text), text);
    }
}

} // namespace spline
