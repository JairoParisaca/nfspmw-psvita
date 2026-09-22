#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

// Bounded host indexer for the real PC STREAML2RA.BUN.  It intentionally
// writes metadata only; geometry and textures remain in the user's install.
// The format names and record offsets follow the public parser in the
// reference port, but the output is owned by this repository and is not an
// NFWI/NFWT copy of the reference project's generated data.
namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kWorldRoot = 0x80134000u;
constexpr std::uint32_t kWorldMeta = 0x80134001u;
constexpr std::uint32_t kGroup = 0x80134010u;
constexpr std::uint32_t kScenery = 0x80034100u;
constexpr std::uint32_t kGeometry = 0x80134100u;
constexpr std::uint32_t kObject = 0x00134011u;
constexpr std::uint32_t kTextures = 0x00134012u;
constexpr std::uint32_t kDescriptor = 0x00134b02u;
constexpr std::uint32_t kVertex = 0x00134b01u;
constexpr std::uint32_t kIndex = 0x00134b03u;
constexpr std::uint32_t kSceneryInfo = 0x00034102u;
constexpr std::uint32_t kSceneryInstances = 0x00034103u;

std::uint32_t u32(const Bytes& b, std::size_t p) {
    if (p + 4u > b.size()) return 0u;
    return static_cast<std::uint32_t>(b[p]) |
           (static_cast<std::uint32_t>(b[p + 1u]) << 8u) |
           (static_cast<std::uint32_t>(b[p + 2u]) << 16u) |
           (static_cast<std::uint32_t>(b[p + 3u]) << 24u);
}

std::int32_t i32(const Bytes& b, std::size_t p) {
    return static_cast<std::int32_t>(u32(b, p));
}

bool chunk_ok(const Bytes& b, std::size_t p, std::size_t end,
              std::uint32_t* tag = nullptr, std::size_t* payload = nullptr,
              std::size_t* chunk_end = nullptr) {
    if (p + 8u > end || p + 8u > b.size()) return false;
    const std::uint32_t t = u32(b, p);
    const std::uint32_t n = u32(b, p + 4u);
    const std::size_t s = p + 8u;
    if (static_cast<std::size_t>(n) > end - s || s + n > b.size()) return false;
    if (tag) *tag = t;
    if (payload) *payload = s;
    if (chunk_end) *chunk_end = s + n;
    return true;
}

std::string ascii_at(const Bytes& b, std::size_t p, std::size_t limit) {
    if (p >= b.size()) return {};
    const std::size_t end = std::min(b.size(), p + limit);
    std::size_t q = p;
    while (q < end && b[q] >= 0x20u && b[q] <= 0x7eu) ++q;
    if (q == p) return {};
    std::string out(reinterpret_cast<const char*>(b.data() + p), q - p);
    const std::size_t nul = out.find('\0');
    if (nul != std::string::npos) out.resize(nul);
    return out;
}

std::string first_name(const Bytes& b, std::size_t p, std::size_t end) {
    const std::size_t cap = std::min(end, p + 0x180u);
    for (std::size_t q = p; q + 8u <= cap; ++q) {
        if (b[q] < 0x20u || b[q] > 0x7eu) continue;
        const std::string value = ascii_at(b, q, cap - q);
        if (value.size() >= 8u && value.find(".bin") != std::string::npos) {
            return value;
        }
    }
    return {};
}

std::string object_name(const Bytes& b, std::size_t begin, std::size_t end) {
    static constexpr const char* markers[] = {
        "OBJ_", "ARC_", "WAL_", "TRN", "XW_", "ORG_", "SKY",
        "ROAD", "FENCE", "BARRIER", "LIGHT", "FX_"};
    const std::size_t cap = std::min(end, begin + 0x120u);
    for (std::size_t q = begin; q + 8u <= cap; ++q) {
        const std::string run = ascii_at(b, q, cap - q);
        if (run.size() < 8u) continue;
        for (const char* marker : markers) {
            const std::size_t at = run.find(marker);
            if (at != std::string::npos && run.size() - at >= 8u) {
                return run.substr(at);
            }
        }
    }
    return {};
}

struct RootSummary {
    std::uint64_t offset = 0;
    std::uint32_t bytes = 0;
    std::string name;
    std::uint32_t object_count = 0;
    std::uint32_t geometry_count = 0;
    std::uint32_t descriptor_count = 0;
    std::uint64_t vertex_count = 0;
    std::uint64_t triangle_count = 0;
    std::uint32_t scenery_sections = 0;
    std::uint32_t scenery_instances = 0;
};

struct Totals {
    std::uint64_t objects = 0;
    std::uint64_t geometries = 0;
    std::uint64_t descriptors = 0;
    std::uint64_t vertices = 0;
    std::uint64_t triangles = 0;
    std::uint64_t scenery_sections = 0;
    std::uint64_t scenery_instances = 0;
    std::uint64_t scenery_info_records = 0;
};

struct ScenerySummary {
    std::uint64_t offset = 0;
    std::uint32_t bytes = 0;
    std::int32_t section = 0;
    std::uint32_t info_records = 0;
    std::uint32_t instances = 0;
};

struct ParseState {
    RootSummary* root = nullptr;
    std::unordered_set<std::string>* object_names = nullptr;
    std::map<std::uint32_t, std::string>* object_keys = nullptr;
};

void parse_tree(const Bytes& b, std::size_t begin, std::size_t end,
                ParseState& state, unsigned depth = 0u) {
    if (depth > 32u) return;
    for (std::size_t p = begin; p + 8u <= end;) {
        std::uint32_t tag = 0u;
        std::size_t payload = 0u, chunk_end = 0u;
        if (!chunk_ok(b, p, end, &tag, &payload, &chunk_end)) return;

        if (tag == kGroup || tag == kGeometry || tag == kScenery ||
            tag == kWorldRoot || tag == kWorldMeta) {
            if (tag == kGeometry) ++state.root->geometry_count;
            if (tag == kScenery) ++state.root->scenery_sections;
            parse_tree(b, payload, chunk_end, state, depth + 1u);
        } else if (tag == kObject) {
            ++state.root->object_count;
            // The 0x134011 header stores its NUL-terminated name close to
            // byte 160.  The stream edition has a four-byte variant of the
            // alignment used by the standalone BIN, so search that small
            // header window instead of assuming one absolute offset.
            const std::size_t aligned = (payload + 15u) & ~std::size_t(15u);
            const std::size_t header = payload + 16u <= chunk_end &&
                                               b[payload + 12u] == 0x16u
                                           ? payload
                                           : aligned;
            if (header + 16u <= chunk_end && b[header + 12u] == 0x16u) {
                const std::string name = object_name(
                    b, header + 120u, std::min(chunk_end, header + 224u));
                if (!name.empty()) {
                    state.object_names->insert(name);
                    state.object_keys->emplace(u32(b, header + 16u), name);
                }
            }
        } else if (tag == kDescriptor) {
            // The stream world uses an 0x11 padding prefix, usually eight
            // bytes, before 0x68-byte submesh descriptors.  Accept both the
            // stream and standalone alignments while still requiring the
            // complete record shape.
            std::size_t aligned = payload;
            while (aligned + 4u <= chunk_end && aligned - payload < 32u &&
                   b[aligned] == 0x11u && b[aligned + 1u] == 0x11u &&
                   b[aligned + 2u] == 0x11u && b[aligned + 3u] == 0x11u) {
                aligned += 4u;
            }
            if ((chunk_end - aligned) % 104u != 0u) {
                const std::size_t standalone =
                    (payload + 15u) & ~std::size_t(15u);
                if (standalone <= chunk_end &&
                    (chunk_end - standalone) % 104u == 0u) {
                    aligned = standalone;
                }
            }
            if (aligned <= chunk_end && (chunk_end - aligned) % 104u == 0u) {
                for (std::size_t q = aligned; q + 104u <= chunk_end; q += 104u) {
                    ++state.root->descriptor_count;
                    state.root->vertex_count += u32(b, q + 60u);
                    state.root->triangle_count += u32(b, q + 64u);
                }
            }
        } else if (tag == kSceneryInstances) {
            const std::size_t aligned = (payload + 15u) & ~std::size_t(15u);
            if (aligned <= chunk_end && (chunk_end - aligned) % 64u == 0u) {
                state.root->scenery_instances +=
                    static_cast<std::uint32_t>((chunk_end - aligned) / 64u);
            }
        } else if (tag == kVertex) {
            // Count only as a consistency signal; the exporter will resolve
            // the actual stride from descriptor totals later.
        } else if (tag == kIndex || tag == kTextures || tag == kSceneryInfo) {
            // These are covered by their descriptor/instance records.
        }
        p = chunk_end;
    }
}

bool valid_root_header(const Bytes& h, std::uint64_t file_size,
                       std::uint64_t offset, std::uint32_t* root_size) {
    if (h.size() < 0x20u || u32(h, 0u) != kWorldRoot) return false;
    const std::uint32_t size = u32(h, 4u);
    if (size < 0x20u || static_cast<std::uint64_t>(size) > file_size - offset - 8u)
        return false;
    const bool compact_meta = u32(h, 0x14u) == kWorldMeta;
    const bool extended_meta = u32(h, 0x18u) == kWorldMeta;
    const std::uint32_t metadata_size = compact_meta
        ? u32(h, 0x18u) : extended_meta ? u32(h, 0x1cu) : 0u;
    if ((!compact_meta && !extended_meta) || metadata_size >= size)
        return false;
    *root_size = size;
    return true;
}

bool parse_scenery(const Bytes& b, std::uint64_t offset,
                   ScenerySummary& summary) {
    std::uint32_t tag = 0u;
    std::size_t payload = 0u, end = 0u;
    if (!chunk_ok(b, 0u, b.size(), &tag, &payload, &end) || tag != kScenery)
        return false;
    summary.bytes = static_cast<std::uint32_t>(b.size());
    for (std::size_t p = payload; p + 8u <= end;) {
        std::uint32_t child = 0u;
        std::size_t child_payload = 0u, child_end = 0u;
        if (!chunk_ok(b, p, end, &child, &child_payload, &child_end)) return false;
        if (child == 0x00034101u && child_payload + 16u <= child_end) {
            summary.section = i32(b, child_payload + 12u);
        } else if (child == kSceneryInfo &&
                   (child_end - child_payload) % 72u == 0u) {
            summary.info_records = static_cast<std::uint32_t>(
                (child_end - child_payload) / 72u);
        } else if (child == kSceneryInstances) {
            const std::size_t aligned =
                (child_payload + 15u) & ~std::size_t(15u);
            if (aligned <= child_end && (child_end - aligned) % 64u == 0u) {
                summary.instances = static_cast<std::uint32_t>(
                    (child_end - aligned) / 64u);
            }
        }
        p = child_end;
    }
    summary.offset = offset;
    return true;
}

void json_string(std::ostream& out, const std::string& value) {
    out << '"';
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c == '\n') out << "\\n";
        else if (c == '\r') out << "\\r";
        else if (c == '\t') out << "\\t";
        else if (c < 0x20u) out << '?';
        else out << c;
    }
    out << '"';
}

bool index_stream(const std::string& input_path, const std::string& output_path) {
    std::ifstream input(input_path, std::ios::binary | std::ios::ate);
    if (!input) {
        std::cerr << "cannot open stream: " << input_path << "\n";
        return false;
    }
    const std::uint64_t file_size = static_cast<std::uint64_t>(input.tellg());
    input.seekg(0, std::ios::beg);

    constexpr std::size_t kWindow = 16u * 1024u * 1024u;
    Bytes window(kWindow + 8u);
    std::uint64_t base = 0u;
    std::vector<RootSummary> roots;
    std::vector<ScenerySummary> scenery;
    std::unordered_set<std::uint64_t> scenery_seen;
    Totals totals;
    std::unordered_set<std::string> object_names;
    std::map<std::uint32_t, std::string> object_keys;
    std::uint64_t scanned = 0u;

    // The scan is sequential and bounded. A candidate root is validated from
    // its header before its complete sector is read with a single seek.
    while (base < file_size) {
        const std::size_t want = static_cast<std::size_t>(
            std::min<std::uint64_t>(kWindow, file_size - base));
        input.seekg(static_cast<std::streamoff>(base), std::ios::beg);
        input.read(reinterpret_cast<char*>(window.data()),
                   static_cast<std::streamsize>(want));
        const std::size_t got = static_cast<std::size_t>(input.gcount());
        if (got < 8u) break;
        const std::size_t scan_end = got >= 8u ? got - 8u : 0u;
        for (std::size_t local = 0u; local <= scan_end; local += 4u) {
            if (u32(window, local) == kScenery) {
                const std::uint64_t offset = base + local;
                if (scenery_seen.insert(offset).second && local + 8u <= got) {
                    const std::uint32_t size = u32(window, local + 4u);
                    if (size >= 16u && size <= 16u * 1024u * 1024u &&
                        static_cast<std::uint64_t>(size) <=
                            file_size - offset - 8u) {
                        Bytes chunk(static_cast<std::size_t>(size) + 8u);
                        input.seekg(static_cast<std::streamoff>(offset),
                                    std::ios::beg);
                        input.read(reinterpret_cast<char*>(chunk.data()),
                                   static_cast<std::streamsize>(chunk.size()));
                        if (static_cast<std::size_t>(input.gcount()) == chunk.size()) {
                            ScenerySummary record;
                            if (parse_scenery(chunk, offset, record)) {
                                totals.scenery_sections += 1u;
                                totals.scenery_instances += record.instances;
                                totals.scenery_info_records += record.info_records;
                                scenery.push_back(record);
                            }
                        }
                    }
                }
            }
            if (u32(window, local) != kWorldRoot) continue;
            const std::uint64_t offset = base + local;
            Bytes header(window.begin() + local,
                         window.begin() + std::min(got, local + 0x20u));
            std::uint32_t root_size = 0u;
            if (!valid_root_header(header, file_size, offset, &root_size)) continue;
            Bytes root(static_cast<std::size_t>(root_size) + 8u);
            input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
            input.read(reinterpret_cast<char*>(root.data()),
                       static_cast<std::streamsize>(root.size()));
            if (static_cast<std::size_t>(input.gcount()) != root.size()) continue;

            RootSummary summary;
            summary.offset = offset;
            summary.bytes = root_size + 8u;
            summary.name = first_name(root, 0x20u,
                                      std::min<std::size_t>(root.size(), 0x200u));
            ParseState state{&summary, &object_names, &object_keys};
            const std::size_t metadata_end =
                u32(root, 0x14u) == kWorldMeta
                    ? 0x1cu + u32(root, 0x18u)
                    : 0x20u + u32(root, 0x1cu);
            const std::size_t body = metadata_end >= 8u ? metadata_end - 8u
                                                        : metadata_end;
            const std::size_t end = root.size();
            if (body < end) parse_tree(root, body, end, state);
            totals.objects += summary.object_count;
            totals.geometries += summary.geometry_count;
            totals.descriptors += summary.descriptor_count;
            totals.vertices += summary.vertex_count;
            totals.triangles += summary.triangle_count;
            totals.scenery_sections += summary.scenery_sections;
            totals.scenery_instances += summary.scenery_instances;
            roots.push_back(std::move(summary));
        }
        scanned += got;
        if (file_size != 0u && (roots.size() % 64u == 0u || scanned == file_size)) {
            std::cerr << "indexed " << scanned << "/" << file_size
                      << " bytes, roots=" << roots.size() << "\r";
        }
        if (got <= 8u) break;
        base += got - 8u;
    }
    std::cerr << "\n";

    std::ofstream output(output_path, std::ios::binary | std::ios::trunc);
    if (!output) {
        std::cerr << "cannot write index: " << output_path << "\n";
        return false;
    }
    output << "{\n  \"schema\": \"nfsmw-original-world-index/v1\",\n"
           << "  \"source\": \"STREAML2RA.BUN\",\n"
           << "  \"file_bytes\": " << file_size << ",\n"
           << "  \"root_count\": " << roots.size() << ",\n"
           << "  \"totals\": {\n"
           << "    \"objects\": " << totals.objects << ",\n"
           << "    \"geometries\": " << totals.geometries << ",\n"
           << "    \"descriptors\": " << totals.descriptors << ",\n"
           << "    \"vertices\": " << totals.vertices << ",\n"
           << "    \"triangles\": " << totals.triangles << ",\n"
           << "    \"scenery_sections\": " << totals.scenery_sections << ",\n"
           << "    \"scenery_instances\": " << totals.scenery_instances << ",\n"
           << "    \"scenery_info_records\": " << totals.scenery_info_records << "\n"
           << "  },\n  \"roots\": [\n";
    for (std::size_t i = 0; i < roots.size(); ++i) {
        const RootSummary& r = roots[i];
        output << "    {\"offset\": " << r.offset
               << ", \"bytes\": " << r.bytes << ", \"name\": ";
        json_string(output, r.name);
        output << ", \"objects\": " << r.object_count
               << ", \"geometries\": " << r.geometry_count
               << ", \"descriptors\": " << r.descriptor_count
               << ", \"vertices\": " << r.vertex_count
               << ", \"triangles\": " << r.triangle_count
               << ", \"scenery_sections\": " << r.scenery_sections
               << ", \"scenery_instances\": " << r.scenery_instances << '}';
        if (i + 1u != roots.size()) output << ',';
        output << '\n';
    }
    output << "  ],\n  \"scenery\": [\n";
    for (std::size_t i = 0; i < scenery.size(); ++i) {
        const ScenerySummary& s = scenery[i];
        output << "    {\"offset\": " << s.offset
               << ", \"bytes\": " << s.bytes
               << ", \"section\": " << s.section
               << ", \"info_records\": " << s.info_records
               << ", \"instances\": " << s.instances << '}';
        if (i + 1u != scenery.size()) output << ',';
        output << '\n';
    }
    output << "  ],\n  \"objects\": [\n";
    std::size_t object_index = 0u;
    for (const auto& object : object_keys) {
        output << "    {\"key\": " << object.first << ", \"name\": ";
        json_string(output, object.second);
        output << '}';
        if (++object_index != object_keys.size()) output << ',';
        output << '\n';
    }
    output << "  ],\n  \"object_names\": [\n";
    std::vector<std::string> names(object_names.begin(), object_names.end());
    std::sort(names.begin(), names.end());
    for (std::size_t i = 0; i < names.size(); ++i) {
        output << "    ";
        json_string(output, names[i]);
        if (i + 1u != names.size()) output << ',';
        output << '\n';
    }
    output << "  ]\n}\n";
    std::cout << "indexed " << roots.size() << " world roots, "
              << totals.triangles << " triangles, " << totals.scenery_instances
              << " scenery instances, " << object_names.size()
              << " unique objects -> " << output_path << "\n";
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]) == "--help") {
        std::cout << "Usage: " << argv[0]
                  << " STREAML2RA.BUN [output.json]\n";
        return argc < 2 ? 2 : 0;
    }
    const std::string output = argc >= 3 ? argv[2] : "stream-world-index.json";
    return index_stream(argv[1], output) ? 0 : 1;
}
