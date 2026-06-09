/*
 * fits_reader.cpp - FITS file reader for SPIDERS
 */

#include "fits_reader.hpp"

#include <fitsio.h>

#include <algorithm>
#include <cctype>

namespace spidersmsg {

// Thread-local error message
static thread_local std::string s_fits_error;

const std::string& fits_error() {
    return s_fits_error;
}

bool is_fits_file(const std::string& str) {
    // Convert to lowercase for comparison
    std::string lower = str;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return std::tolower(c); });

    // Check common FITS extensions
    if (lower.size() >= 5) {
        if (lower.substr(lower.size() - 5) == ".fits") return true;
    }
    if (lower.size() >= 4) {
        if (lower.substr(lower.size() - 4) == ".fit") return true;
    }
    if (lower.size() >= 8) {
        if (lower.substr(lower.size() - 8) == ".fits.gz") return true;
    }
    if (lower.size() >= 7) {
        if (lower.substr(lower.size() - 7) == ".fit.gz") return true;
    }

    return false;
}

// Map FITS bitpix to GenICam pixel format
static uint32_t bitpix_to_pixel_format(int bitpix) {
    switch (bitpix) {
        case BYTE_IMG:     return PIXEL_FORMAT_UINT8;    // 8-bit unsigned
        case SHORT_IMG:    return PIXEL_FORMAT_INT16;    // 16-bit signed
        case LONG_IMG:     return PIXEL_FORMAT_INT32;    // 32-bit signed
        case LONGLONG_IMG: return PIXEL_FORMAT_INT64;    // 64-bit signed
        case FLOAT_IMG:    return PIXEL_FORMAT_FLOAT32;  // 32-bit float
        case DOUBLE_IMG:   return PIXEL_FORMAT_FLOAT64;  // 64-bit float
        default:           return 0;
    }
}

// Get element size in bytes for FITS data type
static size_t get_element_size(int bitpix) {
    switch (bitpix) {
        case BYTE_IMG:     return 1;
        case SHORT_IMG:    return 2;
        case LONG_IMG:     return 4;
        case LONGLONG_IMG: return 8;
        case FLOAT_IMG:    return 4;
        case DOUBLE_IMG:   return 8;
        default:           return 0;
    }
}

// Get CFITSIO datatype for reading
static int get_cfitsio_datatype(int bitpix) {
    switch (bitpix) {
        case BYTE_IMG:     return TBYTE;
        case SHORT_IMG:    return TSHORT;
        case LONG_IMG:     return TINT;
        case LONGLONG_IMG: return TLONGLONG;
        case FLOAT_IMG:    return TFLOAT;
        case DOUBLE_IMG:   return TDOUBLE;
        default:           return 0;
    }
}

bool fits_read_primary(const std::string& filename, FitsArrayData& array) {
    fitsfile* fptr = nullptr;
    int status = 0;

    // Open FITS file
    if (fits_open_file(&fptr, filename.c_str(), READONLY, &status)) {
        char errmsg[FLEN_ERRMSG];
        fits_get_errstatus(status, errmsg);
        s_fits_error = std::string("Cannot open FITS file: ") + errmsg;
        return false;
    }

    // Get image info
    int bitpix = 0;
    int naxis = 0;
    long naxes[FITS_MAX_DIMS] = {0};

    if (fits_get_img_param(fptr, FITS_MAX_DIMS, &bitpix, &naxis, naxes, &status)) {
        char errmsg[FLEN_ERRMSG];
        fits_get_errstatus(status, errmsg);
        s_fits_error = std::string("Cannot get image parameters: ") + errmsg;
        fits_close_file(fptr, &status);
        return false;
    }

    if (naxis < 1 || naxis > FITS_MAX_DIMS) {
        s_fits_error = "Unsupported number of axes: " + std::to_string(naxis);
        fits_close_file(fptr, &status);
        return false;
    }

    // Get pixel format
    array.pixel_format = bitpix_to_pixel_format(bitpix);
    if (array.pixel_format == 0) {
        s_fits_error = "Unsupported FITS data type (bitpix=" + std::to_string(bitpix) + ")";
        fits_close_file(fptr, &status);
        return false;
    }

    // Calculate total number of elements and set shape
    long total_elements = 1;
    array.ndims = naxis;

    // FITS arrays are stored in Fortran (column-major) order
    // The first axis is the fastest-varying
    for (int i = 0; i < FITS_MAX_DIMS; ++i) {
        if (i < naxis) {
            array.shape[i] = static_cast<uint32_t>(naxes[i]);
            total_elements *= naxes[i];
        } else {
            array.shape[i] = 0;  // Unused dimensions are 0 (Julia convention)
        }
    }

    // Handle 2D arrays with second dimension = 1 (treat as 1D)
    if (naxis == 2 && naxes[1] == 1) {
        array.ndims = 1;
        array.shape[1] = 0;
    }

    // Allocate data buffer
    size_t elem_size = get_element_size(bitpix);
    size_t data_size = static_cast<size_t>(total_elements) * elem_size;
    array.data.resize(data_size);

    // Read the data
    long fpixel[FITS_MAX_DIMS] = {1, 1, 1, 1};  // FITS is 1-indexed
    int datatype = get_cfitsio_datatype(bitpix);

    if (fits_read_pix(fptr, datatype, fpixel, total_elements, nullptr,
                      array.data.data(), nullptr, &status)) {
        char errmsg[FLEN_ERRMSG];
        fits_get_errstatus(status, errmsg);
        s_fits_error = std::string("Cannot read image data: ") + errmsg;
        fits_close_file(fptr, &status);
        return false;
    }

    fits_close_file(fptr, &status);
    return true;
}

}  // namespace spidersmsg
