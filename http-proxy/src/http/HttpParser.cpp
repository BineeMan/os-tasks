#include "http/HttpParser.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <string_view>

namespace proxy::http {
    namespace {
        std::string_view trimStringView(std::string_view sv) {
            while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
                sv.remove_prefix(1);
            }
            while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
                sv.remove_suffix(1);
            }
            return sv;
        }

        std::string toLowerCase(std::string_view sv) {
            std::string out(sv);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return out;
        }

        bool stringViewEquals(std::string_view a, std::string_view b) {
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

        bool isHopByHopHeader(std::string_view name) {
            return stringViewEquals(name, "Connection") ||
                   stringViewEquals(name, "Proxy-Connection") ||
                   stringViewEquals(name, "Keep-Alive");
        }

        bool parsePort(std::string_view sv, uint16_t& port_out) {
            if (sv.empty()) {
                return false;
            }
            uint32_t val = 0;
            auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
            if (ec != std::errc{} || ptr != sv.data() + sv.size() || val == 0 || val > 65535) {
                return false;
            }
            port_out = static_cast<uint16_t>(val);
            return true;
        }
    }

    ParseResult HttpRequestParser::feed(const char* data, size_t len) {
        if (complete_) {
            return ParseResult::Complete;
        }

        buffer_.append(data, len);
        const size_t header_end = buffer_.find("\r\n\r\n");
        if (header_end == std::string::npos) {
            if (buffer_.size() > kMaxHeaderBytes) {
                return ParseResult::Error400;
            }
            return ParseResult::Incomplete;
        }
        if (header_end > kMaxHeaderBytes) {
            return ParseResult::Error400;
        }

        std::string_view block(buffer_.data(), header_end);
        const size_t first_crlf = block.find("\r\n");
        if (first_crlf == std::string_view::npos) {
            return ParseResult::Error400;
        }

        if (!parseRequestLine(block.substr(0, first_crlf))) {
            return ParseResult::Error400;
        }

        size_t pos = first_crlf + 2;
        while (pos < block.size()) {
            const size_t next_crlf = block.find("\r\n", pos);
            std::string_view line = (next_crlf == std::string_view::npos)
                                        ? block.substr(pos)
                                        : block.substr(pos, next_crlf - pos);
            pos = (next_crlf == std::string_view::npos) ? block.size() : next_crlf + 2;

            if (line.empty()) {
                continue;
            }

            const size_t colon = line.find(':');
            if (colon == std::string_view::npos || colon == 0) {
                return ParseResult::Error400;
            }

            std::string_view name = trimStringView(line.substr(0, colon));
            std::string_view value = trimStringView(line.substr(colon + 1));
            if (name.empty()) {
                return ParseResult::Error400;
            }

            if (stringViewEquals(name, "Host") && request_.host.empty()) {
                if (!parseHostPort(value)) {
                    return ParseResult::Error400;
                }
            }

            request_.headers.push_back(HttpHeader{std::string(name), std::string(value)});
        }

        if (request_.host.empty()) {
            return ParseResult::Error400;
        }

        finalizeCanonicalUrl();
        complete_ = true;
        buffer_.clear();
        buffer_.shrink_to_fit();
        return ParseResult::Complete;
    }

    bool HttpRequestParser::parseRequestLine(std::string_view line) {
        const size_t sp1 = line.find(' ');
        if (sp1 == std::string_view::npos) {
            return false;
        }
        const size_t sp2 = line.find(' ', sp1 + 1);
        if (sp2 == std::string_view::npos) {
            return false;
        }

        std::string_view method = line.substr(0, sp1);
        std::string_view target = line.substr(sp1 + 1, sp2 - (sp1 + 1));
        std::string_view version = trimStringView(line.substr(sp2 + 1));

        if (method != "GET") {
            return false;
        }
        if (version != "HTTP/1.0" && version != "HTTP/1.1") {
            return false;
        }

        request_.method = HttpMethod::GET;
        request_.method_str = "GET";
        return parseTargetUri(target);
    }

    bool HttpRequestParser::parseTargetUri(std::string_view target) {
        if (target.empty()) {
            return false;
        }

        // Origin-form: GET /index.html HTTP/1.0 (host will be read from Host header)
        if (target.front() == '/') {
            request_.path = std::string(target);
            return true;
        }

        // Absolute-form: GET http://example.com:8080/path HTTP/1.0
        constexpr std::string_view kHttpPrefix = "http://";
        if (target.size() <= kHttpPrefix.size() || !stringViewEquals(target.substr(0, kHttpPrefix.size()), kHttpPrefix)) {
            return false;
        }

        std::string_view rest = target.substr(kHttpPrefix.size());
        const size_t slash = rest.find('/');
        std::string_view authority = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
        request_.path = (slash == std::string_view::npos) ? "/" : std::string(rest.substr(slash));

        return parseHostPort(authority);
    }

    bool HttpRequestParser::parseHostPort(std::string_view authority) {
        authority = trimStringView(authority);
        if (authority.empty()) {
            return false;
        }

        // IPv6 literal in brackets: [::1]:8080
        if (authority.front() == '[') {
            const size_t close_bracket = authority.find(']');
            if (close_bracket == std::string_view::npos || close_bracket == 1) {
                return false;
            }
            request_.host = toLowerCase(authority.substr(1, close_bracket - 1));
            if (close_bracket + 1 < authority.size()) {
                if (authority[close_bracket + 1] != ':') {
                    return false;
                }
                if (!parsePort(authority.substr(close_bracket + 2), request_.port)) {
                    return false;
                }
            } else {
                request_.port = 80;
            }
            return true;
        }

        const size_t colon = authority.find(':');
        if (colon != std::string_view::npos) {
            if (colon == 0) {
                return false;
            }
            request_.host = toLowerCase(authority.substr(0, colon));
            if (!parsePort(authority.substr(colon + 1), request_.port)) {
                return false;
            }
        } else {
            request_.host = toLowerCase(authority);
            request_.port = 80;
        }

        return !request_.host.empty();
    }

    void HttpRequestParser::finalizeCanonicalUrl() {
        if (request_.port == 80) {
            request_.host_header = request_.host;
            request_.canonical_url = "http://" + request_.host + request_.path;
        } else {
            request_.host_header = request_.host + ":" + std::to_string(request_.port);
            request_.canonical_url = "http://" + request_.host_header + request_.path;
        }
    }

    std::string HttpRequestParser::serializeForUpstream() const {
        std::string out;
        out.reserve(256);

        out += "GET ";
        out += request_.path;
        out += " HTTP/1.0\r\n";

        out += "Host: ";
        out += request_.host_header;
        out += "\r\n";

        for (const auto& h: request_.headers) {
            if (stringViewEquals(h.name, "Host") || isHopByHopHeader(h.name)) {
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

    // ===================== HttpResponseParser =====================

    ParseResult HttpResponseParser::feed(const char* data, size_t len) {
        if (complete_) {
            return ParseResult::Complete;
        }

        buffer_.append(data, len);
        const size_t header_end = buffer_.find("\r\n\r\n");
        if (header_end == std::string::npos) {
            if (buffer_.size() > kMaxHeaderBytes) {
                return ParseResult::Error502;
            }
            return ParseResult::Incomplete;
        }
        if (header_end > kMaxHeaderBytes) {
            return ParseResult::Error502;
        }

        std::string_view block(buffer_.data(), header_end);
        const size_t first_crlf = block.find("\r\n");
        if (first_crlf == std::string_view::npos) {
            return ParseResult::Error502;
        }

        if (!parseStatusLine(block.substr(0, first_crlf))) {
            return ParseResult::Error502;
        }

        size_t pos = first_crlf + 2;
        while (pos < block.size()) {
            const size_t next_crlf = block.find("\r\n", pos);
            std::string_view line = (next_crlf == std::string_view::npos)
                                        ? block.substr(pos)
                                        : block.substr(pos, next_crlf - pos);
            pos = (next_crlf == std::string_view::npos) ? block.size() : next_crlf + 2;

            if (line.empty()) {
                continue;
            }

            const size_t colon = line.find(':');
            if (colon == std::string_view::npos || colon == 0) {
                return ParseResult::Error502;
            }

            std::string_view name = trimStringView(line.substr(0, colon));
            std::string_view value = trimStringView(line.substr(colon + 1));

            if (stringViewEquals(name, "Content-Length")) {
                size_t cl = 0;
                auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), cl);
                if (ec != std::errc{} || ptr != value.data() + value.size()) {
                    return ParseResult::Error502;
                }
                head_.content_length = cl;
            } else if (stringViewEquals(name, "Content-Type")) {
                head_.content_type = std::string(value);
            }

            head_.headers.push_back(HttpHeader{std::string(name), std::string(value)});
        }

        const size_t body_start = header_end + 4;
        if (body_start < buffer_.size()) {
            body_remainder_.assign(
                reinterpret_cast<const uint8_t *>(buffer_.data() + body_start),
                reinterpret_cast<const uint8_t *>(buffer_.data() + buffer_.size()));
        }

        complete_ = true;
        buffer_.clear();
        buffer_.shrink_to_fit();
        return ParseResult::Complete;
    }

    bool HttpResponseParser::parseStatusLine(std::string_view line) {
        const size_t sp1 = line.find(' ');
        if (sp1 == std::string_view::npos) {
            return false;
        }

        std::string_view version = line.substr(0, sp1);
        if (version != "HTTP/1.0" && version != "HTTP/1.1") {
            return false;
        }
        head_.http_version = std::string(version);

        std::string_view rest = trimStringView(line.substr(sp1 + 1));
        const size_t sp2 = rest.find(' ');
        std::string_view code_sv = (sp2 == std::string_view::npos) ? rest : rest.substr(0, sp2);

        int code = 0;
        auto [ptr, ec] = std::from_chars(code_sv.data(), code_sv.data() + code_sv.size(), code);
        if (ec != std::errc{} || ptr != code_sv.data() + code_sv.size() || code < 100 || code > 599) {
            return false;
        }

        head_.status_code = code;
        head_.status_text = (sp2 == std::string_view::npos)
                                ? ""
                                : std::string(trimStringView(rest.substr(sp2 + 1)));
        return true;
    }

    std::string HttpResponseParser::serializeHeadersForClient() const {
        std::string out;
        out.reserve(512);

        out += "HTTP/1.0 ";
        out += std::to_string(head_.status_code);
        if (!head_.status_text.empty()) {
            out += ' ';
            out += head_.status_text;
        }
        out += "\r\n";

        for (const auto& h: head_.headers) {
            if (isHopByHopHeader(h.name)) {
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
}
