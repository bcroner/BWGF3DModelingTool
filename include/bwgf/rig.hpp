#pragma once
// A skeleton and its animations, carried through editing.
//
// Everything a glTF scene can animate is held one way: vertices follow joints. A part that moves as a
// whole simply has one joint with full weight. `inverse_bind` takes a vertex at rest into its joint's
// space, so a posed vertex is  root * World(joint, time) * inverse_bind * vertex.
#include "bwgf/json.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>

namespace bwgf {

// Up to four joints per vertex. All weights zero means "not attached".
struct SkinWeights {
    std::array<uint16_t, 4> joints{};
    std::array<float, 4> weights{};
    bool operator==(const SkinWeights&) const = default;
    bool Any() const { return weights[0] + weights[1] + weights[2] + weights[3] > 0.0f; }

    // Weighted mix of several vertices, keeping the four strongest joints.
    class Blend {
    public:
        void Add(const SkinWeights& s, float amount) {
            for (int k = 0; k < 4; ++k) if (s.weights[k] > 0.0f && amount > 0.0f) Add(s.joints[k], s.weights[k] * amount);
        }
        void Add(uint16_t joint, float weight) {
            for (auto& [j, w] : parts_) if (j == joint) { w += weight; return; }
            parts_.emplace_back(joint, weight);
        }
        SkinWeights Result() {
            SkinWeights out;
            std::stable_sort(parts_.begin(), parts_.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            if (parts_.size() > 4) parts_.resize(4);
            float total = 0.0f;
            for (const auto& p : parts_) total += p.second;
            for (size_t k = 0; k < parts_.size() && total > 0.0f; ++k) {
                out.joints[k] = parts_[k].first;
                out.weights[k] = parts_[k].second / total;
            }
            return out;
        }
    private:
        std::vector<std::pair<uint16_t, float>> parts_;
    };
};

// A glTF accessor's data, tightly packed and in its original number format.
struct PackedAccessor {
    size_t component = 5126, count = 0, width = 1;
    std::string type;
    bool normalized = false;
    Json min, max;
    std::vector<uint8_t> bytes;

    static size_t ComponentSize(size_t c) { return c == 5120 || c == 5121 ? 1 : c == 5122 || c == 5123 ? 2 : c == 5125 || c == 5126 ? 4 : 0; }

    float At(size_t element, size_t k) const {
        const uint8_t* p = bytes.data() + (element * width + k) * ComponentSize(component);
        auto read = [&](auto v) { std::memcpy(&v, p, sizeof v); return static_cast<float>(v); };
        switch (component) {
            case 5120: { const float v = read(int8_t{}); return normalized ? std::max(v / 127.0f, -1.0f) : v; }
            case 5121: { const float v = read(uint8_t{}); return normalized ? v / 255.0f : v; }
            case 5122: { const float v = read(int16_t{}); return normalized ? std::max(v / 32767.0f, -1.0f) : v; }
            case 5123: { const float v = read(uint16_t{}); return normalized ? v / 65535.0f : v; }
            case 5125: return read(uint32_t{});
            default: return read(float{});
        }
    }
};

struct Rig {
    enum class Path { Translation, Rotation, Scale };
    struct Joint { int node = 0; glm::mat4 inverse_bind{1.0f}; };
    struct Sampler { int input = 0, output = 0; std::string interpolation; };
    struct Channel { int sampler = 0, node = 0; Path path = Path::Translation; };
    struct Animation { std::string name; std::vector<Sampler> samplers; std::vector<Channel> channels; };

    Json nodes;                       // glTF nodes: names, transforms, children
    std::vector<int> parents;         // parallel to `nodes`; -1 for a root
    std::vector<int> roots;
    glm::mat4 root{1.0f};             // applied above the whole skeleton (moves, scales and mirrors)
    std::vector<Joint> joints;
    std::vector<Animation> animations;
    std::vector<PackedAccessor> data; // sampler inputs and outputs

    float Duration(int animation) const {
        float end = 0.0f;
        if (animation < 0 || animation >= static_cast<int>(animations.size())) return end;
        for (const auto& s : animations[animation].samplers) {
            const auto& in = data[s.input];
            if (in.count) end = std::max(end, in.At(in.count - 1, 0));
        }
        return end;
    }

    // World matrix of every node. animation -1 gives the rest pose.
    std::vector<glm::mat4> NodeMatrices(int animation = -1, float time = 0.0f) const {
        struct Trs { glm::vec3 t{0.0f}; glm::quat r{1, 0, 0, 0}; glm::vec3 s{1.0f}; };
        const size_t n = nodes.Size();
        std::vector<glm::mat4> local(n), world(n);
        std::vector<Trs> trs(n);
        std::vector<char> moved(n, 0), state(n, 0);
        for (size_t i = 0; i < n; ++i) {
            local[i] = LocalMatrix(nodes[i]);
            const auto &t = nodes[i]["translation"], &q = nodes[i]["rotation"], &s = nodes[i]["scale"];
            for (int k = 0; k < 3; ++k) { trs[i].t[k] = Num(t[k], 0); trs[i].s[k] = Num(s[k], 1); }
            trs[i].r = glm::quat(Num(q[3], 1), Num(q[0], 0), Num(q[1], 0), Num(q[2], 0));
        }
        if (animation >= 0 && animation < static_cast<int>(animations.size())) {
            const auto& a = animations[animation];
            for (const auto& c : a.channels) {
                const glm::vec4 v = Sample(a.samplers[c.sampler], c.path, time);
                moved[c.node] = 1;
                if (c.path == Path::Translation) trs[c.node].t = glm::vec3(v);
                else if (c.path == Path::Scale) trs[c.node].s = glm::vec3(v);
                else trs[c.node].r = glm::quat(v.w, v.x, v.y, v.z);
            }
        }
        for (size_t i = 0; i < n; ++i) if (moved[i]) local[i] = Compose(trs[i].t, trs[i].r, trs[i].s);
        for (size_t i = 0; i < n; ++i) {
            std::vector<int> chain;
            for (int j = static_cast<int>(i); j >= 0 && !state[j]; j = parents[j]) { state[j] = 1; chain.push_back(j); }
            for (auto it = chain.rbegin(); it != chain.rend(); ++it) world[*it] = (parents[*it] >= 0 ? world[parents[*it]] : root) * local[*it];
        }
        return world;
    }

    std::vector<glm::mat4> JointMatrices(int animation = -1, float time = 0.0f) const {
        const auto world = NodeMatrices(animation, time);
        std::vector<glm::mat4> out;
        for (const auto& j : joints) out.push_back(world[j.node] * j.inverse_bind);
        return out;
    }

    // Where each joint sits while the mesh is at rest.
    std::vector<glm::vec3> JointPositions() const {
        std::vector<glm::vec3> out;
        for (const auto& j : joints) out.emplace_back(glm::inverse(j.inverse_bind)[3]);
        return out;
    }

    // The joint on the other side of a mirror plane for each joint, or itself when there is no counterpart.
    std::vector<uint16_t> MirroredJoints(int axis) const {
        const auto p = JointPositions();
        glm::vec3 lo(1e30f), hi(-1e30f);
        for (const auto& x : p) { lo = glm::min(lo, x); hi = glm::max(hi, x); }
        const float reach = p.empty() ? 0.0f : 0.05f * glm::length(hi - lo);
        std::vector<uint16_t> out(p.size());
        for (size_t i = 0; i < p.size(); ++i) {
            glm::vec3 q = p[i];
            q[axis] = -q[axis];
            size_t best = i;
            float d = glm::length(p[i] - q);
            for (size_t j = 0; j < p.size(); ++j) if (glm::length(p[j] - q) < d - 1e-6f) { d = glm::length(p[j] - q); best = j; }
            out[i] = static_cast<uint16_t>(d <= reach ? best : i);
        }
        return out;
    }

    static glm::mat4 LocalMatrix(const Json& n) {
        if (n.Has("matrix")) {
            glm::mat4 m(1.0f);
            for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) m[c][k] = Num(n["matrix"][c * 4 + k], 0);
            return m;
        }
        const auto &t = n["translation"], &q = n["rotation"], &s = n["scale"];
        return Compose({Num(t[0], 0), Num(t[1], 0), Num(t[2], 0)}, glm::quat(Num(q[3], 1), Num(q[0], 0), Num(q[1], 0), Num(q[2], 0)),
                       {Num(s[0], 1), Num(s[1], 1), Num(s[2], 1)});
    }

private:
    static float Num(const Json& j, double fallback) { return static_cast<float>(j.Num(fallback)); }

    static glm::mat4 Compose(const glm::vec3& t, const glm::quat& r, const glm::vec3& s) {
        glm::mat4 m = glm::mat4_cast(glm::dot(r, r) > 0.0f ? glm::normalize(r) : glm::quat(1, 0, 0, 0));
        for (int k = 0; k < 3; ++k) m[k] *= s[k];
        m[3] = glm::vec4(t, 1.0f);
        return m;
    }

    glm::vec4 Sample(const Sampler& s, Path path, float time) const {
        const auto &in = data[s.input], &out = data[s.output];
        const int width = path == Path::Rotation ? 4 : 3;
        const bool cubic = s.interpolation == "CUBICSPLINE";
        auto value = [&](size_t key, size_t part) {  // part: 0 in-tangent, 1 value, 2 out-tangent
            glm::vec4 v(0.0f);
            for (int k = 0; k < width; ++k) v[k] = out.At(cubic ? key * 3 + part : key, k);
            return v;
        };
        size_t hi = 0;
        while (hi < in.count && in.At(hi, 0) <= time) ++hi;
        if (hi == 0) return value(0, 1);
        if (hi == in.count) return value(in.count - 1, 1);
        const float t0 = in.At(hi - 1, 0), dt = in.At(hi, 0) - t0, u = dt > 0.0f ? (time - t0) / dt : 0.0f;
        if (s.interpolation == "STEP") return value(hi - 1, 1);
        glm::vec4 a = value(hi - 1, 1), b = value(hi, 1);
        if (cubic) {
            const float u2 = u * u, u3 = u2 * u;
            const glm::vec4 v = (2 * u3 - 3 * u2 + 1) * a + dt * (u3 - 2 * u2 + u) * value(hi - 1, 2) +
                                (-2 * u3 + 3 * u2) * b + dt * (u3 - u2) * value(hi, 0);
            return v;
        }
        if (path != Path::Rotation) return glm::mix(a, b, u);
        const glm::quat q = glm::slerp(glm::quat(a.w, a.x, a.y, a.z), glm::quat(b.w, b.x, b.y, b.z), u);
        return {q.x, q.y, q.z, q.w};
    }
};

// Shared and never modified, like MaterialSetPtr.
using RigPtr = std::shared_ptr<const Rig>;

} // namespace bwgf
