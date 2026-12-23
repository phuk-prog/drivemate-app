#pragma once
// Gzip that gives the same bytes on every device. The system zlib does not:
// Android's and a PC's compress differently, so a map pack put together on the
// phone could never match the published file's SHA-256. Reading needs nothing
// special; any gzip reader opens these.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace dm {

std::vector<uint8_t> gzipSame(const uint8_t* data, size_t size);

}  // namespace dm
