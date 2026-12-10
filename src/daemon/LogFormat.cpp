#include "LogFormat.h"

#include <boost/io/ios_state.hpp>
#include <cstdlib>
#include <iomanip>

#include "Session.h"

namespace Log {
    std::ostream& operator<<(std::ostream& out, const Address address) {
        boost::io::ios_all_saver restoreFormat(out);
        return out << "0x" << std::hex << std::setfill('0') << std::setw(8) << address.value;
    }

    std::ostream& operator<<(std::ostream& out, const OperationSummary& summary) {
        const MemoryOperation& op = summary.op;
        boost::io::ios_all_saver restoreFormat(out);

        out << "At ";
        if (op.hasOffset) {
            out << '*' << Address{summary.baseAddress} << ' ' << (op.offset < 0 ? '-' : '+')
                << std::hex << std::setfill('0') << std::setw(4) << std::abs(op.offset) << std::dec;
        } else {
            out << Address{summary.baseAddress};
        }
        out << ", ";

        if (op.hasRead) {
            out << "read " << static_cast<int>(op.byteCount) << " bytes";
        }
        if (op.hasWrite) {
            if (op.hasRead) {
                out << " and ";
            }
            out << "write " << std::hex << std::setfill('0');
            for (const uint8_t byte : op.writeBytes) {
                out << std::setw(2) << static_cast<int>(byte);
            }
        }

        if (op.hasOffset) {
            out << " (resolved to " << Address{summary.effectiveAddress} << ")";
        }
        return out;
    }

    std::ostream& operator<<(std::ostream& out, const ReadArraySummary& summary) {
        const ReadArrayOperation& op = summary.op;
        return out << "At " << Address{op.address} << ", read " << op.count << " x " << op.size
                   << " bytes with a stride of " << op.stride;
    }

    std::ostream& operator<<(std::ostream& out, const AccessFailureReason reason) {
        switch (reason.value) {
            case MemoryAccessFailure::InvalidAddress:
                return out << "invalid address";
            case MemoryAccessFailure::DolphinReadFailed:
                return out << "Dolphin read failed";
            case MemoryAccessFailure::DolphinWriteFailed:
                return out << "Dolphin write failed";
        }
        return out;
    }

    std::ostream& operator<<(std::ostream& out, const FailedOperations& failed) {
        const char* separator = "";
        for (const FailedOperation& operation : failed.operations) {
            out << separator << operation.index << " (" << AccessFailureReason{operation.reason} << ")";
            separator = ", ";
        }
        return out;
    }
}
