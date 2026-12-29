#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace bwgf::modeler {

struct ModelerVec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct LoadedBdbManifold {
    std::vector<ModelerVec3>             vertices;
    std::vector<std::array<uint32_t, 3>> faces;
    std::array<float, 3>                 bbox_min{};
    std::array<float, 3>                 bbox_max{};
};

// Loads 44-byte BDB1 (0x0044) delta-float32 manifolds exported by BDECAD into BWGF3DModelingTool
class BdbManifoldImporter {
public:
    static constexpr uint32_t BDB_MAGIC = 0x31424442u;
    static constexpr uint16_t DDG_TYPE  = 0x0044u;

    [[nodiscard]] static LoadedBdbManifold load_bdb_file(const std::string& path) {
        std::ifstream ifs(path, std::ios::binary | std::ios::ate);
        if (!ifs) throw std::runtime_error("Cannot open .bdb file: " + path);
        std::streamsize sz = ifs.tellg();
        ifs.seekg(0, std::ios::beg);
        std::vector<uint8_t> buf(static_cast<size_t>(sz));
        if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
            throw std::runtime_error("Failed reading .bdb file: " + path);
        }
        if (buf.size() < 44) throw std::runtime_error("BDB1 file smaller than 44-byte header");

        uint32_t magic = 0, v_cnt = 0, f_cnt = 0;
        uint16_t stype = 0;
        std::memcpy(&magic, buf.data() + 0, 4);
        std::memcpy(&stype, buf.data() + 4, 2);
        std::memcpy(&v_cnt, buf.data() + 8, 4);
        std::memcpy(&f_cnt, buf.data() + 12, 4);
        if (magic != BDB_MAGIC || stype != DDG_TYPE) {
            throw std::runtime_error("Invalid BDB1 DDG magic or stream_type in " + path);
        }

        LoadedBdbManifold out{};
        std::memcpy(out.bbox_min.data(), buf.data() + 20, 12);
        std::memcpy(out.bbox_max.data(), buf.data() + 32, 12);

        size_t off = 44;
        out.vertices.resize(v_cnt);
        ModelerVec3 acc{};
        for (uint32_t i = 0; i < v_cnt; ++i) {
            float d[3];
            std::memcpy(d, buf.data() + off, 12);
            off += 12;
            acc.x += d[0]; acc.y += d[1]; acc.z += d[2];
            out.vertices[i] = acc;
        }

        out.faces.resize(f_cnt);
        for (uint32_t i = 0; i < f_cnt; ++i) {
            std::memcpy(out.faces[i].data(), buf.data() + off, 12);
            off += 12;
        }
        return out;
    }
};

} // namespace bwgf::modeler
