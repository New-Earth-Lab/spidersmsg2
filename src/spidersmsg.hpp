/*
 * spidersmsg.hpp - Main header for SPIDERS message sender (C++)
 */

#ifndef SPIDERSMSG_HPP
#define SPIDERSMSG_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace spidersmsg {

// Version info
constexpr int VERSION_MAJOR = 1;
constexpr int VERSION_MINOR = 0;
constexpr int VERSION_PATCH = 0;

// Maximum buffer size for a single message.
//
// This must hold the largest array we ever push. The SCC reconstructor
// (scc-image-to-actus.fits) is ~60 MB of pixel data, plus TensorMessage +
// EventMessage SBE framing, so 16 MB was far too small and the SBE encoder
// threw "buffer too short [E100]" mid-encode.
//
// It is capped at 128 MB to stay consistent with Aeron's publish-side limit:
// the C client allows a max message of term-length/8, and the largest legal
// term length is TERM_MAX_LENGTH = 1024 MB, so term-length=1024m (passed via
// --uri for the SCC case, see DEFAULT_AERON_URI below) yields exactly a 128 MB
// ceiling. Keep these two numbers in lockstep.
constexpr size_t MAX_MESSAGE_SIZE = 128 * 1024 * 1024;  // 128 MB

// Default Aeron settings
constexpr const char* DEFAULT_AERON_DIR = "/dev/shm/aeron-rtc/";
// Default publication/subscription channel: plain IPC, which uses the media
// driver's default term length (64 MB). Every other SPIDERS publisher (services,
// the spiderman GUI) also uses plain "aeron:ipc", so spidersmsg agrees with them
// and does NOT force a 1 GB term buffer on every stream -- doing that on all
// streams would exhaust /dev/shm shared memory.
//
// The large SCC calibration arrays (scc-image-to-actus.fits, ~57 MiB) exceed a
// 64 MB term's per-message limit (term/8 = 8 MB), so ONLY those call sites pass
//   --uri="aeron:ipc?term-length=1024m"
// explicitly (term/8 = 128 MB). See sccservice/configure.sh, sccservice/start.sh,
// perfmonservice/configure.sh.
constexpr const char* DEFAULT_AERON_URI = "aeron:ipc";

// Event value types
enum class EventType {
    Nothing,   // No value (e.g., --event Stop)
    Number,    // Numeric value (e.g., --event count=5)
    String,    // String value (e.g., --event mode=NORMAL)
    Fits       // FITS file path (e.g., --event dark=/path/file.fits)
};

// Parsed event from command line
struct ParsedEvent {
    std::string name;
    EventType type = EventType::Nothing;
    double number_value = 0.0;
    std::string string_value;
};

// Command-line configuration
struct Config {
    std::string aeron_dir = DEFAULT_AERON_DIR;
    std::string uri = DEFAULT_AERON_URI;
    int32_t stream_id = 0;
    std::vector<ParsedEvent> events;
    bool verbose = false;

    // Array mode (--array option)
    bool array_mode = false;
    std::string array_path;
    std::string description;
};

// Parse command-line arguments
// Returns true on success, false on error (prints usage)
bool parse_args(int argc, char* argv[], Config& config);

// Print usage information
void print_usage(const char* prog_name);

// Print version information
void print_version();

}  // namespace spidersmsg

#endif  // SPIDERSMSG_HPP
