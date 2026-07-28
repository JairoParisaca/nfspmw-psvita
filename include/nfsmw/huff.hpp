#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nfsmw {

struct HuffHeader {
    std::uint32_t version = 0;
    std::uint32_t uncompressed_size = 0;
    std::uint32_t declared_compressed_size = 0;
};

bool read_huff_header(const std::vector<std::uint8_t>& input,
                      HuffHeader& header,
                      std::string& error);

// Decodes the portable EA HUFF bitstream. input includes the 16-byte HUFF
// wrapper. The implementation intentionally does not execute the x86 helper
// used by some PC tools, so the same decoder can be compiled for Vita ARM.
bool decompress_huff(const std::vector<std::uint8_t>& input,
                     std::vector<std::uint8_t>& output,
                     std::string& error);

} // namespace nfsmw
