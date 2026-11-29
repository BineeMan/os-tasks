#include "http/HttpParser.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace proxy::http {

namespace {

std::string toLower(std::string_view sv) {
    std::string out(sv.size(), '\0');
    std::transform(sv.begin(), sv.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string_view trimOws(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool isValidToken(std::string_view sv) {
    if (sv.empty()) {
        return false;
    }
    for (unsigned char c : sv) {
        if (c <= 32 || c >= 127) {
            return false;
        }
        switch (c) {
            case '(': case ')': case '<': case '>': case '@':
            case ',': case ';': case ':': case '\\': case '"':
            case '/': case '[': case ']': case '?': case '=':
            case '{': case '}':
                return false;
            default:
                break;
        }
    }
    return true;
}

bool parseHostAndPort(std::string_view authority, std::string& host_out, uint16_t& port_out) {
    if (authority.empty()) {
        return false;
    }

    // Reject userinfo (`user@host`) for security and simplicity
    if (authority.find('@') != std::string_view::npos) {
        return false;
    }

    if (authority.front() == '[') {
        size_t close_bracket = authority.find(']');
        if (close_bracket == std::string_view::npos || close_bracket == 1) {
            return false;
        }
        host_out = std::string(authority.substr(1, close_bracket - 1));
        std::string_view rest = authority.substr(close_bracket + 1);
        if (rest.empty()) {
            port_out = 80;
            return true;
        }
        if (rest.front() != ':' || rest.size() == 1) {
            return false;
        }
        uint16_t p = 0;
        auto [ptr, ec] = std::from_chars(rest.data() + 1, rest.data() + rest.size(), p);
        if (ec != std::errc() || ptr != rest.data() + rest.size() || p == 0) {
            return false;
        }
        port_out = p;
        return true;
    }

    size_t colon = authority.find(':');
    if (colon == std::string_view::npos) {
        host_out = std::string(authority);
        port_out = 80;
        return !host_out.empty();
    }

    if (colon == 0 || colon + 1 >= authority.size()) {
        return false;
    }
    // Reject multiple colons outside IPv6 brackets
    if (authority.find(':', colon + 1) != std::string_view::npos) {
        return false;
    }

    host_out = std::string(authority.substr(0, colon));
    std::string_view port_sv = authority.substr(colon + 1);
    uint16_t p = 0;
    auto [ptr, ec] = std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), p);
    if (ec != std::errc() || ptr != port_sv.data() + port_sv.size() || p == 0) {
        return false;
    }
    port_out = p;
    return true;
}

bool isHopByHopHeader(std::string_view name) {
    return iequals(name, "Connection") ||
           iequals(name, "Proxy-Connection") ||
           iequals(name, "Keep-Alive") ||
           iequals(name, "Transfer-Encoding") ||
           iequals(name, "TE") ||
           iequals(name, "Trailer") ||
           iequals(name, "Upgrade");
}

} // namespace

// ============================================================================
// HttpRequestParser
// ============================================================================

ParseResult HttpRequestParser::feed(const uint8_t* data, size_t len) {
    if (complete_) {
        return ParseResult::Complete;
    }

    buffer_.append(reinterpret_cast<const char*>(data), len);

    const size_t header_end = buffer_.find("\r\n\r\n");
    if (header_end == std::string::npos) {
        if (buffer_.size() > kMaxHeaderBytes) {
            return ParseResult::Error400;
        }
        return ParseResult::NeedMoreData;
    }

    if (header_end + 4 > kMaxHeaderBytes) {
        return ParseResult::Error400;
    }

    std::string_view header_block(buffer_.data(), header_end);
    ParseResult res = parseHeadersBlock(header_block);
    if (res != ParseResult::Complete) {
        return res;
    }

    const size_t body_offset = header_end + 4;
    if (body_offset < buffer_.size()) {
        body_remainder_.assign(
            reinterpret_cast<const uint8_t*>(buffer_.data() + body_offset),
            reinterpret_cast<const uint8_t*>(buffer_.data() + buffer_.size()));
    }

    buffer_.clear();
    buffer_.shrink_to_fit();
    complete_ = true;
    return ParseResult::Complete;
}

bool HttpRequestParser::parseRequestLine(std::string_view line) {
    size_t sp1 = line.find(' ');
    if (sp1 == std::string_view::npos || sp1 == 0) {
        return false;
    }
    std::string_view method_sv = line.substr(0, sp1);
    if (!isValidToken(method_sv)) {
        return false;
    }

    size_t sp2 = line.find(' ', sp1 + 1);
    if (sp2 == std::string_view::npos || sp2 == sp1 + 1) {
        return false;
    }
    std::string_view target_sv = line.substr(sp1 + 1, sp2 - (sp1 + 1));
    std::string_view version_sv = line.substr(sp2 + 1);

    // Reject extra spaces in request line
    if (version_sv.find(' ') != std::string_view::npos) {
        return false;
    }

    if (version_sv == "HTTP/1.0") {
        request_.version_minor = 0;
    } else if (version_sv == "HTTP/1.1") {
        request_.version_minor = 1;
    } else {
        return false;
    }

    request_.method_str = std::string(method_sv);
    if (method_sv == "GET") {
        request_.method = HttpMethod::GET;
    } else if (method_sv == "POST") {
        request_.method = HttpMethod::POST;
    } else if (method_sv == "PUT") {
        request_.method = HttpMethod::PUT;
    } else if (method_sv == "DELETE") {
        request_.method = HttpMethod::DELETE_METHOD;
    } else if (method_sv == "HEAD") {
        request_.method = HttpMethod::HEAD;
    } else {
        // Unsupported method (e.g., CONNECT) -> reject as 400
        return false;
    }

    request_.raw_target = std::string(target_sv);
    return parseTargetUrl(target_sv);
}

bool HttpRequestParser::parseTargetUrl(std::string_view target) {
    if (target.empty()) {
        return false;
    }

    if (target.front() == '/') {
        // Origin-form: host will be resolved from Host header
        request_.path_and_query = std::string(target);
        return true;
    }

    // Absolute-URI form: http://host[:port][/path[?query]]
    constexpr std::string_view kHttpScheme = "http://";
    if (target.size() <= kHttpScheme.size() || !iequals(target.substr(0, kHttpScheme.size()), kHttpScheme)) {
        return false;
    }

    std::string_view rest = target.substr(kHttpScheme.size());
    size_t path_pos = rest.find_first_of("/?#");
    std::string_view authority = (path_pos == std::string_view::npos) ? rest : rest.substr(0, path_pos);

    if (!parseHostAndPort(authority, request_.host, request_.port)) {
        return false;
    }

    if (path_pos == std::string_view::npos) {
        request_.path_and_query = "/";
    } else if (rest[path_pos] == '/') {
        request_.path_and_query = std::string(rest.substr(path_pos));
    } else {
        request_.path_and_query = "/" + std::string(rest.substr(path_pos));
    }

    return true;
}

void HttpRequestParser::applyHostHeaderIfNeeded() {
    for (const auto& h : request_.headers) {
        if (iequals(h.name, "Host")) {
            if (request_.host.empty()) {
                parseHostAndPort(h.value, request_.host, request_.port);
            }
            break;
        }
    }

    if (!request_.host.empty()) {
        const bool is_ipv6 = request_.host.find(':') != std::string::npos;
        std::string formatted_host = is_ipv6 ? ("[" + request_.host + "]") : request_.host;
        if (request_.port != 80) {
            formatted_host += ":" + std::to_string(request_.port);
        }
        request_.host_header = formatted_host;
        request_.canonical_url = "http://" + toLower(formatted_host) + request_.path_and_query;
    }
}

ParseResult HttpRequestParser::parseHeadersBlock(std::string_view header_block) {
    size_t first_crlf = header_block.find("\r\n");
    std::string_view req_line = (first_crlf == std::string_view::npos)
                                    ? header_block
                                    : header_block.substr(0, first_crlf);

    if (!parseRequestLine(req_line)) {
        return ParseResult::Error400;
    }

    if (first_crlf != std::string_view::npos) {
        size_t pos = first_crlf + 2;
        while (pos <= header_block.size()) {
            size_t next_crlf = header_block.find("\r\n", pos);
            std::string_view line = (next_crlf == std::string_view::npos)
                                        ? header_block.substr(pos)
                                        : header_block.substr(pos, next_crlf - pos);

            if (!line.empty()) {
                // Reject obs-fold (leading whitespace)
                if (line.front() == ' ' || line.front() == '\t') {
                    return ParseResult::Error400;
                }
                size_t colon = line.find(':');
                if (colon == std::string_view::npos || colon == 0) {
                    return ParseResult::Error400;
                }
                std::string_view name = line.substr(0, colon);
                if (!isValidToken(name)) {
                    return ParseResult::Error400;
                }
                std::string_view val = trimOws(line.substr(colon + 1));

                if (iequals(name, "Content-Length")) {
                    if (val.empty()) {
                        return ParseResult::Error400;
                    }
                    size_t cl = 0;
                    auto [ptr, ec] = std::from_chars(val.data(), val.data() + val.size(), cl);
                    if (ec != std::errc() || ptr != val.data() + val.size()) {
                        return ParseResult::Error400;
                    }
                    if (request_.content_length.has_value() && *request_.content_length != cl) {
                        return ParseResult::Error400;
                    }
                    request_.content_length = cl;
                } else if (iequals(name, "Transfer-Encoding")) {
                    if (toLower(val).find("chunked") != std::string::npos) {
                        request_.has_chunked_encoding = true;
                    }
                }

                request_.headers.push_back(HttpHeader{std::string(name), std::string(val)});
            }

            if (next_crlf == std::string_view::npos) {
                break;
            }
            pos = next_crlf + 2;
        }
    }

    applyHostHeaderIfNeeded();
    if (request_.host.empty()) {
        return ParseResult::Error400;
    }

    // Request chunked encoding without Content-Length is unsupported in HTTP/1.0 proxy
    if (request_.has_chunked_encoding && !request_.content_length.has_value()) {
        return ParseResult::Error400;
    }

    return ParseResult::Complete;
}

std::string HttpRequestParser::serializeForUpstream() const {
    std::string out;
    out.reserve(512);

    out += request_.method_str;
    out += ' ';
    out += request_.path_and_query;
    out += " HTTP/1.0\r\n";

    out += "Host: ";
    out += request_.host_header;
    out += "\r\n";

    for (const auto& h : request_.headers) {
        if (iequals(h.name, "Host") || isHopByHopHeader(h.name)) {
            continue;
        }
        out += h.name;
        out += ": ";
        out += h.value;
        out += "\r\n";
    }

    out += "Connection: close\r\n\r\n";
    return out;
}

// ============================================================================
// ChunkedDecoder
// ============================================================================

ChunkedDecoder::Status ChunkedDecoder::decode(const uint8_t* data, size_t len, std::vector<uint8_t>& out) {
    size_t idx = 0;

    while (idx < len) {
        switch (state_) {
            case State::ReadChunkSize: {
                char c = static_cast<char>(data[idx++]);
                line_buf_.push_back(c);
                if (line_buf_.size() > 1024) {
                    return Status::Error;
                }
                if (line_buf_.size() >= 2 &&
                    line_buf_[line_buf_.size() - 2] == '\r' &&
                    line_buf_[line_buf_.size() - 1] == '\n') {
                    std::string_view line(line_buf_.data(), line_buf_.size() - 2);
                    size_t semi = line.find(';');
                    if (semi != std::string_view::npos) {
                        line = line.substr(0, semi);
                    }
                    line = trimOws(line);
                    if (line.empty()) {
                        return Status::Error;
                    }
                    size_t chunk_sz = 0;
                    auto [ptr, ec] = std::from_chars(line.data(), line.data() + line.size(), chunk_sz, 16);
                    if (ec != std::errc() || ptr != line.data() + line.size()) {
                        return Status::Error;
                    }
                    line_buf_.clear();
                    if (chunk_sz == 0) {
                        state_ = State::ReadTrailers;
                    } else {
                        current_chunk_remaining_ = chunk_sz;
                        state_ = State::ReadChunkData;
                    }
                }
                break;
            }
            case State::ReadChunkData: {
                size_t avail = len - idx;
                size_t to_copy = std::min(avail, current_chunk_remaining_);
                out.insert(out.end(), data + idx, data + idx + to_copy);
                idx += to_copy;
                current_chunk_remaining_ -= to_copy;
                if (current_chunk_remaining_ == 0) {
                    state_ = State::ReadChunkCrlf;
                }
                break;
            }
            case State::ReadChunkCrlf: {
                char c = static_cast<char>(data[idx++]);
                line_buf_.push_back(c);
                if (line_buf_.size() == 2) {
                    if (line_buf_ != "\r\n") {
                        return Status::Error;
                    }
                    line_buf_.clear();
                    state_ = State::ReadChunkSize;
                }
                break;
            }
            case State::ReadTrailers: {
                char c = static_cast<char>(data[idx++]);
                line_buf_.push_back(c);
                if (line_buf_.size() > 8192) {
                    return Status::Error;
                }
                if (line_buf_.size() >= 2 &&
                    line_buf_[line_buf_.size() - 2] == '\r' &&
                    line_buf_[line_buf_.size() - 1] == '\n') {
                    if (line_buf_.size() == 2) {
                        line_buf_.clear();
                        state_ = State::Done;
                        return Status::Complete;
                    }
                    line_buf_.clear();
                }
                break;
            }
            case State::Done:
                return Status::Complete;
        }
    }

    return (state_ == State::Done) ? Status::Complete : Status::InProgress;
}

// ============================================================================
// HttpResponseParser
// ============================================================================

ParseResult HttpResponseParser::feed(const uint8_t* data, size_t len) {
    if (headers_complete_) {
        return ParseResult::Complete;
    }

    buffer_.append(reinterpret_cast<const char*>(data), len);

    const size_t header_end = buffer_.find("\r\n\r\n");
    if (header_end == std::string::npos) {
        if (buffer_.size() > kMaxResponseHeaderBytes) {
            return ParseResult::Error502;
        }
        return ParseResult::NeedMoreData;
    }

    if (header_end + 4 > kMaxResponseHeaderBytes) {
        return ParseResult::Error502;
    }

    std::string_view header_block(buffer_.data(), header_end);
    ParseResult res = parseHeadersBlock(header_block);
    if (res != ParseResult::Complete) {
        return res;
    }

    const size_t body_offset = header_end + 4;
    if (body_offset < buffer_.size()) {
        body_remainder_.assign(
            reinterpret_cast<const uint8_t*>(buffer_.data() + body_offset),
            reinterpret_cast<const uint8_t*>(buffer_.data() + buffer_.size()));
    }

    buffer_.clear();
    buffer_.shrink_to_fit();
    headers_complete_ = true;
    return ParseResult::Complete;
}

bool HttpResponseParser::parseStatusLine(std::string_view line) {
    size_t sp1 = line.find(' ');
    if (sp1 == std::string_view::npos) {
        return false;
    }
    std::string_view version_sv = line.substr(0, sp1);
    if (version_sv == "HTTP/1.0") {
        head_.version_minor = 0;
    } else if (version_sv == "HTTP/1.1") {
        head_.version_minor = 1;
    } else {
        return false;
    }

    std::string_view rest = line.substr(sp1 + 1);
    size_t sp2 = rest.find(' ');
    std::string_view code_sv = (sp2 == std::string_view::npos) ? rest : rest.substr(0, sp2);

    if (code_sv.size() != 3) {
        return false;
    }
    int code = 0;
    auto [ptr, ec] = std::from_chars(code_sv.data(), code_sv.data() + code_sv.size(), code);
    if (ec != std::errc() || ptr != code_sv.data() + code_sv.size() || code < 100 || code > 599) {
        return false;
    }

    head_.status_code = code;
    head_.reason_phrase = (sp2 == std::string_view::npos)
                              ? std::string("OK")
                              : std::string(rest.substr(sp2 + 1));
    return true;
}

ParseResult HttpResponseParser::parseHeadersBlock(std::string_view header_block) {
    size_t first_crlf = header_block.find("\r\n");
    std::string_view status_line = (first_crlf == std::string_view::npos)
                                       ? header_block
                                       : header_block.substr(0, first_crlf);

    if (!parseStatusLine(status_line)) {
        return ParseResult::Error502;
    }

    if (first_crlf != std::string_view::npos) {
        size_t pos = first_crlf + 2;
        while (pos <= header_block.size()) {
            size_t next_crlf = header_block.find("\r\n", pos);
            std::string_view line = (next_crlf == std::string_view::npos)
                                        ? header_block.substr(pos)
                                        : header_block.substr(pos, next_crlf - pos);

            if (!line.empty()) {
                size_t colon = line.find(':');
                if (colon == std::string_view::npos || colon == 0) {
                    return ParseResult::Error502;
                }
                std::string_view name = line.substr(0, colon);
                if (!isValidToken(name)) {
                    return ParseResult::Error502;
                }
                std::string_view val = trimOws(line.substr(colon + 1));

                if (iequals(name, "Content-Length")) {
                    size_t cl = 0;
                    auto [ptr, ec] = std::from_chars(val.data(), val.data() + val.size(), cl);
                    if (ec != std::errc() || ptr != val.data() + val.size()) {
                        return ParseResult::Error502;
                    }
                    head_.content_length = cl;
                } else if (iequals(name, "Transfer-Encoding")) {
                    if (toLower(val).find("chunked") != std::string::npos) {
                        head_.is_chunked = true;
                    }
                } else if (iequals(name, "Content-Type")) {
                    head_.content_type = std::string(val);
                }

                head_.headers.push_back(HttpHeader{std::string(name), std::string(val)});
            }

            if (next_crlf == std::string_view::npos) {
                break;
            }
            pos = next_crlf + 2;
        }
    }

    return ParseResult::Complete;
}

std::vector<uint8_t> HttpResponseParser::takeBodyRemainder() {
    std::vector<uint8_t> rem;
    rem.swap(body_remainder_);
    return rem;
}

std::string HttpResponseParser::serializeHeadersForClient(bool is_head_request) const {
    std::string out;
    out.reserve(512);

    out += "HTTP/1.0 ";
    out += std::to_string(head_.status_code);
    out += ' ';
    out += head_.reason_phrase;
    out += "\r\n";

    for (const auto& h : head_.headers) {
        if (isHopByHopHeader(h.name)) {
            continue;
        }
        // If upstream used chunked encoding, we dechunk on the fly, so omit Content-Length mismatch
        if (head_.is_chunked && iequals(h.name, "Content-Length")) {
            continue;
        }
        out += h.name;
        out += ": ";
        out += h.value;
        out += "\r\n";
    }

    if (is_head_request && head_.content_length.has_value()) {
        // Content-Length already copied above if present
    }

    out += "Connection: close\r\n\r\n";
    return out;
}

} // namespace proxy::http