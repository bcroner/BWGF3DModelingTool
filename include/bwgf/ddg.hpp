#pragma once
// Discrete differential geometry: cotangent Laplacian, curvature, and fairing.
#include "bwgf/half_edge_mesh.hpp"
#include <map>

namespace bwgf {

inline constexpr double kPi = 3.14159265358979323846;

inline double Cotan(const glm::dvec3& a, const glm::dvec3& b) {
    const double s = glm::length(glm::cross(a, b));
    return s > 1e-14 ? glm::dot(a, b) / s : 0.0;
}

struct WeightedEdge { uint32_t u, v; double w; };

// w_ij = (cot a + cot b) / 2 over the fan-triangulated mesh, sorted by (u, v) with u < v.
inline std::vector<WeightedEdge> CotanEdges(const std::vector<glm::dvec3>& p,
                                            const std::vector<std::array<uint32_t, 3>>& tris) {
    std::vector<WeightedEdge> e;
    e.reserve(tris.size() * 3);
    for (const auto& t : tris) {
        for (int k = 0; k < 3; ++k) {
            const uint32_t o = t[k], a = t[(k + 1) % 3], b = t[(k + 2) % 3];
            e.push_back({std::min(a, b), std::max(a, b), 0.5 * Cotan(p[a] - p[o], p[b] - p[o])});
        }
    }
    std::sort(e.begin(), e.end(), [](const auto& x, const auto& y) { return x.u != y.u ? x.u < y.u : x.v < y.v; });
    size_t n = 0;
    for (const auto& x : e) {
        if (n && e[n - 1].u == x.u && e[n - 1].v == x.v) e[n - 1].w += x.w;
        else e[n++] = x;
    }
    e.resize(n);
    return e;
}

inline std::vector<glm::dvec3> Positions(const HalfEdgeMesh& m) {
    std::vector<glm::dvec3> p;
    p.reserve(m.vertices.size());
    for (const auto& v : m.vertices) p.emplace_back(v.position);
    return p;
}

inline std::vector<WeightedEdge> CotanEdges(const HalfEdgeMesh& m) { return CotanEdges(Positions(m), m.Triangles()); }

struct Curvature {
    std::vector<double> dual_area;       // barycentric, one third of each incident triangle
    std::vector<double> mean;            // signed: positive where the surface is convex
    std::vector<double> gaussian;        // angle defect / dual area
    double total_angle_defect = 0.0;     // = 2*pi*chi (Gauss-Bonnet), boundary turning included
};

inline Curvature ComputeCurvature(const HalfEdgeMesh& m) {
    const auto p = Positions(m);
    const auto tris = m.Triangles();
    const size_t nv = p.size();
    Curvature c;
    c.dual_area.assign(nv, 0.0);
    c.mean.assign(nv, 0.0);
    c.gaussian.assign(nv, 0.0);
    std::vector<double> angle(nv, 0.0);
    std::vector<glm::dvec3> lap(nv, glm::dvec3(0.0));
    for (const auto& t : tris) {
        const double area = 0.5 * glm::length(glm::cross(p[t[1]] - p[t[0]], p[t[2]] - p[t[0]]));
        for (int k = 0; k < 3; ++k) {
            const glm::dvec3 a = p[t[(k + 1) % 3]] - p[t[k]], b = p[t[(k + 2) % 3]] - p[t[k]];
            c.dual_area[t[k]] += area / 3.0;
            angle[t[k]] += std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
        }
    }
    for (const auto& e : CotanEdges(p, tris)) {
        lap[e.u] += e.w * (p[e.v] - p[e.u]);
        lap[e.v] += e.w * (p[e.u] - p[e.v]);
    }
    std::vector<char> boundary(nv, 0);
    for (size_t h = 0; h < m.half_edges.size(); ++h) {
        if (m.half_edges[h].twin < 0) {
            boundary[m.half_edges[h].vertex] = 1;
            boundary[m.Origin(static_cast<int32_t>(h))] = 1;
        }
    }
    for (size_t i = 0; i < nv; ++i) {
        if (m.vertices[i].half_edge < 0) continue;
        const double defect = (boundary[i] ? kPi : 2.0 * kPi) - angle[i];
        c.total_angle_defect += defect;
        if (boundary[i] || c.dual_area[i] < 1e-20) continue;  // pointwise values are undefined on a boundary
        const double h = glm::length(lap[i]) / (2.0 * c.dual_area[i]);
        c.mean[i] = glm::dot(lap[i], glm::dvec3(m.vertices[i].normal)) > 0.0 ? -h : h;
        c.gaussian[i] = defect / c.dual_area[i];
    }
    return c;
}

// Symmetric positive-definite matrix D + L(w), solved by Jacobi-preconditioned conjugate gradients.
class GraphSystem {
public:
    GraphSystem(size_t n, const std::vector<WeightedEdge>& edges) : diag_(n, 0.0), start_(n + 1, 0) {
        for (const auto& e : edges) { ++start_[e.u + 1]; ++start_[e.v + 1]; }
        for (size_t i = 0; i < n; ++i) start_[i + 1] += start_[i];
        col_.resize(start_[n]);
        val_.resize(start_[n]);
        auto at = start_;
        for (const auto& e : edges) {
            col_[at[e.u]] = e.v; val_[at[e.u]++] = e.w;
            col_[at[e.v]] = e.u; val_[at[e.v]++] = e.w;
            diag_[e.u] += e.w;
            diag_[e.v] += e.w;
        }
    }
    void AddDiagonal(size_t i, double d) { diag_[i] += d; }

    // Rows flagged in `pinned` keep their incoming x value. Returns false if it did not converge.
    bool Solve(const std::vector<double>& b, std::vector<double>& x, const std::vector<char>& pinned,
               double tolerance = 1e-10) const {
        const size_t n = diag_.size();
        std::vector<double> r(n, 0.0), z(n, 0.0), d(n, 0.0), q(n, 0.0);
        double rz = 0.0, norm0 = 0.0;
        for (size_t i = 0; i < n; ++i) {
            if (pinned[i] || diag_[i] <= 0.0) continue;
            double known = b[i];  // right-hand side with pinned values moved across, for a stable scale
            r[i] = b[i] - diag_[i] * x[i];
            for (size_t k = start_[i]; k < start_[i + 1]; ++k) {
                r[i] += val_[k] * x[col_[k]];
                if (pinned[col_[k]]) known += val_[k] * x[col_[k]];
            }
            z[i] = d[i] = r[i] / diag_[i];
            rz += r[i] * z[i];
            norm0 += known * known / diag_[i];
        }
        const double stop = tolerance * tolerance * std::max(norm0, 1e-300);
        const size_t max_iter = 20 * n + 100;
        for (size_t it = 0; it < max_iter && rz > stop; ++it) {
            double dq = 0.0;
            for (size_t i = 0; i < n; ++i) {
                if (pinned[i] || diag_[i] <= 0.0) continue;
                double s = diag_[i] * d[i];
                for (size_t k = start_[i]; k < start_[i + 1]; ++k) s -= val_[k] * d[col_[k]];
                q[i] = s;
                dq += d[i] * s;
            }
            if (!(dq > 0.0)) break;
            const double alpha = rz / dq;
            double next = 0.0;
            for (size_t i = 0; i < n; ++i) {
                if (pinned[i] || diag_[i] <= 0.0) continue;
                x[i] += alpha * d[i];
                r[i] -= alpha * q[i];
                z[i] = r[i] / diag_[i];
                next += r[i] * z[i];
            }
            const double beta = next / rz;
            rz = next;
            for (size_t i = 0; i < n; ++i) d[i] = z[i] + beta * d[i];
        }
        return rz <= stop;
    }

private:
    std::vector<double> diag_;
    std::vector<size_t> start_;
    std::vector<uint32_t> col_;
    std::vector<double> val_;
};

struct FairSettings {
    float strength = 1.0f;        // diffusion time, in units of the mean dual vertex area
    int iterations = 1;
    bool keep_volume = true;      // closed meshes only: rescale about the centroid
    bool pin_boundary = true;
};

// Implicit cotangent mean-curvature flow: (M + tL) x' = M x. Stable for any strength.
inline bool FairImplicit(HalfEdgeMesh& m, const FairSettings& cfg = {}) {
    if (m.faces.empty() || cfg.strength <= 0.0f) return true;
    const bool closed = m.IsClosed();
    const double vol0 = closed ? m.Volume() : 0.0;
    std::vector<char> pinned(m.vertices.size(), 0);
    if (cfg.pin_boundary) {
        for (size_t h = 0; h < m.half_edges.size(); ++h) {
            if (m.half_edges[h].twin < 0) pinned[m.half_edges[h].vertex] = pinned[m.Origin(static_cast<int32_t>(h))] = 1;
        }
    }
    const auto tris = m.Triangles();
    for (int it = 0; it < std::max(1, cfg.iterations); ++it) {
        const auto p = Positions(m);
        std::vector<double> mass(p.size(), 0.0);
        double total = 0.0;
        for (const auto& t : tris) {
            const double a = glm::length(glm::cross(p[t[1]] - p[t[0]], p[t[2]] - p[t[0]])) / 6.0;
            for (uint32_t v : t) mass[v] += a;
            total += 3.0 * a;
        }
        const double dt = cfg.strength * total / static_cast<double>(p.size());
        if (!(dt > 0.0)) return false;
        auto edges = CotanEdges(p, tris);
        for (auto& e : edges) e.w = std::max(e.w, 1e-6) * dt;  // clamp keeps obtuse triangles stable
        GraphSystem sys(p.size(), edges);
        for (size_t i = 0; i < p.size(); ++i) sys.AddDiagonal(i, mass[i]);
        std::vector<glm::dvec3> out = p;
        for (int axis = 0; axis < 3; ++axis) {
            std::vector<double> b(p.size()), x(p.size());
            for (size_t i = 0; i < p.size(); ++i) { x[i] = p[i][axis]; b[i] = mass[i] * x[i]; }
            if (!sys.Solve(b, x, pinned, 1e-8)) return false;
            for (size_t i = 0; i < p.size(); ++i) out[i][axis] = x[i];
        }
        for (size_t i = 0; i < p.size(); ++i) m.vertices[i].position = glm::vec3(out[i]);
    }
    if (closed && cfg.keep_volume) {
        const double vol1 = m.Volume();
        if (vol0 * vol1 > 1e-30) {
            glm::dvec3 c(0.0);
            for (const auto& v : m.vertices) c += glm::dvec3(v.position);
            c /= static_cast<double>(m.vertices.size());
            const double s = std::cbrt(vol0 / vol1);
            for (auto& v : m.vertices) v.position = glm::vec3(c + (glm::dvec3(v.position) - c) * s);
        }
    }
    m.RecomputeNormals();
    return true;
}

} // namespace bwgf
