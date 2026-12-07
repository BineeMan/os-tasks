#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace proxy::http {

    enum class HttpMethod {
        GET
    };

    struct HttpHeader {
        std::string name;
        std::string value;
    };

    struct HttpRequest {
        HttpMethod method = HttpMethod::GET;
        std::string method_str;
        std::string scheme = "http";
        std::string host;
        uint16_t port = 80;
        std::string path = "/";
        std::string host_header;
        std::string canonical_url;
        std::vector<HttpHeader> headers;
    };

    struct HttpResponseHead {
        int status_code = 0;
        std::string status_text;
        std::string http_version;
        std::vector<HttpHeader> headers;
        std::optional<size_t> content_length;
        std::string content_type;
    };

}