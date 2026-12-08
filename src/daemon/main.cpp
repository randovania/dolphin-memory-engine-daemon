#include <iostream>
#include <string_view>
#include <unistd.h>
#include <boost/asio/io_context.hpp>
#include "Daemon.h"
#include "Log.h"

int main(int argc, char* argv[]) {
    for (int i = 1; i < argc; i++) {
        const std::string_view arg = argv[i];
        if (arg == "--debug") {
            Log::debugEnabled = true;
        } else {
            Log::error("Unknown argument: ", arg);
            std::cerr << "Usage: " << argv[0] << " [--debug]" << std::endl;
            return 1;
        }
    }

    signal(SIGPIPE, SIG_IGN);

    try {
        boost::asio::io_context io_context;

        Daemon daemon(io_context);
        daemon.start();

        io_context.run();

        Log::info("Exiting");
    }
    catch (std::exception& e)
    {
        Log::error("Exception: ", e.what());
    }

    return 0;
}
