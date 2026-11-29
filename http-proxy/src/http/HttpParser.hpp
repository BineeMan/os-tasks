#pragma once

#include "http/HttpTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace proxy::http {

enum class ParseResult {
    NeedMoreData,
    Complete,
    Error400,
    Error502
};

class HttpRequestParser {
public:
    static constexpr size_t kMaxHeaderBytes = 16 * 1024; // 16 KB limit per spec

    ParseResult feed(const uint8_t* data, size_t len);
    bool isComplete() const noexcept { return complete_; }

    const HttpRequest& request() const noexcept { return request_; }
    const std::vector<uint8_t>& bodyRemainder() const noexcept { return body_remainder_; }
    void clearBodyRemainder() { body_remainder_.clear(); }

    // Serializes request for upstream server (HTTP/1.0 origin-form + Connection: close).
    std::string serializeForUpstream() const;

private:
    ParseResult parseHeadersBlock(std::string_view header_block);
    bool parseRequestLine(std::string_view line);
    bool parseTargetUrl(std::string_view target);
    void applyHostHeaderIfNeeded();

    std::string buffer_;
    bool complete_ = false;
    HttpRequest request_;
    std::vector<uint8_t> body_remainder_;
};

class ChunkedDecoder {
public:
    enum class Status {
        InProgress,
        Complete,
        Error
    };

    // Decodes chunked bytes from `in` and appends raw payload bytes to `out`.
    Status decode(const uint8_t* data, size_t len, std::vector<uint8_t>& out);

private:
    enum class State {
        ReadChunkSize,
        ReadChunkData,
        ReadChunkCrlf,
        ReadTrailers,
        Done
    };

    State state_ = State::ReadChunkSize;
    size_t current_chunk_remaining_ = 0;
    std::string line_buf_;
};

class HttpResponseParser {
public:
    static constexpr size_t kMaxResponseHeaderBytes = 64 * 1024;

    ParseResult feed(const uint8_t* data, size_t len);
    bool headersComplete() const noexcept { return headers_complete_; }

    const HttpResponseHead& responseHead() const noexcept { return head_; }
    std::vector<uint8_t> takeBodyRemainder();

    // Serializes clean HTTP/1.0 response headers for client (preserves 3xx Location, Content-Type, etc.).
    std::string serializeHeadersForClient(bool is_head_request) const;

private:
    ParseResult parseHeadersBlock(std::string_view header_block);
    bool parseStatusLine(std::string_view line);

    std::string buffer_;
    bool headers_complete_ = false;
    HttpResponseHead head_;
    std::vector<uint8_t> body_remainder_;
};

} // namespace proxy::http