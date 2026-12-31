#pragma once
// BriansDB BDB1 manifold stream (type 0x0044), shared with BDECAD, BWGFGraphics and BriansAssetGenerator.
//
//   44-byte header   magic "BDB1", u16 stream type, u16 flags, u32 vertex/face/edge counts, bbox min/max
//   vertices         3 x f32 each, delta-encoded against the previous vertex
//   faces            3 x u32 each (triangles)
//   edges            u32 u, u32 v, f32 cotangent weight, sorted, u < v
//   atomic numbers   u8 per vertex                         flag 0x0004
//   corner UVs       3 x (f32 u, f32 v) per triangle       flag 0x0008  (added by this tool)
//   polygons         u32 count, then u32 corners per face  flag 0x0010  (added by this tool)
//
// The two added sections follow everything the other projects read, so their loaders ignore them.
#include "bwgf/binary_io.hpp"
#include "bwgf/ddg.hpp"

namespace bwgf {

class BriansDBBridge {
public:
    static constexpr uint32_t kMagic = 0x31424442u;  // "BDB1"
    static constexpr uint16_t kStreamType = 0x0044u;
    enum Flags : uint16_t { kDelta = 1, kCotan = 2, kAtomicNumbers = 4, kCornerUVs = 8, kPolygons = 16 };

    static std::vector<uint8_t> Encode(const HalfEdgeMesh& mesh) {
        const auto tris = mesh.Triangles();
        const auto corners = mesh.TriangleCorners();
        const auto edges = CotanEdges(mesh);
        const bool uvs = mesh.HasUVs();
        const bool polygons = tris.size() != mesh.faces.size();
        const bool atoms = std::any_of(mesh.vertices.begin(), mesh.vertices.end(),
                                       [](const Vertex& v) { return v.atomic_number != 0; });
        uint16_t flags = kDelta | kCotan;
        if (atoms) flags |= kAtomicNumbers;
        if (uvs) flags |= kCornerUVs;
        if (polygons) flags |= kPolygons;

        ByteWriter w;
        w.Put(kMagic);
        w.Put(kStreamType);
        w.Put(flags);
        w.Put(static_cast<uint32_t>(mesh.vertices.size()));
        w.Put(static_cast<uint32_t>(tris.size()));
        w.Put(static_cast<uint32_t>(edges.size()));
        const auto [lo, hi] = mesh.Bounds();
        for (const auto& b : {lo, hi}) for (int k = 0; k < 3; ++k) w.Put(b[k]);

        // Each delta is taken from what the reader will have accumulated, so rounding cannot build up.
        glm::vec3 acc(0.0f);
        for (const auto& v : mesh.vertices) {
            for (int k = 0; k < 3; ++k) {
                const float d = v.position[k] - acc[k];
                w.Put(d);
                acc[k] += d;
            }
        }
        for (const auto& t : tris) for (uint32_t i : t) w.Put(i);
        for (const auto& e : edges) { w.Put(e.u); w.Put(e.v); w.Put(static_cast<float>(e.w)); }
        if (atoms) for (const auto& v : mesh.vertices) w.Put(v.atomic_number);
        if (uvs) {
            for (const auto& t : corners) for (int32_t h : t) { w.Put(mesh.half_edges[h].uv.x); w.Put(mesh.half_edges[h].uv.y); }
        }
        if (polygons) {
            w.Put(static_cast<uint32_t>(mesh.faces.size()));
            for (size_t f = 0; f < mesh.faces.size(); ++f) {
                w.Put(static_cast<uint32_t>(mesh.GetFaceHalfEdges(static_cast<int32_t>(f)).size()));
            }
        }
        return w.bytes;
    }

    // Throws std::runtime_error on anything malformed.
    static HalfEdgeMesh Decode(const std::vector<uint8_t>& bytes) {
        ByteReader r(bytes);
        if (bytes.size() < 44) throw std::runtime_error("smaller than the 44-byte BDB1 header");
        if (r.Get<uint32_t>() != kMagic) throw std::runtime_error("not a BDB1 file");
        if (r.Get<uint16_t>() != kStreamType) throw std::runtime_error("BDB1 file does not hold a manifold (type 0x0044)");
        const auto flags = r.Get<uint16_t>();
        const auto nv = r.Get<uint32_t>(), nt = r.Get<uint32_t>(), ne = r.Get<uint32_t>();
        for (int i = 0; i < 6; ++i) r.Get<float>();  // bounds are recomputed

        HalfEdgeMesh mesh;
        r.Require(nv, 12);
        glm::vec3 acc(0.0f);
        for (uint32_t i = 0; i < nv; ++i) {
            glm::vec3 d;
            for (int k = 0; k < 3; ++k) d[k] = r.Get<float>();
            acc = (flags & kDelta) ? acc + d : d;
            if (!std::isfinite(acc.x) || !std::isfinite(acc.y) || !std::isfinite(acc.z)) {
                throw std::runtime_error("vertex " + std::to_string(i) + " is not finite");
            }
            mesh.AddVertex(acc);
        }
        r.Require(nt, 12);
        std::vector<std::array<int32_t, 3>> tris(nt);
        for (auto& t : tris) for (auto& i : t) {
            const auto v = r.Get<uint32_t>();
            if (v >= nv) throw std::runtime_error("face refers to missing vertex " + std::to_string(v));
            i = static_cast<int32_t>(v);
        }
        r.Require(ne, 12);
        for (uint32_t i = 0; i < ne; ++i) { r.Get<uint32_t>(); r.Get<uint32_t>(); r.Get<float>(); }  // recomputed too
        if (flags & kAtomicNumbers) for (auto& v : mesh.vertices) v.atomic_number = r.Get<uint8_t>();
        std::vector<std::array<glm::vec2, 3>> uvs;
        if (flags & kCornerUVs) {
            r.Require(nt, 24);
            uvs.resize(nt);
            for (auto& t : uvs) for (auto& c : t) { c.x = r.Get<float>(); c.y = r.Get<float>(); }
        }
        std::vector<uint32_t> sizes;
        if (flags & kPolygons) {
            const auto np = r.Get<uint32_t>();
            r.Require(np, 4);
            uint64_t covered = 0;
            for (uint32_t i = 0; i < np; ++i) {
                sizes.push_back(r.Get<uint32_t>());
                if (sizes.back() < 3) throw std::runtime_error("polygon with fewer than 3 corners");
                covered += sizes.back() - 2;
            }
            if (covered != nt) throw std::runtime_error("polygon table does not match the triangles");
        } else {
            sizes.assign(nt, 3);
        }
        size_t t = 0;
        for (uint32_t n : sizes) {
            std::vector<int32_t> loop{tris[t][0], tris[t][1]};
            std::vector<glm::vec2> uv;
            if (!uvs.empty()) uv = {uvs[t][0], uvs[t][1]};
            for (uint32_t k = 0; k + 2 < n; ++k, ++t) {
                loop.push_back(tris[t][2]);
                if (!uvs.empty()) uv.push_back(uvs[t][2]);
            }
            mesh.AddPolygonFace(loop, uv);
        }
        mesh.Finalize();
        return mesh;
    }

    static bool ExportBDB(const HalfEdgeMesh& mesh, const std::string& path, std::string* error = nullptr) {
        try { WriteFileBytes(path, Encode(mesh)); return true; }
        catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    }
    static bool ImportBDB(const std::string& path, HalfEdgeMesh& mesh, std::string* error = nullptr) {
        try { mesh = Decode(ReadFileBytes(path)); return true; }
        catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    }
};

} // namespace bwgf
