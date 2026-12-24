#pragma once
// Lets spline-mcp --attach work in the open editor. Each connection has a
// thread of its own. What touches the map or the window runs on the main thread.
#include "core/local_socket.h"
#include "mcp/transport.h"

#include <atomic>
#include <condition_variable>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace spline {

class App;

class Attach final : public mcp::EditorLink {
public:
    using json = mcp::json;
    static Result<std::unique_ptr<Attach>> start(App& app, const std::string& name);
    ~Attach() override; // on the main thread

    Status on_main(const std::function<void()>& function) override;
    MapDocument& document() override;
    std::filesystem::path path() const override;
    std::optional<FileStamp> stamp() const override;
    std::uint64_t version() const override;
    void before_change() override;
    void after_change() override;
    void saved(const std::filesystem::path& path, const FileStamp& stamp, std::uint64_t state, std::uint64_t version) override;
    Status open(const std::filesystem::path& path) override;
    bool busy() const override;
    mcp::ScriptState script() const override;
    Status edit_script(const std::string& label, Graph graph) override;
    void script_saved(const FileStamp& stamp, std::uint64_t state, std::uint64_t version) override;
    mcp::BotState bots() const override;
    Status edit_bots(const std::string& label, BotData data) override;
    void bots_saved(OpenedBots now, std::uint64_t state, std::uint64_t version) override;
    UndoStack& history(mcp::Part part) override;
    void step(bool undo, mcp::Part part) override;
    json state() const override;
    json actions() const override;
    Status invoke(const std::string& id) override;
    Result<Image> picture(const mcp::Shot& shot) override;
    std::vector<double> frame_times(int count) override;
    bool may_launch() const override;

private:
    explicit Attach(App& app) : app_(app) {}
    struct Client {
        std::unique_ptr<LocalConnection> connection;
        std::thread thread;
        std::atomic<bool> done{false};
    };
    void accept_clients();
    void work(Client& client);

    App& app_;
    std::unique_ptr<LocalServer> server_;
    std::thread listener_;
    std::mutex mutex_; // for the clients
    std::list<Client> clients_;

    // Shared with functions that wait for the main thread and may outlive us.
    struct Gate {
        std::mutex mutex;
        std::condition_variable changed;
        bool closed = false;
    };
    std::shared_ptr<Gate> gate_ = std::make_shared<Gate>();
};

} // namespace spline
