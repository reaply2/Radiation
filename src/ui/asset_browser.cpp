#include "ui/asset_browser.h"

#include "core/file_io.h"
#include "core/platform.h"
#include "ui/theme.h"
#include "vfs/thumbnail.h"

#include <imgui.h>

#include <algorithm>

namespace spline {
namespace {

constexpr std::size_t max_pictures = 1500; // about 100 MB of graphics memory
constexpr std::size_t max_loading = 48;

constexpr std::pair<AssetKind, const char*> kinds[] = {{AssetKind::texture, "Textures"}, {AssetKind::shader, "Shaders"}, {AssetKind::model, "Models"}, {AssetKind::sound, "Sounds"}, {AssetKind::prefab, "Prefabs"}};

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

void Thumbnails::drop_oldest() {
    std::vector<std::pair<std::uint64_t, const std::string*>> ages;
    for (const auto& [name, entry] : entries_) {
        if (entry.ready && entry.used + 2 < frame_) ages.emplace_back(entry.used, &name);
    }
    std::sort(ages.begin(), ages.end());
    ages.resize(std::min(ages.size(), max_pictures / 4));
    for (const auto& [age, name] : ages) {
        const auto it = entries_.find(*name);
        if (it->second.picture.texture) gl::DeleteTextures(1, &it->second.picture.texture);
        entries_.erase(it);
    }
}

const Thumbnails::Picture* Thumbnails::get(const std::string& name) {
    if (const auto it = entries_.find(name); it != entries_.end()) {
        it->second.used = frame_;
        return it->second.ready ? &it->second.picture : nullptr;
    }
    // While scrolling fast most requests would be out of sight before they are done.
    const bool prefab = name.starts_with("prefabs/");
    if ((!editor_.assets && !prefab) || loading_ >= max_loading) return nullptr;
    if (entries_.size() >= max_pictures) drop_oldest();
    entries_[name].used = frame_;
    ++loading_;
    editor_.jobs.submit("Make thumbnail", [this, alive = std::weak_ptr<bool>(alive_), name, assets = editor_.assets, cache = editor_.data_folder.empty() ? std::filesystem::path() : editor_.data_folder / "thumbnails", generation = generation_, prefabs = editor_.prefab_folder(), prefab, &jobs = editor_.jobs](Job&) {
        auto image = std::make_shared<Image>();
        if (prefab) {
            if (const auto data = read_file(prefabs / (name.substr(8) + ".png"), 16u << 20)) {
                if (auto picture = decode_image(*data)) *image = std::move(*picture);
            }
        } else if (auto made = make_thumbnail(*assets->vfs, assets->shaders, name, cache)) *image = std::move(*made);
        jobs.post_to_main([this, alive, name, image, generation] {
            if (alive.expired() || generation != generation_) return;
            --loading_;
            const auto it = entries_.find(name);
            if (it == entries_.end()) return;
            it->second.ready = true;
            Picture& p = it->second.picture;
            p.failed = image->rgba.empty();
            if (p.failed) return;
            p.width = image->width;
            p.height = image->height;
            gl::CreateTextures(GL_TEXTURE_2D, 1, &p.texture);
            gl::TextureStorage2D(p.texture, 1, GL_RGBA8, p.width, p.height);
            gl::TextureSubImage2D(p.texture, 0, 0, 0, p.width, p.height, GL_RGBA, GL_UNSIGNED_BYTE, image->rgba.data());
            gl::TextureParameteri(p.texture, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        });
    });
    return nullptr;
}

// ---- AssetBrowser

AssetBrowser::AssetBrowser(Editor& editor, SoundPlayer& sounds) : editor_(editor), sounds_(sounds), thumbnails_(editor) {}

void AssetBrowser::assets_changed() {
    thumbnails_.clear();
    search();
}

void AssetBrowser::set_search(const std::string& text) {
    std::snprintf(text_, sizeof text_, "%s", text.c_str());
    filter_.text = text_;
    search();
}

void AssetBrowser::set_kind(AssetKind kind) {
    filter_.kind = kind;
    search();
}

void AssetBrowser::set_map(const std::string& map) {
    filter_.map = map;
    search();
}

void AssetBrowser::set_folder(const std::string& folder) {
    filter_.folder = folder;
    search();
}

void AssetBrowser::search() {
    searched_sets_ = editor_.map_sets;
    searched_ = filter_;
    searched_used_ = editor_.used;
    searched_marks_ = editor_.settings.favourites.size();
    searching_ = true;
    editor_.jobs.submit("Search assets", [this, filter = filter_, list = editor_.asset_list, used = editor_.used, sets = editor_.map_sets, request = ++request_,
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
        auto folders = std::make_shared<Folder>();
        std::vector<std::pair<int, std::uint32_t>> hits;
        for (std::uint32_t i = 0; i < list->size(); ++i) {
            const AssetItem& item = (*list)[i];
            const bool in_pak = item.name.starts_with(pak_folder);
            if (item.kind != filter.kind || (item.picture == AssetItem::Picture::lost && !filter.lost && !open_map) || (open_map && !used->contains(item.name)) || (set != sets->end() && !set->names.contains(asset_stem(in_pak ? item.name.substr(pak_folder.size()) : item.name))) || (filter.favourites && !marks->favourites.contains(item.name))) continue;
            const std::string_view file = short_name(item.name);
            const auto tag = marks->tags.empty() ? marks->tags.end() : marks->tags.find(item.name);
            int score = in_pak ? 10 : 0; // after the real textures
            bool all = true;
            for (const std::string& word : words) {
                if (file.starts_with(word)) continue;
                if (file.find(word) != std::string_view::npos) score += 1;
                else if (item.name.find(word) != std::string::npos) score += 2;
                else if (tag != marks->tags.end() && tag->second.find(word) != std::string::npos) score += 1;
                else all = false;
            }
            if (!all) continue;
            Folder* at = folders.get();
            ++at->count;
            for (std::size_t from = 0, slash = 0; (slash = item.name.find('/', from)) != std::string::npos; from = slash + 1) {
                at = &at->inside[item.name.substr(from, slash - from)];
                ++at->count;
            }
            if (filter.folder.empty() || item.name.starts_with(folder)) hits.emplace_back(score, i);
        }
        std::sort(hits.begin(), hits.end());
        auto shown = std::make_shared<std::vector<std::uint32_t>>();
        shown->reserve(hits.size());
        for (const auto& [score, i] : hits) shown->push_back(i);
        jobs.post_to_main([this, shown, list, folders, request] {
            if (request != request_) return;
            shown_ = shown;
            shown_list_ = list;
            folders_ = folders;
            searching_ = false;
        });
    });
}

void AssetBrowser::draw_item(std::size_t index, float side) {
    const AssetItem& item = (*shown_list_)[index];
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float line = ImGui::GetTextLineHeight();
    ImDrawList* list = ImGui::GetWindowDrawList();
    ImGui::PushID(static_cast<int>(index));
    const bool chosen = chosen_ == item.name && chosen_kind_ == item.kind;
    if (ImGui::Selectable("##item", chosen, ImGuiSelectableFlags_AllowDoubleClick, {side, side + line + 4})) {
        chosen_ = item.name;
        chosen_kind_ = item.kind;
        if (item.kind == AssetKind::texture || item.kind == AssetKind::shader) {
            if (const std::string name = editor_.brush_name(item.name); !name.empty()) {
                editor_.use_texture(name);
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) editor_.apply_texture(name);
            }
        }
        if (item.kind == AssetKind::prefab && on_place && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) on_place(item.name);
        if (item.kind == AssetKind::sound && editor_.assets) sounds_.play(editor_.assets->vfs, item.name, [this](const Error& e) { editor_.report(e); });
    }
    if (ImGui::BeginDragDropSource()) {
        AssetDrag drag{};
        std::snprintf(drag.name, sizeof drag.name, "%s", item.name.c_str());
        drag.kind = item.kind;
        ImGui::SetDragDropPayload(AssetDrag::type, &drag, sizeof drag);
        ImGui::TextUnformatted(item.name.c_str());
        ImGui::EndDragDropSource();
    }
    tooltip(item.name.c_str());
    const ImVec2 end{at.x + side, at.y + side};
    if (item.kind == AssetKind::sound) {
        const float mid = at.y + side / 2;
        // Bars that look like a sound. They come from the name, so they stay the same.
        const std::uint64_t seed = hash64(item.name);
        for (int i = 0; i < 9; ++i) {
            const float x = at.x + side * (0.18f + 0.08f * static_cast<float>(i)), h = side * (0.06f + 0.035f * static_cast<float>(seed >> (i * 3) & 7));
            list->AddLine({x, mid - h}, {x, mid + h}, ImGui::GetColorU32(sounds_.playing() && sounds_.name() == item.name ? colors::selected : colors::accent), side * 0.03f);
        }
    } else if (const auto* picture = thumbnails_.get(item.name); picture && !picture->failed) {
        const float scale = (side - 6) / static_cast<float>(std::max(picture->width, picture->height));
        const float w = static_cast<float>(picture->width) * scale / 2, h = static_cast<float>(picture->height) * scale / 2;
        const ImVec2 mid{at.x + side / 2, at.y + side / 2};
        list->AddImage(static_cast<ImTextureID>(picture->texture), {mid.x - w, mid.y - h}, {mid.x + w, mid.y + h});
    } else {
        list->AddRectFilled({at.x + 3, at.y + 3}, {end.x - 3, end.y - 3}, ImGui::GetColorU32(ImGuiCol_FrameBg), 3);
        if (picture) {
            const char* text = item.picture == AssetItem::Picture::tool ? "tool" : "no picture";
            const ImVec2 size = ImGui::CalcTextSize(text);
            list->AddText({at.x + (side - size.x) / 2, at.y + (side - size.y) / 2}, ImGui::GetColorU32(ImGuiCol_TextDisabled), text);
        }
    }
    if (editor_.settings.favourites.contains(item.name)) list->AddCircleFilled({end.x - side * 0.1f, at.y + side * 0.1f}, side * 0.045f, ImGui::GetColorU32(colors::warning));
    const std::string_view name = short_name(item.name);
    const ImVec4 clip{at.x, at.y, at.x + side, at.y + side + line + 4};
    list->AddText(nullptr, 0, {at.x + 3, end.y + 1}, ImGui::GetColorU32(ImGuiCol_Text), name.data(), name.data() + name.size(), 0, &clip);
    ImGui::PopID();
}

void AssetBrowser::draw_details() {
    if (chosen_kind_ == AssetKind::prefab && !chosen_.empty()) {
        ImGui::TextUnformatted(chosen_.c_str());
        ImGui::PushTextWrapPos(0);
        if (on_place && ImGui::Button("Place it")) on_place(chosen_);
        tooltip("In front of the camera. You can also drag it into the map.");
        ImGui::TextDisabled("To change it, change one copy in the map, then right-click it and choose Update prefab. All other copies follow.");
        ImGui::PopTextWrapPos();
        return;
    }
    if (chosen_.empty() || !editor_.assets) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("Choose something to see where it comes from.");
        ImGui::Spacing();
        ImGui::TextDisabled("Click a texture to build and paint with it. Double-click puts it on everything that is selected, and dragging puts it on one side. Drag a model or a sound into the map to place it.");
        ImGui::PopTextWrapPos();
        return;
    }
    const Assets& assets = *editor_.assets;
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(chosen_.c_str());
    if (chosen_kind_ != AssetKind::sound) {
        if (const auto* picture = thumbnails_.get(chosen_); picture && picture->texture) {
            const float side = std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 9);
            const float scale = side / static_cast<float>(std::max(picture->width, picture->height));
            ImGui::Image(static_cast<ImTextureID>(picture->texture), {static_cast<float>(picture->width) * scale, static_cast<float>(picture->height) * scale});
        }
    } else if (ImGui::Button(sounds_.playing() && sounds_.name() == chosen_ ? "Stop" : "Play")) {
        if (sounds_.playing() && sounds_.name() == chosen_) sounds_.stop();
        else sounds_.play(assets.vfs, chosen_, [this](const Error& e) { editor_.report(e); });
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
    const bool open = ImGui::TreeNodeEx(name.c_str(), flags, "%s  (%zu)", name.c_str(), folder.count);
    // A second click on it shows everything again.
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) filter_.folder = filter_.folder == path ? "" : path;
    if (!open) return;
    for (const auto& [inner, next] : folder.inside) draw_folder(inner, next, path + "/" + inner);
    ImGui::TreePop();
}

void AssetBrowser::draw_folders() {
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
    if (ImGui::BeginChild("##tree", {0, 0}, 0, ImGuiWindowFlags_HorizontalScrollbar)) {
        char all[64];
        std::snprintf(all, sizeof all, "All folders  (%zu)", folders_->count);
        if (ImGui::Selectable(all, filter_.folder.empty())) filter_.folder.clear();
        for (const auto& [name, folder] : folders_->inside) {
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
            } else {
                draw_folder(name, folder, name);
            }
        }
    }
    ImGui::EndChild();
}

void AssetBrowser::draw() {
    thumbnails_.next_frame();
    const float unit = ImGui::GetFontSize();
    for (const auto& [kind, name] : kinds) {
        if (ImGui::RadioButton(name, filter_.kind == kind)) filter_.kind = kind, filter_.folder.clear();
        ImGui::SameLine();
    }
    ImGui::Dummy({unit * 0.5f, 0});
    ImGui::SameLine();
    ImGui::SetNextItemWidth(unit * 16);
    if (ImGui::InputTextWithHint("##search", "Search names and tags", text_, sizeof text_)) filter_.text = text_;
    ImGui::SameLine();
    ImGui::Checkbox("Favourites", &filter_.favourites);
    ImGui::SameLine();
    if (filter_.kind == AssetKind::texture || filter_.kind == AssetKind::shader) {
        ImGui::Checkbox("Without picture", &filter_.lost);
        tooltip("Also shows what the game names but has no picture for. On a wall it looks broken in the game.");
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(unit * 6);
    ImGui::SliderFloat("##size", &picture_size_, 48, 192, "");
    tooltip("Size of the pictures");
    ImGui::SameLine();
    if (!editor_.assets) ImGui::TextDisabled(editor_.mounting() ? "Reading the game files..." : "No game folder yet");
    else ImGui::TextDisabled("%zu", shown_->size());
    const bool marks = filter_.favourites && searched_marks_ != editor_.settings.favourites.size();
    if (!(filter_ == searched_) || marks || (filter_.map == "*" && searched_used_ != editor_.used) || searched_sets_ != editor_.map_sets) search();

    const float details = unit * 18;
    const bool wide = ImGui::GetContentRegionAvail().x > details * 3;
    if (ImGui::BeginChild("##folders", {unit * 14, 0}, ImGuiChildFlags_ResizeX)) draw_folders();
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##grid", {wide ? -details : 0, 0})) {
        const float side = picture_size_ * ImGui::GetStyle().FontScaleDpi, gap = ImGui::GetStyle().ItemSpacing.x;
        const int columns = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + gap) / (side + gap)));
        const int rows = (static_cast<int>(shown_->size()) + columns - 1) / columns;
        ImGuiListClipper clipper;
        clipper.Begin(rows, side + ImGui::GetTextLineHeight() + 4 + ImGui::GetStyle().ItemSpacing.y);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                for (int column = 0; column < columns; ++column) {
                    const std::size_t i = static_cast<std::size_t>(row) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(column);
                    if (i >= shown_->size()) break;
                    if (column > 0) ImGui::SameLine();
                    draw_item((*shown_)[i], side);
                }
            }
        }
        if (shown_->empty() && !searching_ && filter_.kind == AssetKind::prefab) ImGui::TextDisabled("No prefabs yet. Select some things in the map and choose Change, Make prefab.");
        else if (shown_->empty() && editor_.assets && !searching_) ImGui::TextDisabled("Nothing matches.");
    }
    ImGui::EndChild();
    if (wide) {
        ImGui::SameLine();
        if (ImGui::BeginChild("##details", {0, 0})) draw_details();
        ImGui::EndChild();
    }
}

} // namespace spline
