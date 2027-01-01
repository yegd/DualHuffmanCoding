/* SPDX-License-Identifier: MIT */
#include "dhc.h"

#define DHC_STR_VALUE(value) #value
#define DHC_STR(value) DHC_STR_VALUE(value)

const char *dhc_version_string(void)
{
    return DHC_STR(DHC_VERSION_MAJOR) "." DHC_STR(DHC_VERSION_MINOR) "." DHC_STR(DHC_VERSION_PATCH);
}

unsigned dhc_version_number(void)
{
    return DHC_VERSION_NUMBER;
}

const char *dhc_error_string(DhcStatus status)
{
    switch (status) {
        case DHC_OK:                return "Success";
        case DHC_INVALID_ARGUMENT:  return "Invalid argument or overlapping buffers";
        case DHC_IO_ERROR:          return "File I/O error";
        case DHC_RESOURCE_ERROR:    return "Insufficient memory or worker resources";
        case DHC_INVALID_FORMAT:    return "Invalid, truncated or unsupported DHC file or block";
        case DHC_CHECKSUM_MISMATCH: return "CRC32C mismatch";
        case DHC_SIZE_LIMIT:        return "File exceeds a local size, block count or expansion limit";
        case DHC_ENCODE_ERROR:      return "DHC encoding failed";
        case DHC_MODEL_MISMATCH:   return "Model does not match block";
        case DHC_OUTPUT_TOO_SMALL:  return "Destination buffer is too small";
        default:                    return "Unknown DHC status";
    }
}
