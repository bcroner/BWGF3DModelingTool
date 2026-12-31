#pragma once
// Wavefront OBJ geometry: polygons with per-corner UVs. Materials and groups are not kept.
#include "bwgf/binary_io.hpp"
#include "bwgf/half_edge_mesh.hpp"
#include <limits>
#include <locale>
#include <sstream>

namespace bwgf {

class OBJBridge {
public:
    static std::string Encode(const HalfEdgeMesh& mesh) {
        std::ostringstream o;
        o.imbue(std::locale::classic());
        o.precision(std::numeric_limits<float>::max_digits10);
        o << "# BWGF3DModelingTool\n";
        for (const auto& v : mesh.vertices) o << "v " << v.position.x << ' ' << v.position.y << ' ' << v.position.z << '\n';
        const bool uvs = mesh.HasUVs();
        if (uvs) for (const auto& h : mesh.half_edges) o << "vt " << h.uv.x << ' ' << h.uv.y << '\n';
        for (int32_t f = 0; f < static_cast<int32_t>(mesh.faces.size()); ++f) {
            o << 'f';
            for (int32_t h : mesh.GetFaceHalfEdges(f)) {
                o << ' ' << mesh.Origin(h) + 1;
                if (uvs) o << '/' << h + 1;
            }
            o << '\n';
        }
        return o.str();
    }

    static HalfEdgeMesh Decode(const std::string& text) {
        HalfEdgeMesh mesh;
        std::vector<glm::vec2> vt;
        std::istringstream in(text);
        std::string line;
        size_t line_no = 0;
        auto fail = [&](const std::string& why) { throw std::runtime_error("OBJ line " + std::to_string(line_no) + ": " + why); };
        while (std::getline(in, line)) {
            ++line_no;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            while (!line.empty() && line.back() == '\\') {
                std::string more;
                line.pop_back();
                if (!std::getline(in, more)) break;
                ++line_no;
                if (!more.empty() && more.back() == '\r') more.pop_back();
                line += ' ' + more;
            }
            std::istringstream ls(line);
            ls.imbue(std::locale::classic());
            std::string tag;
            ls >> tag;
            if (tag == "v") {
                glm::vec3 p;
                if (!(ls >> p.x >> p.y >> p.z)) fail("bad vertex");
                mesh.AddVertex(p);
            } else if (tag == "vt") {
                glm::vec2 t(0.0f);
                if (!(ls >> t.x)) fail("bad texture coordinate");
                ls >> t.y;
                vt.push_back(t);
            } else if (tag == "f") {
                std::vector<int32_t> loop;
                std::vector<glm::vec2> uv;
                std::string tok;
                while (ls >> tok) {
                    auto index = [&](const std::string& s, size_t n) -> int32_t {
                        char* end = nullptr;
                        const long i = std::strtol(s.c_str(), &end, 10);
                        const long k = i > 0 ? i - 1 : static_cast<long>(n) + i;
                        if (end == s.c_str() || *end || i == 0 || k < 0 || k >= static_cast<long>(n)) fail("bad index '" + s + "'");
                        return static_cast<int32_t>(k);
                    };
                    const size_t a = tok.find('/');
                    loop.push_back(index(tok.substr(0, a), mesh.vertices.size()));
                    if (a != std::string::npos) {
                        const std::string t = tok.substr(a + 1, tok.find('/', a + 1) - a - 1);
                        if (!t.empty()) uv.push_back(vt[index(t, vt.size())]);
                    }
                }
                if (loop.size() < 3) fail("face with fewer than 3 corners");
                mesh.AddPolygonFace(loop, uv);
            }
        }
        if (mesh.faces.empty()) throw std::runtime_error("no faces found in OBJ");
        mesh.Finalize();
        return mesh;
    }

    static bool ExportOBJ(const HalfEdgeMesh& mesh, const std::string& path, std::string* error = nullptr) {
        try { const auto s = Encode(mesh); WriteFileBytes(path, {s.begin(), s.end()}); return true; }
        catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    }
    static bool ImportOBJ(const std::string& path, HalfEdgeMesh& mesh, std::string* error = nullptr) {
        try { const auto b = ReadFileBytes(path); mesh = Decode({b.begin(), b.end()}); return true; }
        catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    }
};

} // namespace bwgf
