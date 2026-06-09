/*
 * fits_reader.hpp - FITS file reader for SPIDERS
 */

#ifndef FITS_READER_HPP
#define FITS_READER_HPP

#include "message_sender.hpp"
#include <string>

namespace spidersmsg {

// Maximum dimensions supported
constexpr int FITS_MAX_DIMS = 4;

// SPIDERS pixel format codes (from SpidersMessageEncoding.jl)
constexpr uint32_t PIXEL_FORMAT_UINT8   = 0x01080116;
constexpr uint32_t PIXEL_FORMAT_INT8    = 0x01080117;
constexpr uint32_t PIXEL_FORMAT_UINT16  = 0x01100118;
constexpr uint32_t PIXEL_FORMAT_INT16   = 0x01100119;
constexpr uint32_t PIXEL_FORMAT_UINT32  = 0x0120011A;
constexpr uint32_t PIXEL_FORMAT_INT32   = 0x0120011B;
constexpr uint32_t PIXEL_FORMAT_FLOAT32 = 0x0120011C;
constexpr uint32_t PIXEL_FORMAT_UINT64  = 0x0140011D;
constexpr uint32_t PIXEL_FORMAT_INT64   = 0x0140011E;
constexpr uint32_t PIXEL_FORMAT_FLOAT64 = 0x0140011F;

// Read primary HDU from FITS file
// Returns true on success
bool fits_read_primary(const std::string& filename, FitsArrayData& array);

// Check if a string looks like a FITS filename
// Returns true if ends with .fits, .fit, .fits.gz, or .fit.gz (case insensitive)
bool is_fits_file(const std::string& str);

// Get last FITS error message
const std::string& fits_error();

}  // namespace spidersmsg

#endif  // FITS_READER_HPP
