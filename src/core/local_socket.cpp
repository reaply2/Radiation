#include "core/local_socket.h"

#include "core/platform.h"

#include <atomic>
#include <cstdlib>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
// after windows.h
#include <sddl.h>
#else
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace spline {
namespace {

Error nobody() { return {ErrorCode::not_found, "no SplineEditor is waiting for a connection.", "", "Start SplineEditor, and turn on Edit, Preferences, \"AI assistants may connect\"."}; }
Error taken() { return {ErrorCode::conflict, "another SplineEditor already waits for connections.", "", "Close it, or turn the connection off there."}; }

#if defined(_WIN32)

struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h = nullptr) : value(h == INVALID_HANDLE_VALUE ? nullptr : h) {}
    ~Handle() {
        if (value) CloseHandle(value);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

// The security id of the user that a program runs as, as text.
std::string user_of(HANDLE process) {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &raw)) return {};
    const Handle token(raw);
    alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size = 0;
    if (!GetTokenInformation(token.value, TokenUser, buffer, sizeof buffer, &size)) return {};
    LPSTR text = nullptr;
    if (!ConvertSidToStringSidA(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &text)) return {};
    std::string out = text;
    LocalFree(text);
    return out;
}

std::wstring pipe_name(const std::string& name) { return path_from_utf8("\\\\.\\pipe\\" + name + "-" + user_of(GetCurrentProcess())).wstring(); }

class PipeConnection final : public LocalConnection {
public:
    explicit PipeConnection(HANDLE pipe) : pipe_(pipe), stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)), read_(CreateEventW(nullptr, TRUE, FALSE, nullptr)), write_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

    long read(char* buffer, unsigned size) override {
        DWORD count = 0;
        return transfer(read_.value, count, [&](OVERLAPPED* o) { return ReadFile(pipe_.value, buffer, size, nullptr, o); }) ? static_cast<long>(count) : 0;
    }
    bool write(std::string_view data) override {
        while (!data.empty()) {
            DWORD count = 0;
            const DWORD size = static_cast<DWORD>(data.size() < 65536 ? data.size() : 65536);
            if (!transfer(write_.value, count, [&](OVERLAPPED* o) { return WriteFile(pipe_.value, data.data(), size, nullptr, o); }) || count == 0) return false;
            data.remove_prefix(count);
        }
        return true;
    }
    void close() override { SetEvent(stop_.value); }

private:
    template <class Start> bool transfer(HANDLE event, DWORD& count, Start start) {
        OVERLAPPED o{};
        o.hEvent = event;
        ResetEvent(event);
        if (!start(&o) && GetLastError() != ERROR_IO_PENDING) return false;
        const HANDLE events[] = {stop_.value, event};
        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) CancelIoEx(pipe_.value, &o);
        return GetOverlappedResult(pipe_.value, &o, &count, TRUE) && WaitForSingleObject(stop_.value, 0) != WAIT_OBJECT_0;
    }
    Handle pipe_, stop_, read_, write_;
};

class PipeServer final : public LocalServer {
public:
    explicit PipeServer(std::wstring name) : name_(std::move(name)), stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)), ready_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~PipeServer() override {
        if (next_) CloseHandle(next_);
    }

    // The next end of the pipe, for one more program.
    bool prepare(bool first) {
        // Full access for this user, and for nobody else.
        const std::string rule = "D:P(A;;GA;;;" + user_of(GetCurrentProcess()) + ")";
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(rule.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) return false;
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
        const HANDLE pipe = CreateNamedPipeW(name_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0), PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, PIPE_UNLIMITED_INSTANCES,
                                             1 << 16, 1 << 16, 0, &security);
        const DWORD error = GetLastError();
        LocalFree(descriptor);
        SetLastError(error);
        if (pipe == INVALID_HANDLE_VALUE) return false;
        next_ = pipe;
        return true;
    }
    std::unique_ptr<LocalConnection> accept() override {
        for (;;) {
            if (!next_ && !prepare(false)) return nullptr;
            OVERLAPPED o{};
            o.hEvent = ready_.value;
            ResetEvent(ready_.value);
            bool connected = ConnectNamedPipe(next_, &o) != 0;
            if (const DWORD error = GetLastError(); !connected && error == ERROR_PIPE_CONNECTED) {
                connected = true;
            } else if (!connected && error == ERROR_IO_PENDING) {
                const HANDLE events[] = {stop_.value, ready_.value};
                const bool stopped = WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1;
                if (stopped) CancelIoEx(next_, &o);
                DWORD unused = 0;
                connected = GetOverlappedResult(next_, &o, &unused, TRUE) != 0;
                if (stopped) return nullptr;
            }
            if (WaitForSingleObject(stop_.value, 0) == WAIT_OBJECT_0) return nullptr;
            const HANDLE pipe = std::exchange(next_, nullptr);
            // There must always be an end, or a program that comes now finds nothing.
            static_cast<void>(prepare(false));
            if (connected) return std::make_unique<PipeConnection>(pipe);
            CloseHandle(pipe);
            Sleep(10);
        }
    }
    void stop() override { SetEvent(stop_.value); }

private:
    const std::wstring name_;
    HANDLE next_ = nullptr;
    Handle stop_, ready_;
};

#else

std::string last_error() { return std::strerror(errno); }

// The socket file sits in a folder that only this user can enter.
Result<std::string> socket_path(const std::string& name) {
    const char* run = std::getenv("XDG_RUNTIME_DIR");
    const std::string folder = run && *run == '/' ? std::string(run) + "/SplineEditor" : "/tmp/SplineEditor-" + std::to_string(getuid());
    if (mkdir(folder.c_str(), 0700) != 0 && errno != EEXIST) return Error{ErrorCode::io, "the folder for the connection cannot be made: " + last_error() + ".", folder, ""};
    struct stat info {};
    if (lstat(folder.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != getuid() || (info.st_mode & 077) != 0) {
        return Error{ErrorCode::access_denied, "the folder for the connection belongs to someone else, or others can enter it.", folder, "Remove it."};
    }
    const std::string path = folder + "/" + name;
    if (path.size() >= sizeof(sockaddr_un::sun_path)) return Error{ErrorCode::too_large, "the path of the connection is too long.", path, ""};
    return path;
}

sockaddr_un address_of(const std::string& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    path.copy(address.sun_path, sizeof address.sun_path - 1);
    return address;
}

bool same_user(int socket) {
#if defined(SO_PEERCRED)
    ucred other{};
    socklen_t size = sizeof other;
    return getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &other, &size) == 0 && other.uid == getuid();
#else
    return true; // the folder already keeps others out
#endif
}

class SocketConnection final : public LocalConnection {
public:
    explicit SocketConnection(int socket) : socket_(socket) {}
    ~SocketConnection() override { ::close(socket_); }
    long read(char* buffer, unsigned size) override {
        for (;;) {
            const auto count = recv(socket_, buffer, size, 0);
            if (count >= 0) return static_cast<long>(count);
            if (errno != EINTR) return 0;
        }
    }
    bool write(std::string_view data) override {
        while (!data.empty()) {
            const auto count = send(socket_, data.data(), data.size(), MSG_NOSIGNAL);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            data.remove_prefix(static_cast<std::size_t>(count));
        }
        return true;
    }
    void close() override { shutdown(socket_, SHUT_RDWR); }

private:
    const int socket_;
};

class SocketServer final : public LocalServer {
public:
    SocketServer(int socket, int lock, std::string path) : socket_(socket), lock_(lock), path_(std::move(path)) {}
    ~SocketServer() override {
        unlink(path_.c_str());
        ::close(socket_);
        ::close(lock_);
    }
    std::unique_ptr<LocalConnection> accept() override {
        while (!stop_) {
            pollfd wait{socket_, POLLIN, 0};
            if (poll(&wait, 1, 200) <= 0) continue;
            const int other = accept4(socket_, nullptr, nullptr, SOCK_CLOEXEC);
            if (other < 0) continue;
            if (same_user(other)) return std::make_unique<SocketConnection>(other);
            ::close(other);
        }
        return nullptr;
    }
    void stop() override { stop_ = true; }

private:
    const int socket_, lock_;
    const std::string path_;
    std::atomic<bool> stop_{false};
};

#endif

} // namespace

#if defined(_WIN32)

Result<std::unique_ptr<LocalServer>> listen_locally(const std::string& name) {
    auto server = std::make_unique<PipeServer>(pipe_name(name));
    if (!server->prepare(true)) {
        const DWORD error = GetLastError();
        if (error == ERROR_ACCESS_DENIED || error == ERROR_PIPE_BUSY) return taken();
        return Error{ErrorCode::io, "the connection for AI assistants cannot be opened (Windows error " + std::to_string(error) + ").", "", ""};
    }
    return std::unique_ptr<LocalServer>(std::move(server));
}

Result<std::unique_ptr<LocalConnection>> connect_locally(const std::string& name) {
    const std::wstring path = pipe_name(name);
    for (int i = 0; i < 20; ++i) {
        // The other side may ask who we are, but not act as us.
        const HANDLE pipe = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) {
            // Someone else could have taken the name first.
            ULONG id = 0;
            const Handle owner(GetNamedPipeServerProcessId(pipe, &id) ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id) : nullptr);
            if (!owner.value || user_of(owner.value) != user_of(GetCurrentProcess())) {
                CloseHandle(pipe);
                return Error{ErrorCode::access_denied, "the program that answers belongs to another user.", "", ""};
            }
            return std::unique_ptr<LocalConnection>(std::make_unique<PipeConnection>(pipe));
        }
        if (GetLastError() != ERROR_PIPE_BUSY) return nobody();
        WaitNamedPipeW(path.c_str(), 200);
    }
    return nobody();
}

#else

Result<std::unique_ptr<LocalServer>> listen_locally(const std::string& name) {
    const auto path = socket_path(name);
    if (!path) return path.error();
    // The lock tells a running editor from a file that a crash left behind.
    const int lock = ::open((*path + ".lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lock < 0) return Error{ErrorCode::io, "the connection for AI assistants cannot be opened: " + last_error() + ".", *path, ""};
    if (flock(lock, LOCK_EX | LOCK_NB) != 0) {
        ::close(lock);
        return taken();
    }
    unlink(path->c_str());
    const int socket = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const sockaddr_un address = address_of(*path);
    if (socket < 0 || bind(socket, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 || chmod(path->c_str(), 0600) != 0 || ::listen(socket, 8) != 0) {
        const std::string why = last_error();
        if (socket >= 0) ::close(socket);
        ::close(lock);
        return Error{ErrorCode::io, "the connection for AI assistants cannot be opened: " + why + ".", *path, ""};
    }
    return std::unique_ptr<LocalServer>(std::make_unique<SocketServer>(socket, lock, *path));
}

Result<std::unique_ptr<LocalConnection>> connect_locally(const std::string& name) {
    const auto path = socket_path(name);
    if (!path) return path.error();
    const int socket = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    const sockaddr_un address = address_of(*path);
    if (socket < 0 || connect(socket, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 || !same_user(socket)) {
        if (socket >= 0) ::close(socket);
        return nobody();
    }
    return std::unique_ptr<LocalConnection>(std::make_unique<SocketConnection>(socket));
}

#endif

} // namespace spline
