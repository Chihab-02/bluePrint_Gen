#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "blueprint/result.hpp"

namespace bp::process {

// Runs `argv[0]` (looked up on PATH) with the remaining arguments and waits
// for it to finish. No shell is involved, so arguments are passed exactly as
// given: spaces, quotes, '&' or ';' in a path cannot start other commands.
// Returns the program's exit code; fails if it cannot be started.
Result<int> run(const std::vector<std::string>& argv);

// Quotes one argument for a Windows command line so that the standard
// CommandLineToArgvW / C runtime parser yields exactly `arg` again.
std::string quote_windows_arg(std::string_view arg);

}  // namespace bp::process
