#include "nfsmw/asset_formats.hpp"

#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

void usage(const char* executable) {
    std::cout << "Usage: " << executable << " INPUT.BUN|INPUT.BIN [INDEX.txt]\n"
              << "Resolves manifest asset names to payload file offsets.\n";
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

    std::vector<nfsmw::ResourceRecord> resources;
    if (!nfsmw::resolve_bpack_resources(argv[1], records, resources, error)) {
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

    *output << "NFSMW resource index\nfile: " << argv[1]
            << "\nresources: " << resources.size() << "\n\n";
    for (const auto& resource : resources) {
        *output << resource.name
                << " kind=" << nfsmw::resource_kind_name(
                                     nfsmw::classify_resource(resource.name))
                << " root=0x" << std::hex << resource.root_offset
                << " payload_chunk=0x" << resource.payload_chunk_offset
                << " data=0x" << resource.data_offset
                << "..0x" << resource.data_end
                << " size=0x" << resource.size << std::dec << "\n";
    }
    return 0;
}
