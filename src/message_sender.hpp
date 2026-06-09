/*
 * message_sender.hpp - Message encoding using SBE codecs
 */

#ifndef MESSAGE_SENDER_HPP
#define MESSAGE_SENDER_HPP

#include "spidersmsg.hpp"
#include <cstdint>
#include <vector>

namespace spidersmsg {

// Forward declaration
class AeronClient;

// FITS array data container
struct FitsArrayData {
    std::vector<uint8_t> data;
    uint32_t pixel_format = 0;
    int ndims = 0;
    uint32_t shape[4] = {0, 0, 0, 0};
};

// Encode an EventMessage with no value
// Returns encoded message size, or 0 on error
size_t encode_event_nothing(uint8_t* buffer, size_t buf_size,
                            const std::string& name, int64_t corr_id);

// Encode an EventMessage with numeric (float64) value
size_t encode_event_number(uint8_t* buffer, size_t buf_size,
                           const std::string& name, double value, int64_t corr_id);

// Encode an EventMessage with string value
size_t encode_event_string(uint8_t* buffer, size_t buf_size,
                           const std::string& name, const std::string& value, int64_t corr_id);

// Encode an EventMessage with embedded TensorMessage value (for FITS data)
size_t encode_event_tensor(uint8_t* buffer, size_t buf_size,
                           const std::string& name, const FitsArrayData& array_data,
                           int64_t corr_id);

// Encode a standalone TensorMessage (for --array mode)
size_t encode_tensor(uint8_t* buffer, size_t buf_size,
                     const FitsArrayData& array_data, int64_t corr_id,
                     const std::string& description = "");

// Send events and wait for acknowledgments
// Returns 0 on success, number of failed events on partial success, -1 on complete failure
int send_events(const Config& config);

// Get current timestamp in nanoseconds
int64_t get_timestamp_ns();

// Generate random correlation ID
int64_t generate_correlation_id();

}  // namespace spidersmsg

#endif  // MESSAGE_SENDER_HPP
