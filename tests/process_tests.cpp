#include <filesystem>
#include <string>

#include "blueprint/process/process.hpp"
#include "test_support.hpp"

namespace {

using bp::test::check;
using bp::test::contains;

void test_quote_windows_arg() {
    using bp::process::quote_windows_arg;
    check(quote_windows_arg("plain") == "plain", "plain argument unchanged");
    check(quote_windows_arg("C:\\dir\\file.svg") == "C:\\dir\\file.svg", "backslashes without quotes unchanged");
    check(quote_windows_arg("") == "\"\"", "empty argument kept as \"\"");
    check(quote_windows_arg("a b") == "\"a b\"", "space quoted");
    check(quote_windows_arg("say \"hi\"") == "\"say \\\"hi\\\"\"", "inner quotes escaped");
    check(quote_windows_arg("C:\\my dir\\") == "\"C:\\my dir\\\\\"", "trailing backslash doubled before closing quote");
    check(quote_windows_arg("a\\\"b") == "\"a\\\\\\\"b\"", "backslash before a quote doubled, quote escaped");
}

void test_run() {
    const auto missing = bp::process::run({"bp-no-such-program-xyz"});
    check(!missing && contains(missing.error().message, "not found"), "missing program reported");
    check(!bp::process::run({}), "empty argv rejected");

    const auto ok = bp::process::run({"cmake", "-E", "true"});
    check(ok && *ok == 0, "exit code 0 returned");
    const auto failed = bp::process::run({"cmake", "-E", "false"});
    check(failed && *failed != 0, "non-zero exit code returned");

    // The directory name must arrive as one argument, with '&' not acting as a command separator.
    const std::filesystem::path base = std::filesystem::temp_directory_path() / "bp_process_test";
    const std::filesystem::path tricky = base / "a b & c 'd'";
    std::filesystem::remove_all(base);
    const auto made = bp::process::run({"cmake", "-E", "make_directory", tricky.string()});
    check(made && *made == 0 && std::filesystem::is_directory(tricky), "argument with space, & and ' passed intact");
    std::size_t entries = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(base)) ++entries;
    check(entries == 1, "exactly one directory created (argument not split)");
    std::filesystem::remove_all(base);
}

}  // namespace

int main() {
    test_quote_windows_arg();
    test_run();
    return bp::test::report();
}
