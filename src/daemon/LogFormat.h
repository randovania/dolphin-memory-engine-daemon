#ifndef DOLPHIN_MEMORY_ENGINE_DAEMON_LOGFORMAT_H
#define DOLPHIN_MEMORY_ENGINE_DAEMON_LOGFORMAT_H

#include <cstdint>
#include <ostream>

struct MemoryOperation;
struct ReadArrayOperation;

// Values that format themselves for log lines when streamed, e.g. Log::debug("At ", Log::Address{0x80001234}).
// Log::debug only streams its arguments when debug output is on, so nothing is formatted otherwise. Each restores the
// stream's format afterwards, so a hex address doesn't turn later numbers in the same line into hex
namespace Log {
    // Streams as 0x followed by 8 hex digits, e.g. 0x80001234
    struct Address {
        uint32_t value;
    };

    // Streams like Randovania's MemoryOperation.__str__, e.g. "At *0x80001234 +0010, read 4 bytes", so a line can be
    // matched against the same operation in Randovania's log. Adds what only the daemon knows: where a pointer
    // resolved to, and why the operation failed
    struct OperationSummary {
        const MemoryOperation& op;
        uint32_t baseAddress;
        uint32_t effectiveAddress;
        // False if the address, or for a pointer the pointer itself, can't be used
        bool addressValid;
        bool successful;
    };

    // Streams in the same style, e.g. "At 0x80001234, read 4 x 8 bytes with a stride of 16"
    struct ReadArraySummary {
        const ReadArrayOperation& op;
    };

    std::ostream& operator<<(std::ostream& out, Address address);
    std::ostream& operator<<(std::ostream& out, const OperationSummary& summary);
    std::ostream& operator<<(std::ostream& out, const ReadArraySummary& summary);
}

#endif //DOLPHIN_MEMORY_ENGINE_DAEMON_LOGFORMAT_H
