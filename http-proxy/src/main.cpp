#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/ProxyServer.hpp"
#include "core/SignalHandler.hpp"

#include <exception>
#include <string>

int main(int argc, char* argv[]) {
    try {
        proxy::core::SignalHandler::blockTerminationSignals();

        const auto cfg_opt = proxy::core::Config::parseArgs(argc, argv);
        if (!cfg_opt.has_value()) {
            return 0;
        }

        proxy::core::ProxyServer server(*cfg_opt);
        server.run();
        return 0;
    } catch (const std::exception& ex) {
        proxy::core::Logger::instance().error(std::string("Fatal error: ") + ex.what());
        return 1;
    }
}