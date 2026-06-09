/*
 * spiderspoll.cpp - subscribe to a SPIDERS Aeron stream and print decoded
 * EventMessages as `name=value` lines.
 *
 * General-purpose status/telemetry poller. RTCBlock services (DM mixer,
 * integrator, LOWFS, SCC, stages, ...) publish their state variables as a burst
 * of EventMessages on their status stream (control stream + 1) roughly once a
 * second. This tool subscribes, decodes that burst, and prints it.
 *
 * It is read-only: it never publishes, so it cannot perturb the control path.
 * Deliberately independent of the spidersmsg send path (aeron_client.cpp) so the
 * safety-critical dmsafe/spidersmsg tooling is unaffected.
 *
 * Usage:
 *   spiderspoll --stream <N> [--dir <path>] [--timeout <ms>] [--once] [--raw]
 *
 *   --stream <N>     Aeron stream ID to subscribe to (e.g. 102 for the DM mixer)
 *   --dir <path>     Aeron media driver directory (default /dev/shm/aeron-rtc/)
 *   --timeout <ms>   How long to listen before exiting (default 1500)
 *   --once           Exit as soon as one full status burst is seen (the trailing
 *                    `state` message), instead of waiting for the full timeout
 *   --raw            Print every fragment's messages (no dedup / no --once stop)
 */

#include "spiders_sbe/MessageHeader.h"
#include "spiders_sbe/EventMessage.h"
#include "spiders_sbe/ValueFormat.h"

#include <aeron/aeronc.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr const char* DEFAULT_AERON_DIR = "/dev/shm/aeron-rtc/";
constexpr const char* AERON_URI = "aeron:ipc";
constexpr int CONNECT_TIMEOUT_MS = 5000;

struct Options {
    std::string aeron_dir = DEFAULT_AERON_DIR;
    int32_t stream_id = -1;
    int timeout_ms = 1500;
    bool once = false;
    bool raw = false;
};

struct PollState {
    bool saw_state = false;  // saw the trailing `state` message of a burst
};

void print_usage(const char* prog) {
    std::cerr << "Usage: " << prog << " --stream <N> [--dir <path>] [--timeout <ms>] [--once] [--raw]\n"
              << "Subscribe to a SPIDERS Aeron stream and print decoded EventMessages.\n";
}

// Decode and print all EventMessages packed into one Aeron fragment.
void handle_fragment(void* clientd, const uint8_t* buffer, size_t length, aeron_header_t* /*header*/) {
    auto* st = static_cast<PollState*>(clientd);
    char* buf = const_cast<char*>(reinterpret_cast<const char*>(buffer));

    size_t offset = 0;
    while (offset + spiders::sbe::MessageHeader::encodedLength() <= length) {
        spiders::sbe::MessageHeader hdr;
        try {
            hdr.wrap(buf, offset, 0, length);
        } catch (const std::exception&) {
            break;
        }

        const std::uint16_t template_id = hdr.templateId();
        const std::uint64_t header_len = spiders::sbe::MessageHeader::encodedLength();

        // Only EventMessages carry name=value status. Stop on anything else.
        if (template_id != spiders::sbe::EventMessage::sbeTemplateId()) {
            break;
        }

        spiders::sbe::EventMessage msg;
        try {
            msg.wrapForDecode(buf, offset + header_len, hdr.blockLength(), hdr.version(), length);
        } catch (const std::exception&) {
            break;
        }

        const auto fmt = msg.format();
        // Var-data must be read in schema order: name first, then value.
        const std::string name = msg.getNameAsString();

        std::cout << name;
        switch (fmt) {
            case spiders::sbe::ValueFormat::ValueFormatNumber: {
                const std::uint32_t vlen = msg.valueLength();
                double dval = 0.0;
                if (vlen >= sizeof(double)) {
                    char tmp[sizeof(double)];
                    msg.getValue(tmp, sizeof(double));
                    std::memcpy(&dval, tmp, sizeof(double));
                }
                std::cout << "=" << dval;
                break;
            }
            case spiders::sbe::ValueFormat::ValueFormatString: {
                std::cout << "=" << msg.getValueAsString();
                break;
            }
            case spiders::sbe::ValueFormat::ValueFormatMessage: {
                std::cout << "=[message " << msg.valueLength() << " bytes]";
                msg.skipValue();
                break;
            }
            case spiders::sbe::ValueFormat::ValueFormatNothing:
            default:
                break;
        }
        std::cout << "\n";

        if (name == "state") {
            st->saw_state = true;
        }

        offset += header_len + msg.encodedLength();
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    Options opt;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") { print_usage(argv[0]); return 0; }
        else if (a == "--stream" && i + 1 < argc) { opt.stream_id = static_cast<int32_t>(std::strtol(argv[++i], nullptr, 10)); }
        else if (a == "--dir" && i + 1 < argc) { opt.aeron_dir = argv[++i]; }
        else if (a == "--timeout" && i + 1 < argc) { opt.timeout_ms = static_cast<int>(std::strtol(argv[++i], nullptr, 10)); }
        else if (a == "--once") { opt.once = true; }
        else if (a == "--raw") { opt.raw = true; }
        else { std::cerr << "Unknown/incomplete argument: " << a << "\n"; print_usage(argv[0]); return 1; }
    }
    if (opt.stream_id < 0) { std::cerr << "Error: --stream <N> is required\n"; print_usage(argv[0]); return 1; }

    aeron_context_t* context = nullptr;
    aeron_t* client = nullptr;
    aeron_subscription_t* subscription = nullptr;
    aeron_fragment_assembler_t* assembler = nullptr;

    auto cleanup = [&]() {
        if (assembler) aeron_fragment_assembler_delete(assembler);
        if (subscription) aeron_subscription_close(subscription, nullptr, nullptr);
        if (client) aeron_close(client);
        if (context) aeron_context_close(context);
    };

    if (aeron_context_init(&context) < 0 ||
        aeron_context_set_dir(context, opt.aeron_dir.c_str()) < 0 ||
        aeron_init(&client, context) < 0 ||
        aeron_start(client) < 0) {
        std::cerr << "Error: failed to init Aeron: " << aeron_errmsg() << "\n";
        cleanup();
        return 1;
    }

    aeron_async_add_subscription_t* async_sub = nullptr;
    if (aeron_async_add_subscription(&async_sub, client, AERON_URI, opt.stream_id,
                                     nullptr, nullptr, nullptr, nullptr) < 0) {
        std::cerr << "Error: failed to add subscription: " << aeron_errmsg() << "\n";
        cleanup();
        return 1;
    }

    auto connect_start = std::chrono::steady_clock::now();
    while (true) {
        int result = aeron_async_add_subscription_poll(&subscription, async_sub);
        if (result == 1) break;
        if (result < 0) {
            std::cerr << "Error: subscription poll error: " << aeron_errmsg() << "\n";
            cleanup();
            return 1;
        }
        auto elapsed = std::chrono::steady_clock::now() - connect_start;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() > CONNECT_TIMEOUT_MS) {
            std::cerr << "Error: timeout waiting for subscription on stream " << opt.stream_id << "\n";
            cleanup();
            return 1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    PollState st;

    // Status variables such as bestflat are arrays larger than the Aeron MTU,
    // so they arrive as multiple fragments. Reassemble them into whole messages
    // before decoding, otherwise the SBE decoder sees a truncated buffer.
    if (aeron_fragment_assembler_create(&assembler, handle_fragment, &st) < 0) {
        std::cerr << "Error: failed to create fragment assembler: " << aeron_errmsg() << "\n";
        cleanup();
        return 1;
    }

    auto start = std::chrono::steady_clock::now();
    while (true) {
        aeron_subscription_poll(subscription, aeron_fragment_assembler_handler, assembler, 10);

        if (opt.once && !opt.raw && st.saw_state) break;

        auto elapsed = std::chrono::steady_clock::now() - start;
        if (std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count() > opt.timeout_ms) break;

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    cleanup();
    // If --once was requested but we never saw a full burst, signal that.
    if (opt.once && !opt.raw && !st.saw_state) {
        std::cerr << "Warning: no status burst received on stream " << opt.stream_id
                  << " within " << opt.timeout_ms << "ms\n";
        return 2;
    }
    return 0;
}
