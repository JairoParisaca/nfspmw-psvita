#include "nfsmw/asset_formats.hpp"

#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage: " << executable << " INPUT.BUN|INPUT.BIN [INDEX.txt]\n"
              << "Reads bChunk headers without loading payloads.\n";
}

void write_record(std::ostream& output,
                  const nfsmw::BChunkRecord& record,
                  std::size_t root_index) {
    output << "  " << nfsmw::bchunk_kind_name(record.kind)
           << " root=" << root_index
           << " offset=0x" << std::hex << record.offset
           << " id=0x" << record.id
           << " size=0x" << record.size
           << " end=0x" << record.end << std::dec << "\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3 || std::string(argv[1]) == "--help" ||
        std::string(argv[1]) == "-h") {
        usage(argv[0]);
        return argc > 1 ? 0 : 2;
    }

    std::vector<nfsmw::BChunkRecord> records;
    std::string error;
    if (!nfsmw::scan_bchunks(argv[1], records, error)) {
        std::cerr << "error: " << error << "\n";
        return 1;
    }

    std::ofstream index;
    std::ostream* output = &std::cout;
    if (argc == 3) {
        index.open(argv[2], std::ios::trunc);
        if (!index) {
            std::cerr << "error: cannot write " << argv[2] << "\n";
            return 1;
        }
        output = &index;
    }

    *output << "NFSMW bChunk index\nfile: " << argv[1]
            << "\nrecords: " << records.size() << "\n";

    std::size_t root_index = 0;
    for (const auto& record : records) {
        if (record.kind == nfsmw::BChunkKind::Bpack) {
            *output << "\nroot " << root_index << " range=0x"
                    << std::hex << record.offset << "..0x" << record.end
                    << std::dec << "\n";
            write_record(*output, record, root_index);

            for (const auto& child : records) {
                if (child.kind == nfsmw::BChunkKind::Bpack ||
                    child.offset <= record.offset || child.end > record.end) {
                    continue;
                }
                write_record(*output, child, root_index);

                if (child.kind == nfsmw::BChunkKind::Manifest) {
                    std::vector<nfsmw::ManifestEntry> entries;
                    std::string manifest_error;
                    if (nfsmw::read_manifest_entries(argv[1], child, entries,
                                                     manifest_error)) {
                        *output << "    manifest entries: " << entries.size()
                                << "\n";
                        for (const auto& entry : entries) {
                            *output << "      child id=0x" << std::hex
                                    << entry.id << " size=0x" << entry.size
                                    << std::dec;
                            if (!entry.strings.empty()) {
                                *output << " strings:";
                                const std::size_t max_strings =
                                    entry.strings.size() < 8 ? entry.strings.size() : 8;
                                for (std::size_t i = 0; i < max_strings; ++i) {
                                    *output << " \"" << entry.strings[i] << "\"";
                                }
                                if (entry.strings.size() > max_strings) {
                                    *output << " ...";
                                }
                            }
                            *output << "\n";
                        }
                    } else {
                        *output << "    manifest parse warning: "
                                << manifest_error << "\n";
                    }
                }
            }
            ++root_index;
        }
    }

    if (root_index == 0) {
        *output << "\nNo valid BPACK root was found.\n";
    }
    return 0;
}
