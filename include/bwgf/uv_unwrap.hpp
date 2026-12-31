#pragma once
// Harmonic UV unwrapping for a surface of any genus and any number of boundaries.
//
// Each connected piece is cut open into a disk, its boundary is pinned to a circle by arc length, and
// the interior solves the cotangent Laplace equation. Weights are clamped positive, so by Tutte's
// theorem the map has no flipped triangles. Pieces are packed on a square grid.
#include "bwgf/ddg.hpp"
#include <numeric>
#include <queue>

namespace bwgf {

struct UnwrapResult {
    bool ok = false;
    int charts = 0;
    int flipped = 0;       // UV triangles with non-positive area after rounding to float
    int seam_edges = 0;    // cut edges added in the interior of the surface
    std::string message;
};

namespace detail {

struct UnionFind {
    std::vector<int32_t> parent;
    explicit UnionFind(size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
    int32_t Find(int32_t a) {
        while (parent[a] != a) a = parent[a] = parent[parent[a]];
        return a;
    }
    void Join(int32_t a, int32_t b) { parent[Find(a)] = Find(b); }
};

// Groups face corners into surface vertices, gluing only across edges that are not cut.
inline std::vector<int32_t> CornerClasses(const HalfEdgeMesh& m, const std::vector<char>& cut) {
    UnionFind uf(m.half_edges.size());
    for (int32_t h = 0; h < static_cast<int32_t>(m.half_edges.size()); ++h) {
        const int32_t t = m.half_edges[h].twin;
        if (t < 0 || cut[h]) continue;
        uf.Join(h, m.half_edges[t].next);
    }
    std::vector<int32_t> cls(m.half_edges.size());
    for (size_t h = 0; h < cls.size(); ++h) cls[h] = uf.Find(static_cast<int32_t>(h));
    return cls;
}

// Marks in `cut` the interior edges that open one piece into a disk.
inline void CutToDisk(const HalfEdgeMesh& m, const std::vector<int32_t>& piece,
                      const std::vector<int32_t>& cls, std::vector<char>& cut) {
    const auto& H = m.half_edges;
    // 1. A spanning tree over faces glues them into a disk; every edge it does not cross is a candidate cut.
    std::vector<int32_t> hes;
    for (int32_t f : piece) for (int32_t h : m.GetFaceHalfEdges(f)) { hes.push_back(h); if (H[h].twin >= 0) cut[h] = 1; }
    std::unordered_map<int32_t, char> seen;
    std::queue<int32_t> q;
    q.push(piece[0]);
    seen[piece[0]] = 1;
    while (!q.empty()) {
        const int32_t f = q.front();
        q.pop();
        for (int32_t h : m.GetFaceHalfEdges(f)) {
            const int32_t t = H[h].twin;
            if (t < 0 || !seen.try_emplace(H[t].face, 1).second) continue;
            cut[h] = cut[t] = 0;
            q.push(H[t].face);
        }
    }
    // 2. Prune dangling cut branches: what remains is only what the topology needs.
    std::unordered_map<int32_t, std::vector<int32_t>> out;  // vertex class -> outgoing half-edges
    std::unordered_map<int32_t, int> degree;
    for (int32_t h : hes) {
        out[cls[h]].push_back(h);
        if (H[h].twin < 0) { degree[cls[h]] += 2; degree[cls[H[h].next]] += 2; }  // boundary: never a leaf
        else if (cut[h]) ++degree[cls[h]];
    }
    std::vector<int32_t> leaves;
    for (const auto& [v, d] : degree) if (d == 1) leaves.push_back(v);
    while (!leaves.empty()) {
        const int32_t v = leaves.back();
        leaves.pop_back();
        if (degree[v] != 1) continue;
        for (int32_t h : out[v]) {
            if (H[h].twin < 0 || !cut[h]) continue;
            cut[h] = cut[H[h].twin] = 0;
            const int32_t w = cls[H[h].next];
            --degree[v];
            if (--degree[w] == 1) leaves.push_back(w);
            break;
        }
    }
    for (int32_t h : hes) if (H[h].twin < 0 || cut[h]) return;

    // 3. A closed sphere prunes to nothing, so cut it along a shortest path between two distant vertices.
    auto search = [&](int32_t root, std::unordered_map<int32_t, int32_t>& via) {
        via.clear();
        via[root] = -1;
        std::queue<int32_t> bfs;
        bfs.push(root);
        int32_t last = root;
        while (!bfs.empty()) {
            last = bfs.front();
            bfs.pop();
            for (int32_t h : out[last]) if (via.try_emplace(cls[H[h].next], h).second) bfs.push(cls[H[h].next]);
        }
        return last;
    };
    std::unordered_map<int32_t, int32_t> via;
    const int32_t a = search(cls[hes[0]], via);
    int32_t b = search(a, via);
    std::vector<int32_t> path;
    for (int32_t h = via[b]; h >= 0; h = via[cls[h]]) path.push_back(h);
    if (path.size() == 1) {  // e.g. a tetrahedron: extend to two edges so the disk boundary has four corners
        for (int32_t h : out[b]) if (cls[H[h].next] != a) { path.push_back(h); break; }
    }
    for (int32_t h : path) cut[h] = cut[H[h].twin] = 1;
}

} // namespace detail

inline UnwrapResult UnwrapHarmonic(HalfEdgeMesh& mesh) {
    UnwrapResult res;
    const auto& H = mesh.half_edges;
    const int32_t nf = static_cast<int32_t>(mesh.faces.size());
    if (nf == 0) { res.message = "mesh has no faces"; return res; }
    if (mesh.HasTextures()) {
        res.message = "new UVs would scramble this model's textures; remove its materials first";
        return res;
    }

    // Connected pieces, by shared edges.
    std::vector<std::vector<int32_t>> pieces;
    {
        std::vector<char> seen(nf, 0);
        for (int32_t s = 0; s < nf; ++s) {
            if (seen[s]) continue;
            seen[s] = 1;
            std::vector<int32_t> piece{s};
            for (size_t i = 0; i < piece.size(); ++i) {
                for (int32_t h : mesh.GetFaceHalfEdges(piece[i])) {
                    if (H[h].twin < 0 || seen[H[H[h].twin].face]) continue;
                    seen[H[H[h].twin].face] = 1;
                    piece.push_back(H[H[h].twin].face);
                }
            }
            pieces.push_back(std::move(piece));
        }
    }

    std::vector<char> cut(H.size(), 0);
    const auto whole = detail::CornerClasses(mesh, cut);
    for (const auto& piece : pieces) detail::CutToDisk(mesh, piece, whole, cut);
    for (size_t h = 0; h < H.size(); ++h) if (cut[h]) ++res.seam_edges;
    res.seam_edges /= 2;
    const auto cls = detail::CornerClasses(mesh, cut);

    std::vector<glm::vec2> uv(H.size());
    const int grid = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(pieces.size()))));
    const double cell = 1.0 / grid;

    for (size_t c = 0; c < pieces.size(); ++c) {
        std::unordered_map<int32_t, uint32_t> local;
        std::vector<glm::dvec3> p;
        auto index = [&](int32_t h) {
            auto [it, fresh] = local.try_emplace(cls[h], static_cast<uint32_t>(p.size()));
            if (fresh) p.emplace_back(mesh.vertices[mesh.Origin(h)].position);
            return it->second;
        };
        std::vector<std::array<uint32_t, 3>> tris;
        std::unordered_map<uint32_t, uint32_t> next;  // boundary successor
        size_t boundary_edges = 0;
        for (int32_t f : pieces[c]) {
            const auto hs = mesh.GetFaceHalfEdges(f);
            for (size_t i = 1; i + 1 < hs.size(); ++i) tris.push_back({index(hs[0]), index(hs[i]), index(hs[i + 1])});
            for (int32_t h : hs) if (H[h].twin < 0 || cut[h]) { next[index(h)] = index(H[h].next); ++boundary_edges; }
        }
        std::vector<uint32_t> ring;
        std::vector<double> arc{0.0};
        double extent = 0.0;
        for (const auto& x : p) extent = std::max(extent, glm::length(x - p[0]));
        if (!next.empty()) {
            const uint32_t s = next.begin()->first;
            uint32_t v = s;
            do {
                ring.push_back(v);
                const auto it = next.find(v);
                if (it == next.end()) break;
                arc.push_back(arc.back() + glm::length(p[it->second] - p[v]) + 1e-6 * extent + 1e-300);
                v = it->second;
            } while (v != s && ring.size() <= boundary_edges);
        }
        if (ring.size() < 3 || ring.size() != boundary_edges) {
            res.message = "piece " + std::to_string(c) + " could not be opened into a disk";
            return res;
        }
        std::vector<char> pinned(p.size(), 0);
        std::vector<double> u(p.size(), 0.0), v(p.size(), 0.0), zero(p.size(), 0.0);
        for (size_t i = 0; i < ring.size(); ++i) {
            const double a = 2.0 * kPi * arc[i] / arc.back();
            pinned[ring[i]] = 1;
            u[ring[i]] = std::cos(a);
            v[ring[i]] = std::sin(a);
        }
        auto edges = CotanEdges(p, tris);
        for (auto& e : edges) e.w = std::clamp(e.w, 1e-3, 1e3);
        GraphSystem sys(p.size(), edges);
        if (!sys.Solve(zero, u, pinned) || !sys.Solve(zero, v, pinned)) {
            res.message = "harmonic solve did not converge";
            return res;
        }
        const double x0 = (static_cast<double>(c % grid) + 0.5) * cell;
        const double y0 = (static_cast<double>(c / grid) + 0.5) * cell;
        for (int32_t f : pieces[c]) {
            for (int32_t h : mesh.GetFaceHalfEdges(f)) {
                const uint32_t i = local[cls[h]];
                uv[h] = glm::vec2(x0 + 0.48 * cell * u[i], y0 + 0.48 * cell * v[i]);
            }
        }
    }
    for (size_t h = 0; h < uv.size(); ++h) mesh.half_edges[h].uv = uv[h];
    for (const auto& t : mesh.TriangleCorners()) {
        const glm::dvec2 a(uv[t[0]]), b(uv[t[1]]), c(uv[t[2]]);
        if ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) <= 0.0) ++res.flipped;
    }
    res.charts = static_cast<int>(pieces.size());
    res.ok = true;
    return res;
}

} // namespace bwgf
