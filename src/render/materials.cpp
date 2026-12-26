#include "render/materials.h"

#include "core/platform.h"
#include "core/profile.h"
#include "vfs/tool_picture.h"

#include <bit>
#include <chrono>
#include <cmath>
#include <deque>
#include <mutex>

namespace spline {
struct Materials::Inbox {
    std::mutex mutex;
    std::deque<Loaded> done;
};

Surface resolve_surface(const Assets& assets, std::string_view name) {
    Surface out;
    const auto image = [&](std::string_view file) { return assets.shaders.image_file(*assets.vfs, file); };
    const ShaderIndex::Entry* entry = assets.shaders.find(name);
    if (!entry) {
        out.image = assets.shaders.picture(*assets.vfs, name);
        return out;
    }
    const ShaderDef& def = entry->def;
    out.blend = def.blend();
    out.opacity = def.opacity;
    out.two_sided = def.two_sided;
    out.tool = def.nodraw && !def.sky && !def.fog;
    out.sky = def.sky;
    out.fog = def.fog;
    out.self_lit = def.self_lit();
    out.cloud_height = def.cloud_height;
    out.fog_color = def.fog_color;
    out.tint = def.tint();
    const ShaderStage* stage = def.main_stage();
    const std::string from_stage = stage ? image(stage->map == "-" ? name : std::string_view(stage->map)) : std::string();
    if (stage) {
        out.alpha_above = stage->alpha_above;
        out.alpha_below = stage->alpha_below;
        out.clamp = stage->clamp;
        out.motion = stage->motion;
    }
    // Where transparency matters the real picture is better, because editor
    // images often have none. Everywhere else the editor image is what mappers know.
    const bool see_through = out.blend != BlendMode::none || out.alpha_above >= 0;
    out.image = see_through && !from_stage.empty() ? from_stage : assets.shaders.picture(*assets.vfs, name);
    // The game draws the box first and the clouds over it (RB_StageIteratorSky in
    // tr_sky.c), so solid clouds hide the box.
    if (def.sky && !from_stage.empty() && out.blend == BlendMode::none) out.image = from_stage;
    else if (!def.sky_box.empty()) {
        for (const char* side : {"_rt", "_lf", "_bk", "_ft", "_up", "_dn"}) {
            std::string file = image(def.sky_box + side);
            if (file.empty()) break;
            out.sky_images.push_back(std::move(file));
        }
        if (out.sky_images.size() != 6) out.sky_images.clear();
    }
    return out;
}

Materials::Materials(JobSystem& jobs, float max_anisotropy) : jobs_(jobs), anisotropy_(std::min(max_anisotropy, 8.0f)), inbox_(std::make_shared<Inbox>()) {
    Image white{1, 1, {255, 255, 255, 255}, false};
    white_ = make_texture(white, false);
    Image checker{64, 64, std::vector<std::uint8_t>(64 * 64 * 4), false};
    for (std::size_t i = 0; i < 64 * 64; ++i) {
        const bool dark = ((i % 64) / 16 + (i / 64) / 16) % 2 == 0;
        const std::uint8_t color[4] = {static_cast<std::uint8_t>(dark ? 40 : 230), static_cast<std::uint8_t>(dark ? 36 : 60), static_cast<std::uint8_t>(dark ? 44 : 170), 255};
        std::copy(color, color + 4, checker.rgba.begin() + static_cast<std::ptrdiff_t>(i * 4));
    }
    checker_ = make_texture(checker, false);
    Material none;
    none.texture = white_;
    none.width = none.height = 1;
    none.plain = true;
    none.color = {0.8f, 0.8f, 0.8f};
    none.ready = true;
    materials_.push_back(std::move(none));
}

Materials::~Materials() {
    for (const Material& m : materials_) {
        if (m.texture != white_ && m.texture != checker_) gl::DeleteTextures(1, &m.texture);
        if (m.sky_box) gl::DeleteTextures(1, &m.sky_box);
    }
    gl::DeleteTextures(1, &white_);
    gl::DeleteTextures(1, &checker_);
}

GLuint Materials::make_texture(const Image& image, bool clamp) const {
    GLuint texture = 0;
    gl::CreateTextures(GL_TEXTURE_2D, 1, &texture);
    const auto levels = static_cast<GLsizei>(std::bit_width(static_cast<unsigned>(std::max(image.width, image.height))));
    gl::TextureStorage2D(texture, levels, GL_RGBA8, image.width, image.height);
    gl::TextureSubImage2D(texture, 0, 0, 0, image.width, image.height, GL_RGBA, GL_UNSIGNED_BYTE, image.rgba.data());
    gl::GenerateTextureMipmap(texture);
    gl::TextureParameteri(texture, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    gl::TextureParameterf(texture, 0x84FE, anisotropy_); // GL_TEXTURE_MAX_ANISOTROPY
    for (const GLenum side : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TextureParameteri(texture, side, clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    return texture;
}

MaterialId Materials::find(std::string_view name) {
    std::string key = normalize_asset_name(name);
    const auto [it, inserted] = ids_.try_emplace(std::move(key), static_cast<MaterialId>(materials_.size()));
    if (!inserted) return it->second;
    Material m;
    m.name = it->first;
    m.hidden_side = m.name == "textures/common/caulk";
    m.texture = white_;
    // Spread the colours over the wheel, not too bright.
    const std::uint64_t hash = hash64(m.name);
    const double hue = static_cast<double>(hash % 360) / 60;
    for (int i = 0; i < 3; ++i) m.color[static_cast<std::size_t>(i)] = static_cast<float>(0.55 + 0.22 * std::cos((hue + i * 2) * 1.0471975512));
    materials_.push_back(std::move(m));
    load(it->second);
    return it->second;
}

void Materials::set_assets(AssetsPtr assets) {
    assets_ = std::move(assets);
    ++generation_;
    loading_ = 0;
    for (MaterialId id = 1; id < materials_.size(); ++id) load(id);
}

void Materials::load(MaterialId id) {
    if (!assets_) return;
    ++loading_;
    jobs_.submit("Load texture", [inbox = inbox_, assets = assets_, id, generation = generation_, name = materials_[id].name, known = materials_[id].ready ? materials_[id].stamp : 0, &jobs = jobs_](Job&) {
        Loaded loaded;
        loaded.id = id;
        loaded.generation = generation;
        loaded.surface = resolve_surface(*assets, name);
        const auto stamp = [&](const std::string& file) {
            const auto refs = assets->vfs->find_all(file);
            return refs.empty() ? 0 : assets->vfs->stamp(refs.front());
        };
        loaded.stamp = stamp(loaded.surface.image) | 1;
        for (const std::string& side : loaded.surface.sky_images) loaded.stamp = loaded.stamp * 31 + stamp(side);
        loaded.same = known != 0 && known == loaded.stamp;
        const auto decode = [&](const std::string& file) {
            const auto bytes = assets->vfs->read(file);
            return bytes ? decode_image(*bytes) : Result<Image>(bytes.error());
        };
        if (!loaded.same) {
            if (!loaded.surface.image.empty()) {
                if (auto image = decode(loaded.surface.image)) {
                    // As the shader will have it that the compiler gets.
                    if (name.starts_with(pak_folder) && cut_out(*image)) loaded.surface.alpha_above = 0.5f, loaded.surface.two_sided = true;
                    if (const auto& t = loaded.surface.tint; t != std::array<double, 3>{1, 1, 1}) {
                        for (std::size_t i = 0; i < image->rgba.size(); ++i) if (i % 4 < 3) image->rgba[i] = static_cast<std::uint8_t>(image->rgba[i] * t[i % 4]);
                    }
                    loaded.image = std::move(*image);
                }
            }
            if (loaded.image.rgba.empty() && loaded.surface.tool) {
                const ShaderIndex::Entry* entry = assets->shaders.find(name);
                if (auto made = tool_picture(name, entry ? &entry->def : nullptr)) loaded.image = std::move(*made);
            }
            for (const std::string& side : loaded.surface.sky_images) {
                auto image = decode(side);
                if (!image || image->width != image->height || (!loaded.sky.empty() && loaded.sky[0].width != image->width)) {
                    loaded.sky.clear();
                    break;
                }
                loaded.sky.push_back(std::move(*image));
            }
        }
        {
            const std::scoped_lock lock(inbox->mutex);
            inbox->done.push_back(std::move(loaded));
        }
        jobs.post_to_main([] {}); // wakes the window
    });
}

bool Materials::waiting() const {
    const std::scoped_lock lock(inbox_->mutex);
    return !inbox_->done.empty();
}

bool Materials::upload(double milliseconds) {
    SPLINE_ZONE("Materials::upload");
    const auto start = std::chrono::steady_clock::now();
    bool changed = false;
    while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() < milliseconds) {
        Loaded loaded;
        {
            const std::scoped_lock lock(inbox_->mutex);
            if (inbox_->done.empty()) break;
            loaded = std::move(inbox_->done.front());
            inbox_->done.pop_front();
        }
        if (loaded.generation != generation_) continue;
        --loading_;
        changed = true;
        Material& m = materials_[loaded.id];
        m.surface = std::move(loaded.surface);
        m.stamp = loaded.stamp;
        m.ready = true;
        if (loaded.same) continue;
        if (m.texture != white_ && m.texture != checker_) gl::DeleteTextures(1, &m.texture);
        if (m.sky_box) gl::DeleteTextures(1, &m.sky_box);
        m.sky_box = 0;
        // Fog, skies and tool surfaces may have no picture of their own.
        m.missing = loaded.image.rgba.empty() && !m.surface.sky && !m.surface.fog && !m.surface.tool;
        m.plain = loaded.image.rgba.empty() && m.surface.tool;
        if (loaded.image.rgba.empty()) {
            m.texture = m.missing ? checker_ : white_;
            m.width = m.height = 64;
        } else {
            m.texture = make_texture(loaded.image, m.surface.clamp);
            m.width = loaded.image.width;
            m.height = loaded.image.height;
        }
        if (loaded.sky.size() == 6) {
            const int side = loaded.sky[0].width;
            gl::CreateTextures(GL_TEXTURE_2D_ARRAY, 1, &m.sky_box);
            gl::TextureStorage3D(m.sky_box, 1, GL_RGBA8, side, side, 6);
            for (int i = 0; i < 6; ++i) gl::TextureSubImage3D(m.sky_box, 0, 0, 0, i, side, side, 1, GL_RGBA, GL_UNSIGNED_BYTE, loaded.sky[static_cast<std::size_t>(i)].rgba.data());
            gl::TextureParameteri(m.sky_box, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            for (const GLenum edge : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) gl::TextureParameteri(m.sky_box, edge, GL_CLAMP_TO_EDGE);
        }
    }
    return changed;
}

} // namespace spline
