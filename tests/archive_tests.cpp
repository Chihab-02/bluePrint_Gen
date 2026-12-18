#include <zlib.h>

#include <format>
#include <map>
#include <string>

#include "blueprint/archive/archive.hpp"
#include "test_support.hpp"

using bp::test::check;
using bp::test::contains;

namespace {

// --- Building archives in memory -------------------------------------------

std::string header(std::string_view name, std::size_t size, char type, std::string_view prefix = {}) {
    std::string h(512, '\0');
    h.replace(0, name.size(), name);
    h.replace(100, 7, "0000644");
    h.replace(124, 11, std::format("{:011o}", size));
    h.replace(136, 11, "00000000000");
    h[156] = type;
    h.replace(257, 6, std::string("ustar\0", 6));
    h.replace(263, 2, "00");
    h.replace(345, prefix.size(), prefix);
    h.replace(148, 8, "        ");
    unsigned sum = 0;
    for (const char c : h) sum += static_cast<unsigned char>(c);
    h.replace(148, 7, std::format("{:06o}", sum) + '\0');
    return h;
}

std::string padded(std::string_view data) {
    std::string out(data);
    out.append((512 - data.size() % 512) % 512, '\0');
    return out;
}

std::string file(std::string_view name, std::string_view data, std::string_view prefix = {}) {
    return header(name, data.size(), '0', prefix) + padded(data);
}

std::string pax_record(std::string_view key, std::string_view value) {
    // The length prefix counts itself, so find the fixed point.
    const std::size_t body = key.size() + value.size() + 3;   // ' ' '=' '\n'
    std::size_t length = body + 1;
    while (std::to_string(length).size() + body != length) ++length;
    return std::format("{} {}={}\n", length, key, value);
}

std::string pax(char type, std::string_view records) {
    return header("pax_header", records.size(), type) + padded(records);
}

std::string end_marker() { return std::string(1024, '\0'); }

std::string gzip(std::string_view data) {
    z_stream zs{};
    deflateInit2(&zs, Z_BEST_SPEED, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    std::string out(deflateBound(&zs, static_cast<uLong>(data.size())) + 64, '\0');
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    zs.avail_in = static_cast<uInt>(data.size());
    zs.next_out = reinterpret_cast<Bytef*>(out.data());
    zs.avail_out = static_cast<uInt>(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}

// --- Reading ---------------------------------------------------------------

struct ReadResult {
    bool ok = false;
    std::string error;
    std::map<std::string, std::string> files;
    std::vector<std::string> seen;
    std::string comment;
};

ReadResult read_tar(std::string_view tar, std::size_t chunk, bool keep_all = true) {
    ReadResult r;
    bp::archive::TarReader reader(
        [&](const bp::archive::TarEntry& e) {
            r.seen.push_back(e.path);
            return keep_all || e.path.ends_with(".sym");
        },
        [&](const bp::archive::TarEntry& e, std::string&& content) { r.files[e.path] = std::move(content); });
    for (std::size_t offset = 0; offset < tar.size(); offset += chunk) {
        if (auto ok = reader.feed(tar.substr(offset, chunk)); !ok) {
            r.error = ok.error().message;
            return r;
        }
    }
    if (auto ok = reader.finish(); !ok) {
        r.error = ok.error().message;
        return r;
    }
    r.ok = true;
    r.comment = reader.global_comment();
    return r;
}

void test_tar_basic() {
    const std::string tar = header("lib/", 0, '5') + file("lib/a.sym", "(symbol \"A\")") +
                            file("lib/notes.txt", std::string(700, 'n')) + file("lib/empty.sym", "") + end_marker();
    for (const std::size_t chunk : {std::size_t{1}, std::size_t{7}, std::size_t{512}, tar.size()}) {
        const auto r = read_tar(tar, chunk, false);
        const std::string tag = std::format(" (chunk {})", chunk);
        check(r.ok, "archive reads" + tag);
        check(r.files.size() == 2 && r.files.contains("lib/a.sym") && r.files.at("lib/a.sym") == "(symbol \"A\")",
              "selected content kept" + tag);
        check(r.files.contains("lib/empty.sym") && r.files.at("lib/empty.sym").empty(), "zero-length file" + tag);
        check(!r.files.contains("lib/notes.txt"), "unselected content skipped" + tag);
        check(r.seen.size() == 3, "directories are not reported as files" + tag);
    }
    const auto multi = read_tar(file("x", std::string(1536, 'm')) + end_marker(), 100);
    check(multi.ok && multi.files.contains("x") && multi.files.at("x").size() == 1536, "multi-block file across chunk boundaries");
}

void test_tar_names() {
    const std::string long_path = std::string(120, 'd') + "/long.sym";
    const std::string tar = pax('g', pax_record("comment", "0123456789abcdef")) +
                            file("short.sym", "s", "prefix/dir") +
                            pax('x', pax_record("path", long_path)) + file("truncated-name", "p") +
                            header("././@LongLink", 15, 'L') + padded("gnu/long/n.sym") + file("ignored", "g") +
                            end_marker();
    const auto r = read_tar(tar, 13);
    check(r.ok, "pax / GNU archive reads");
    check(r.comment == "0123456789abcdef", "pax global comment (git commit id)");
    check(r.files.contains("prefix/dir/short.sym"), "ustar prefix joined to name");
    check(r.files.contains(long_path) && r.files.at(long_path) == "p", "pax path overrides header name");
    check(r.files.contains("gnu/long/n.sym") && r.files.at("gnu/long/n.sym") == "g", "GNU long name");
    check(!r.files.contains("truncated-name") && !r.files.contains("ignored"), "overridden names not used");
    check(r.files.size() == 3, "metadata entries are not reported as files");

    const auto sized = read_tar(pax('x', pax_record("size", "3")) + header("s", 99, '0') + padded("abc") +
                                    end_marker(),
                                512);
    check(sized.ok && sized.files.contains("s") && sized.files.at("s") == "abc", "pax size overrides header size");
}

void test_tar_errors() {
    std::string corrupt = file("a.sym", "data") + end_marker();
    corrupt[10] = 'X';
    const auto bad_sum = read_tar(corrupt, 512);
    check(!bad_sum.ok && contains(bad_sum.error, "checksum"), "checksum mismatch rejected");

    const std::string full = file("a.sym", std::string(2000, 'a')) + end_marker();
    check(!read_tar(full.substr(0, 1000), 512).ok, "archive cut inside data rejected");
    check(!read_tar(full.substr(0, 300), 512).ok, "archive cut inside header rejected");
    check(!read_tar(file("a.sym", "x"), 512).ok, "archive without end marker rejected");
    check(read_tar(file("a.sym", "x") + std::string(512, '\0'), 512).ok, "single end block accepted");

    check(!read_tar(pax('x', "garbage") + file("a", "b") + end_marker(), 512).ok, "malformed pax rejected");
    check(!read_tar(pax('x', "99 path=x\n") + file("a", "b") + end_marker(), 512).ok, "pax length mismatch rejected");

    const auto after_end = read_tar(file("a.sym", "1") + end_marker() + "trailing junk", 512);
    check(after_end.ok && after_end.files.size() == 1, "data after the end marker ignored");
}

void test_gunzip() {
    const std::string tar = file("lib/a.sym", "hello") + file("lib/b.sym", std::string(100000, 'z')) + end_marker();
    const std::string gz = gzip(tar);
    check(gz.size() < tar.size() / 10, "test data compresses");

    std::string out;
    auto ok = bp::archive::gunzip(gz, [&](std::string_view chunk) -> bp::Result<void> {
        out.append(chunk);
        return {};
    }, 1 << 24);
    check(ok.has_value() && out == tar, "gunzip round trip");

    std::map<std::string, std::string> files;
    bp::archive::TarReader reader([](const bp::archive::TarEntry&) { return true; },
                                  [&](const bp::archive::TarEntry& e, std::string&& c) { files[e.path] = std::move(c); });
    ok = bp::archive::gunzip(gz, [&](std::string_view chunk) { return reader.feed(chunk); }, 1 << 24);
    check(ok && reader.finish() && files.size() == 2 && files["lib/b.sym"].size() == 100000, "gunzip into tar reader");

    auto discard = [](std::string_view) -> bp::Result<void> { return {}; };
    check(!bp::archive::gunzip(gz, discard, 1000), "output limit enforced");
    check(!bp::archive::gunzip(gz.substr(0, gz.size() / 2), discard, 1 << 24), "truncated gzip rejected");
    std::string corrupt = gz;
    corrupt[corrupt.size() / 2] = static_cast<char>(corrupt[corrupt.size() / 2] ^ 0x55);
    check(!bp::archive::gunzip(corrupt, discard, 1 << 24), "corrupt gzip rejected");
    check(!bp::archive::gunzip("not gzip at all", discard, 1 << 24), "non-gzip input rejected");
    check(!bp::archive::gunzip("", discard, 1 << 24), "empty input rejected");

    const auto aborting = bp::archive::gunzip(gz, [](std::string_view) -> bp::Result<void> {
        return bp::fail("stop");
    }, 1 << 24);
    check(!aborting && aborting.error().message == "stop", "sink error stops decompression");
}

}  // namespace

int main() {
    test_tar_basic();
    test_tar_names();
    test_tar_errors();
    test_gunzip();
    return bp::test::report();
}
