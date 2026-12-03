#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace proxy::http {
    enum class HttpMethod {
        GET,
        POST,
        PUT,
        DELETE_METHOD,
        HEAD,
        UNKNOWN
    };
    
    constexpr std::string_view methodToString(HttpMethod method) noexcept {
        switch (method) {
            case HttpMethod::GET:
                return "GET";
            case HttpMethod::POST:
                return "POST";
            case HttpMethod::PUT:
                return "PUT";
            case HttpMethod::DELETE_METHOD:
                return "DELETE";
            case HttpMethod::HEAD:
                return "HEAD";
            case HttpMethod::UNKNOWN:
                return "UNKNOWN";
        }
        return "UNKNOWN";
    }

    struct HttpHeader {
        std::string name;
        std::string value;
    };

    struct HttpRequest {
        HttpMethod method = HttpMethod::UNKNOWN;
        std::string method_str;
        std::string raw_target;
        std::string canonical_url; // адрес типа http://example.com:8080/path?query
        std::string host; // Hostname or IP without brackets
        std::string host_header; // Host[:port] for Host header
        uint16_t port = 80;
        std::string path_and_query; // Starts with '/'
        int version_minor = 0; // 0 for HTTP/1.0, 1 for HTTP/1.1
        std::vector<HttpHeader> headers;
        std::optional<size_t> content_length;
        bool has_chunked_encoding = false;
    };

    struct HttpResponseHead {
        int version_minor = 0;
        int status_code = 0;
        std::string reason_phrase;
        std::vector<HttpHeader> headers;
        std::optional<size_t> content_length;
        bool is_chunked = false;
        std::string content_type;
    };
}
