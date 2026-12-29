#pragma once
#include "bwgf/half_edge_mesh.hpp"
#include <fstream>
#include <string>
#include <cstring>

namespace bwgf {

class BriansDBBridge {
public:
    static bool ExportBDB(const HalfEdgeMesh& mesh, const std::string& path) {
        std::ofstream out(path, std::ios::binary);
        if (!out) return false;

        const char magic[4] = {'B', 'D', 'B', '1'};
        uint32_t version = 1;
        uint32_t v_count = static_cast<uint32_t>(mesh.vertices.size());
        uint32_t f_count = static_cast<uint32_t>(mesh.faces.size());
        uint32_t he_count = static_cast<uint32_t>(mesh.half_edges.size());

        out.write(magic, 4);
        out.write(reinterpret_cast<const char*>(&version), sizeof(version));
        out.write(reinterpret_cast<const char*>(&v_count), sizeof(v_count));
        out.write(reinterpret_cast<const char*>(&f_count), sizeof(f_count));
        out.write(reinterpret_cast<const char*>(&he_count), sizeof(he_count));

        for (const auto& v : mesh.vertices) {
            out.write(reinterpret_cast<const char*>(&v.position), sizeof(glm::vec3));
            out.write(reinterpret_cast<const char*>(&v.normal), sizeof(glm::vec3));
            out.write(reinterpret_cast<const char*>(&v.uv), sizeof(glm::vec2));
            out.write(reinterpret_cast<const char*>(&v.half_edge), sizeof(int32_t));
        }

        for (const auto& f : mesh.faces) {
            out.write(reinterpret_cast<const char*>(&f.half_edge), sizeof(int32_t));
            out.write(reinterpret_cast<const char*>(&f.normal), sizeof(glm::vec3));
        }

        for (const auto& he : mesh.half_edges) {
            out.write(reinterpret_cast<const char*>(&he.vertex), sizeof(int32_t));
            out.write(reinterpret_cast<const char*>(&he.twin), sizeof(int32_t));
            out.write(reinterpret_cast<const char*>(&he.next), sizeof(int32_t));
            out.write(reinterpret_cast<const char*>(&he.prev), sizeof(int32_t));
            out.write(reinterpret_cast<const char*>(&he.face), sizeof(int32_t));
        }
        return out.good();
    }

    static bool ImportBDB(const std::string& path, HalfEdgeMesh& mesh) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;

        char magic[4] = {};
        uint32_t version = 0, v_count = 0, f_count = 0, he_count = 0;
        in.read(magic, 4);
        if (std::strncmp(magic, "BDB1", 4) != 0) return false;

        in.read(reinterpret_cast<char*>(&version), sizeof(version));
        in.read(reinterpret_cast<char*>(&v_count), sizeof(v_count));
        in.read(reinterpret_cast<char*>(&f_count), sizeof(f_count));
        in.read(reinterpret_cast<char*>(&he_count), sizeof(he_count));

        mesh.Clear();
        mesh.vertices.resize(v_count);
        mesh.faces.resize(f_count);
        mesh.half_edges.resize(he_count);

        for (auto& v : mesh.vertices) {
            in.read(reinterpret_cast<char*>(&v.position), sizeof(glm::vec3));
            in.read(reinterpret_cast<char*>(&v.normal), sizeof(glm::vec3));
            in.read(reinterpret_cast<char*>(&v.uv), sizeof(glm::vec2));
            in.read(reinterpret_cast<char*>(&v.half_edge), sizeof(int32_t));
        }
        for (auto& f : mesh.faces) {
            in.read(reinterpret_cast<char*>(&f.half_edge), sizeof(int32_t));
            in.read(reinterpret_cast<char*>(&f.normal), sizeof(glm::vec3));
        }
        for (auto& he : mesh.half_edges) {
            in.read(reinterpret_cast<char*>(&he.vertex), sizeof(int32_t));
            in.read(reinterpret_cast<char*>(&he.twin), sizeof(int32_t));
            in.read(reinterpret_cast<char*>(&he.next), sizeof(int32_t));
            in.read(reinterpret_cast<char*>(&he.prev), sizeof(int32_t));
            in.read(reinterpret_cast<char*>(&he.face), sizeof(int32_t));
        }
        return in.good();
    }
};

} // namespace bwgf
