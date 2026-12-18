#include <string>

#include "blueprint/net/http.hpp"
#include "test_support.hpp"

using bp::net::redact_secret;
using bp::net::redact_url;
using bp::net::url_encode;
using bp::test::check;
using bp::test::contains;

namespace {

constexpr std::string_view kKey = "0123abcd-4567-89ef-0123-456789abcdef";

void test_redact_url() {
    check(redact_url("https://api.mouser.com/api/v1/search") == "https://api.mouser.com/api/v1/search",
          "URL without query unchanged");
    check(redact_url("https://h/p?apiKey=SECRET") == "https://h/p?<redacted>", "query removed");
    check(redact_url("https://h/p#apiKey=SECRET") == "https://h/p?<redacted>", "fragment removed");
    check(!contains(redact_url("https://h/p%3FapiKey=SECRET"), "SECRET"), "encoded '?' removed");
    check(!contains(redact_url("https://h/p%3fapiKey=SECRET"), "SECRET"), "lowercase encoded '?' removed");
    check(!contains(redact_url("https://h/p%253FapiKey=SECRET"), "SECRET"), "double-encoded '?' removed");
    check(!contains(redact_url("https://h/p%23apiKey=SECRET"), "SECRET"), "encoded '#' removed");
    check(redact_url("https://user:SECRET@h/p") == "https://<redacted>@h/p", "userinfo removed");
    check(redact_url("https://user:SECRET@h?x=1") == "https://<redacted>@h?<redacted>", "userinfo and query removed");
    check(redact_url("https://h/a@b") == "https://h/a@b", "'@' in path is not userinfo");
    check(redact_url("https://h/datasheet%20rev2.pdf") == "https://h/datasheet%20rev2.pdf",
          "other percent-escapes kept");
    check(redact_url("") == "", "empty URL");
}

void test_redact_secret() {
    const std::string url = "https://api.mouser.com/api/v1/search/partnumber?apiKey=" + std::string(kKey);
    check(!contains(redact_secret("Failed to connect to " + url, kKey), kKey), "raw key removed");
    check(!contains(redact_secret("bad key 0123ABCD-4567-89EF-0123-456789ABCDEF", kKey), "0123ABCD"),
          "key removed regardless of case");
    check(redact_secret("x k&y z k%26y", "k&y") == "x <redacted> z <redacted>", "encoded key removed");
    check(redact_secret("nothing here", kKey) == "nothing here", "text without key unchanged");
    check(redact_secret("abc", "") == "abc", "empty secret is a no-op");
}

void test_url_encode() {
    check(url_encode("AZaz09-._~") == "AZaz09-._~", "unreserved kept");
    check(url_encode("a&b=c?d#e f") == "a%26b%3Dc%3Fd%23e%20f", "reserved encoded");
    check(url_encode("\xC2\xB0") == "%C2%B0", "UTF-8 bytes encoded");
    check(url_encode(kKey) == kKey, "GUID key unchanged");
}

}  // namespace

void test_header_injection() {
    // Rejected before any connection is made, so this needs no network.
    const bp::net::HttpClient http;
    const bp::net::PostRequest request{.url = "https://example.invalid/", .body = "{}",
                                       .content_type = "application/json",
                                       .headers = {"X-Test: a\r\nX-Injected: b"}};
    const auto response = http.post(request);
    check(!response && contains(response.error().message, "invalid HTTP header"), "CR/LF in a header is rejected");
    const bp::net::PostRequest bad_type{.url = "https://example.invalid/", .body = "{}",
                                        .content_type = "text/plain\nX-Injected: b", .headers = {}};
    check(!http.post(bad_type), "CR/LF in the content type is rejected");
}

int main() {
    test_redact_url();
    test_redact_secret();
    test_url_encode();
    test_header_injection();
    return bp::test::report();
}
