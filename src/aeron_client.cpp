/*
 * aeron_client.cpp - Aeron IPC client wrapper for SPIDERS
 */

#include "aeron_client.hpp"
#include "spidersmsg.hpp"

#include <aeron/aeronc.h>

#include <chrono>
#include <thread>
#include <cstring>

namespace spidersmsg {

// Static callback data for fragment handling
struct PollContext {
    AckHandler handler;
    int received_count;
};

// Fragment handler callback
static void fragment_handler(void* clientd, const uint8_t* buffer, size_t length, aeron_header_t* /*header*/) {
    auto* ctx = static_cast<PollContext*>(clientd);

    // Extract correlation ID from SpidersMessageHeader (offset 24 after SBE header at offset 8)
    // Total offset = 8 (SBE header) + 24 (correlationId offset in SpidersMessageHeader) = 32
    int64_t corr_id = 0;
    if (length >= 40) {  // Minimum size to have correlation ID
        std::memcpy(&corr_id, buffer + 32, sizeof(int64_t));
    }

    if (ctx->handler) {
        ctx->handler(buffer, length, corr_id);
    }
    ctx->received_count++;
}

AeronClient::AeronClient() = default;

AeronClient::~AeronClient() {
    cleanup();
}

void AeronClient::cleanup() {
    if (publication_) {
        aeron_publication_close(publication_, nullptr, nullptr);
        publication_ = nullptr;
    }
    if (subscription_) {
        aeron_subscription_close(subscription_, nullptr, nullptr);
        subscription_ = nullptr;
    }
    if (client_) {
        aeron_close(client_);
        client_ = nullptr;
    }
    if (context_) {
        aeron_context_close(context_);
        context_ = nullptr;
    }
    connected_ = false;
}

bool AeronClient::init(const std::string& aeron_dir, const std::string& uri,
                       int32_t pub_stream, int32_t sub_stream) {
    cleanup();

    uri_ = uri;
    pub_stream_id_ = pub_stream;
    sub_stream_id_ = sub_stream;

    // Initialize context
    if (aeron_context_init(&context_) < 0) {
        last_error_ = std::string("Failed to init context: ") + aeron_errmsg();
        return false;
    }

    // Set Aeron directory
    if (aeron_context_set_dir(context_, aeron_dir.c_str()) < 0) {
        last_error_ = std::string("Failed to set dir: ") + aeron_errmsg();
        cleanup();
        return false;
    }

    // Initialize client
    if (aeron_init(&client_, context_) < 0) {
        last_error_ = std::string("Failed to init client: ") + aeron_errmsg();
        cleanup();
        return false;
    }

    // Start client
    if (aeron_start(client_) < 0) {
        last_error_ = std::string("Failed to start client: ") + aeron_errmsg();
        cleanup();
        return false;
    }

    // Add publication asynchronously
    aeron_async_add_publication_t* async_pub = nullptr;
    if (aeron_async_add_publication(&async_pub, client_, uri_.c_str(), pub_stream_id_) < 0) {
        last_error_ = std::string("Failed to add publication: ") + aeron_errmsg();
        cleanup();
        return false;
    }

    // Poll for publication to be ready
    auto start = std::chrono::steady_clock::now();
    while (true) {
        int result = aeron_async_add_publication_poll(&publication_, async_pub);
        if (result == 1) {
            break;  // Success
        }
        if (result < 0) {
            last_error_ = std::string("Publication poll error: ") + aeron_errmsg();
            cleanup();
            return false;
        }

        auto elapsed = std::chrono::steady_clock::now() - start;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() > AERON_CONNECT_TIMEOUT_MS) {
            last_error_ = "Timeout waiting for publication";
            cleanup();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // Add subscription asynchronously
    aeron_async_add_subscription_t* async_sub = nullptr;
    if (aeron_async_add_subscription(&async_sub, client_, uri_.c_str(), sub_stream_id_,
                                     nullptr, nullptr, nullptr, nullptr) < 0) {
        last_error_ = std::string("Failed to add subscription: ") + aeron_errmsg();
        cleanup();
        return false;
    }

    // Poll for subscription to be ready
    start = std::chrono::steady_clock::now();
    while (true) {
        int result = aeron_async_add_subscription_poll(&subscription_, async_sub);
        if (result == 1) {
            break;  // Success
        }
        if (result < 0) {
            last_error_ = std::string("Subscription poll error: ") + aeron_errmsg();
            cleanup();
            return false;
        }

        auto elapsed = std::chrono::steady_clock::now() - start;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() > AERON_CONNECT_TIMEOUT_MS) {
            last_error_ = "Timeout waiting for subscription";
            cleanup();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    connected_ = true;
    return true;
}

bool AeronClient::publish(const uint8_t* buffer, size_t length) {
    if (!connected_ || !publication_) {
        last_error_ = "Not connected";
        return false;
    }

    // Try to offer the message with retries for back pressure
    auto start = std::chrono::steady_clock::now();
    while (true) {
        int64_t result = aeron_publication_offer(
            publication_,
            buffer,
            length,
            nullptr,  // reserved_value_supplier
            nullptr   // clientd
        );

        if (result > 0) {
            return true;  // Success
        }

        if (result == AERON_PUBLICATION_NOT_CONNECTED) {
            last_error_ = "Publication not connected";
            return false;
        }

        if (result == AERON_PUBLICATION_CLOSED) {
            last_error_ = "Publication closed";
            return false;
        }

        if (result == AERON_PUBLICATION_MAX_POSITION_EXCEEDED) {
            last_error_ = "Publication max position exceeded";
            return false;
        }

        // Back pressure - retry
        auto elapsed = std::chrono::steady_clock::now() - start;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() > 1000) {
            last_error_ = "Timeout offering message (back pressure)";
            return false;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
}

int AeronClient::poll_acks(AckHandler handler, int timeout_ms, int expected_count) {
    if (!connected_ || !subscription_) {
        last_error_ = "Not connected";
        return 0;
    }

    PollContext ctx;
    ctx.handler = handler;
    ctx.received_count = 0;

    auto start = std::chrono::steady_clock::now();
    while (ctx.received_count < expected_count) {
        int fragments = aeron_subscription_poll(subscription_, fragment_handler, &ctx, 10);
        (void)fragments;

        auto elapsed = std::chrono::steady_clock::now() - start;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() > timeout_ms) {
            break;  // Timeout
        }

        if (ctx.received_count < expected_count) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    return ctx.received_count;
}

}  // namespace spidersmsg
