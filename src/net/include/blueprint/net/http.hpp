#pragma once

#include <chrono>
#include <string>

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
    long                 max_redirects = 5;
};

class HttpClient {
public:
    explicit HttpClient(HttpOptions options = {});

    Result<HttpResponse> get(const std::string& url) const;
    Result<HttpResponse> post_json(const std::string& url, const std::string& json_body) const;

private:
    Result<HttpResponse> perform(const std::string& url, const std::string* json_body) const;

    HttpOptions options_;
};

// Strips the query string so URLs carrying secrets (e.g. ?apiKey=) are safe to log.
std::string redact_url(const std::string& url);

}  // namespace bp::net
