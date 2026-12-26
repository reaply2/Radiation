#include "app/app.h"
#include "app/attach.h"
#include "app/window_place.h"

#include "core/log.h"
#include "core/platform.h"
#include "core/profile.h"
#include "ui/theme.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>
#include <atomic>

namespace fs = std::filesystem;

namespace spline {
namespace {

std::uint32_t wake_event = 0;
std::atomic<bool> wake_pending{false};

Error sdl_error(const char* what, const char* hint) { return {ErrorCode::unsupported, std::string(what) + ": " + SDL_GetError() + ".", "", hint}; }

} // namespace

Result<std::unique_ptr<App>> App::create(const AppOptions& options) {
    std::unique_ptr<App> app(new App);
    if (auto status = app->start(options); !status) return status.error();
    return app;
}

Status App::start(const AppOptions& options) {
    hidden_ = options.hidden;
    width_ = options.width;
    height_ = options.height;
    SDL_SetHint(SDL_HINT_APP_NAME, "SplineEditor");
    if (!SDL_Init(SDL_INIT_VIDEO)) return sdl_error("the window system could not be started", "Check that a display is connected.");
    wake_event = SDL_RegisterEvents(1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#ifndef NDEBUG
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
#endif
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    auto settings = options.data_folder.empty() ? Result<Settings>(Settings{}) : load_settings(options.data_folder);
    const auto place = hidden_ || !settings ? std::nullopt : place_on_screens(settings->window, screens_now());
    SDL_DisplayID display = SDL_GetPrimaryDisplay();
    if (place) {
        const SDL_Rect area{place->x, place->y, place->width, place->height};
        if (const SDL_DisplayID there = SDL_GetDisplayForRect(&area)) display = there;
    }
    const float scale = hidden_ ? 1.0f : std::max(SDL_GetDisplayContentScale(display), 1.0f);
    const SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY | (hidden_ ? SDL_WINDOW_BORDERLESS : SDL_WINDOW_RESIZABLE);
    const SDL_PropertiesID wish = SDL_CreateProperties();
    SDL_SetStringProperty(wish, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "SplineEditor");
    SDL_SetNumberProperty(wish, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, static_cast<Sint64>(flags));
    SDL_SetNumberProperty(wish, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, place ? place->width : static_cast<int>(static_cast<float>(width_) * scale));
    SDL_SetNumberProperty(wish, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, place ? place->height : static_cast<int>(static_cast<float>(height_) * scale));
    if (place) {
        SDL_SetNumberProperty(wish, SDL_PROP_WINDOW_CREATE_X_NUMBER, place->x);
        SDL_SetNumberProperty(wish, SDL_PROP_WINDOW_CREATE_Y_NUMBER, place->y);
    }
    window_ = SDL_CreateWindowWithProperties(wish);
    SDL_DestroyProperties(wish);
    if (window_) context_ = SDL_GL_CreateContext(window_);
    if (!context_) return sdl_error("SplineEditor needs OpenGL 4.5, and this graphics driver did not offer it", "Install the newest driver from the maker of your graphics card.");
    auto gpu = load_gl(reinterpret_cast<GlLookup>(SDL_GL_GetProcAddress));
    if (!gpu) return gpu.error();
    gpu_ = *gpu;
    if (hidden_) SDL_GL_SetSwapInterval(0);
    else if (!SDL_GL_SetSwapInterval(-1)) SDL_GL_SetSwapInterval(1);

    std::optional<Error> settings_error;
    fs::path data_folder = options.data_folder;
    if (!settings) {
        // Start with defaults, and leave the damaged file alone.
        settings_error = settings.error();
        data_folder.clear();
        settings = Settings{};
    }
    if (!options.game.empty()) {
        settings->profiles = {profile_from_folder(options.game)};
        settings->profile = settings->profiles[0].name;
        data_folder.clear();
        // Nobody sees a hidden run, so it must not put maps into the real home folder.
        if (hidden_) settings->profiles[0].home_path = fs::temp_directory_path() / "SplineEditor" / "hidden";
    }
    const std::string layout = settings->layout;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ui_ready_ = true;
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.IniFilename = nullptr; // the layout is part of the settings
    if (!layout.empty()) ImGui::LoadIniSettingsFromMemory(layout.data(), layout.size());
    apply_theme(static_cast<float>(settings->text_size), scale, {settings->high_contrast, settings->safe_colors, settings->calm});
    const char* base = SDL_GetBasePath();
    load_font(path_from_utf8(base ? base : "") / "data");
    ImGui_ImplSDL3_InitForOpenGL(window_, context_);
    ImGui_ImplOpenGL3_Init("#version 450 core");

    jobs_ = std::make_unique<JobSystem>();
    jobs_->set_wake([] {
        // One event is enough for any number of results.
        if (wake_pending.exchange(true)) return;
        SDL_Event event{};
        event.type = wake_event;
        SDL_PushEvent(&event);
    });
    editor_ = std::make_unique<Editor>(*jobs_, data_folder, std::move(*settings));
    editor_->library = options.data_folder;
    if (auto catalogue = Catalogue::load(path_from_utf8(base ? base : "") / "data" / "catalogue" / "entities.json"); catalogue) editor_->set_catalogue(std::move(*catalogue));
    else editor_->report(catalogue.error());
    if (auto scripts = ScriptCatalogue::load(path_from_utf8(base ? base : "") / "data" / "catalogue")) editor_->script.catalogue = std::make_shared<ScriptCatalogue>(std::move(*scripts));
    else editor_->report(scripts.error());
    if (auto lessons = Lessons::load(path_from_utf8(base ? base : "") / "data" / "catalogue", *editor_->script.catalogue)) editor_->lessons = std::make_shared<Lessons>(std::move(*lessons));
    else editor_->report(lessons.error());
    if (settings_error) editor_->report(*settings_error);
    auto renderer = MapRenderer::create();
    if (!renderer) return renderer.error();
    renderer_ = std::move(*renderer);
    materials_ = std::make_unique<Materials>(*jobs_, gpu_.max_anisotropy);
    workbench_ = std::make_unique<Workbench>(*editor_, *renderer_, *materials_, window_, gpu_, path_from_utf8(base ? base : ""));
    editor_->on_scene = [this](const Scene::Changes& changes) {
        if (document_version_ != editor_->document_version) {
            document_version_ = editor_->document_version;
            renderer_->clear();
        }
        renderer_->update(editor_->scene(), changes, editor_->document().content().shaders, *materials_, *jobs_);
        workbench_->views().scene_changed();
    };
    editor_->on_assets = [this] {
        materials_->set_assets(editor_->assets);
        workbench_->browser().assets_changed();
    };
    editor_->find_prefab_files();
    if (editor_->settings.active()) editor_->mount();
    else if (!hidden_) workbench_->setup().open();
    if (!options.map.empty()) editor_->open(options.map);

    tools_name_ = options.tools_name;
    if (hidden_) {
        make_canvas(width_, height_);
    } else {
        workbench_->open_page = [](const fs::path& page) { SDL_OpenURL(url_of_file(page).c_str()); };
        workbench_->world().web = web_get;
        workbench_->world().open_link = [](const char* link) { SDL_OpenURL(link); };
        // Show the window only once it has something in it.
        draw_frame(0, 0.016f);
        SDL_ShowWindow(window_);
        if (place && place->maximized) SDL_MaximizeWindow(window_);
    }
    last_time_ = SDL_GetTicksNS();
    return {};
}

App::~App() {
    attach_.reset(); // before what it works on
    if (jobs_) jobs_->set_wake({});
    // Everything that owns textures goes before the context, and the editor
    // before the jobs that report to it.
    workbench_.reset();
    materials_.reset();
    renderer_.reset();
    editor_.reset();
    jobs_.reset();
    drop_canvas();
    if (ui_ready_) {
        if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplOpenGL3_Shutdown();
        if (ImGui::GetIO().BackendPlatformUserData) ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }
    if (context_) SDL_GL_DestroyContext(context_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

void App::make_canvas(int width, int height) {
    gl::CreateTextures(GL_TEXTURE_2D, 1, &canvas_color_);
    gl::TextureStorage2D(canvas_color_, 1, GL_RGBA8, width, height);
    gl::CreateFramebuffers(1, &canvas_);
    gl::NamedFramebufferTexture(canvas_, GL_COLOR_ATTACHMENT0, canvas_color_, 0);
}

void App::drop_canvas() {
    if (!canvas_) return;
    gl::DeleteFramebuffers(1, &canvas_);
    gl::DeleteTextures(1, &canvas_color_);
    canvas_ = canvas_color_ = 0;
}

Image App::shoot() {
    if (!hidden_) {
        SDL_GetWindowSizeInPixels(window_, &width_, &height_);
        make_canvas(std::max(width_, 1), std::max(height_, 1));
    }
    present_ = false;
    // A panel may need a second frame to find its size.
    for (int i = 0; i < 2; ++i) draw_frame(static_cast<double>(SDL_GetTicksNS()) * 1e-9, 0.001f);
    Image image = picture();
    present_ = true;
    if (!hidden_) drop_canvas();
    redraws_ = std::max(redraws_, 2);
    return image;
}

std::vector<double> App::measure_frames(int count) {
    std::vector<double> out;
    present_ = false;
    for (int i = 0; i < count; ++i) {
        workbench_->views().scene_changed(); // or the views would keep their pictures
        const std::uint64_t start = SDL_GetTicksNS();
        draw_frame(static_cast<double>(start) * 1e-9, 0.001f);
        gl::Finish();
        out.push_back(static_cast<double>(SDL_GetTicksNS() - start) * 1e-6);
    }
    present_ = true;
    redraws_ = std::max(redraws_, 2);
    return out;
}

void App::update_tools() {
    const bool wanted = !tools_name_.empty() || (!hidden_ && editor_->settings.allow_tools);
    if (wanted == tools_wanted_) return;
    tools_wanted_ = wanted;
    attach_.reset();
    workbench_->tools_note.clear();
    if (!wanted) return;
    auto attach = Attach::start(*this, tools_name_.empty() ? mcp::attach_name : tools_name_);
    workbench_->tools_good = static_cast<bool>(attach);
    workbench_->tools_note = attach ? "Ready. Start spline-mcp with --attach." : attach.error().text();
    if (attach) attach_ = std::move(*attach);
}

void App::handle(const SDL_Event& event) {
    if (event.type == wake_event) {
        wake_pending = false;
        redraws_ = std::max(redraws_, 2);
        return;
    }
    ImGui_ImplSDL3_ProcessEvent(&event);
    redraws_ = 3;
    settling_ = true;
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
        if (workbench_->views().flying()) workbench_->views().look(event.motion.xrel, event.motion.yrel);
        break;
    case SDL_EVENT_QUIT: workbench_->request_quit(); break;
    // One event for each file, and then the end.
    case SDL_EVENT_DROP_BEGIN:
        dropped_.clear();
        workbench_->show_drop(true);
        break;
    case SDL_EVENT_DROP_FILE:
        if (event.drop.data) dropped_.push_back(path_from_utf8(event.drop.data));
        break;
    case SDL_EVENT_DROP_COMPLETE:
        workbench_->show_drop(false);
        if (!dropped_.empty()) workbench_->drop_files(std::exchange(dropped_, {}));
        break;
    case SDL_EVENT_WINDOW_MOVED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        if (!hidden_ && event.window.windowID == SDL_GetWindowID(window_)) moved_at_ = SDL_GetTicksNS();
        break;
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        if (!hidden_) apply_theme(static_cast<float>(editor_->settings.text_size), std::max(SDL_GetWindowDisplayScale(window_), 1.0f), {editor_->settings.high_contrast, editor_->settings.safe_colors, editor_->settings.calm});
        break;
    default: break;
    }
}

void App::remember_window(bool last) {
    if (hidden_) return;
    // While somebody drags it, there is an event for each step. The last one counts.
    if (!last && (moved_at_ == 0 || SDL_GetTicksNS() - moved_at_ < 400'000'000)) return;
    moved_at_ = 0;
    read_place(window_, editor_->settings.window);
    if (!last) return editor_->save_settings_soon();
    editor_->settings.layout = ImGui::SaveIniSettingsToMemory();
    editor_->save_settings_now();
}

void App::step() {
    SPLINE_ZONE("App::step");
    const bool minimized = !hidden_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0;
    const bool now = !minimized && (redraws_ > 0 || workbench_->needs_frames() || materials_->waiting());
    SDL_Event event;
    int wait = minimized ? -1 : settling_ ? 500 : ImGui::GetIO().WantTextInput ? 400 : -1;
    double due = editor_->seconds_to_update();
    if (const double play = workbench_->play().seconds_to_update(); play >= 0) due = due < 0 ? play : std::min(due, play);
    const int until_work = due < 0 ? -1 : static_cast<int>(std::min(due, 3600.0) * 1000) + 10;
    const bool for_work = until_work >= 0 && (wait < 0 || until_work < wait);
    if (for_work) wait = until_work;
    bool any = now ? SDL_PollEvent(&event) : SDL_WaitEventTimeout(&event, wait);
    if (!now && !any && !for_work) {
        settling_ = false;
        redraws_ = 1; // the pause is over: tooltips and the text cursor
    }
    for (; any; any = SDL_PollEvent(&event)) handle(event);
    jobs_->run_main_queue();
    if (materials_->upload(4)) {
        workbench_->views().materials_changed();
        redraws_ = std::max(redraws_, 1);
    }
    editor_->update();
    update_tools();
    if (const std::uint64_t seen = workbench_->play().version; workbench_->play().update(), seen != workbench_->play().version) redraws_ = 2;
    if (workbench_->quitting()) remember_window(true), stop_ = true;
    else remember_window(false);
    if (minimized || (redraws_ <= 0 && !workbench_->needs_frames())) return;
    --redraws_;
    const std::uint64_t time = SDL_GetTicksNS();
    const float passed = std::clamp(static_cast<float>(time - last_time_) * 1e-9f, 0.0005f, 0.25f);
    last_time_ = time;
    draw_frame(static_cast<double>(time) * 1e-9, passed);
}

void App::draw_frame(double seconds, float seconds_passed) {
    SPLINE_ZONE("App::draw_frame");
    ImGuiIO& io = ImGui::GetIO();
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    if (hidden_) {
        io.DisplaySize = {static_cast<float>(width_), static_cast<float>(height_)};
        io.DisplayFramebufferScale = {1, 1};
    }
    io.DeltaTime = seconds_passed;
    renderer_->begin_frame();
    ImGui::NewFrame();
    workbench_->draw(seconds, seconds_passed);
    ImGui::Render();
    renderer_->end_frame();

    gl::BindFramebuffer(GL_FRAMEBUFFER, canvas_);
    int w = width_, h = height_;
    if (!hidden_) SDL_GetWindowSizeInPixels(window_, &w, &h);
    gl::Viewport(0, 0, w, h);
    const float black[4] = {0, 0, 0, 1};
    if (canvas_) gl::ClearNamedFramebufferfv(canvas_, GL_COLOR, 0, black);
    else gl::ClearNamedFramebufferfv(0, GL_COLOR, 0, black);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (!hidden_ && present_) SDL_GL_SwapWindow(window_);
    if (io.WantSaveIniSettings) {
        io.WantSaveIniSettings = false;
        editor_->settings.layout = ImGui::SaveIniSettingsToMemory();
        editor_->save_settings_soon();
    }
    std::string title = editor_->title() + (editor_->modified() ? " *" : "") + " - SplineEditor";
    if (title != title_) {
        title_ = std::move(title);
        SDL_SetWindowTitle(window_, title_.c_str());
    }
}

bool App::settle(double seconds) {
    const std::uint64_t end = SDL_GetTicksNS() + static_cast<std::uint64_t>(seconds * 1e9);
    int quiet = 0;
    while (SDL_GetTicksNS() < end) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) handle(event);
        jobs_->run_main_queue();
        if (materials_->upload(50)) workbench_->views().materials_changed();
        editor_->update();
        update_tools();
        draw_frame(static_cast<double>(SDL_GetTicksNS()) * 1e-9, 0.016f);
        workbench_->play().update();
        const bool busy = editor_->busy() || workbench_->play().busy() || workbench_->release().busy() || materials_->busy() || workbench_->browser().searching() || workbench_->browser().loading();
        quiet = busy ? 0 : quiet + 1;
        if (quiet > 5) return true;
        if (busy) SDL_Delay(5);
    }
    return false;
}

Image App::picture() const {
    Image image;
    image.width = width_;
    image.height = height_;
    const std::size_t row = static_cast<std::size_t>(width_) * 4;
    std::vector<std::uint8_t> flipped(row * static_cast<std::size_t>(height_));
    gl::BindFramebuffer(GL_READ_FRAMEBUFFER, canvas_);
    gl::PixelStorei(GL_PACK_ALIGNMENT, 1);
    gl::ReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, flipped.data());
    gl::BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    for (std::size_t y = static_cast<std::size_t>(height_); y-- > 0;) image.rgba.insert(image.rgba.end(), flipped.begin() + static_cast<std::ptrdiff_t>(y * row), flipped.begin() + static_cast<std::ptrdiff_t>((y + 1) * row));
    for (std::size_t i = 3; i < image.rgba.size(); i += 4) image.rgba[i] = 255;
    return image;
}

std::uint32_t App::window_id() const { return SDL_GetWindowID(window_); }

double App::pixel_scale() const {
    int w = 0, h = 0, pixels = 0;
    SDL_GetWindowSize(window_, &w, &h);
    SDL_GetWindowSizeInPixels(window_, &pixels, &h);
    return hidden_ || w <= 0 ? 1 : static_cast<double>(pixels) / w;
}

void App::run() {
    while (!stop_) step();
}

} // namespace spline
