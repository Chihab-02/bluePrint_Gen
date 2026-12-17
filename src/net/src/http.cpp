#include "blueprint/net/http.hpp"

#include <curl/curl.h>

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
    return perform(url, &json_body);
}

Result<HttpResponse> HttpClient::perform(const std::string& url,
                                         const std::string* json_body) const {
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
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h, CURLOPT_MAXREDIRS, options_.max_redirects);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, static_cast<long>(options_.connect_timeout.count()));
    curl_easy_setopt(h, CURLOPT_TIMEOUT, static_cast<long>(options_.total_timeout.count()));
    curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, "");             // any encoding curl supports
    curl_easy_setopt(h, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_NATIVE_CA));  // Windows cert store
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, on_body_chunk);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, &response.body);

    HeaderList headers;
    if (json_body != nullptr) {
        curl_slist* list = curl_slist_append(nullptr, "Content-Type: application/json");
        list = curl_slist_append(list, "Accept: application/json");
        headers.reset(list);
        curl_easy_setopt(h, CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(h, CURLOPT_POSTFIELDS, json_body->c_str());
        curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(json_body->size()));
    }

    const CURLcode rc = curl_easy_perform(h);
    if (rc != CURLE_OK) {
        const std::string detail = error_buffer[0] != '\0' ? error_buffer : curl_easy_strerror(rc);
        return fail("HTTP request to " + redact_url(url) + " failed: " + detail);
    }

    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &response.status);

    const char* content_type = nullptr;
    curl_easy_getinfo(h, CURLINFO_CONTENT_TYPE, &content_type);
    if (content_type != nullptr) response.content_type = content_type;

    const char* effective_url = nullptr;
    curl_easy_getinfo(h, CURLINFO_EFFECTIVE_URL, &effective_url);
    response.final_url = redact_url(effective_url != nullptr ? effective_url : url);

    return response;
}

std::string redact_url(const std::string& url) {
    const auto query = url.find('?');
    if (query == std::string::npos) return url;
    return url.substr(0, query) + "?<redacted>";
}

}  // namespace bp::net
