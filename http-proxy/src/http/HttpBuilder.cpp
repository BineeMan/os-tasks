#include "http/HttpBuilder.hpp"

namespace proxy::http {

    std::string_view HttpBuilder::statusText(int status_code) noexcept {
        switch (status_code) {
            case 400: return "Bad Request";
            case 500: return "Internal Server Error";
            case 502: return "Bad Gateway";
            case 503: return "Service Unavailable";
            case 504: return "Gateway Timeout";
            default:  return "Error";
        }
    }

    std::string HttpBuilder::buildErrorResponse(int status_code, std::string_view details) {
        const std::string_view reason = statusText(status_code);

        std::string body;
        body.reserve(reason.size() + details.size() + 32);
        body += std::to_string(status_code);
        body += ' ';
        body += reason;
        body += "\n";
        body += details;
        body += "\n";

        std::string resp;
        resp.reserve(body.size() + 160);
        resp += "HTTP/1.0 ";
        resp += std::to_string(status_code);
        resp += ' ';
        resp += reason;
        resp += "\r\n";
        resp += "Content-Type: text/plain; charset=utf-8\r\n";
        resp += "Content-Length: " + std::to_string(body.size()) + "\r\n";
        resp += "Connection: close\r\n\r\n";
        resp += body;

        return resp;
    }

}