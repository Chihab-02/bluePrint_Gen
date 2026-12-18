#pragma once

#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include "blueprint/result.hpp"

namespace bp::net {

// Process-wide libcurl initialisation. Create exactly one, in main(),
// before any HttpClient is used.
class CurlGlobal {
public:
    CurlGlobal();
    ~CurlGlobal();
    CurlGlobal(const CurlGlobal&) = delete;
    CurlGlobal& operator=(const CurlGlobal&) = delete;
};

struct HttpResponse {
    long        status = 0;
    std::string content_type;
    std::string body;
    std::string final_url;   // after redirects, query string removed
};

struct HttpOptions {
    std::chrono::seconds connect_timeout{10};
    std::chrono::seconds total_timeout{30};
    long                 max_redirects = 5;   // 0: do not follow; a 3xx is returned as-is
};

// A POST request. Header lines are "Name: value"; lines containing CR or LF
// are rejected so a value cannot inject extra headers.
struct PostRequest {
    std::string              url;
    std::string              body;
    std::string              content_type = "application/json";
    std::vector<std::string> headers;
};

class HttpClient {
public:
    explicit HttpClient(HttpOptions options = {});

    Result<HttpResponse> get(const std::string& url) const;
    Result<HttpResponse> post_json(const std::string& url, const std::string& json_body) const;
    Result<HttpResponse> post(const PostRequest& request) const;

private:
    Result<HttpResponse> perform(const std::string& url, const PostRequest* post) const;

    HttpOptions options_;
};

// Makes a URL safe to log: removes user:password@ credentials and everything
// from the query or fragment onward, including percent-encoded ('%3F', '%23')
// and double-encoded ('%253F', '%2523') separators.
std::string redact_url(std::string_view url);

// Replaces every occurrence of `secret`, raw or percent-encoded, in `text`.
std::string redact_secret(std::string_view text, std::string_view secret);

// Percent-encodes everything except RFC 3986 unreserved characters.
std::string url_encode(std::string_view text);

}  // namespace bp::net
