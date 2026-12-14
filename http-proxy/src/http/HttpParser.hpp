#pragma once

#include "http/HttpTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace proxy::http {
    enum class ParseResult {
        Incomplete,
        Complete,
        Error400,
        Error502
    };

    class HttpRequestParser {
    public:
        static constexpr size_t kMaxHeaderBytes = 16 * 1024;

        ParseResult feed(const char* data, size_t len);

        bool isComplete() const noexcept { return complete_; }

        const HttpRequest& get_request() const noexcept { return request_; }

        std::string serializeForUpstream() const;

    private:
        bool parseRequestLine(std::string_view line);

        bool parseTargetUri(std::string_view target);

        bool parseHostPort(std::string_view authority);

        void finalizeCanonicalUrl();

        std::string buffer_;
        bool complete_ = false;
        HttpRequest request_;
    };

    class HttpResponseParser {
    public:
        static constexpr size_t kMaxHeaderBytes = 32 * 1024;

        ParseResult feed(const char* data, size_t len);

        bool isComplete() const noexcept { return complete_; }
        const HttpResponseHead& head() const noexcept { return head_; }

        const std::vector<uint8_t>& bodyRemainder() const noexcept { return body_remainder_; }
        void clearBodyRemainder() { body_remainder_.clear(); }

        std::string serializeHeadersForClient() const;

    private:
        bool parseStatusLine(std::string_view line);

        std::string buffer_;
        bool complete_ = false;
        HttpResponseHead head_;
        std::vector<uint8_t> body_remainder_;
    };
}
