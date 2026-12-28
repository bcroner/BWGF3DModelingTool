#pragma once
#include "bwgf/half_edge_mesh.hpp"
#include <fstream>
#include <string>
#include <vector>
#include <sstream>
#include <cstring>
#include <cctype>

namespace bwgf {

class GLBBridge {
public:
    static bool ExportGLB(const HalfEdgeMesh& mesh, const std::string& path) {
        auto rb = mesh.BuildRenderBuffers();
        uint32_t v_count = static_cast<uint32_t>(mesh.vertices.size());
        uint32_t i_count = static_cast<uint32_t>(rb.indices.size());
        if (v_count == 0 || i_count == 0) return false;

        glm::vec3 min_p(1e9f), max_p(-1e9f);
        std::vector<float> pos_data;
        std::vector<float> norm_data;
        pos_data.reserve(v_count * 3);
        norm_data.reserve(v_count * 3);

        for (const auto& v : mesh.vertices) {
            min_p = glm::min(min_p, v.position);
            max_p = glm::max(max_p, v.position);
            pos_data.insert(pos_data.end(), {v.position.x, v.position.y, v.position.z});
            norm_data.insert(norm_data.end(), {v.normal.x, v.normal.y, v.normal.z});
        }

        uint32_t idx_bytes = i_count * sizeof(uint32_t);
        uint32_t pos_bytes = v_count * 3 * sizeof(float);
        uint32_t norm_bytes = v_count * 3 * sizeof(float);
        uint32_t bin_total = idx_bytes + pos_bytes + norm_bytes;
        uint32_t bin_pad = (4 - (bin_total % 4)) % 4;
        uint32_t bin_chunk_len = bin_total + bin_pad;

        std::ostringstream json;
        json << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"BWGF3DModelingTool\"},"
             << "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],"
             << "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":1,\"NORMAL\":2},\"indices\":0}]}],"
             << "\"buffers\":[{\"byteLength\":" << bin_chunk_len << "}],"
             << "\"bufferViews\":["
             << "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":" << idx_bytes << ",\"target\":34963},"
             << "{\"buffer\":0,\"byteOffset\":" << idx_bytes << ",\"byteLength\":" << pos_bytes << ",\"target\":34962},"
             << "{\"buffer\":0,\"byteOffset\":" << (idx_bytes + pos_bytes) << ",\"byteLength\":" << norm_bytes << ",\"target\":34962}],"
             << "\"accessors\":["
             << "{\"bufferView\":0,\"componentType\":5125,\"count\":" << i_count << ",\"type\":\"SCALAR\"},"
             << "{\"bufferView\":1,\"componentType\":5126,\"count\":" << v_count << ",\"type\":\"VEC3\","
             << "\"min\":[" << min_p.x << "," << min_p.y << "," << min_p.z << "],"
             << "\"max\":[" << max_p.x << "," << max_p.y << "," << max_p.z << "]},"
             << "{\"bufferView\":2,\"componentType\":5126,\"count\":" << v_count << ",\"type\":\"VEC3\"}]}";

        std::string json_str = json.str();
        while (json_str.size() % 4 != 0) json_str.push_back(' ');

        uint32_t json_len = static_cast<uint32_t>(json_str.size());
        uint32_t total_len = 12 + 8 + json_len + 8 + bin_chunk_len;

        std::ofstream out(path, std::ios::binary);
        if (!out) return false;

        uint32_t magic = 0x46546C67; // "glTF"
        uint32_t version = 2;
        out.write(reinterpret_cast<const char*>(&magic), 4);
        out.write(reinterpret_cast<const char*>(&version), 4);
        out.write(reinterpret_cast<const char*>(&total_len), 4);

        uint32_t json_type = 0x4E4F534A; // "JSON"
        out.write(reinterpret_cast<const char*>(&json_len), 4);
        out.write(reinterpret_cast<const char*>(&json_type), 4);
        out.write(json_str.data(), json_len);

        uint32_t bin_type = 0x004E4942; // "BIN\0"
        out.write(reinterpret_cast<const char*>(&bin_chunk_len), 4);
        out.write(reinterpret_cast<const char*>(&bin_type), 4);
        out.write(reinterpret_cast<const char*>(rb.indices.data()), idx_bytes);
        out.write(reinterpret_cast<const char*>(pos_data.data()), pos_bytes);
        out.write(reinterpret_cast<const char*>(norm_data.data()), norm_bytes);
        for (uint32_t i = 0; i < bin_pad; ++i) { char z = 0; out.write(&z, 1); }

        return out.good();
    }

    static bool ImportGLB(const std::string& path, HalfEdgeMesh& mesh) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;

        uint32_t magic = 0, version = 0, total_len = 0;
        in.read(reinterpret_cast<char*>(&magic), 4);
        in.read(reinterpret_cast<char*>(&version), 4);
        in.read(reinterpret_cast<char*>(&total_len), 4);
        if (magic != 0x46546C67) return false;

        uint32_t json_len = 0, json_type = 0;
        in.read(reinterpret_cast<char*>(&json_len), 4);
        in.read(reinterpret_cast<char*>(&json_type), 4);
        std::string jstr(json_len, '\0');
        in.read(jstr.data(), json_len);

        uint32_t bin_len = 0, bin_type = 0;
        in.read(reinterpret_cast<char*>(&bin_len), 4);
        in.read(reinterpret_cast<char*>(&bin_type), 4);
        std::vector<uint8_t> bin(bin_len);
        in.read(reinterpret_cast<char*>(bin.data()), bin_len);

        auto parse_uint = [&](const std::string& key, size_t pos) -> uint32_t {
            size_t k = jstr.find(key, pos);
            if (k == std::string::npos) return 0;
            k += key.size();
            while (k < jstr.size() && !std::isdigit(static_cast<unsigned char>(jstr[k]))) ++k;
            return (k < jstr.size()) ? static_cast<uint32_t>(std::stoul(jstr.substr(k))) : 0;
        };

        size_t pos_attr = jstr.find("\"POSITION\"");
        size_t idx_attr = jstr.find("\"indices\"");
        size_t acc_sec  = jstr.find("\"accessors\"");
        size_t bv_sec   = jstr.find("\"bufferViews\"");
        if (pos_attr == std::string::npos || idx_attr == std::string::npos ||
            acc_sec == std::string::npos || bv_sec == std::string::npos) return false;

        uint32_t pos_acc_idx = parse_uint(":", pos_attr);
        uint32_t idx_acc_idx = parse_uint(":", idx_attr);

        auto get_accessor = [&](uint32_t acc_i, uint32_t& bv_i, uint32_t& comp_t, uint32_t& cnt) {
            size_t cur = acc_sec;
            for (uint32_t i = 0; i <= acc_i && cur != std::string::npos; ++i) {
                cur = jstr.find('{', cur + 1);
            }
            if (cur == std::string::npos) return;
            bv_i   = parse_uint("\"bufferView\"", cur);
            comp_t = parse_uint("\"componentType\"", cur);
            cnt    = parse_uint("\"count\"", cur);
        };

        auto get_bv_offset = [&](uint32_t bv_i) -> uint32_t {
            size_t cur = bv_sec;
            for (uint32_t i = 0; i <= bv_i && cur != std::string::npos; ++i) {
                cur = jstr.find('{', cur + 1);
            }
            if (cur == std::string::npos) return 0;
            size_t end_obj = jstr.find('}', cur);
            size_t bo = jstr.find("\"byteOffset\"", cur);
            if (bo == std::string::npos || bo > end_obj) return 0;
            return parse_uint(":", bo);
        };

        uint32_t pos_bv = 0, pos_comp = 0, v_count = 0;
        uint32_t idx_bv = 0, idx_comp = 0, i_count = 0;
        get_accessor(pos_acc_idx, pos_bv, pos_comp, v_count);
        get_accessor(idx_acc_idx, idx_bv, idx_comp, i_count);

        uint32_t pos_off = get_bv_offset(pos_bv);
        uint32_t idx_off = get_bv_offset(idx_bv);
        if (v_count == 0 || i_count == 0 || pos_off + v_count * 12 > bin.size()) return false;

        mesh.Clear();
        const float* fptr = reinterpret_cast<const float*>(bin.data() + pos_off);
        for (uint32_t v = 0; v < v_count; ++v) {
            mesh.AddVertex(glm::vec3(fptr[v * 3], fptr[v * 3 + 1], fptr[v * 3 + 2]));
        }

        if (idx_comp == 5125 && idx_off + i_count * 4 <= bin.size()) {
            const uint32_t* iptr = reinterpret_cast<const uint32_t*>(bin.data() + idx_off);
            for (uint32_t i = 0; i + 2 < i_count; i += 3) {
                mesh.AddPolygonFace({static_cast<int32_t>(iptr[i]),
                                     static_cast<int32_t>(iptr[i + 1]),
                                     static_cast<int32_t>(iptr[i + 2])});
            }
        } else if (idx_comp == 5123 && idx_off + i_count * 2 <= bin.size()) {
            const uint16_t* iptr = reinterpret_cast<const uint16_t*>(bin.data() + idx_off);
            for (uint32_t i = 0; i + 2 < i_count; i += 3) {
                mesh.AddPolygonFace({static_cast<int32_t>(iptr[i]),
                                     static_cast<int32_t>(iptr[i + 1]),
                                     static_cast<int32_t>(iptr[i + 2])});
            }
        } else {
            return false;
        }

        mesh.LinkTwins();
        mesh.RecomputeNormals();
        return true;
    }
};

} // namespace bwgf
