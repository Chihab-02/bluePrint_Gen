#include "blueprint/archive/archive.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <charconv>

namespace bp::archive {

// ---------------------------------------------------------------------------
// gzip
// ---------------------------------------------------------------------------
Result<void> gunzip(std::string_view gz, const std::function<Result<void>(std::string_view)>& sink,
                    std::uint64_t max_output) {
    z_stream zs{};
    // 16 + MAX_WBITS: expect a gzip header and trailer (CRC32 + length are checked).
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) return fail("zlib initialisation failed");
    struct Guard {
        z_stream* zs;
        ~Guard() { inflateEnd(zs); }
    } guard{&zs};

    std::array<char, 64 * 1024> out{};
    std::uint64_t total = 0;
    std::size_t offset = 0;
    while (true) {
        if (zs.avail_in == 0 && offset < gz.size()) {
            const std::size_t piece = std::min<std::size_t>(gz.size() - offset, 1u << 30);
            zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(gz.data() + offset));
            zs.avail_in = static_cast<uInt>(piece);
            offset += piece;
        }
        zs.next_out = reinterpret_cast<Bytef*>(out.data());
        zs.avail_out = static_cast<uInt>(out.size());

        const int rc = inflate(&zs, Z_NO_FLUSH);
        if (rc == Z_NEED_DICT || rc == Z_DATA_ERROR || rc == Z_MEM_ERROR || rc == Z_STREAM_ERROR) {
            return fail("corrupt gzip data");
        }
        const std::size_t produced = out.size() - zs.avail_out;
        total += produced;
        if (total > max_output) return fail("gzip data expands beyond the size limit");
        if (produced > 0) {
            if (auto ok = sink(std::string_view(out.data(), produced)); !ok) return ok;
        }
        if (rc == Z_STREAM_END) return {};
        if (rc == Z_BUF_ERROR && zs.avail_in == 0 && offset >= gz.size()) return fail("truncated gzip data");
    }
}

// ---------------------------------------------------------------------------
// tar
// ---------------------------------------------------------------------------
namespace {

constexpr std::size_t kBlock = 512;
constexpr std::uint64_t kMaxMetaSize = 1 << 20;   // pax / long-name records

std::string_view field(std::string_view header, std::size_t offset, std::size_t length) {
    std::string_view f = header.substr(offset, length);
    return f.substr(0, std::min(f.find('\0'), f.size()));
}

// Octal number field, optionally padded with spaces or NULs.
Result<std::uint64_t> octal(std::string_view header, std::size_t offset, std::size_t length) {
    std::string_view f = header.substr(offset, length);
    if (!f.empty() && (static_cast<unsigned char>(f.front()) & 0x80) != 0) {
        return fail("tar base-256 numbers are not supported");
    }
    while (!f.empty() && f.front() == ' ') f.remove_prefix(1);
    std::size_t end = 0;
    while (end < f.size() && f[end] >= '0' && f[end] <= '7') ++end;
    std::uint64_t value = 0;
    if (end > 0) {
        const auto [ptr, ec] = std::from_chars(f.data(), f.data() + end, value, 8);
        if (ec != std::errc{}) return fail("invalid tar number field");
    }
    return value;
}

bool all_zero(std::string_view block) {
    return std::all_of(block.begin(), block.end(), [](char c) { return c == '\0'; });
}

}  // namespace

TarReader::TarReader(Select select, Sink sink) : select_(std::move(select)), sink_(std::move(sink)) {}

Result<void> TarReader::feed(std::string_view bytes) {
    while (!bytes.empty()) {
        switch (state_) {
            case State::End:
                return {};   // trailing blocks after the end marker are ignored
            case State::Header: {
                const std::size_t take = std::min(kBlock - header_.size(), bytes.size());
                header_.append(bytes.substr(0, take));
                bytes.remove_prefix(take);
                if (header_.size() == kBlock) {
                    if (auto ok = process_header(); !ok) return ok;
                    header_.clear();
                }
                break;
            }
            case State::Data: {
                const auto take = static_cast<std::size_t>(std::min<std::uint64_t>(remaining_, bytes.size()));
                if (keep_) content_.append(bytes.substr(0, take));
                bytes.remove_prefix(take);
                remaining_ -= take;
                if (remaining_ == 0) {
                    if (auto ok = finish_entry(); !ok) return ok;
                }
                break;
            }
            case State::Padding: {
                const auto take = static_cast<std::size_t>(std::min<std::uint64_t>(padding_, bytes.size()));
                bytes.remove_prefix(take);
                padding_ -= take;
                if (padding_ == 0) state_ = State::Header;
                break;
            }
        }
    }
    return {};
}

Result<void> TarReader::finish() const {
    if (state_ == State::End) return {};
    if (state_ == State::Header && header_.empty() && zero_blocks_ > 0) return {};   // one end block only
    return fail("tar archive is truncated");
}

Result<void> TarReader::process_header() {
    if (all_zero(header_)) {
        if (++zero_blocks_ == 2) state_ = State::End;
        return {};
    }
    zero_blocks_ = 0;

    // Checksum: byte sum of the header with the checksum field read as spaces.
    auto stored = octal(header_, 148, 8);
    if (!stored) return std::unexpected(stored.error());
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < kBlock; ++i) {
        sum += (i >= 148 && i < 156) ? static_cast<unsigned char>(' ') : static_cast<unsigned char>(header_[i]);
    }
    if (sum != *stored) return fail("tar header checksum mismatch (corrupt archive)");

    auto size = octal(header_, 124, 12);
    if (!size) return std::unexpected(size.error());

    type_ = header_[156];
    std::string path;
    if (!pending_path_.empty()) {
        path = std::move(pending_path_);
    } else {
        const std::string_view name = field(header_, 0, 100);
        const std::string_view prefix = field(header_, 345, 155);
        const bool ustar = header_.compare(257, 5, "ustar") == 0;
        path = (ustar && !prefix.empty()) ? std::string(prefix) + "/" + std::string(name) : std::string(name);
    }
    entry_ = TarEntry{.path = std::move(path), .size = has_pending_size_ ? pending_size_ : *size};
    pending_path_.clear();
    has_pending_size_ = false;

    const bool meta = type_ == 'x' || type_ == 'g' || type_ == 'L';
    const bool regular = type_ == '0' || type_ == '\0' || type_ == '7';
    if (meta && entry_.size > kMaxMetaSize) return fail("tar metadata record too large");
    keep_ = meta || (regular && select_ && select_(entry_));
    content_.clear();
    remaining_ = entry_.size;
    padding_ = (kBlock - entry_.size % kBlock) % kBlock;
    if (remaining_ == 0) return finish_entry();
    state_ = State::Data;
    return {};
}

Result<void> TarReader::finish_entry() {
    state_ = padding_ > 0 ? State::Padding : State::Header;
    if (!keep_) return {};
    switch (type_) {
        case 'x': return apply_pax(content_, false);
        case 'g': return apply_pax(content_, true);
        case 'L':
            pending_path_ = content_.substr(0, std::min(content_.find('\0'), content_.size()));
            return {};
        default:
            if (sink_) sink_(entry_, std::move(content_));
            content_.clear();
            return {};
    }
}

// Pax records: "<length> <key>=<value>\n", where <length> counts the whole record.
Result<void> TarReader::apply_pax(std::string_view records, bool global) {
    while (!records.empty()) {
        const auto space = records.find(' ');
        if (space == std::string_view::npos) return fail("malformed pax record");
        std::size_t length = 0;
        const auto [ptr, ec] = std::from_chars(records.data(), records.data() + space, length);
        if (ec != std::errc{} || ptr != records.data() + space || length <= space + 1 || length > records.size() ||
            records[length - 1] != '\n') {
            return fail("malformed pax record");
        }
        const std::string_view record = records.substr(space + 1, length - space - 2);
        records.remove_prefix(length);
        const auto eq = record.find('=');
        if (eq == std::string_view::npos) return fail("malformed pax record");
        const std::string_view key = record.substr(0, eq), value = record.substr(eq + 1);
        if (global) {
            if (key == "comment") global_comment_ = std::string(value);
        } else if (key == "path") {
            pending_path_ = std::string(value);
        } else if (key == "size") {
            std::uint64_t size = 0;
            const auto [p, e] = std::from_chars(value.data(), value.data() + value.size(), size);
            if (e != std::errc{} || p != value.data() + value.size()) return fail("malformed pax size");
            pending_size_ = size;
            has_pending_size_ = true;
        }
    }
    return {};
}

}  // namespace bp::archive
