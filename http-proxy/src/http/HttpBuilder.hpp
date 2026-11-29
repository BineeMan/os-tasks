#pragma once

#include <string>
#include <string_view>

namespace proxy::http {

    class HttpBuilder {
    public:
        static std::string buildErrorResponse(int status_code, std::string_view details);

        static std::string badRequest(std::string_view details = "Malformed HTTP request.") {
            return buildErrorResponse(400, details);
        }
        static std::string internalServerError(std::string_view details = "Internal proxy error.") {
            return buildErrorResponse(500, details);
        }
        static std::string badGateway(std::string_view details = "Upstream server error.") {
            return buildErrorResponse(502, details);
        }
        static std::string serviceUnavailable(std::string_view details = "Proxy connection queue is full.") {
            return buildErrorResponse(503, details);
        }
        static std::string gatewayTimeout(std::string_view details = "Upstream server timed out.") {
            return buildErrorResponse(504, details);
        }

    private:
        static std::string_view statusText(int status_code) noexcept;
    };

} // namespace proxy::http