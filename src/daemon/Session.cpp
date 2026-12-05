#include "Session.h"

#include <boost/asio/write.hpp>
#include <boost/endian/conversion.hpp>
#include <array>
#include <cstring>
#include <iostream>
#include <vector>

#include "DolphinProcess/DolphinAccessor.h"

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
            DolphinComm::DolphinAccessor::hook();
            const auto requestPacket = parseRequestPacket(readBuffer->data(), length);

            if (!requestPacket) return;

            switch (requestPacket->type) {
                case RequestPacket::RequestType::ApiInfo:
                    writeAPIInfoResponse();
                    break;
                case RequestPacket::RequestType::MemoryOperations: {
                    const auto bulkMemoryOperation = parseBulkMemoryOperation(requestPacket->data, length - 2);

                    if (!bulkMemoryOperation) return;

                    processMemoryOperations(*bulkMemoryOperation);
                    break;
                }
                case RequestPacket::RequestType::ReadArrayOperation: {
                    const auto readArrayOperation = parseReadArrayOperation(requestPacket->data, length - 2);

                    if (!readArrayOperation) return;

                    processReadArrayOperation(*readArrayOperation);
                    break;
                }
                default:
                    break;
            }
        } else {
            std::cout << "Error encountered " << error << std::endl;
        }
    });
}

void Session::processMemoryOperations(const BulkMemoryOperation& bulkMemoryOperation) {
    std::vector<char> memoryOperationResponse;
    DolphinComm::DolphinAccessor::DolphinStatus currentDolphinStatus =
        DolphinComm::DolphinAccessor::getStatus();

    if (currentDolphinStatus == DolphinComm::DolphinAccessor::DolphinStatus::hooked) {

        const uint8_t successBytesCount = 1 + (bulkMemoryOperation.operationsCount - 1) / 8;
        std::vector<uint8_t> successBytes(successBytesCount, 0);
        memoryOperationResponse.resize(successBytesCount, 0);
        uint8_t byteOffset = 0;
        for (int i = 0; i < bulkMemoryOperation.operationsCount; i++) {
            const MemoryOperation op = parseMemoryOperation(&bulkMemoryOperation.data[byteOffset]);

            bool operationSuccessful = false;
            const uint32_t baseAddress = bulkMemoryOperation.addresses.at(op.addressIndex);
            uint32_t effectiveAddress = baseAddress;
            bool addressValid = true;
            if (op.hasOffset) {
                uint32_t pointer = 0;
                addressValid = isValidConsoleRange(baseAddress, sizeof(pointer)) &&
                               DolphinComm::DolphinAccessor::readFromRAM(
                                   Common::dolphinAddrToOffset(baseAddress,
                                                               DolphinComm::DolphinAccessor::isARAMAccessible()),
                                   reinterpret_cast<char*>(&pointer), sizeof(pointer), true);
                effectiveAddress = pointer + op.offset;
            }
            addressValid = addressValid && isValidConsoleRange(effectiveAddress, op.byteCount);

            std::cout << "Using Address " << std::hex << effectiveAddress << std::endl;


            if (op.hasRead) {
                std::cout << "Got Dolphin Read Request" << std::endl;
                const size_t oldSize = memoryOperationResponse.size();
                memoryOperationResponse.resize(oldSize + op.byteCount);
                operationSuccessful = addressValid && DolphinComm::DolphinAccessor::readFromRAM(
                    Common::dolphinAddrToOffset(effectiveAddress,
                                                DolphinComm::DolphinAccessor::isARAMAccessible()),
                    memoryOperationResponse.data() + oldSize, op.byteCount, false);

            } else if (op.hasWrite) {
                std::cout << "Got Dolphin Write Request" << std::endl;
                operationSuccessful = addressValid && DolphinComm::DolphinAccessor::writeToRAM(
                    Common::dolphinAddrToOffset(effectiveAddress,
                                                DolphinComm::DolphinAccessor::isARAMAccessible()),
                    reinterpret_cast<const char*>(op.writeBytes.data()), op.byteCount, false);
            }

            if (operationSuccessful) {
                successBytes[i / 8] |= (1 << (i % 8));
            }

            // flags byte
            byteOffset += 1;
            // byteCount byte
            if (!op.isWord)   byteOffset += 1;
            // offset field
            if (op.hasOffset) byteOffset += sizeof(int16_t);
            // write payload
            if (op.hasWrite)  byteOffset += op.byteCount;
        }

        std::memcpy(memoryOperationResponse.data(), successBytes.data(), successBytesCount);
    }

    currentDolphinStatus = DolphinComm::DolphinAccessor::getStatus();
    //If Dolphin isn't hooked into the daemon, close the connection
    if (currentDolphinStatus != DolphinComm::DolphinAccessor::DolphinStatus::hooked) {
        return;
    }

    writeOperationResponse(std::move(memoryOperationResponse));
}

bool Session::isValidConsoleRange(const uint32_t start, const uint8_t size) {
    if (!DolphinComm::DolphinAccessor::isValidConsoleAddress(start)) {
        return false;
    }
    // Console memory regions are millions of bytes apart, so a range this short with both ends valid is
    // entirely inside one region
    return size == 0 || DolphinComm::DolphinAccessor::isValidConsoleAddress(start + size - 1);
}

void Session::processReadArrayOperation(const ReadArrayOperation& readArrayOperation) {
    std::vector<char> readArrayOperationResponse {0};
    uint32_t address = readArrayOperation.address;
    uint16_t size = readArrayOperation.size;

    uint32_t effectiveAddress = address;
    bool operationSuccessful = true;

    for (int i = 0; i  < readArrayOperation.count; i++) {

        const size_t oldSize = readArrayOperationResponse.size();
        const size_t newSize = oldSize + size;


        if (newSize > MAX_OUTPUT_BYTES) {
            operationSuccessful = false;
            break;
        }

        readArrayOperationResponse.resize(newSize);

        operationSuccessful = isValidConsoleRange(effectiveAddress, readArrayOperation.size) &&
            DolphinComm::DolphinAccessor::readFromRAM(
            Common::dolphinAddrToOffset(effectiveAddress,
                                        DolphinComm::DolphinAccessor::isARAMAccessible()),
            readArrayOperationResponse.data() + oldSize, size, false);

        if (!operationSuccessful) {
            break;
        }

        effectiveAddress += readArrayOperation.stride;
    }

    readArrayOperationResponse[0] = operationSuccessful;

    //If there was a failure, we write exactly '0', otherwise we write '1' plus the results
    if (!operationSuccessful) {
        // Drop any data read before the failure, keeping only the status byte
        readArrayOperationResponse.erase(readArrayOperationResponse.begin() + 1, readArrayOperationResponse.end());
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
    if (2 + addressBytes > length)
        return std::nullopt;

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

MemoryOperation Session::parseMemoryOperation(const uint8_t* data) {
    MemoryOperation op{};
    uint8_t readOffset = 0;

    op.hasRead = data[readOffset] & 0x80;
    op.hasWrite = data[readOffset] & 0x40;
    op.isWord = data[readOffset] & 0x20;
    op.hasOffset = data[readOffset] & 0x10;
    op.addressIndex = data[readOffset] & 0x0F;
    readOffset++;

    if (op.isWord) {
        op.byteCount = 4;
    } else {
        op.byteCount = data[readOffset++];
    }

    if (op.hasOffset) {
        int16_t bigEndianOffset;
        std::memcpy(&bigEndianOffset, &data[readOffset], sizeof(int16_t));
        op.offset = boost::endian::big_to_native(bigEndianOffset);

        readOffset += sizeof(int16_t);
    }

    if (op.hasWrite) {
        const uint8_t* writeStart = &data[readOffset];
        op.writeBytes.assign(writeStart, writeStart + op.byteCount);
    }
    return op;
}

void Session::writeAPIInfoResponse() {
    //If Dolphin isn't hooked into the daemon, close the connection
    if (DolphinComm::DolphinAccessor::getStatus() != DolphinComm::DolphinAccessor::DolphinStatus::hooked) {
        return;
    }
    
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
                                 std::cout << "Writing Data " << ec.message() << std::endl;
                                 if (!ec) {
                                     readRequest();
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
            std::cout << "Writing Data " << ec.message() << std::endl;
            // Only listen for more if there was no error and dolphin is hooked
            if (!ec) {
                readRequest();
            }
        });
}
