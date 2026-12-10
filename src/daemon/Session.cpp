#include "Session.h"

#include <boost/asio/write.hpp>
#include <boost/endian/conversion.hpp>
#include <array>
#include <cstring>
#include <vector>

#include "DolphinProcess/DolphinAccessor.h"
#include "Log.h"
#include "LogFormat.h"

using boost::asio::ip::tcp;

Session::Session(tcp::socket sock) : socket_(std::move(sock)) {}

void Session::startSession() { readRequest(); }

void Session::close() { socket_.close(); }

void Session::readRequest() {
    // Create self as a shared point to ensure that the session doesn't go out of scope before the buffer has been
    // processed
    auto self{shared_from_this()};
    auto readBuffer = std::make_shared<std::array<char, REQUEST_PACKET_MAX_SIZE>>();
    socket_.async_read_some(boost::asio::buffer(*readBuffer), [this, readBuffer, self](
                                                                  const boost::system::error_code& error,
                                                                  std::size_t length) {
        if (!error) {
            requestStart_ = std::chrono::steady_clock::now();

            DolphinComm::DolphinAccessor::hook();
            // Every request needs Dolphin hooked; returning without calling readRequest() again closes the connection
            if (DolphinComm::DolphinAccessor::getStatus() != DolphinComm::DolphinAccessor::DolphinStatus::hooked) {
                Log::warning("Dolphin is not hooked - closing connection");
                return;
            }

            const auto requestPacket = parseRequestPacket(readBuffer->data(), length);

            if (!requestPacket) {
                Log::warning("Request is too short - closing connection");
                return;
            }

            switch (requestPacket->type) {
                case RequestPacket::RequestType::ApiInfo:
                    Log::debug("Received API details request");
                    writeAPIInfoResponse();
                    break;
                case RequestPacket::RequestType::MemoryOperations: {
                    // Input bytes counts the same bytes as Randovania's RequestBatch.input_bytes
                    Log::debug("Received memory operations request (Input bytes: ", length - 2, ")");
                    const auto bulkMemoryOperation = parseBulkMemoryOperation(requestPacket->data, length - 2);

                    if (!bulkMemoryOperation) {
                        Log::warning("Memory operations request is too short for its addresses - closing connection");
                        return;
                    }

                    processMemoryOperations(*bulkMemoryOperation);
                    break;
                }
                case RequestPacket::RequestType::ReadArrayOperation: {
                    Log::debug("Received read array request (Input bytes: ", length - 2, ")");
                    const auto readArrayOperation = parseReadArrayOperation(requestPacket->data, length - 2);

                    if (!readArrayOperation) {
                        Log::warning("Read array request is too short - closing connection");
                        return;
                    }

                    processReadArrayOperation(*readArrayOperation);
                    break;
                }
                default:
                    Log::warning("Unknown request type ", static_cast<int>(requestPacket->type), " - closing connection");
                    break;
            }
        } else if (error == boost::asio::error::eof) {
            Log::info("Client disconnected");
        } else if (error == boost::asio::error::operation_aborted) {
            // The socket was closed on shutdown
            Log::info("Connection closed: ", error.message());
        } else {
            Log::warning("Connection closed: ", error.message());
        }
    });
}

void Session::processMemoryOperations(const BulkMemoryOperation& bulkMemoryOperation) {
    std::vector<char> memoryOperationResponse;

    const uint8_t successBytesCount = 1 + (bulkMemoryOperation.operationsCount - 1) / 8;
    std::vector<uint8_t> successBytes(successBytesCount, 0);
    memoryOperationResponse.resize(successBytesCount, 0);
    size_t byteOffset = 0;
    // Reported together in one warning once every operation has run
    std::vector<Log::FailedOperation> failedOperations;
    for (int i = 0; i < bulkMemoryOperation.operationsCount; i++) {
        const auto parsed = parseMemoryOperation(bulkMemoryOperation.data + byteOffset,
                                                 MAX_INPUT_BYTES - byteOffset);
        if (!parsed) {
            Log::warning("Memory operation ", i, " runs past the ", MAX_INPUT_BYTES,
                         " byte input limit - skipping it and the operations after it");
            break;
        }
        const MemoryOperation& op = *parsed;
        byteOffset += op.encodedSize;

        // A response that would exceed MAX_OUTPUT_BYTES sends an empty response instead
        if (op.hasRead && memoryOperationResponse.size() + op.byteCount > MAX_OUTPUT_BYTES) {
            Log::warning("Memory operation ", i, " would take the response to ",
                         memoryOperationResponse.size() + op.byteCount, " bytes, over the ", MAX_OUTPUT_BYTES,
                         " byte limit - sending an empty response");
            writeOperationResponse(std::vector<char>{});
            return;
        }

        if (op.addressIndex >= bulkMemoryOperation.addresses.size()) {
            // Cast so the uint8_t index prints as a number, not a character
            Log::warning("Memory operation ", i, " uses address index ", static_cast<int>(op.addressIndex),
                         " but the request has only ", bulkMemoryOperation.addresses.size(),
                         " addresses - skipping it and the operations after it");
            break;
        }

        // Its success bit stays 0
        if (!op.hasRead && !op.hasWrite) {
            Log::warning("Memory operation ", i, " has neither read nor write set - skipping it");
            continue;
        }
        if (op.hasRead && op.hasWrite) {
            Log::warning("Memory operation ", i, " has both read and write set - only reading");
        }

        const uint32_t baseAddress = bulkMemoryOperation.addresses.at(op.addressIndex);
        uint32_t effectiveAddress = baseAddress;
        bool pointerValid = true;
        if (op.hasOffset) {
            uint32_t pointer = 0;
            pointerValid = isValidConsoleRange(baseAddress, sizeof(pointer)) &&
                           DolphinComm::DolphinAccessor::readFromRAM(
                               Common::dolphinAddrToOffset(baseAddress,
                                                           DolphinComm::DolphinAccessor::isARAMAccessible()),
                               reinterpret_cast<char*>(&pointer), sizeof(pointer), true);
            effectiveAddress = pointer + op.offset;
        }

        // A read takes up its bytes in the response even if it fails
        const size_t readPosition = memoryOperationResponse.size();
        if (op.hasRead) {
            memoryOperationResponse.resize(readPosition + op.byteCount);
        }

        std::optional<MemoryAccessFailure> failure;
        if (!pointerValid) {
            failure = MemoryAccessFailure::InvalidAddress;
        } else if (op.hasRead) {
            failure = readConsoleMemory(effectiveAddress, memoryOperationResponse.data() + readPosition, op.byteCount);
        } else {
            failure = writeConsoleMemory(effectiveAddress, reinterpret_cast<const char*>(op.writeBytes.data()),
                                         op.byteCount);
        }

        if (!failure) {
            successBytes[i / 8] |= (1 << (i % 8));
            Log::debug("  Operation ", i, ": ", Log::OperationSummary{op, baseAddress, effectiveAddress});
        } else {
            failedOperations.push_back({i, *failure});
            Log::debug("  Operation ", i, ": ", Log::OperationSummary{op, baseAddress, effectiveAddress},
                       " - failed: ", Log::AccessFailureReason{*failure});
        }
    }

    if (!failedOperations.empty()) {
        // Cast so the uint8_t count prints as a number, not a character
        Log::warning(failedOperations.size(), " of ", static_cast<int>(bulkMemoryOperation.operationsCount),
                     " memory operations failed: ", Log::FailedOperations{failedOperations});
    }

    std::memcpy(memoryOperationResponse.data(), successBytes.data(), successBytesCount);

    writeOperationResponse(std::move(memoryOperationResponse));
}

bool Session::isValidConsoleRange(const uint32_t start, const size_t size) {
    if (!DolphinComm::DolphinAccessor::isValidConsoleAddress(start)) {
        return false;
    }
    // Console memory regions are at least 16 MB apart, so a range shorter than that with both ends valid is
    // entirely inside one region. Callers pass at most a uint16_t size
    return size == 0 || DolphinComm::DolphinAccessor::isValidConsoleAddress(start + size - 1);
}

std::optional<MemoryAccessFailure> Session::readConsoleMemory(const uint32_t address, char* destination,
                                                              const size_t size) {
    if (!isValidConsoleRange(address, size)) {
        return MemoryAccessFailure::InvalidAddress;
    }
    if (!DolphinComm::DolphinAccessor::readFromRAM(
            Common::dolphinAddrToOffset(address, DolphinComm::DolphinAccessor::isARAMAccessible()),
            destination, size, false)) {
        return MemoryAccessFailure::DolphinReadFailed;
    }
    return std::nullopt;
}

std::optional<MemoryAccessFailure> Session::writeConsoleMemory(const uint32_t address, const char* source,
                                                               const size_t size) {
    if (!isValidConsoleRange(address, size)) {
        return MemoryAccessFailure::InvalidAddress;
    }
    if (!DolphinComm::DolphinAccessor::writeToRAM(
            Common::dolphinAddrToOffset(address, DolphinComm::DolphinAccessor::isARAMAccessible()),
            source, size, false)) {
        return MemoryAccessFailure::DolphinWriteFailed;
    }
    return std::nullopt;
}

void Session::processReadArrayOperation(const ReadArrayOperation& readArrayOperation) {
    // Converting to size_t since that's what the consumers expect and prevents integer promotion
    const size_t size = readArrayOperation.size;
    // One status byte followed by count reads of size bytes each
    const size_t responseSize = 1 + readArrayOperation.count * size;

    // A failure writes exactly '0'
    const auto writeFailureResponse = [this] { writeOperationResponse(std::vector<char>{0}); };

    Log::debug("  ", Log::ReadArraySummary{readArrayOperation});

    if (responseSize > MAX_OUTPUT_BYTES) {
        Log::warning("Read array response of ", responseSize, " bytes is over the ", MAX_OUTPUT_BYTES, " byte limit - sending a failure response");
        writeFailureResponse();
        return;
    }

    // A success writes '1' followed by the results
    std::vector<char> readArrayOperationResponse(responseSize);
    readArrayOperationResponse[0] = 1;

    uint32_t effectiveAddress = readArrayOperation.address;
    char* writePosition = readArrayOperationResponse.data() + 1;
    for (int i = 0; i < readArrayOperation.count; i++) {
        if (const auto failure = readConsoleMemory(effectiveAddress, writePosition, size)) {
            Log::warning("Read array item ", i, " at ", Log::Address{effectiveAddress}, " failed: ",
                         Log::AccessFailureReason{*failure}, " - sending a failure response");
            writeFailureResponse();
            return;
        }

        effectiveAddress += readArrayOperation.stride;
        writePosition += size;
    }

    writeOperationResponse(std::move(readArrayOperationResponse));
}

std::optional<RequestPacket> Session::parseRequestPacket(const char* data, std::size_t length) {
    if (length < 2) {
        return std::nullopt;
    }

    RequestPacket packet{};
    std::size_t offset = 0;

    packet.type = static_cast<RequestPacket::RequestType>(data[offset++]);
    packet.keep_alive = data[offset++];

    if (packet.type == RequestPacket::RequestType::ApiInfo) {
        return packet;
    }

    const std::size_t dataBytes = length - offset;
    std::memcpy(packet.data, data + offset, std::min(dataBytes, static_cast<std::size_t>(REQUEST_PACKET_BODY_MAX_SIZE)));

    return packet;
}

std::optional<BulkMemoryOperation> Session::parseBulkMemoryOperation(const uint8_t *data, size_t length) {
    BulkMemoryOperation bulkMemoryOperation{};
    std::size_t offset = 0;

    bulkMemoryOperation.operationsCount = data[offset++];
    bulkMemoryOperation.absolute_addresses_count = data[offset++];

    const std::size_t addressBytes = bulkMemoryOperation.absolute_addresses_count * sizeof(uint32_t);
    if (2 + addressBytes > length) {
        return std::nullopt;
    }

    bulkMemoryOperation.addresses.resize(bulkMemoryOperation.absolute_addresses_count);
    for (uint8_t i = 0; i < bulkMemoryOperation.absolute_addresses_count; i++) {
        uint32_t address;
        std::memcpy(&address, data + offset, sizeof(uint32_t));
        bulkMemoryOperation.addresses[i] = boost::endian::big_to_native(address);
        offset += sizeof(uint32_t);
    }

    const std::size_t dataBytes = length - offset;
    std::memcpy(bulkMemoryOperation.data, data + offset, std::min(dataBytes, static_cast<std::size_t>(MAX_INPUT_BYTES)));

    return bulkMemoryOperation;
}

std::optional<ReadArrayOperation> Session::parseReadArrayOperation(const uint8_t *data, size_t length) {
    if (length < sizeof(uint32_t) + 3 * sizeof(uint16_t))
        return std::nullopt;

    ReadArrayOperation readArrayOperation{};
    std::size_t offset = 0;

    uint32_t address;
    std::memcpy(&address, data + offset, sizeof(uint32_t));
    offset += sizeof(uint32_t);
    readArrayOperation.address = boost::endian::big_to_native(address);

    uint16_t count;
    std::memcpy(&count, data + offset, sizeof(uint16_t));
    offset += sizeof(uint16_t);
    readArrayOperation.count = boost::endian::big_to_native(count);

    uint16_t size;
    std::memcpy(&size, data + offset, sizeof(uint16_t));
    offset += sizeof(uint16_t);
    readArrayOperation.size = boost::endian::big_to_native(size);

    uint16_t stride;
    std::memcpy(&stride, data + offset, sizeof(uint16_t));
    offset += sizeof(uint16_t);
    readArrayOperation.stride = boost::endian::big_to_native(stride);

    return readArrayOperation;
}

std::optional<MemoryOperation> Session::parseMemoryOperation(const uint8_t* data, std::size_t available) {
    MemoryOperation op{};
    std::size_t readOffset = 0;
    // True if n more bytes can be read without running past the buffer
    const auto hasBytesLeft = [&](std::size_t n) { return readOffset + n <= available; };

    if (!hasBytesLeft(1)) {
        return std::nullopt;
    }
    op.hasRead = data[readOffset] & 0x80;
    op.hasWrite = data[readOffset] & 0x40;
    op.isWord = data[readOffset] & 0x20;
    op.hasOffset = data[readOffset] & 0x10;
    op.addressIndex = data[readOffset] & 0x0F;
    readOffset++;

    if (op.isWord) {
        op.byteCount = 4;
    } else {
        if (!hasBytesLeft(1)) {
            return std::nullopt;
        }
        op.byteCount = data[readOffset++];
    }

    if (op.hasOffset) {
        if (!hasBytesLeft(sizeof(int16_t))) {
            return std::nullopt;
        }
        int16_t bigEndianOffset;
        std::memcpy(&bigEndianOffset, &data[readOffset], sizeof(int16_t));
        op.offset = boost::endian::big_to_native(bigEndianOffset);

        readOffset += sizeof(int16_t);
    }

    if (op.hasWrite) {
        if (!hasBytesLeft(op.byteCount)) {
            return std::nullopt;
        }
        const uint8_t* writeStart = &data[readOffset];
        op.writeBytes.assign(writeStart, writeStart + op.byteCount);
        readOffset += op.byteCount;
    }

    op.encodedSize = readOffset;
    return op;
}

void Session::writeAPIInfoResponse() {
    static constexpr std::array apiInfo = {
        boost::endian::native_to_big(API_VERSION),
        boost::endian::native_to_big(MAX_INPUT_BYTES),
        boost::endian::native_to_big(MAX_OUTPUT_BYTES),
        boost::endian::native_to_big(MAX_ABSOLUTE_ADDRESSES),
        boost::endian::native_to_big(DMED_MAJOR_VERSION),
        boost::endian::native_to_big(DMED_MINOR_VERSION),
    };

    // Create self as a shared point to ensure that the session doesn't go out of scope before the buffer has been
    // processed
    auto self{shared_from_this()};
    boost::asio::async_write(socket_, boost::asio::buffer(apiInfo),
                             [this, self](boost::system::error_code ec, std::size_t) {
                                 if (!ec) {
                                     Log::debug("Replied with API level ", API_VERSION,
                                                ", max input ", MAX_INPUT_BYTES,
                                                ", max output ", MAX_OUTPUT_BYTES,
                                                ", max addresses ", MAX_ABSOLUTE_ADDRESSES,
                                                ", daemon version ", DMED_MAJOR_VERSION, ".", DMED_MINOR_VERSION);
                                     Log::info("Client connected");
                                     readRequest();
                                 } else {
                                     Log::warning("Unable to send API details: ", ec.message(), " - closing connection");
                                 }
                             });
}

void Session::writeOperationResponse(std::vector<char> response) {
    // Create self as a shared point to ensure that the session doesn't go out of scope before the buffer has been
    // processed
    auto self{shared_from_this()};

    // The buffer has to outlive async_write, so the handler keeps the shared_ptr alive
    auto writeBuffer = std::make_shared<std::vector<char>>(std::move(response));
    boost::asio::async_write(
        socket_, boost::asio::buffer(*writeBuffer),
        [this, writeBuffer, self](boost::system::error_code ec, std::size_t bytesWritten) {
            // Only listen for more if there was no error
            if (!ec) {
                const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - requestStart_);
                // Output bytes counts the same bytes as Randovania's RequestBatch.output_bytes
                Log::debug("Sent response (Output bytes: ", bytesWritten, "), request took ", elapsed.count(), " us");
                readRequest();
            } else {
                Log::warning("Unable to send response: ", ec.message(), " - closing connection");
            }
        });
}
