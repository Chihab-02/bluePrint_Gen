#include "blueprint/net/http.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <memory>
#include <new>

#include "blueprint/version.hpp"

namespace bp::net {

namespace {

// RAII owners for libcurl handles.
struct EasyDeleter {
    void operator()(CURL* handle) const noexcept { curl_easy_cleanup(handle); }
};
struct SlistDeleter {
    void operator()(curl_slist* list) const noexcept { curl_slist_free_all(list); }
};
using EasyHandle = std::unique_ptr<CURL, EasyDeleter>;
using HeaderList = std::unique_ptr<curl_slist, SlistDeleter>;

// Called by libcurl for each chunk of the response body. Exceptions must not
// cross back into C code, so allocation failure aborts the transfer instead.
std::size_t on_body_chunk(char* data, std::size_t size, std::size_t count, void* user) noexcept {
    const std::size_t bytes = size * count;
    try {
        static_cast<std::string*>(user)->append(data, bytes);
    } catch (const std::bad_alloc&) {
        return 0;
    }
    return bytes;
}

std::string user_agent() {
    return "BluePrint-Gen/" + std::string(bp::version());
}

}  // namespace

CurlGlobal::CurlGlobal() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

CurlGlobal::~CurlGlobal() {
    curl_global_cleanup();
}

HttpClient::HttpClient(HttpOptions options) : options_(options) {}

Result<HttpResponse> HttpClient::get(const std::string& url) const {
    return perform(url, nullptr);
}

Result<HttpResponse> HttpClient::post_json(const std::string& url,
                                           const std::string& json_body) const {
    const PostRequest request{.url = url, .body = json_body, .content_type = "application/json", .headers = {}};
    return perform(url, &request);
}

Result<HttpResponse> HttpClient::post(const PostRequest& request) const {
    return perform(request.url, &request);
}

Result<HttpResponse> HttpClient::perform(const std::string& url, const PostRequest* post) const {
    EasyHandle curl(curl_easy_init());
    if (!curl) return fail("curl_easy_init failed");

    HttpResponse response;
    char error_buffer[CURL_ERROR_SIZE] = {};
    const std::string agent = user_agent();

    CURL* h = curl.get();
    curl_easy_setopt(h, CURLOPT_URL, url.c_str());
    curl_easy_setopt(h, CURLOPT_ERRORBUFFER, error_buffer);
    curl_easy_setopt(h, CURLOPT_USERAGENT, agent.c_str());
    curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(h, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, options_.max_redirects > 0 ? 1L : 0L);
    curl_easy_setopt(h, CURLOPT_MAXREDIRS, options_.max_redirects);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, static_cast<long>(options_.connect_timeout.count()));
    curl_easy_setopt(h, CURLOPT_TIMEOUT, static_cast<long>(options_.total_timeout.count()));
    curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, "");             // any encoding curl supports
    curl_easy_setopt(h, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA));  // Windows cert store
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_body_chunk);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, &response.body);

    HeaderList headers;
    if (post != nullptr) {
        std::vector<std::string> lines = {"Content-Type: " + post->content_type, "Accept: application/json"};
        lines.insert(lines.end(), post->headers.begin(), post->headers.end());
        for (const std::string& line : lines) {
            if (line.find_first_of("\r\n") != std::string::npos) return fail("invalid HTTP header line");
            curl_slist* list = curl_slist_append(headers.get(), line.c_str());
            if (list == nullptr) return fail("curl_slist_append failed");
            static_cast<void>(headers.release());
            headers.reset(list);
        }
        curl_easy_setopt(h, CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(h, CURLOPT_POSTFIELDS, post->body.c_str());
        curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(post->body.size()));
    }

    const CURLcode rc = curl_easy_perform(h);
    if (rc != CURLE_OK) {
        std::string detail = error_buffer[0] != '\0' ? error_buffer : curl_easy_strerror(rc);
        // libcurl messages may quote the URL; never let the query string through.
        if (const auto q = url.find('?'); q != std::string::npos && q + 1 < url.size()) {
            detail = redact_secret(detail, std::string_view(url).substr(q + 1));
        }
        return fail("HTTP request to " + redact_url(url) + " failed: " + detail);
    }

    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &response.status);

    const char* content_type = nullptr;
    curl_easy_getinfo(h, CURLINFO_CONTENT_TYPE, &content_type);
    if (content_type != nullptr) response.content_type = content_type;

    const char* effective_url = nullptr;
    curl_easy_getinfo(h, CURLINFO_EFFECTIVE_URL, &effective_url);
    response.final_url = redact_url(effective_url != nullptr ? std::string_view(effective_url) : std::string_view(url));

    return response;
}

namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

std::size_t find_ci(std::string_view text, std::string_view needle, std::size_t from) {
    if (needle.empty() || text.size() < needle.size()) return std::string_view::npos;
    for (std::size_t i = from; i + needle.size() <= text.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size() && match; ++j) {
            match = lower(text[i + j]) == lower(needle[j]);
        }
        if (match) return i;
    }
    return std::string_view::npos;
}

}  // namespace

std::string redact_url(std::string_view url) {
    const auto scheme = url.find("://");
    const std::size_t authority = scheme == std::string_view::npos ? 0 : scheme + 3;

    std::size_t cut = url.find_first_of("?#", authority);
    for (const std::string_view encoded : {"%3f", "%23", "%253f", "%2523"}) {
        cut = std::min(cut, find_ci(url, encoded, authority));
    }

    std::string head(url.substr(0, cut));
    const std::size_t authority_end = std::min(head.find('/', authority), head.size());
    if (const auto at = head.rfind('@', authority_end);
        at != std::string::npos && at >= authority && at < authority_end) {
        head.replace(authority, at - authority, "<redacted>");
    }
    if (cut != std::string_view::npos) head += "?<redacted>";
    return head;
}

std::string redact_secret(std::string_view text, std::string_view secret) {
    std::string out(text);
    if (secret.empty()) return out;
    const std::string encoded = url_encode(secret);
    for (const std::string_view needle : {secret, std::string_view(encoded)}) {
        std::size_t pos = 0;
        while ((pos = find_ci(out, needle, pos)) != std::string::npos) {
            out.replace(pos, needle.size(), "<redacted>");
            pos += 10;
        }
    }
    return out;
}

std::string url_encode(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~';
        if (unreserved) {
            out += c;
        } else {
            out += '%';
            out += kHex[byte >> 4];
            out += kHex[byte & 0x0F];
        }
    }
    return out;
}

}  // namespace bp::net
