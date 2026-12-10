#ifndef DOLPHIN_MEMORY_ENGINE_DAEMON_SESSION_H
#define DOLPHIN_MEMORY_ENGINE_DAEMON_SESSION_H

#include <boost/asio/ip/tcp.hpp>
#include <chrono>
#include <optional>
#include <vector>
#include <algorithm>
#include <cstdint>

constexpr uint32_t API_VERSION = 2;
constexpr uint32_t MAX_INPUT_BYTES = 256;
constexpr uint32_t MAX_ABSOLUTE_ADDRESSES = 16;
constexpr uint32_t MAX_OUTPUT_BYTES = 256;
constexpr uint32_t DMED_MAJOR_VERSION = 0;
constexpr uint32_t DMED_MINOR_VERSION = 2;

// Wire layout for MemoryOperations: [type(1)] [keep_alive(1)] [operationsCount(1)] [absolute_addresses_count(1)]
//              [addresses(MAX_ABSOLUTE_ADDRESSES × 4)] [data(MAX_INPUT_BYTES)]

constexpr size_t MEMORY_OPERATIONS_PACKET_MAX_SIZE = 4 + MAX_ABSOLUTE_ADDRESSES * sizeof(uint32_t) + MAX_INPUT_BYTES;
//Wire layout for ReadArrayOperation [type(1)] [keep_alive(1)] [address(4)] [count(2)] [size(2)] [stride(2)]
constexpr size_t READ_ARRAY_OPERATION_PACKET_MAX_SIZE = 2 + sizeof(uint32_t) + 3 * sizeof(uint16_t);

// ApiInfo requests carry only the first two bytes: [type(1)] [keep_alive(1)]

constexpr size_t REQUEST_PACKET_MAX_SIZE = std::max(MEMORY_OPERATIONS_PACKET_MAX_SIZE, READ_ARRAY_OPERATION_PACKET_MAX_SIZE);
constexpr size_t REQUEST_PACKET_BODY_MAX_SIZE = REQUEST_PACKET_MAX_SIZE - 2;

struct RequestPacket {
    enum class RequestType : uint8_t {
        ApiInfo = 0,
        MemoryOperations = 1,
        ReadArrayOperation = 2
    };
    RequestType type;
    uint8_t keep_alive;
    uint8_t data[REQUEST_PACKET_BODY_MAX_SIZE];
};

struct BulkMemoryOperation {
    uint8_t operationsCount;
    uint8_t absolute_addresses_count;
    std::vector<uint32_t> addresses;
    uint8_t data[MAX_INPUT_BYTES];
};

struct MemoryOperation {
    bool hasRead: 1;
    bool hasWrite: 1;
    bool isWord: 1;
    bool hasOffset: 1;
    uint8_t addressIndex: 4;

    uint8_t byteCount;
    int16_t offset;
    std::vector<uint8_t> writeBytes;
    std::size_t encodedSize; // bytes this operation took up in BulkMemoryOperation::data
};

struct ReadArrayOperation {
    uint32_t address;
    uint16_t count;
    uint16_t size;
    uint16_t stride;
};

// Why a read or write of console memory failed
enum class MemoryAccessFailure {
    // The address, or for a pointer the pointer itself, can't be used
    InvalidAddress,
    DolphinReadFailed,
    DolphinWriteFailed,
};

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(boost::asio::ip::tcp::socket sock);

    void startSession();
    void close();

private:
    void readRequest();

    void processMemoryOperations(const BulkMemoryOperation &bulkMemoryOperation);
    void processReadArrayOperation(const ReadArrayOperation &readArrayOperation);

    static std::optional<RequestPacket> parseRequestPacket(const char* data, std::size_t length);
    static std::optional<BulkMemoryOperation> parseBulkMemoryOperation(const uint8_t *data, size_t length);
    static std::optional<ReadArrayOperation> parseReadArrayOperation(const uint8_t *data, size_t length);

    static std::optional<MemoryOperation> parseMemoryOperation(const uint8_t* data, std::size_t available);
    static bool isValidConsoleRange(uint32_t start, size_t size);
    // Each returns why the access failed, or nothing if it succeeded
    static std::optional<MemoryAccessFailure> readConsoleMemory(uint32_t address, char* destination, size_t size);
    static std::optional<MemoryAccessFailure> writeConsoleMemory(uint32_t address, const char* source, size_t size);

    void writeAPIInfoResponse();

    void writeOperationResponse(std::vector<char> response);

    boost::asio::ip::tcp::socket socket_;
    // When the request being handled arrived, for the debug log
    std::chrono::steady_clock::time_point requestStart_;
};


#endif //DOLPHIN_MEMORY_ENGINE_DAEMON_SESSION_H
