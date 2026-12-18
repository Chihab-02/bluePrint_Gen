#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "blueprint/result.hpp"

namespace bp::archive {

// Decompresses gzip data in chunks; `sink` receives each decompressed chunk
// and may abort by returning an error. Fails on corrupt or truncated input or
// when the output would exceed `max_output` bytes.
Result<void> gunzip(std::string_view gz, const std::function<Result<void>(std::string_view)>& sink,
                    std::uint64_t max_output);

struct TarEntry {
    std::string path;       // "dir/file.txt" (pax and GNU long names applied)
    std::uint64_t size = 0;
};

// Streaming reader for POSIX ustar archives, including pax extended headers
// (as written by `git archive`) and GNU long names. Bytes can be fed in
// chunks of any size. Only regular files are reported; `select` decides which
// contents are kept and passed to `sink`.
class TarReader {
public:
    using Select = std::function<bool(const TarEntry&)>;
    using Sink = std::function<void(const TarEntry&, std::string&& content)>;

    TarReader(Select select, Sink sink);

    Result<void> feed(std::string_view bytes);

    // Call after the last byte: fails if the archive stopped inside an entry.
    Result<void> finish() const;

    bool at_end() const { return state_ == State::End; }

    // "comment" from the pax global header; git stores the commit id there.
    const std::string& global_comment() const { return global_comment_; }

private:
    enum class State { Header, Data, Padding, End };

    Result<void> process_header();
    Result<void> finish_entry();
    Result<void> apply_pax(std::string_view records, bool global);

    Select select_;
    Sink sink_;
    State state_ = State::Header;

    std::string header_;              // bytes of the header being assembled
    TarEntry entry_;
    char type_ = '0';
    bool keep_ = false;
    std::string content_;
    std::uint64_t remaining_ = 0;     // data bytes left in the current entry
    std::uint64_t padding_ = 0;       // padding bytes left after the data
    int zero_blocks_ = 0;

    std::string pending_path_;        // from a pax 'x' header or GNU 'L' entry
    std::uint64_t pending_size_ = 0;
    bool has_pending_size_ = false;
    std::string global_comment_;
};

}  // namespace bp::archive
