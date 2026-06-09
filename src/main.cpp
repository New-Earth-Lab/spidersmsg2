/*
 * main.cpp - Entry point for spidersmsg
 */

#include "spidersmsg.hpp"
#include "message_sender.hpp"
#include "fits_reader.hpp"

#include <iostream>
#include <cstring>
#include <cstdlib>

namespace spidersmsg {

void print_usage(const char* prog_name) {
    std::cerr << "Usage: " << prog_name << " --stream <N> [options] [--event <name>[=<value>]]...\n"
              << "\n"
              << "Send SPIDERS event messages over Aeron IPC.\n"
              << "\n"
              << "Required:\n"
              << "  --stream <N>          Aeron stream ID (integer)\n"
              << "\n"
              << "Options:\n"
              << "  --dir <path>          Aeron media driver directory\n"
              << "                        (default: " << DEFAULT_AERON_DIR << ")\n"
              << "  --uri <channel>       Aeron channel for pub/sub\n"
              << "                        (default: " << DEFAULT_AERON_URI << ")\n"
              << "                        Pass aeron:ipc?term-length=1024m only for\n"
              << "                        large arrays (SCC calibration); the default\n"
              << "                        64 MB term matches all other publishers.\n"
              << "  --event <name>        Send event with no value\n"
              << "  --event <key>=<val>   Send event with value (can be repeated)\n"
              << "  --array <path.fits>   Send FITS file as TensorMessage\n"
              << "  --description <str>   Description for array message\n"
              << "  -v, --verbose         Verbose output\n"
              << "  -h, --help            Show this help\n"
              << "  --version             Show version\n"
              << "\n"
              << "Value types are auto-detected:\n"
              << "  - Numeric: parsed as float64 (e.g., count=42, temp=3.14)\n"
              << "  - FITS file: ends with .fits/.fit (loaded as TensorMessage)\n"
              << "  - String: everything else (e.g., mode=NORMAL)\n"
              << "\n"
              << "Examples:\n"
              << "  " << prog_name << " --stream 301 --event Stop\n"
              << "  " << prog_name << " --stream 901 --event serialno=27261006\n"
              << "  " << prog_name << " --stream 701 --event dark=/path/dark.fits\n"
              << "  " << prog_name << " --stream 701 --event Play --event value=100\n"
              << "  " << prog_name << " --stream 701 --array /path/data.fits --description=test\n";
}

void print_version() {
    std::cout << "spidersmsg " << VERSION_MAJOR << "." << VERSION_MINOR << "." << VERSION_PATCH
              << " (C++ with SBE codecs)\n";
}

// Try to parse a string as a double
static bool try_parse_double(const std::string& str, double& value) {
    char* end;
    value = std::strtod(str.c_str(), &end);
    // Check if entire string was consumed and it's not empty
    return end != str.c_str() && *end == '\0';
}

// Parse a single event argument
static bool parse_event(const std::string& arg, ParsedEvent& event) {
    // Find '=' separator
    size_t eq_pos = arg.find('=');

    if (eq_pos == std::string::npos) {
        // No value - just event name
        event.name = arg;
        event.type = EventType::Nothing;
        return true;
    }

    event.name = arg.substr(0, eq_pos);
    std::string value_str = arg.substr(eq_pos + 1);

    if (event.name.empty()) {
        std::cerr << "Error: empty event name\n";
        return false;
    }

    if (value_str.empty()) {
        // Empty value treated as Nothing
        event.type = EventType::Nothing;
        return true;
    }

    // Check if it's a FITS file
    if (is_fits_file(value_str)) {
        event.type = EventType::Fits;
        event.string_value = value_str;
        return true;
    }

    // Try to parse as number
    double num_val;
    if (try_parse_double(value_str, num_val)) {
        event.type = EventType::Number;
        event.number_value = num_val;
        return true;
    }

    // Otherwise it's a string
    event.type = EventType::String;
    event.string_value = value_str;
    return true;
}

bool parse_args(int argc, char* argv[], Config& config) {
    config = Config();  // Reset to defaults

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return false;
        }

        if (arg == "--version") {
            print_version();
            return false;
        }

        if (arg == "-v" || arg == "--verbose") {
            config.verbose = true;
            continue;
        }

        if (arg == "--stream") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --stream requires an argument\n";
                return false;
            }
            char* end;
            config.stream_id = static_cast<int32_t>(std::strtol(argv[++i], &end, 10));
            if (*end != '\0') {
                std::cerr << "Error: invalid stream ID: " << argv[i] << "\n";
                return false;
            }
            continue;
        }

        if (arg == "--dir") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --dir requires an argument\n";
                return false;
            }
            config.aeron_dir = argv[++i];
            continue;
        }

        // Handle --uri or --uri=value (e.g. aeron:ipc?term-length=1024m for SCC)
        if (arg == "--uri" || arg.rfind("--uri=", 0) == 0) {
            if (arg == "--uri") {
                if (i + 1 >= argc) {
                    std::cerr << "Error: --uri requires an argument\n";
                    return false;
                }
                config.uri = argv[++i];
            } else {
                config.uri = arg.substr(6);  // After "--uri="
            }
            continue;
        }

        if (arg == "--event") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --event requires an argument\n";
                return false;
            }
            ParsedEvent event;
            if (!parse_event(argv[++i], event)) {
                return false;
            }
            config.events.push_back(event);
            continue;
        }

        if (arg == "--array") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --array requires an argument\n";
                return false;
            }
            config.array_mode = true;
            config.array_path = argv[++i];
            continue;
        }

        // Handle --description or --description=value
        if (arg == "--description" || arg.rfind("--description=", 0) == 0) {
            if (arg == "--description") {
                if (i + 1 >= argc) {
                    std::cerr << "Error: --description requires an argument\n";
                    return false;
                }
                config.description = argv[++i];
            } else {
                config.description = arg.substr(14);  // After "--description="
            }
            continue;
        }

        std::cerr << "Error: unknown argument: " << arg << "\n";
        print_usage(argv[0]);
        return false;
    }

    // Validate required arguments
    if (config.stream_id == 0) {
        std::cerr << "Error: --stream is required\n";
        print_usage(argv[0]);
        return false;
    }

    if (config.events.empty() && !config.array_mode) {
        std::cerr << "Error: at least one --event or --array is required\n";
        print_usage(argv[0]);
        return false;
    }

    return true;
}

}  // namespace spidersmsg

int main(int argc, char* argv[]) {
    spidersmsg::Config config;

    if (!spidersmsg::parse_args(argc, argv, config)) {
        return 1;
    }

    int result = spidersmsg::send_events(config);

    if (result < 0) {
        return 1;
    } else if (result > 0) {
        std::cerr << "Warning: " << result << " event(s) not acknowledged\n";
        return 1;
    }

    return 0;
}
