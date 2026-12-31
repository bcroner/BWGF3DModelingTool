#pragma once
// Binary glTF 2.0 geometry: positions, normals and UVs. Materials, textures and animation are not kept.
#include "bwgf/binary_io.hpp"
#include "bwgf/half_edge_mesh.hpp"
#include "bwgf/json.hpp"
#include <glm/gtc/quaternion.hpp>
#include <limits>
#include <locale>
#include <sstream>

namespace bwgf {

class GLBBridge {
public:
    static std::vector<uint8_t> Encode(const HalfEdgeMesh& mesh) {
        const auto rb = mesh.BuildRenderBuffers();
        if (rb.indices.empty()) throw std::runtime_error("mesh has no faces to export");
        const bool uvs = mesh.HasUVs();
        const size_t nv = rb.positions.size(), ni = rb.indices.size();
        glm::vec3 lo = rb.positions[0], hi = lo;
        for (const auto& p : rb.positions) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
        const size_t idx = ni * 4, vec = nv * 12, tex = uvs ? nv * 8 : 0, total = idx + 2 * vec + tex;
        if (total > 0xF0000000u) throw std::runtime_error("mesh is too large for a GLB file");

        std::ostringstream j;
        j.imbue(std::locale::classic());
        j.precision(std::numeric_limits<float>::max_digits10);
        j << R"({"asset":{"version":"2.0","generator":"BWGF3DModelingTool"},"scene":0,"scenes":[{"nodes":[0]}],)"
          << R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":1,"NORMAL":2)"
          << (uvs ? R"(,"TEXCOORD_0":3)" : "") << R"(},"indices":0}]}],"buffers":[{"byteLength":)" << total
          << R"(}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":)" << idx << R"(,"target":34963})";
        auto view = [&](size_t off, size_t len) {
            j << R"(,{"buffer":0,"byteOffset":)" << off << R"(,"byteLength":)" << len << R"(,"target":34962})";
        };
        view(idx, vec);
        view(idx + vec, vec);
        if (uvs) view(idx + 2 * vec, tex);
        j << R"(],"accessors":[{"bufferView":0,"componentType":5125,"count":)" << ni << R"(,"type":"SCALAR"},)"
          << R"({"bufferView":1,"componentType":5126,"count":)" << nv << R"(,"type":"VEC3","min":[)"
          << lo.x << ',' << lo.y << ',' << lo.z << R"(],"max":[)" << hi.x << ',' << hi.y << ',' << hi.z
          << R"(]},{"bufferView":2,"componentType":5126,"count":)" << nv << R"(,"type":"VEC3"})";
        if (uvs) j << R"(,{"bufferView":3,"componentType":5126,"count":)" << nv << R"(,"type":"VEC2"})";
        j << "]}";
        std::string json = j.str();
        while (json.size() % 4) json += ' ';

        ByteWriter w;
        w.Put(uint32_t{0x46546C67});
        w.Put(uint32_t{2});
        w.Put(static_cast<uint32_t>(12 + 8 + json.size() + 8 + total));
        w.Put(static_cast<uint32_t>(json.size()));
        w.Put(uint32_t{0x4E4F534A});
        w.bytes.insert(w.bytes.end(), json.begin(), json.end());
        w.Put(static_cast<uint32_t>(total));
        w.Put(uint32_t{0x004E4942});
        for (uint32_t i : rb.indices) w.Put(i);
        for (const auto& p : rb.positions) for (int k = 0; k < 3; ++k) w.Put(p[k]);
        for (const auto& n : rb.normals) for (int k = 0; k < 3; ++k) w.Put(n[k]);
        if (uvs) for (const auto& t : rb.uvs) { w.Put(t.x); w.Put(1.0f - t.y); }  // glTF's V axis points down
        return w.bytes;
    }

    // Loads every triangle primitive in the scene, applies node transforms, and welds UV-seam vertices.
    static HalfEdgeMesh Decode(const std::vector<uint8_t>& bytes) {
        ByteReader r(bytes);
        if (r.Get<uint32_t>() != 0x46546C67) throw std::runtime_error("not a GLB file");
        if (r.Get<uint32_t>() != 2) throw std::runtime_error("only glTF 2.0 is supported");
        r.Get<uint32_t>();
        std::string text;
        std::vector<uint8_t> bin;
        size_t at = 12;
        while (at + 8 <= bytes.size()) {
            uint32_t len = 0, type = 0;
            std::memcpy(&len, bytes.data() + at, 4);
            std::memcpy(&type, bytes.data() + at + 4, 4);
            at += 8;
            if (len > bytes.size() - at) throw std::runtime_error("file is truncated");
            const auto b = bytes.begin() + static_cast<std::ptrdiff_t>(at);
            if (type == 0x4E4F534A && text.empty()) text.assign(b, b + len);
            if (type == 0x004E4942 && bin.empty()) bin.assign(b, b + len);
            at += len;
        }
        const Json doc = Json::Parse(text);
        for (const auto& e : doc["extensionsRequired"].items) {
            if (e.string == "KHR_draco_mesh_compression" || e.string == "EXT_meshopt_compression" ||
                e.string == "KHR_mesh_quantization") throw std::runtime_error("unsupported glTF extension " + e.string);
        }
        HalfEdgeMesh mesh;
        const auto& nodes = doc["nodes"];
        const auto& scene = doc["scenes"][doc["scene"].Index()];
        if (scene["nodes"].Size()) for (const auto& n : scene["nodes"].items) Node(doc, bin, n.Index(), glm::mat4(1.0f), 0, mesh);
        else if (!nodes.Size()) for (const auto& m : doc["meshes"].items) Mesh(doc, bin, m, glm::mat4(1.0f), mesh);
        if (mesh.faces.empty()) throw std::runtime_error("no triangles found in GLB");
        mesh.WeldCoincident();
        return mesh;
    }

    static bool ExportGLB(const HalfEdgeMesh& mesh, const std::string& path, std::string* error = nullptr) {
        try { WriteFileBytes(path, Encode(mesh)); return true; }
        catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    }
    static bool ImportGLB(const std::string& path, HalfEdgeMesh& mesh, std::string* error = nullptr) {
        try { mesh = Decode(ReadFileBytes(path)); return true; }
        catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    }

private:
    static void Node(const Json& doc, const std::vector<uint8_t>& bin, size_t i, const glm::mat4& parent, int depth,
                     HalfEdgeMesh& out) {
        if (depth > 64 || i >= doc["nodes"].Size()) throw std::runtime_error("bad node hierarchy in GLB");
        const auto& n = doc["nodes"][i];
        glm::mat4 local(1.0f);
        if (n.Has("matrix")) {
            for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) local[c][k] = static_cast<float>(n["matrix"][c * 4 + k].Num());
        } else {
            const auto &t = n["translation"], &q = n["rotation"], &s = n["scale"];
            const glm::quat rot(static_cast<float>(q[3].Num(1)), static_cast<float>(q[0].Num()),
                                static_cast<float>(q[1].Num()), static_cast<float>(q[2].Num()));
            local = glm::mat4_cast(rot);
            for (int k = 0; k < 3; ++k) local[k] *= static_cast<float>(s[k].Num(1));
            local[3] = glm::vec4(t[0].Num(), t[1].Num(), t[2].Num(), 1.0);
        }
        const glm::mat4 world = parent * local;
        // glTF places skinned meshes by their skeleton and ignores the node transform.
        if (n.Has("mesh")) Mesh(doc, bin, doc["meshes"][n["mesh"].Index()], n.Has("skin") ? glm::mat4(1.0f) : world, out);
        for (const auto& c : n["children"].items) Node(doc, bin, c.Index(), world, depth + 1, out);
    }

    struct View { const uint8_t* data; size_t count, stride, component; };

    static View Accessor(const Json& doc, const std::vector<uint8_t>& bin, size_t i, size_t width) {
        const auto& a = doc["accessors"][i];
        if (!a || !a.Has("bufferView") || a.Has("sparse")) throw std::runtime_error("unsupported accessor in GLB");
        const auto& v = doc["bufferViews"][a["bufferView"].Index()];
        if (!v || v["buffer"].Index() != 0 || doc["buffers"][0].Has("uri")) throw std::runtime_error("GLB uses an external buffer");
        View out{};
        out.component = a["componentType"].Index();
        size_t size = 0;
        switch (out.component) {
            case 5121: size = 1; break;
            case 5123: size = 2; break;
            case 5125: case 5126: size = 4; break;
            default: throw std::runtime_error("unsupported component type in GLB");
        }
        const char* want = width == 1 ? "SCALAR" : width == 2 ? "VEC2" : "VEC3";
        if (a["type"].string != want) throw std::runtime_error("unexpected accessor type in GLB");
        out.count = a["count"].Index();
        const size_t elem = size * width, off = v["byteOffset"].Index() + a["byteOffset"].Index();
        out.stride = v["byteStride"].Index(elem);
        if (out.stride < elem || off > bin.size() || (out.count && (bin.size() - off < elem ||
            (out.count - 1) > (bin.size() - off - elem) / out.stride))) throw std::runtime_error("GLB accessor runs past its data");
        out.data = bin.data() + off;
        return out;
    }

    static void Mesh(const Json& doc, const std::vector<uint8_t>& bin, const Json& m, const glm::mat4& world, HalfEdgeMesh& out) {
        const bool flip = glm::determinant(glm::mat3(world)) < 0.0f;
        for (const auto& prim : m["primitives"].items) {
            if (prim["mode"].Index(4) != 4 || !prim["attributes"].Has("POSITION")) continue;
            const auto pos = Accessor(doc, bin, prim["attributes"]["POSITION"].Index(), 3);
            if (pos.component != 5126) throw std::runtime_error("GLB positions are not 32-bit floats");
            const int32_t base = static_cast<int32_t>(out.vertices.size());
            for (size_t i = 0; i < pos.count; ++i) {
                float p[3];
                std::memcpy(p, pos.data + i * pos.stride, 12);
                const glm::vec3 x(world * glm::vec4(p[0], p[1], p[2], 1.0f));
                if (!std::isfinite(x.x) || !std::isfinite(x.y) || !std::isfinite(x.z)) throw std::runtime_error("GLB vertex is not finite");
                out.AddVertex(x);
            }
            std::vector<glm::vec2> uv;
            if (prim["attributes"].Has("TEXCOORD_0")) {
                const auto t = Accessor(doc, bin, prim["attributes"]["TEXCOORD_0"].Index(), 2);
                if (t.count == pos.count) for (size_t i = 0; i < t.count; ++i) {
                    float c[2];
                    for (int k = 0; k < 2; ++k) c[k] = Scalar(t, i, k);
                    uv.emplace_back(c[0], 1.0f - c[1]);
                }
            }
            View idx{};
            const bool indexed = prim.Has("indices");
            if (indexed) idx = Accessor(doc, bin, prim["indices"].Index(), 1);
            if (indexed && idx.component == 5126) throw std::runtime_error("GLB indices are not integers");
            const size_t n = indexed ? idx.count : pos.count;
            auto fetch = [&](size_t i) -> size_t {
                if (!indexed) return i;
                uint32_t v = 0;
                std::memcpy(&v, idx.data + i * idx.stride, idx.component == 5121 ? 1 : idx.component == 5123 ? 2 : 4);
                return v;
            };
            for (size_t i = 0; i + 2 < n; i += 3) {
                size_t t[3] = {fetch(i), fetch(i + 1), fetch(i + 2)};
                for (size_t v : t) if (v >= pos.count) throw std::runtime_error("GLB index is out of range");
                if (flip) std::swap(t[1], t[2]);
                std::vector<glm::vec2> c;
                if (!uv.empty()) c = {uv[t[0]], uv[t[1]], uv[t[2]]};
                out.AddPolygonFace({base + static_cast<int32_t>(t[0]), base + static_cast<int32_t>(t[1]),
                                    base + static_cast<int32_t>(t[2])}, c);
            }
        }
    }

    static float Scalar(const View& v, size_t i, size_t k) {
        const uint8_t* p = v.data + i * v.stride;
        if (v.component == 5121) return p[k] / 255.0f;
        if (v.component == 5123) { uint16_t s; std::memcpy(&s, p + 2 * k, 2); return s / 65535.0f; }
        if (v.component != 5126) throw std::runtime_error("unsupported UV type in GLB");
        float f;
        std::memcpy(&f, p + 4 * k, 4);
        return f;
    }
};

} // namespace bwgf
