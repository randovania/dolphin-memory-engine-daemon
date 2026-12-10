#include "Daemon.h"

#include <algorithm>
#include <sys/capability.h>

#include "Log.h"

using boost::asio::ip::tcp;

Daemon::Daemon(boost::asio::io_context &io_context)  : acceptor_(io_context), signals_(io_context, SIGINT, SIGTERM) {
}

void Daemon::start() {
    cap_t caps = cap_get_proc();
    cap_flag_value_t value = CAP_CLEAR;
    cap_get_flag(caps, CAP_SYS_PTRACE, CAP_EFFECTIVE, &value);
    cap_free(caps);

    if (value != CAP_SET) {
        Log::error("This program requires CAP_SYS_PTRACE");
        return;
    }

    const tcp::endpoint endpoint(boost::asio::ip::make_address("127.0.0.1"), DAEMON_PORT);
    acceptor_.open(endpoint.protocol());
    acceptor_.set_option(tcp::acceptor::reuse_address(true));
    acceptor_.bind(endpoint);
    acceptor_.listen();

    Log::info("Listening on TCP 127.0.0.1:", DAEMON_PORT);

    acceptSignals();
    acceptData();

}

void Daemon::acceptData() {
    acceptor_.async_accept([this](const boost::system::error_code &error, tcp::socket socket) {
        if (!error) {
            boost::system::error_code endpointError;
            const auto remoteEndpoint = socket.remote_endpoint(endpointError);
            if (endpointError) {
                // Usually the client already disconnected, which the session reports on its first read
                Log::info("Connection open from an unknown address: ", endpointError.message());
            } else {
                Log::info("Connection open from ", remoteEndpoint);
            }
            std::erase_if(sessions_,
                          [](const std::weak_ptr<Session>& s) { return s.expired(); });
            const auto session = std::make_shared<Session>(std::move(socket));
            sessions_.push_back(session);
            session->startSession();
            acceptData();
        } else if (error == boost::asio::error::operation_aborted) {
            // The acceptor was closed on shutdown
            Log::info("Stopped accepting connections");
        } else {
            Log::error("Stopped accepting connections: ", error.message());
        }
    });
}

void Daemon::acceptSignals() {
    signals_.async_wait(
        [this](const boost::system::error_code error, int signal_number) {
            if (!error) {
                Log::info("Received signal ", signal_number, " - shutting down");
                acceptor_.close();
                for (auto& weakSession : sessions_) {
                    if (const auto session = weakSession.lock()) {
                        session->close();
                    }
                }
            }
        });
}