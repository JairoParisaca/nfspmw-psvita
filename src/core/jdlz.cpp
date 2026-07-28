#include "nfsmw/asset_formats.hpp"

#include <algorithm>
#include <vector>

namespace nfsmw {
namespace {

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& bytes,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24u);
}

bool fail(std::string& error, const char* message) {
    error = message;
    return false;
}

} // namespace

bool decompress_jdlz(const std::vector<std::uint8_t>& input,
                     std::vector<std::uint8_t>& output,
                     std::string& error) {
    output.clear();
    error.clear();

    if (input.size() < 16) {
        return fail(error, "JDLZ input is shorter than its 16-byte header");
    }
    if (input[0] != 'J' || input[1] != 'D' || input[2] != 'L' ||
        input[3] != 'Z' || input[4] != 0x02 || input[5] != 0x10) {
        return fail(error, "unsupported JDLZ header or version");
    }

    const std::uint32_t uncompressed_size = read_u32_le(input, 8);
    const std::uint32_t compressed_size = read_u32_le(input, 12);
    if (uncompressed_size == 0) {
        return fail(error, "JDLZ declares an empty output");
    }
    if (compressed_size < 16 || compressed_size > input.size()) {
        return fail(error, "JDLZ compressed size is outside the input buffer");
    }

    output.resize(uncompressed_size);
    std::size_t input_position = 16;
    std::size_t output_position = 0;
    int flags1 = 1;
    int flags2 = 1;

    while (input_position < compressed_size && output_position < output.size()) {
        if (flags1 == 1) {
            if (input_position >= compressed_size) {
                return fail(error, "JDLZ ended while reading flags1");
            }
            flags1 = static_cast<int>(input[input_position++]) | 0x100;
        }
        if (flags2 == 1) {
            if (input_position >= compressed_size) {
                return fail(error, "JDLZ ended while reading flags2");
            }
            flags2 = static_cast<int>(input[input_position++]) | 0x100;
        }

        if ((flags1 & 1) != 0) {
            if (input_position + 2 > compressed_size) {
                return fail(error, "JDLZ ended in a back-reference token");
            }

            const std::uint8_t first = input[input_position];
            const std::uint8_t second = input[input_position + 1];
            std::size_t distance = 0;
            std::size_t length = 0;

            if ((flags2 & 1) != 0) {
                // Form A: short distance, long match. It is also the form
                // that permits the long run-length copies used by the game.
                length = static_cast<std::size_t>(second) |
                         (static_cast<std::size_t>(first & 0xF0u) << 4u);
                length += 3;
                distance = static_cast<std::size_t>(first & 0x0Fu) + 1;
            } else {
                // Form B: long distance, short match.
                distance = static_cast<std::size_t>(second) |
                           (static_cast<std::size_t>(first & 0xE0u) << 3u);
                distance += 17;
                length = static_cast<std::size_t>(first & 0x1Fu) + 3;
            }
            input_position += 2;

            if (distance == 0 || distance > output_position ||
                length > output.size() - output_position) {
                return fail(error, "JDLZ back-reference exceeds output bounds");
            }

            // Copy byte-by-byte rather than using memcpy: overlapping matches
            // are intentional and are how long runs are reconstructed.
            for (std::size_t i = 0; i < length; ++i) {
                output[output_position + i] =
                    output[output_position + i - distance];
            }
            output_position += length;
            flags2 >>= 1;
        } else {
            if (input_position >= compressed_size) {
                return fail(error, "JDLZ ended in a literal token");
            }
            output[output_position++] = input[input_position++];
        }
        flags1 >>= 1;
    }

    if (output_position != output.size()) {
        return fail(error, "JDLZ stream ended before the declared output size");
    }
    return true;
}

} // namespace nfsmw
