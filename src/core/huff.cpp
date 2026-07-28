// Portable C++ translation of the EA HUFF bitstream algorithm. The table
// format and SQgetnum rules follow the public EA/EAC reference implementation;
// this file does not include or execute the original x86 machine-code helper.

#include "nfsmw/huff.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace nfsmw {
namespace {

constexpr std::size_t kHuffHeaderSize = 16;
constexpr std::uint32_t kHuffMagic = 0x46465548u;
constexpr std::uint32_t kMaxHuffOutput = 256u * 1024u * 1024u;

std::uint32_t read_u32_le(const std::vector<std::uint8_t>& bytes,
                          std::size_t offset) {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8u) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16u) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24u);
}

class BitReader {
public:
    BitReader(const std::uint8_t* data, std::size_t size)
        : data_(data), size_(size) {}

    bool peek(unsigned count, std::uint32_t& value) const {
        BitReader copy = *this;
        return copy.read(count, value);
    }

    bool read(unsigned count, std::uint32_t& value) {
        if (count > 32) {
            return false;
        }
        if (count != 0) {
            value = bits_ >> (32u - count);
            bits_ <<= count;
            bits_left_ -= static_cast<int>(count);
        }
        if (bits_left_ < 0) {
            if (position_ + 2 > size_) {
                return false;
            }
            bits_unshifted_ =
                static_cast<std::uint32_t>(data_[position_]) |
                (bits_unshifted_ << 8u);
            ++position_;
            bits_unshifted_ =
                static_cast<std::uint32_t>(data_[position_]) |
                (bits_unshifted_ << 8u);
            ++position_;
            bits_ = bits_unshifted_ << static_cast<unsigned>(-bits_left_);
            bits_left_ += 16;
        }
        return true;
    }

    bool read_num(std::int32_t& value) {
        std::uint32_t raw = 0;
        if (!peek(1, raw)) {
            return false;
        }
        if (static_cast<std::int32_t>(bits_) < 0) {
            if (!read(3, raw)) {
                return false;
            }
            value = static_cast<std::int32_t>(raw) - 4;
            return true;
        }

        int width = 2;
        std::uint32_t value_part = 0;
        if (bits_ >> 16u) {
            // This is the optimized SQgetnum branch. It consumes the
            // leading zero and continues through the first one, yielding a
            // width one smaller than the fallback form below.
            do {
                bits_ <<= 1u;
                ++width;
            } while (static_cast<std::int32_t>(bits_) >= 0);
            bits_ <<= 1u;
            bits_left_ -= width - 1;
            if (!read(0, raw)) {
                return false;
            }
        } else {
            do {
                ++width;
                if (!read(1, raw)) {
                    return false;
                }
            } while (raw == 0);
        }

        if (width > 31) {
            // The original implementation joins a (width - 16)-bit high
            // part with a 16-bit low part. Keep the same arithmetic while
            // avoiding undefined shifts in the portable implementation.
            if (width > 32 || !read(static_cast<unsigned>(width - 16), raw)) {
                return false;
            }
            const std::uint32_t high = raw;
            if (!read(16, value_part)) {
                return false;
            }
            const std::uint64_t combined =
                (static_cast<std::uint64_t>(high) << 16u) | value_part;
            const std::uint64_t decoded = combined + (1ull << width) - 4ull;
            if (decoded > static_cast<std::uint64_t>(
                              std::numeric_limits<std::int32_t>::max())) {
                return false;
            }
            value = static_cast<std::int32_t>(decoded);
            return true;
        }

        if (!read(static_cast<unsigned>(width), raw)) {
            return false;
        }
        const std::uint64_t decoded = static_cast<std::uint64_t>(raw) +
                                      (1ull << width) - 4ull;
        if (decoded > static_cast<std::uint64_t>(
                          std::numeric_limits<std::int32_t>::max())) {
            return false;
        }
        value = static_cast<std::int32_t>(decoded);
        return true;
    }

private:
    const std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t position_ = 0;
    std::uint32_t bits_ = 0;
    std::uint32_t bits_unshifted_ = 0;
    int bits_left_ = -16;
};

bool read_huff_number(BitReader& bits, std::int32_t& value) {
    return bits.read_num(value);
}

bool push_byte(std::vector<std::uint8_t>& output,
               std::uint8_t value,
               std::size_t expected_size) {
    if (output.size() >= expected_size) {
        return false;
    }
    output.push_back(value);
    return true;
}

} // namespace

bool read_huff_header(const std::vector<std::uint8_t>& input,
                      HuffHeader& header,
                      std::string& error) {
    header = {};
    error.clear();
    if (input.size() < kHuffHeaderSize) {
        error = "HUFF block is shorter than its 16-byte header";
        return false;
    }
    const std::uint32_t magic = read_u32_le(input, 0);
    if (magic != kHuffMagic) {
        error = "HUFF magic is missing";
        return false;
    }
    header.version = read_u32_le(input, 4);
    header.uncompressed_size = read_u32_le(input, 8);
    header.declared_compressed_size = read_u32_le(input, 12);
    if (header.uncompressed_size > kMaxHuffOutput) {
        error = "HUFF output exceeds the safety limit";
        return false;
    }
    if (header.declared_compressed_size < kHuffHeaderSize) {
        error = "HUFF compressed-size field is smaller than its header";
        return false;
    }
    return true;
}

bool decompress_huff(const std::vector<std::uint8_t>& input,
                     std::vector<std::uint8_t>& output,
                     std::string& error) {
    output.clear();
    error.clear();

    HuffHeader header;
    if (!read_huff_header(input, header, error)) {
        return false;
    }
    if (input.size() == kHuffHeaderSize) {
        error = "HUFF block has no bitstream payload";
        return false;
    }

    BitReader bits(input.data() + kHuffHeaderSize,
                   input.size() - kHuffHeaderSize);

    std::uint32_t raw = 0;
    if (!bits.read(0, raw)) {
        error = "HUFF stream has no initial 16-bit word";
        return false;
    }
    if (!bits.read(16, raw)) {
        error = "HUFF stream ends before the type word";
        return false;
    }
    std::uint32_t type = raw;

    // The EA format has a short and a long header variant. The high length
    // word is only present for the long form; both variants carry the same
    // 32-bit uncompressed length used for output validation.
    std::uint32_t inner_uncompressed_size = 0;
    if (type & 0x8000u) {
        if (type & 0x0100u) {
            if (!bits.read(16, raw) || !bits.read(16, raw)) {
                error = "HUFF long header is truncated";
                return false;
            }
        }
        type &= ~0x0100u;
        std::uint32_t high = 0;
        if (!bits.read(16, high) || !bits.read(16, raw)) {
            error = "HUFF long output length is truncated";
            return false;
        }
        inner_uncompressed_size = raw | (high << 16u);
    } else {
        if (type & 0x0100u) {
            if (!bits.read(8, raw) || !bits.read(16, raw)) {
                error = "HUFF short header is truncated";
                return false;
            }
        }
        type &= ~0x0100u;
        std::uint32_t high = 0;
        if (!bits.read(8, high) || !bits.read(16, raw)) {
            error = "HUFF short output length is truncated";
            return false;
        }
        inner_uncompressed_size = raw | (high << 16u);
    }
    if (inner_uncompressed_size != header.uncompressed_size) {
        error = "HUFF inner and outer output lengths disagree (inner=" +
                std::to_string(inner_uncompressed_size) + ", outer=" +
                std::to_string(header.uncompressed_size) + ")";
        return false;
    }

    if (!bits.read(8, raw)) {
        error = "HUFF stream ends before the clue byte";
        return false;
    }
    const std::uint8_t clue = static_cast<std::uint8_t>(raw);

    std::array<std::uint32_t, 32> delta_table{};
    std::array<std::uint32_t, 32> compare_table{};
    std::array<std::int32_t, 32> bit_count_table{};
    std::array<std::uint8_t, 256> code_table{};

    std::int32_t num_chars = 0;
    std::int32_t num_bits = 1;
    std::uint32_t base_compare = 0;
    std::uint32_t compare = 0;
    do {
        base_compare <<= 1u;
        if (num_bits >= static_cast<std::int32_t>(delta_table.size()) ||
            num_bits > 16) {
            error = "HUFF code-length table exceeds the safety limit";
            return false;
        }
        delta_table[static_cast<std::size_t>(num_bits)] =
            base_compare - static_cast<std::uint32_t>(num_chars);

        std::int32_t bit_count = 0;
        if (!read_huff_number(bits, bit_count) || bit_count < 0 ||
            bit_count > 256) {
            error = "invalid HUFF code-length entry";
            return false;
        }
        bit_count_table[static_cast<std::size_t>(num_bits)] = bit_count;
        num_chars += bit_count;
        if (num_chars < 0 || num_chars > 256) {
            error = "HUFF code table has an invalid symbol count";
            return false;
        }
        base_compare += static_cast<std::uint32_t>(bit_count);
        compare = bit_count == 0
                      ? 0
                      : ((base_compare << (16u - static_cast<unsigned>(num_bits))) &
                         0xffffu);
        compare_table[static_cast<std::size_t>(num_bits)] = compare;
        ++num_bits;
    } while (bit_count_table[static_cast<std::size_t>(num_bits - 1)] == 0 ||
             compare != 0);

    const std::int32_t most_bits = num_bits - 1;
    compare_table[static_cast<std::size_t>(most_bits)] = 0xffffffffu;

    std::array<std::uint8_t, 256> leap{};
    std::uint8_t next_char = 0xffu;
    for (std::int32_t i = 0; i < num_chars; ++i) {
        std::int32_t leap_delta = 0;
        if (!read_huff_number(bits, leap_delta) || leap_delta < 0) {
            error = "invalid HUFF symbol leap entry";
            return false;
        }
        ++leap_delta;
        do {
            ++next_char;
            if (leap[next_char] == 0) {
                --leap_delta;
            }
            if (leap_delta < 0) {
                error = "HUFF symbol leap table overran 256 symbols";
                return false;
            }
        } while (leap_delta != 0);
        leap[next_char] = 1;
        code_table[static_cast<std::size_t>(i)] = next_char;
    }

    output.reserve(header.uncompressed_size);
    while (output.size() < header.uncompressed_size) {
        std::uint32_t compressed_code = 0;
        if (!bits.peek(16, compressed_code)) {
            error = "HUFF stream ended before the declared output size";
            return false;
        }

        std::int32_t symbol_bits = 1;
        while (symbol_bits < most_bits &&
               (bit_count_table[static_cast<std::size_t>(symbol_bits)] == 0 ||
                compressed_code >=
                    compare_table[static_cast<std::size_t>(symbol_bits)])) {
            ++symbol_bits;
        }
        if (symbol_bits <= 0 || symbol_bits > 31 ||
            symbol_bits >= static_cast<std::int32_t>(delta_table.size())) {
            error = "HUFF code length is outside the decoder table";
            return false;
        }

        std::uint32_t code_value = 0;
        if (!bits.read(static_cast<unsigned>(symbol_bits), code_value)) {
            error = "HUFF stream ended inside a symbol";
            return false;
        }
        const std::int64_t symbol_index =
            static_cast<std::int64_t>(code_value) -
            static_cast<std::int64_t>(delta_table[static_cast<std::size_t>(symbol_bits)]);
        if (symbol_index < 0 || symbol_index >= num_chars) {
            error = "HUFF symbol index is outside the code table (bits=" +
                    std::to_string(symbol_bits) + ", code=" +
                    std::to_string(code_value) + ", delta=" +
                    std::to_string(delta_table[static_cast<std::size_t>(symbol_bits)]) +
                    ")";
            return false;
        }
        const std::uint8_t symbol =
            code_table[static_cast<std::size_t>(symbol_index)];

        if (symbol != clue) {
            if (!push_byte(output, symbol, header.uncompressed_size)) {
                error = "HUFF decoder wrote past the declared output size";
                return false;
            }
            continue;
        }

        std::int32_t run_length = 0;
        if (!read_huff_number(bits, run_length) || run_length < 0) {
            error = "invalid HUFF run length";
            return false;
        }
        if (run_length > 0) {
            if (output.empty() ||
                static_cast<std::size_t>(run_length) >
                    header.uncompressed_size - output.size()) {
                error = "HUFF run exceeds the declared output size";
                return false;
            }
            const std::uint8_t previous = output.back();
            output.insert(output.end(), static_cast<std::size_t>(run_length), previous);
            continue;
        }

        if (!bits.read(1, raw)) {
            error = "HUFF stream ended before an escape marker";
            return false;
        }
        if (raw != 0) {
            error = "HUFF stream reached EOF before the declared output size";
            return false;
        }
        if (!bits.read(8, raw) ||
            !push_byte(output, static_cast<std::uint8_t>(raw),
                       header.uncompressed_size)) {
            error = "HUFF literal escape is truncated or exceeds output size";
            return false;
        }
    }

    if (type == 0x32fbu || type == 0xb2fbu) {
        std::uint8_t accumulator = 0;
        for (std::uint8_t& byte : output) {
            accumulator = static_cast<std::uint8_t>(accumulator + byte);
            byte = accumulator;
        }
    } else if (type == 0x34fbu || type == 0xb4fbu) {
        std::uint8_t accumulator = 0;
        std::uint8_t next = 0;
        for (std::uint8_t& byte : output) {
            accumulator = static_cast<std::uint8_t>(accumulator + byte);
            next = static_cast<std::uint8_t>(next + accumulator);
            byte = next;
        }
    }

    return true;
}

} // namespace nfsmw
