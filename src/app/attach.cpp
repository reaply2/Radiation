#include "app/attach.h"

#include "map/solid.h"
#include "app/app.h"
#include "core/log.h"
#include "core/platform.h"

#include <algorithm>

namespace fs = std::filesystem;

namespace spline {
namespace {

constexpr std::size_t max_clients = 8;

} // namespace

Result<std::unique_ptr<Attach>> Attach::start(App& app, const std::string& name) {
    auto server = listen_locally(name);
    if (!server) return server.error();
    std::unique_ptr<Attach> attach(new Attach(app));
    attach->server_ = std::move(*server);
    attach->listener_ = std::thread([a = attach.get()] { a->accept_clients(); });
    return attach;
}

Attach::~Attach() {
    {
        // Whoever waits for this thread gives up, so that all threads can end.
        const std::lock_guard lock(gate_->mutex);
        gate_->closed = true;
        gate_->changed.notify_all();
    }
    server_->stop();
    listener_.join();
    {
        const std::lock_guard lock(mutex_);
        for (Client& client : clients_) {
            if (client.connection) client.connection->close();
        }
    }
    for (Client& client : clients_) client.thread.join();
}

void Attach::accept_clients() {
    while (auto connection = server_->accept()) {
        const std::lock_guard lock(mutex_);
        for (auto it = clients_.begin(); it != clients_.end();) {
            if (!it->done) {
                ++it;
                continue;
            }
            it->thread.join();
            it = clients_.erase(it);
        }
        if (clients_.size() >= max_clients) continue; // which closes it
        Client& client = clients_.emplace_back();
        client.connection = std::move(connection);
        client.thread = std::thread([this, &client] {
            work(client);
            const std::lock_guard done(mutex_);
            client.connection.reset(); // the other side can still read what is on the way
            client.done = true;
        });
    }
}

void Attach::work(Client& client) {
    LocalConnection& connection = *client.connection;
    // The first line says which folders the client may use.
    std::string first;
    char c = 0;
    while (first.size() < (1 << 20) && connection.read(&c, 1) == 1 && c != '\n') first += c;
    const auto refuse = [&](const std::string& why) { connection.write(mcp::parse_error(why) + "\n"); };
    if (c != '\n') return;
    auto config = mcp::read_hello(first);
    if (!config) return refuse(config.error().text());
    config->editor = this;
    config->program_folder = executable_path().parent_path();
    if (!on_main([&] { config->profiles = app_.editor().settings.profiles; })) return;
    auto workspace = mcp::Workspace::open(std::move(*config));
    if (!workspace) return refuse(workspace.error().text());
    static_cast<void>(on_main([&] { app_.editor().report(Severity::info, "An AI assistant connected."); }));
    {
        mcp::Server server(**workspace);
        bool ended = false;
        const auto read = [&](char* buffer, unsigned size) -> long {
            if (ended) return 0;
            long count = connection.read(buffer, size);
            // spline-mcp sends this when its own input ends. A pipe has no other way to say so.
            if (count > 0 && buffer[count - 1] == mcp::end_of_input) ended = true, --count;
            return count;
        };
        mcp::serve(server, read, [&](std::string_view text) { return connection.write(text); });
        workspace->reset(); // stops its jobs
    }
    static_cast<void>(on_main([&] { app_.editor().report(Severity::info, "The AI assistant disconnected."); }));
}

Status Attach::on_main(const std::function<void()>& function) {
    struct Call {
        bool started = false, given_up = false, done = false;
        std::exception_ptr failure;
    };
    const auto call = std::make_shared<Call>();
    const Error closed{ErrorCode::cancelled, "the editor is closing the connection.", "", ""};
    {
        const std::lock_guard lock(gate_->mutex);
        if (gate_->closed) return closed;
    }
    app_.editor().jobs.post_to_main([call, gate = gate_, &function] {
        {
            const std::lock_guard lock(gate->mutex);
            if (call->given_up || gate->closed) return; // then the function may be gone
            call->started = true;
        }
        try {
            function();
        } catch (...) {
            call->failure = std::current_exception();
        }
        const std::lock_guard lock(gate->mutex);
        call->done = true;
        gate->changed.notify_all();
    });
    std::unique_lock lock(gate_->mutex);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!call->done) {
        if (!call->started && gate_->closed) {
            call->given_up = true;
            return closed;
        }
        if (call->started) {
            gate_->changed.wait(lock);
        } else if (gate_->changed.wait_until(lock, end) == std::cv_status::timeout && !call->started) {
            call->given_up = true;
            return Error{ErrorCode::io, "the editor did not answer in time. It may be showing a dialog of the system.", "", "Try again."};
        }
    }
    lock.unlock();
    if (call->failure) std::rethrow_exception(call->failure);
    return {};
}

MapDocument& Attach::document() { return app_.editor().document(); }
fs::path Attach::path() const { return app_.editor().path(); }
std::optional<FileStamp> Attach::stamp() const { return app_.editor().stamp(); }
std::uint64_t Attach::version() const { return app_.editor().document_version; }
void Attach::before_change() { app_.workbench().views().tools().stop_drag(); }
void Attach::after_change() { app_.editor().changed_outside(); }

void Attach::saved(const fs::path& path, const FileStamp& stamp, std::uint64_t state, std::uint64_t version) {
    if (version == app_.editor().document_version) app_.editor().saved_outside(path, stamp, state);
}

Status Attach::open(const fs::path& path) {
    if (app_.editor().modified()) return Error{ErrorCode::conflict, "the map in the editor has changes that are not saved.", path_to_utf8(app_.editor().path()), "Save it with save_map and document_id \"editor\", or ask the user."};
    app_.editor().open(path);
    return {};
}

bool Attach::busy() const { return app_.editor().loading() || app_.editor().saving(); }

mcp::ScriptState Attach::script() const {
    const ScriptSession& s = app_.editor().script;
    return {s.catalogue, s.check_with(nullptr), s.graph(), s.stamp(), s.document().history().state(), s.modified()};
}

Status Attach::edit_script(const std::string& label, Graph graph) {
    ScriptSession& s = app_.editor().script;
    const Status done = s.document().edit(label, [&](Graph& g) -> Status {
        graph.next_id = std::max(graph.next_id, g.next_id); // ids are never used again
        g = std::move(graph);
        return {};
    });
    s.changed();
    return done;
}

void Attach::script_saved(const FileStamp& stamp, std::uint64_t state, std::uint64_t version) {
    if (version == app_.editor().document_version) app_.editor().script.saved(stamp, state);
}

mcp::BotState Attach::bots() const {
    const BotSession& b = app_.editor().bots;
    const AssetsPtr files = app_.editor().assets;
    return {b.data(), b.opened(), files ? surfaces_of({files, &files->shaders}) : SurfaceLookup(),
            b.document().history().state(), b.modified(),
            files ? std::function<void(MapContent&)>([files](MapContent& map) { add_solids(map, *files->vfs, files->shaders); }) : nullptr};
}

Status Attach::edit_bots(const std::string& label, BotData data) {
    BotSession& b = app_.editor().bots;
    b.document().drop_preview();
    const Status done = b.document().edit(label, [&](BotData& d) -> Status {
        d = std::move(data);
        return {};
    });
    b.changed();
    return done;
}

void Attach::bots_saved(OpenedBots now, std::uint64_t state, std::uint64_t version) {
    if (version == app_.editor().document_version) app_.editor().bots.saved(std::move(now), state);
}

UndoStack& Attach::history(mcp::Part part) {
    Editor& e = app_.editor();
    return part == mcp::Part::script ? e.script.document().history() : part == mcp::Part::bots ? e.bots.document().history() : e.document().history();
}

void Attach::step(bool undo, mcp::Part part) {
    Editor& e = app_.editor();
    if (part == mcp::Part::bots) undo ? e.bots.undo() : e.bots.redo();
    else if (part == mcp::Part::script) undo ? e.undo_script() : e.redo_script();
    else undo ? e.undo() : e.redo();
}

mcp::json Attach::state() const {
    const Editor& editor = app_.editor();
    const Camera& camera = app_.workbench().views().camera();
    json selection = json::array();
    for (const ObjectId id : editor.selection()) {
        if (selection.size() < 1000) selection.push_back(id);
    }
    return {{"selection", selection},
            {"selected", editor.selection().size()},
            {"camera", {{"place", {camera.position.x, camera.position.y, camera.position.z}}, {"yaw", camera.yaw}, {"pitch", camera.pitch}}},
            {"view_mode", editor.settings.view_mode},
            {"grid", editor.settings.grid_size},
            {"profile", editor.settings.active() ? editor.settings.active()->name : ""},
            {"compiling", app_.workbench().play().busy()},
            {"game_running", app_.workbench().play().game_running()}};
}

mcp::json Attach::actions() const {
    json out = json::array();
    for (const Action& a : app_.workbench().actions().all()) {
        json item{{"id", a.id}, {"name", a.name}, {"help", a.help}, {"keys", key_text(a.keys)}, {"enabled", !a.enabled || a.enabled()}};
        if (a.checked) item["on"] = a.checked();
        out.push_back(std::move(item));
    }
    return out;
}

Status Attach::invoke(const std::string& id) {
    const Action* action = app_.workbench().actions().find(id);
    if (!action) return Error{ErrorCode::not_found, "the editor has no command with this id.", id, "Call list_editor_actions."};
    if (action->enabled && !action->enabled()) return Error{ErrorCode::invalid_argument, "\"" + action->name + "\" cannot be used now.", id, "It may need a selection."};
    if ((id == "play.play" || id == "play.here") && !may_launch()) return Error{ErrorCode::access_denied, "starting the game is turned off.", id, "Ask the user to turn on \"and may start the game\" in Edit, Preferences."};
    // The clipboard belongs to the user.
    if (id == "edit.cut" || id == "edit.copy" || id == "edit.paste") return Error{ErrorCode::access_denied, "tools cannot use the clipboard.", id, "Use edit.duplicate, or the duplicate edit of apply_edits."};
    before_change();
    app_.workbench().actions().run(id);
    return {};
}

Result<Image> Attach::picture(const mcp::Shot& shot) {
    Viewports& views = app_.workbench().views();
    const Camera before = views.camera();
    if (shot.from) {
        views.camera().position = *shot.from;
        views.camera().yaw = shot.yaw;
        views.camera().pitch = std::clamp(shot.pitch, -89.0, 89.0);
    }
    Image image = app_.shoot();
    views.camera() = before;
    if (!shot.map_only) return image;
    // The 3D view is a part of the window.
    const double scale = app_.pixel_scale();
    const auto pixels = [&](float value, int most) { return std::clamp(static_cast<int>(static_cast<double>(value) * scale), 0, most); };
    const int x0 = pixels(views.middle().x - views.size().x / 2, image.width), x1 = pixels(views.middle().x + views.size().x / 2, image.width);
    const int y0 = pixels(views.middle().y - views.size().y / 2, image.height), y1 = pixels(views.middle().y + views.size().y / 2, image.height);
    if (x1 <= x0 || y1 <= y0) return Error{ErrorCode::unsupported, "the map is not shown now.", "", "Use area \"window\"."};
    Image part;
    part.width = x1 - x0;
    part.height = y1 - y0;
    for (int y = y0; y < y1; ++y) {
        const auto row = image.rgba.begin() + (static_cast<std::ptrdiff_t>(y) * image.width + x0) * 4;
        part.rgba.insert(part.rgba.end(), row, row + static_cast<std::ptrdiff_t>(part.width) * 4);
    }
    return part;
}

std::vector<double> Attach::frame_times(int count) { return app_.measure_frames(count); }
bool Attach::may_launch() const { return app_.editor().settings.tools_launch; }

} // namespace spline
