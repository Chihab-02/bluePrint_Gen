#include "blueprint/process/process.hpp"

#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace bp::process {

std::string quote_windows_arg(std::string_view arg) {
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string_view::npos) return std::string(arg);

    // Backslashes are literal unless they precede a quote; then each one must be doubled.
    std::string out = "\"";
    std::size_t backslashes = 0;
    for (const char c : arg) {
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');
        } else {
            out.append(backslashes, '\\');
        }
        backslashes = 0;
        out += c;
    }
    out.append(backslashes * 2, '\\');   // they now precede the closing quote
    out += '"';
    return out;
}

#ifdef _WIN32

namespace {

Result<std::wstring> widen(std::string_view text) {
    if (text.empty()) return std::wstring{};
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0);
    if (size <= 0) return fail("command line is not valid UTF-8");
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

// Closes both process handles on every return path.
struct ProcessHandles {
    PROCESS_INFORMATION info{};
    ~ProcessHandles() {
        if (info.hThread != nullptr) CloseHandle(info.hThread);
        if (info.hProcess != nullptr) CloseHandle(info.hProcess);
    }
};

}  // namespace

Result<int> run(const std::vector<std::string>& argv) {
    if (argv.empty() || argv.front().empty()) return fail("no program to run");
    std::string command_line;
    for (const std::string& arg : argv) {
        if (!command_line.empty()) command_line += ' ';
        command_line += quote_windows_arg(arg);
    }
    auto wide = widen(command_line);
    if (!wide) return std::unexpected(wide.error());

    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    ProcessHandles process;
    // CreateProcessW may modify the command-line buffer, so it gets a mutable copy.
    if (!CreateProcessW(nullptr, wide->data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                        &process.info)) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return fail(argv.front() + " not found on PATH");
        }
        return fail("cannot start " + argv.front() + " (Windows error " + std::to_string(error) + ")");
    }
    WaitForSingleObject(process.info.hProcess, INFINITE);
    DWORD exit_code = 0;
    if (!GetExitCodeProcess(process.info.hProcess, &exit_code)) return fail("cannot read the exit code of " + argv.front());
    return static_cast<int>(exit_code);
}

#else

Result<int> run(const std::vector<std::string>& argv) {
    if (argv.empty() || argv.front().empty()) return fail("no program to run");
    std::vector<char*> args;
    for (const std::string& arg : argv) args.push_back(const_cast<char*>(arg.c_str()));
    args.push_back(nullptr);

    pid_t pid = 0;
    if (const int error = posix_spawnp(&pid, args[0], nullptr, nullptr, args.data(), environ); error != 0) {
        if (error == ENOENT) return fail(argv.front() + " not found on PATH");
        return fail("cannot start " + argv.front() + ": " + std::strerror(error));
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return fail("cannot wait for " + argv.front());
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return fail(argv.front() + " was terminated by a signal");
}

#endif

}  // namespace bp::process
