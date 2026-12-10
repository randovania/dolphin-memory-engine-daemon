#ifndef DOLPHIN_MEMORY_ENGINE_DAEMON_LOGFORMAT_H
#define DOLPHIN_MEMORY_ENGINE_DAEMON_LOGFORMAT_H

#include <cstdint>
#include <ostream>
#include <vector>

struct MemoryOperation;
struct ReadArrayOperation;
enum class MemoryAccessFailure;

// Values that format themselves for log lines when streamed, e.g. Log::debug("At ", Log::Address{0x80001234}).
// Log::debug only streams its arguments when debug output is on, so nothing is formatted otherwise. Each restores the
// stream's format afterwards, so a hex address doesn't turn later numbers in the same line into hex
namespace Log {
    // Streams as 0x followed by 8 hex digits, e.g. 0x80001234
    struct Address {
        uint32_t value;
    };

    // Streams like Randovania's MemoryOperation.__str__, e.g. "At *0x80001234 +0010, read 4 bytes", so a line can be
    // matched against the same operation in Randovania's log. Adds where a pointer resolved to, which only the daemon
    // knows. Describes what was requested, the same whether or not it succeeded: a failed operation's line follows it
    // with an AccessFailureReason
    struct OperationSummary {
        const MemoryOperation& op;
        uint32_t baseAddress;
        uint32_t effectiveAddress;
    };

    // Streams in the same style, e.g. "At 0x80001234, read 4 x 8 bytes with a stride of 16"
    struct ReadArraySummary {
        const ReadArrayOperation& op;
    };

    // Streams why a read or write of console memory failed, e.g. "invalid address"
    struct AccessFailureReason {
        MemoryAccessFailure value;
    };

    // A memory operation that failed, by its index in the request
    struct FailedOperation {
        int index;
        MemoryAccessFailure reason;
    };

    // Streams a request's failed operations, e.g. "1 (invalid address), 3 (Dolphin read failed)"
    struct FailedOperations {
        const std::vector<FailedOperation>& operations;
    };

    std::ostream& operator<<(std::ostream& out, Address address);
    std::ostream& operator<<(std::ostream& out, const OperationSummary& summary);
    std::ostream& operator<<(std::ostream& out, const ReadArraySummary& summary);
    std::ostream& operator<<(std::ostream& out, AccessFailureReason reason);
    std::ostream& operator<<(std::ostream& out, const FailedOperations& failed);
}

#endif //DOLPHIN_MEMORY_ENGINE_DAEMON_LOGFORMAT_H
