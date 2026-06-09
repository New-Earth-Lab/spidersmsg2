/*
 * aeron_client.hpp - Aeron IPC client wrapper for SPIDERS
 */

#ifndef AERON_CLIENT_HPP
#define AERON_CLIENT_HPP

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

// Forward declarations for Aeron C types
extern "C" {
    struct aeron_context_stct;
    struct aeron_stct;
    struct aeron_publication_stct;
    struct aeron_subscription_stct;
}

namespace spidersmsg {

// Timeout settings (milliseconds)
constexpr int AERON_CONNECT_TIMEOUT_MS = 5000;
constexpr int AERON_POLL_TIMEOUT_MS = 2500;

// Callback for received ACK messages
using AckHandler = std::function<void(const uint8_t* buffer, size_t length, int64_t corr_id)>;

class AeronClient {
public:
    AeronClient();
    ~AeronClient();

    // Non-copyable
    AeronClient(const AeronClient&) = delete;
    AeronClient& operator=(const AeronClient&) = delete;

    // Initialize connection to Aeron
    // uri: Aeron channel for both publication and subscription (term-length lives here)
    // pub_stream: stream ID for publishing
    // sub_stream: stream ID for subscribing (usually pub_stream + 1)
    bool init(const std::string& aeron_dir, const std::string& uri,
              int32_t pub_stream, int32_t sub_stream);

    // Publish a message
    bool publish(const uint8_t* buffer, size_t length);

    // Poll for ACK responses
    // Returns number of ACKs received
    int poll_acks(AckHandler handler, int timeout_ms, int expected_count);

    // Check if connected
    bool is_connected() const { return connected_; }

    // Get last error message
    const std::string& last_error() const { return last_error_; }

private:
    aeron_context_stct* context_ = nullptr;
    aeron_stct* client_ = nullptr;
    aeron_publication_stct* publication_ = nullptr;
    aeron_subscription_stct* subscription_ = nullptr;

    std::string uri_;
    int32_t pub_stream_id_ = 0;
    int32_t sub_stream_id_ = 0;
    bool connected_ = false;
    std::string last_error_;

    void cleanup();
};

}  // namespace spidersmsg

#endif  // AERON_CLIENT_HPP
