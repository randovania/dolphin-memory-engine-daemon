#ifndef DOLPHIN_MEMORY_ENGINE_DAEMON_LOG_H
#define DOLPHIN_MEMORY_ENGINE_DAEMON_LOG_H

#include <iostream>
#include <sstream>
#include <string_view>

// Each function writes one line built from its arguments, prefixed with its level, e.g.
// Log::info("Listening on port ", port) writes "[INFO] Listening on port 43673".
// Errors and warnings go to stderr, info and debug to stdout. Debug lines are written only when debugEnabled is set
namespace Log {
    // Set by the --debug command-line flag
    inline bool debugEnabled = false;

    // The line is built in its own stream, so manipulators such as std::hex don't carry over to later output
    template <typename... Args>
    void write(std::ostream& out, const std::string_view level, const Args&... args) {
        std::ostringstream line;
        line << '[' << level << "] ";
        (line << ... << args);
        out << line.str() << std::endl;
    }

    template <typename... Args>
    void error(const Args&... args) {
        write(std::cerr, "ERROR", args...);
    }

    template <typename... Args>
    void warning(const Args&... args) {
        write(std::cerr, "WARNING", args...);
    }

    template <typename... Args>
    void info(const Args&... args) {
        write(std::cout, "INFO", args...);
    }

    template <typename... Args>
    void debug(const Args&... args) {
        if (debugEnabled) {
            write(std::cout, "DEBUG", args...);
        }
    }
}

#endif //DOLPHIN_MEMORY_ENGINE_DAEMON_LOG_H
