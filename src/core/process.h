#pragma once
// Starts other programs, always with a list of arguments and never through a shell.
#include "core/result.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct ProcessOptions {
    std::filesystem::path program;
    std::vector<std::string> arguments; // UTF-8
    std::filesystem::path folder;       // to start in. Empty for the folder of the program.
    bool hidden = true;                 // no console window
    bool background = false;            // lower priority, so that the editor stays quick
};

// How the command would be typed. Only for people to read.
std::string shown_command(const ProcessOptions& options);

// Runs a program to its end and hands over its output while it runs. Returns its
// exit code. When stop() says so, or this program ends, it is stopped together
// with everything it started.
Result<int> run_process(const ProcessOptions& options, const std::function<void(std::string_view)>& output, const std::function<bool()>& stop);

// A program that lives on by itself, such as the game.
class Process {
public:
    static Result<std::unique_ptr<Process>> start(const ProcessOptions& options);
    ~Process(); // does not stop it
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;

    bool running();
    int exit_code() const { return exit_code_; } // once it does not run any more
    std::uint32_t id() const { return id_; }
    void stop();

private:
    Process() = default;
    std::intptr_t handle_ = 0;
    std::uint32_t id_ = 0;
    int exit_code_ = 0;
    bool ended_ = false;
};

} // namespace spline
