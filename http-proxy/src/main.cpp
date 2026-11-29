#include "core/Config.hpp"
#include "core/Logger.hpp"
#include "core/ProxyServer.hpp"
#include "core/SignalHandler.hpp"

#include <exception>
#include <string>

int main(int argc, char* argv[]) {
    using proxy::core::Config;
    using proxy::core::Logger;
    using proxy::core::ProxyServer;
    using proxy::core::SignalHandler;

    try {
        SignalHandler::blockTerminationSignals();

        const auto cfg_opt = Config::parseArgs(argc, argv);
        if (!cfg_opt.has_value()) {
            return 0;
        }

        ProxyServer server(*cfg_opt);
        server.run();
        return 0;
    } catch (const std::exception& ex) {
        Logger::instance().error(std::string("Fatal error: ") + ex.what());
        return 1;
    }
}