/*
 * message_sender.cpp - Message encoding using SBE codecs
 */

#include "message_sender.hpp"
#include "aeron_client.hpp"
#include "fits_reader.hpp"

// SBE generated headers
#include "spiders_sbe/MessageHeader.h"
#include "spiders_sbe/EventMessage.h"
#include "spiders_sbe/TensorMessage.h"
#include "spiders_sbe/ValueFormat.h"
#include "spiders_sbe/Order.h"

#include <chrono>
#include <random>
#include <cstring>
#include <iostream>

namespace spidersmsg {

int64_t get_timestamp_ns() {
    auto now = std::chrono::system_clock::now();
    auto duration = now.time_since_epoch();
    return std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count();
}

int64_t generate_correlation_id() {
    static std::random_device rd;
    static std::mt19937_64 gen(rd());
    static std::uniform_int_distribution<int64_t> dist;
    return dist(gen);
}

// Helper to set up SpidersMessageHeader fields
static void setup_spiders_header(spiders::sbe::SpidersMessageHeader& hdr, int64_t corr_id) {
    int64_t ts = get_timestamp_ns();
    hdr.channelRcvTimestampNs(0);
    hdr.channelSndTimestampNs(0);
    hdr.timestampNs(ts);
    hdr.correlationId(corr_id);

    // Zero out description
    char empty[32] = {0};
    hdr.putDescription(empty);
}

size_t encode_event_nothing(uint8_t* buffer, size_t buf_size,
                            const std::string& name, int64_t corr_id) {
    char* buf = reinterpret_cast<char*>(buffer);

    spiders::sbe::EventMessage msg;
    msg.wrapAndApplyHeader(buf, 0, buf_size);

    setup_spiders_header(msg.header(), corr_id);
    msg.putName(name);
    msg.format(spiders::sbe::ValueFormat::ValueFormatNothing);
    msg.putValue("", 0);  // Empty value

    return spiders::sbe::MessageHeader::encodedLength() + msg.encodedLength();
}

size_t encode_event_number(uint8_t* buffer, size_t buf_size,
                           const std::string& name, double value, int64_t corr_id) {
    char* buf = reinterpret_cast<char*>(buffer);

    spiders::sbe::EventMessage msg;
    msg.wrapAndApplyHeader(buf, 0, buf_size);

    setup_spiders_header(msg.header(), corr_id);
    msg.putName(name);
    msg.format(spiders::sbe::ValueFormat::ValueFormatNumber);

    // Encode double as 8 bytes little-endian
    msg.putValue(reinterpret_cast<const char*>(&value), sizeof(double));

    return spiders::sbe::MessageHeader::encodedLength() + msg.encodedLength();
}

size_t encode_event_string(uint8_t* buffer, size_t buf_size,
                           const std::string& name, const std::string& value, int64_t corr_id) {
    char* buf = reinterpret_cast<char*>(buffer);

    spiders::sbe::EventMessage msg;
    msg.wrapAndApplyHeader(buf, 0, buf_size);

    setup_spiders_header(msg.header(), corr_id);
    msg.putName(name);
    msg.format(spiders::sbe::ValueFormat::ValueFormatString);
    msg.putValue(value);

    return spiders::sbe::MessageHeader::encodedLength() + msg.encodedLength();
}

// Encode a TensorMessage into a buffer (without outer message header for embedding)
static size_t encode_tensor_inner(uint8_t* buffer, size_t buf_size,
                                  const FitsArrayData& array_data, int64_t corr_id,
                                  const std::string& description) {
    char* buf = reinterpret_cast<char*>(buffer);

    spiders::sbe::TensorMessage tensor;
    tensor.wrapAndApplyHeader(buf, 0, buf_size);

    int64_t ts = get_timestamp_ns();
    tensor.header().channelRcvTimestampNs(0);
    tensor.header().channelSndTimestampNs(0);
    tensor.header().timestampNs(ts);
    tensor.header().correlationId(corr_id);

    if (!description.empty()) {
        tensor.header().putDescription(description);
    } else {
        char empty[32] = {0};
        tensor.header().putDescription(empty);
    }

    tensor.format(array_data.pixel_format);
    tensor.putShape(
        array_data.shape[0],
        array_data.shape[1],
        array_data.shape[2],
        array_data.shape[3]
    );
    tensor.putOffset(0, 0, 0, 0);  // No subarray offset
    tensor.order(spiders::sbe::Order::OrderColumnMajor);  // FITS is column-major
    tensor.reserved1(0);
    // Note: reserved1 is 3 bytes in the schema but SBE generates a 1-byte setter
    // Manually zero the extra 2 bytes (at offsets 102-103, after SBE header at 8)
    std::memset(buf + 8 + 64 + 4 + 16 + 16 + 1 + 1, 0, 2);  // offset = header + fields before reserved1 + 1
    tensor.hash(0);  // TODO: compute CRC32 if needed

    tensor.putValues(reinterpret_cast<const char*>(array_data.data.data()),
                     static_cast<uint32_t>(array_data.data.size()));

    return spiders::sbe::MessageHeader::encodedLength() + tensor.encodedLength();
}

size_t encode_event_tensor(uint8_t* buffer, size_t buf_size,
                           const std::string& name, const FitsArrayData& array_data,
                           int64_t corr_id) {
    // First encode the tensor message into a temporary buffer
    std::vector<uint8_t> tensor_buf(MAX_MESSAGE_SIZE);
    size_t tensor_size = encode_tensor_inner(tensor_buf.data(), tensor_buf.size(),
                                             array_data, corr_id, "");

    // Now encode the event message with the tensor as value
    char* buf = reinterpret_cast<char*>(buffer);

    spiders::sbe::EventMessage msg;
    msg.wrapAndApplyHeader(buf, 0, buf_size);

    setup_spiders_header(msg.header(), corr_id);
    msg.putName(name);
    msg.format(spiders::sbe::ValueFormat::ValueFormatMessage);
    msg.putValue(reinterpret_cast<const char*>(tensor_buf.data()),
                 static_cast<uint32_t>(tensor_size));

    return spiders::sbe::MessageHeader::encodedLength() + msg.encodedLength();
}

size_t encode_tensor(uint8_t* buffer, size_t buf_size,
                     const FitsArrayData& array_data, int64_t corr_id,
                     const std::string& description) {
    return encode_tensor_inner(buffer, buf_size, array_data, corr_id, description);
}

int send_events(const Config& config) {
    AeronClient client;

    // Connect to Aeron
    // Subscribe on stream_id + 1 for ACKs
    if (!client.init(config.aeron_dir, config.uri, config.stream_id, config.stream_id + 1)) {
        std::cerr << "Error: Failed to connect to Aeron: " << client.last_error() << "\n";
        return -1;
    }

    if (config.verbose) {
        std::cerr << "Connected to Aeron at " << config.aeron_dir << "\n";
        std::cerr << "Publishing on stream " << config.stream_id << "\n";
        std::cerr << "Subscribing on stream " << (config.stream_id + 1) << " for ACKs\n";
    }

    // Handle array mode
    if (config.array_mode) {
        FitsArrayData array_data;
        if (!fits_read_primary(config.array_path, array_data)) {
            std::cerr << "Error: Failed to read FITS file: " << fits_error() << "\n";
            return -1;
        }

        if (config.verbose) {
            std::cerr << "Loaded FITS file: " << config.array_path << "\n";
            std::cerr << "  Shape: [";
            for (int i = 0; i < array_data.ndims; ++i) {
                if (i > 0) std::cerr << ", ";
                std::cerr << array_data.shape[i];
            }
            std::cerr << "]\n";
            std::cerr << "  Data size: " << array_data.data.size() << " bytes\n";
        }

        std::vector<uint8_t> buffer(MAX_MESSAGE_SIZE);
        int64_t corr_id = generate_correlation_id();

        size_t msg_size = encode_tensor(buffer.data(), buffer.size(),
                                        array_data, corr_id, config.description);

        if (config.verbose) {
            std::cerr << "Sending TensorMessage (" << msg_size << " bytes)\n";
        }

        if (!client.publish(buffer.data(), msg_size)) {
            std::cerr << "Error: Failed to publish: " << client.last_error() << "\n";
            return -1;
        }

        // Wait for ACK
        int acks = client.poll_acks(
            [&config](const uint8_t* /*buf*/, size_t /*len*/, int64_t id) {
                if (config.verbose) {
                    std::cerr << "Received ACK for correlation ID: " << id << "\n";
                }
            },
            AERON_POLL_TIMEOUT_MS, 1
        );

        if (config.verbose) {
            std::cerr << "Received " << acks << " ACK(s)\n";
        }

        return (acks > 0) ? 0 : 1;
    }

    // Handle event mode - concatenate all events into one atomic message
    std::vector<uint8_t> buffer(MAX_MESSAGE_SIZE);
    size_t total_size = 0;
    int64_t corr_id = generate_correlation_id();

    // Encode all events into the buffer
    for (const auto& event : config.events) {
        size_t msg_size = 0;
        uint8_t* msg_start = buffer.data() + total_size;
        size_t remaining = buffer.size() - total_size;

        switch (event.type) {
            case EventType::Nothing:
                msg_size = encode_event_nothing(msg_start, remaining, event.name, corr_id);
                break;

            case EventType::Number:
                msg_size = encode_event_number(msg_start, remaining, event.name,
                                               event.number_value, corr_id);
                break;

            case EventType::String:
                msg_size = encode_event_string(msg_start, remaining, event.name,
                                               event.string_value, corr_id);
                break;

            case EventType::Fits: {
                FitsArrayData array_data;
                if (!fits_read_primary(event.string_value, array_data)) {
                    std::cerr << "Error: Failed to read FITS file '" << event.string_value
                              << "': " << fits_error() << "\n";
                    return -1;
                }

                if (config.verbose) {
                    std::cerr << "Loaded FITS file: " << event.string_value << "\n";
                }

                msg_size = encode_event_tensor(msg_start, remaining, event.name,
                                               array_data, corr_id);
                break;
            }
        }

        if (msg_size == 0) {
            std::cerr << "Error: Failed to encode event '" << event.name << "'\n";
            return -1;
        }

        if (config.verbose) {
            std::cerr << "Encoded event '" << event.name << "' (" << msg_size << " bytes)\n";
        }

        total_size += msg_size;
    }

    if (config.verbose) {
        std::cerr << "Sending " << config.events.size() << " event(s) ("
                  << total_size << " bytes total)\n";
    }

    // Publish all events in one atomic message
    if (!client.publish(buffer.data(), total_size)) {
        std::cerr << "Error: Failed to publish: " << client.last_error() << "\n";
        return -1;
    }

    // Wait for ACKs
    int expected_acks = static_cast<int>(config.events.size());
    int acks = client.poll_acks(
        [&config](const uint8_t* /*buf*/, size_t /*len*/, int64_t id) {
            if (config.verbose) {
                std::cerr << "Received ACK for correlation ID: " << id << "\n";
            }
        },
        AERON_POLL_TIMEOUT_MS, expected_acks
    );

    if (config.verbose) {
        std::cerr << "Received " << acks << " of " << expected_acks << " ACK(s)\n";
    }

    return expected_acks - acks;  // Return number of unacknowledged events
}

}  // namespace spidersmsg
