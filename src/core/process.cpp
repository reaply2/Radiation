#include "core/process.h"

#include "core/platform.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif
#endif

namespace fs = std::filesystem;

namespace spline {
namespace {

Error not_started(const ProcessOptions& options, const std::string& why) {
    return {ErrorCode::io, "the program could not be started: " + why, path_to_utf8(options.program), "Check the path of the program in the game settings."};
}

Status check(const ProcessOptions& options) {
    std::error_code ec;
    if (options.program.empty() || !fs::is_regular_file(options.program, ec)) return not_started(options, "there is no such file.");
    for (const std::string& argument : options.arguments) {
        if (argument.find('\0') != std::string::npos) return not_started(options, "an argument has a zero in it.");
    }
    return {};
}

#if defined(_WIN32)

std::wstring wide(std::string_view text) { return path_from_utf8(text).wstring(); }

// The opposite of what CommandLineToArgvW does.
void add_quoted(std::wstring& line, const std::wstring& argument) {
    if (!line.empty()) line += L' ';
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        line += argument;
        return;
    }
    line += L'"';
    std::size_t slashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        line.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        line += c;
    }
    line.append(slashes * 2, L'\\');
    line += L'"';
}

std::string windows_error() {
    const DWORD code = GetLastError();
    wchar_t text[512];
    const DWORD size = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, text, 512, nullptr);
    std::string out = path_to_utf8(fs::path(std::wstring(text, size)));
    while (!out.empty() && static_cast<unsigned char>(out.back()) <= ' ') out.pop_back();
    return out.empty() ? "error " + std::to_string(code) + "." : out;
}

struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    explicit Handle(HANDLE h) : value(h) {}
    ~Handle() { close(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void close() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

// `output` is inherited as stdout and stderr when given, and nothing else is.
Status create(const ProcessOptions& options, HANDLE output, DWORD flags, PROCESS_INFORMATION& info) {
    if (auto status = check(options); !status) return status;
    std::wstring line;
    add_quoted(line, options.program.wstring());
    for (const std::string& argument : options.arguments) {
        // path_from_utf8 only changes the encoding.
        add_quoted(line, wide(argument));
    }
    if (line.size() > 32000) return not_started(options, "the command is too long.");
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof start;
    std::vector<char> list;
    if (output) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        list.resize(size);
        start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list.data());
        if (!InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &size)) return not_started(options, windows_error());
        if (!UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &output, sizeof output, nullptr, nullptr)) return not_started(options, windows_error());
        start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        start.StartupInfo.hStdOutput = start.StartupInfo.hStdError = output;
    }
    if (options.hidden) flags |= CREATE_NO_WINDOW;
    if (options.background) flags |= BELOW_NORMAL_PRIORITY_CLASS;
    const std::wstring folder = (options.folder.empty() ? options.program.parent_path() : options.folder).wstring();
    const BOOL made = CreateProcessW(options.program.c_str(), line.data(), nullptr, nullptr, output != nullptr, flags | (output ? EXTENDED_STARTUPINFO_PRESENT : 0u), nullptr,
                                     folder.empty() ? nullptr : folder.c_str(), &start.StartupInfo, &info);
    const std::string why = made ? "" : windows_error();
    if (start.lpAttributeList) DeleteProcThreadAttributeList(start.lpAttributeList);
    if (!made) return not_started(options, why);
    return {};
}

#else

// Between fork and exec only calls that are safe in a signal handler may run,
// so everything is prepared before.
Result<pid_t> create(const ProcessOptions& options, int output, bool with_parent) {
    if (auto status = check(options); !status) return status.error();
    const std::string program = options.program.string();
    const std::string folder = (options.folder.empty() ? options.program.parent_path() : options.folder).string();
    std::vector<char*> arguments{const_cast<char*>(program.c_str())};
    for (const std::string& argument : options.arguments) arguments.push_back(const_cast<char*>(argument.c_str()));
    arguments.push_back(nullptr);
    int report[2];
    if (pipe(report) != 0) return not_started(options, std::strerror(errno));
    fcntl(report[1], F_SETFD, FD_CLOEXEC);
    fcntl(report[0], F_SETFD, FD_CLOEXEC);
    const pid_t parent = getpid();
    const pid_t child = fork();
    if (child == 0) {
        setpgid(0, 0); // so that it can be stopped with everything it starts
#if defined(__linux__)
        if (with_parent) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            if (getppid() != parent) _exit(127);
        }
#else
        static_cast<void>(with_parent), static_cast<void>(parent);
#endif
        const int nothing = open("/dev/null", O_RDWR);
        dup2(nothing, 0);
        dup2(output >= 0 ? output : nothing, 1);
        dup2(output >= 0 ? output : nothing, 2);
        if (options.background) setpriority(PRIO_PROCESS, 0, 10);
        if (folder.empty() || chdir(folder.c_str()) == 0) execv(program.c_str(), arguments.data());
        const int code = errno;
        [[maybe_unused]] const auto sent = write(report[1], &code, sizeof code);
        _exit(127);
    }
    const int fork_error = errno;
    close(report[1]);
    int code = 0;
    if (child < 0) code = fork_error;
    else {
        ssize_t got = 0;
        while ((got = read(report[0], &code, sizeof code)) < 0 && errno == EINTR) {}
        if (got != sizeof code) code = 0;
    }
    close(report[0]);
    if (code != 0) {
        if (child > 0) waitpid(child, nullptr, 0);
        return not_started(options, std::strerror(code));
    }
    return child;
}

int code_of(int status) { return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status); }

#endif

} // namespace

std::string shown_command(const ProcessOptions& options) {
    const auto quoted = [](const std::string& text) { return text.empty() || text.find_first_of(" \t\"") != std::string::npos ? "\"" + text + "\"" : text; };
    std::string out = quoted(path_to_utf8(options.program));
    for (const std::string& argument : options.arguments) out += " " + quoted(argument);
    return out;
}

#if defined(_WIN32)

Result<int> run_process(const ProcessOptions& options, const std::function<void(std::string_view)>& output, const std::function<bool()>& stop) {
    Handle read, write, group(CreateJobObjectW(nullptr, nullptr));
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    if (!CreatePipe(&read.value, &write.value, &inherit, 1 << 16)) return not_started(options, windows_error());
    SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0);
    // Windows stops everything in the group when its last handle closes, also after a crash.
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!group.value || !SetInformationJobObject(group.value, JobObjectExtendedLimitInformation, &limits, sizeof limits)) return not_started(options, windows_error());
    PROCESS_INFORMATION info{};
    if (auto status = create(options, write.value, CREATE_SUSPENDED, info); !status) return status.error();
    const Handle process(info.hProcess), thread(info.hThread);
    if (!AssignProcessToJobObject(group.value, process.value)) {
        const std::string why = windows_error();
        TerminateProcess(process.value, 1);
        return not_started(options, why);
    }
    ResumeThread(thread.value);
    write.close();
    std::array<char, 1 << 14> buffer;
    for (;;) {
        if (stop && stop()) {
            TerminateJobObject(group.value, 1);
            WaitForSingleObject(process.value, 5000);
            return Error{ErrorCode::cancelled, "stopped.", path_to_utf8(options.program.filename()), ""};
        }
        DWORD waiting = 0;
        const bool open = PeekNamedPipe(read.value, nullptr, 0, nullptr, &waiting, nullptr) != 0;
        if (open && waiting > 0) {
            DWORD got = 0;
            if (ReadFile(read.value, buffer.data(), std::min<DWORD>(waiting, static_cast<DWORD>(buffer.size())), &got, nullptr) && got > 0 && output) output({buffer.data(), got});
            continue;
        }
        if (WaitForSingleObject(process.value, open ? 15 : 50) == WAIT_OBJECT_0) {
            // It may have written something between the look and its end.
            if (!open || !PeekNamedPipe(read.value, nullptr, 0, nullptr, &waiting, nullptr) || waiting == 0) break;
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(process.value, &code);
    return static_cast<int>(code);
}

Result<std::unique_ptr<Process>> Process::start(const ProcessOptions& options) {
    PROCESS_INFORMATION info{};
    if (auto status = create(options, nullptr, 0, info); !status) return status.error();
    CloseHandle(info.hThread);
    std::unique_ptr<Process> process(new Process);
    process->handle_ = reinterpret_cast<std::intptr_t>(info.hProcess);
    process->id_ = info.dwProcessId;
    return process;
}

Process::~Process() { CloseHandle(reinterpret_cast<HANDLE>(handle_)); }

bool Process::running() {
    if (ended_) return false;
    const HANDLE process = reinterpret_cast<HANDLE>(handle_);
    if (WaitForSingleObject(process, 0) != WAIT_OBJECT_0) return true;
    DWORD code = 0;
    GetExitCodeProcess(process, &code);
    exit_code_ = static_cast<int>(code);
    ended_ = true;
    return false;
}

void Process::stop() {
    if (!running()) return;
    TerminateProcess(reinterpret_cast<HANDLE>(handle_), 1);
    WaitForSingleObject(reinterpret_cast<HANDLE>(handle_), 5000);
}

#else

Result<int> run_process(const ProcessOptions& options, const std::function<void(std::string_view)>& output, const std::function<bool()>& stop) {
    int ends[2];
    if (pipe(ends) != 0) return not_started(options, std::strerror(errno));
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    const auto child = create(options, ends[1], true);
    close(ends[1]);
    if (!child) {
        close(ends[0]);
        return child.error();
    }
    std::array<char, 1 << 14> buffer;
    int status = 0;
    bool open = true;
    for (;;) {
        if (stop && stop()) {
            kill(-*child, SIGKILL);
            waitpid(*child, &status, 0);
            close(ends[0]);
            return Error{ErrorCode::cancelled, "stopped.", path_to_utf8(options.program.filename()), ""};
        }
        pollfd wait{ends[0], POLLIN, 0};
        if (open && poll(&wait, 1, 50) > 0) {
            const ssize_t got = read(ends[0], buffer.data(), buffer.size());
            if (got > 0) {
                if (output) output({buffer.data(), static_cast<std::size_t>(got)});
                continue;
            }
            if (got == 0) open = false;
        }
        const pid_t done = waitpid(*child, &status, WNOHANG);
        if (done == *child) break;
        if (!open) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    // Something it started may still hold the pipe, so do not wait for its end.
    if (open) fcntl(ends[0], F_SETFL, O_NONBLOCK);
    for (ssize_t got = 0; open && (got = read(ends[0], buffer.data(), buffer.size())) > 0;) {
        if (output) output({buffer.data(), static_cast<std::size_t>(got)});
    }
    close(ends[0]);
    return code_of(status);
}

Result<std::unique_ptr<Process>> Process::start(const ProcessOptions& options) {
    const auto child = create(options, -1, false);
    if (!child) return child.error();
    std::unique_ptr<Process> process(new Process);
    process->handle_ = *child;
    process->id_ = static_cast<std::uint32_t>(*child);
    return process;
}

Process::~Process() = default;

bool Process::running() {
    if (ended_) return false;
    int status = 0;
    if (waitpid(static_cast<pid_t>(handle_), &status, WNOHANG) == 0) return true;
    exit_code_ = code_of(status);
    ended_ = true;
    return false;
}

void Process::stop() {
    if (!running()) return;
    kill(static_cast<pid_t>(handle_), SIGKILL);
    int status = 0;
    waitpid(static_cast<pid_t>(handle_), &status, 0);
    exit_code_ = code_of(status);
    ended_ = true;
}

#endif

} // namespace spline
