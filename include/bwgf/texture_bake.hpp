#pragma once
// Unwraps a textured model and repaints its textures onto the new layout, so it looks the same.
// Needs the image codec: link bwgf_model_images.
#include "bwgf/image_codec.hpp"
#include "bwgf/uv_unwrap.hpp"
#include <future>
#include <set>

namespace bwgf {

struct RebakeResult : UnwrapResult {
    int texture_size = 0;      // 0 when there was nothing to repaint
    double sharp = 1.0;        // share of the surface that keeps at least half its texture resolution
};

namespace detail {

// One use of a texture by one material, e.g. material 3's normalTexture.
struct TextureUse {
    const Image* image = nullptr;
    int wrap_u = 10497, wrap_v = 10497;
    glm::dmat3 transform{1.0};  // KHR_texture_transform, in glTF UV space

    static double Wrap(double x, int mode, int size) {  // texel position -> texel position inside the image
        if (mode == 33071) return std::clamp(x, 0.0, static_cast<double>(size - 1));
        const double period = mode == 33648 ? 2.0 * size : size;
        x = std::fmod(x, period);
        if (x < 0.0) x += period;
        return mode == 33648 && x >= size ? period - 1.0 - x : x;
    }

    glm::dvec2 Map(const glm::vec2& uv) const { return glm::dvec2(transform * glm::dvec3(uv.x, 1.0 - uv.y, 1.0)); }

    glm::dvec4 Sample(const glm::dvec2& st) const {
        const double x = st.x * image->width - 0.5, y = st.y * image->height - 0.5;
        const double fx = std::floor(x), fy = std::floor(y);
        glm::dvec4 sum(0.0);
        for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
            const int px = std::clamp(static_cast<int>(Wrap(fx + i, wrap_u, image->width)), 0, image->width - 1);
            const int py = std::clamp(static_cast<int>(Wrap(fy + j, wrap_v, image->height)), 0, image->height - 1);
            const uint8_t* p = image->rgba.data() + 4 * (static_cast<size_t>(py) * image->width + px);
            const double w = (i ? x - fx : 1.0 - (x - fx)) * (j ? y - fy : 1.0 - (y - fy));
            sum += w * glm::dvec4(p[0], p[1], p[2], p[3]);
        }
        return sum;
    }
};

inline void FindTextureSlots(const Json& j, const std::string& path, std::map<std::string, const Json*>& out) {
    for (const auto& [name, child] : j.members) {
        const std::string here = path + "/" + name;
        if (name.size() >= 7 && name.compare(name.size() - 7, 7, "Texture") == 0 && child.Has("index")) out[here] = &child;
        else FindTextureSlots(child, here, out);
    }
}

inline void PointSlotsAt(Json& j, const std::string& path, const std::map<std::string, int>& index) {
    for (auto& [name, child] : j.members) {
        const std::string here = path + "/" + name;
        const auto it = index.find(here);
        if (it == index.end() || !child.Has("index")) { PointSlotsAt(child, here, index); continue; }
        child.members["index"] = Json::Number(it->second);
        child.members.erase("texCoord");
        child.members.erase("extensions");
    }
}

// Fills unpainted pixels from their surroundings, so filtering and mipmaps never pick up empty space.
inline void FillGaps(std::vector<glm::vec4>& px, std::vector<float>& weight, int size) {
    if (size == 1) return;
    const int half = size / 2;
    std::vector<glm::vec4> small(static_cast<size_t>(half) * half, glm::vec4(0.0f));
    std::vector<float> small_w(small.size(), 0.0f);
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        const size_t i = static_cast<size_t>(y) * size + x, s = static_cast<size_t>(y / 2) * half + x / 2;
        small[s] += px[i] * weight[i];
        small_w[s] += weight[i];
    }
    for (size_t s = 0; s < small.size(); ++s) if (small_w[s] > 0.0f) { small[s] /= small_w[s]; small_w[s] = 1.0f; }
    FillGaps(small, small_w, half);
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) {
        const size_t i = static_cast<size_t>(y) * size + x, s = static_cast<size_t>(y / 2) * half + x / 2;
        if (weight[i] == 0.0f) { px[i] = small[s]; weight[i] = small_w[s]; }
    }
}

// Tangent and bitangent of a triangle's UVs, made perpendicular to n.
inline std::array<glm::dvec3, 2> TangentFrame(const std::array<glm::dvec3, 3>& p, const std::array<glm::dvec2, 3>& uv, const glm::dvec3& n) {
    const glm::dvec3 e1 = p[1] - p[0], e2 = p[2] - p[0];
    const glm::dvec2 d1 = uv[1] - uv[0], d2 = uv[2] - uv[0];
    const double det = d1.x * d2.y - d2.x * d1.y;
    glm::dvec3 t = det == 0.0 ? e1 : (e1 * d2.y - e2 * d1.y) * (det < 0.0 ? -1.0 : 1.0);
    t -= n * glm::dot(n, t);
    const double len = glm::length(t);
    t = len > 1e-30 ? t / len : glm::normalize(glm::cross(n, std::abs(n.x) < 0.9 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0)));
    return {t, glm::cross(n, t) * (det < 0.0 ? -1.0 : 1.0)};
}

} // namespace detail

// size 0 picks one from the current textures (1024 to 4096). On failure the mesh is left as it was.
inline RebakeResult UnwrapAndRebake(HalfEdgeMesh& mesh, int size = 0) {
    RebakeResult res;
    HalfEdgeMesh fresh = mesh;
    fresh.materials.reset();
    static_cast<UnwrapResult&>(res) = UnwrapHarmonic(fresh, {mesh.HasTextures()});
    if (!res.ok || !mesh.HasTextures()) {
        if (res.ok) { fresh.materials = mesh.materials; mesh = std::move(fresh); }
        return res;
    }

    // Which image each material uses in each slot ("/normalTexture", "/pbrMetallicRoughness/baseColorTexture", ...).
    const MaterialSet& old = *mesh.materials;
    std::vector<Image> images(old.images.Size());
    std::set<size_t> tried;
    std::map<std::string, std::vector<detail::TextureUse>> slots;
    int largest = 1;
    for (size_t m = 0; m < old.materials.Size(); ++m) {
        std::map<std::string, const Json*> found;
        detail::FindTextureSlots(old.materials[m], "", found);
        for (const auto& [path, info] : found) {
            const auto& texture = old.textures[(*info)["index"].Index()];
            const size_t source = texture["source"].Index(images.size());
            if (source < images.size() && tried.insert(source).second) images[source] = DecodeImage(old.image_bytes[source]);
            if (source >= images.size() || images[source].Empty()) {
                res.ok = false;
                res.message = "a texture is not a PNG or JPEG inside the file, so it cannot be repainted";
                return res;
            }
            detail::TextureUse use;
            use.image = &images[source];
            largest = std::max({largest, use.image->width, use.image->height});
            if (texture.Has("sampler")) {
                const auto& s = old.samplers[texture["sampler"].Index()];
                use.wrap_u = static_cast<int>(s["wrapS"].Num(10497));
                use.wrap_v = static_cast<int>(s["wrapT"].Num(10497));
            }
            if (const auto& t = (*info)["extensions"]["KHR_texture_transform"]) {
                const double r = t["rotation"].Num(), c = std::cos(r), s = std::sin(r), sx = t["scale"][0].Num(1), sy = t["scale"][1].Num(1);
                use.transform = glm::dmat3(c * sx, -s * sx, 0, s * sy, c * sy, 0, t["offset"][0].Num(), t["offset"][1].Num(), 1);
            }
            auto& uses = slots[path];
            uses.resize(old.materials.Size());
            uses[m] = use;
        }
    }
    if (slots.empty()) { fresh.materials = mesh.materials; mesh = std::move(fresh); return res; }
    if (size <= 0) for (size = 1024; size < 4096 && size < 2 * largest; size *= 2) {}
    size = std::clamp(size, 16, 8192);
    int pow2 = 16;
    while (pow2 < size) pow2 *= 2;
    size = pow2;

    const auto corners = mesh.TriangleCorners();
    const auto normals = mesh.CornerNormals();
    auto set = std::make_shared<MaterialSet>();
    set->materials = old.materials;
    set->textures.type = set->images.type = Json::Type::Array;
    set->samplers = Json::Parse(R"([{"magFilter":9729,"minFilter":9987,"wrapS":33071,"wrapT":33071}])");
    for (const auto& e : old.extensions_used.items) {
        if (e.string.find("_texture_") != std::string::npos) continue;
        set->extensions_used.type = Json::Type::Array;
        set->extensions_used.items.push_back(e);
    }
    std::map<std::string, int> slot_index;
    struct Painted { std::vector<uint8_t> png; double area_all = 0.0, area_sharp = 0.0; };

    // The new layout has no overlaps, so all materials can share one image per slot.
    auto paint = [&](const std::string& path, const std::vector<detail::TextureUse>& uses) {
        double area_all = 0.0, area_sharp = 0.0;
        const bool is_normal = path.size() >= 13 && path.compare(path.size() - 12, 12, "ormalTexture") == 0;
        const size_t pixels = static_cast<size_t>(size) * size;
        std::vector<glm::vec4> px(pixels, glm::vec4(0.0f));
        std::vector<float> painted(pixels, 0.0f);
        for (const auto& t : corners) {
            const int32_t material = mesh.faces[mesh.half_edges[t[0]].face].material;
            if (material < 0 || material >= static_cast<int32_t>(uses.size()) || !uses[material].image) continue;
            const auto& use = uses[material];
            std::array<glm::dvec2, 3> to, from;  // pixels in the new image; glTF UVs in the old one
            std::array<glm::dvec3, 3> pos;
            for (int k = 0; k < 3; ++k) {
                const glm::vec2 u = fresh.half_edges[t[k]].uv;
                to[k] = {u.x * static_cast<double>(size), (1.0 - u.y) * static_cast<double>(size)};
                from[k] = use.Map(mesh.half_edges[t[k]].uv);
                pos[k] = mesh.vertices[mesh.Origin(t[k])].position;
            }
            const double det = (to[1].x - to[0].x) * (to[2].y - to[0].y) - (to[2].x - to[0].x) * (to[1].y - to[0].y);
            if (det == 0.0) continue;
            const glm::dvec2 f1 = from[1] - from[0], f2 = from[2] - from[0];
            const double old_px = std::abs(f1.x * f2.y - f2.x * f1.y) * use.image->width * use.image->height;
            const double shrink = std::sqrt(old_px / std::abs(det));  // old texels per new pixel, along one side
            const double area = 0.5 * glm::length(glm::cross(pos[1] - pos[0], pos[2] - pos[0]));
            area_all += area;
            if (shrink <= 2.0) area_sharp += area;
            const int taps = std::clamp(static_cast<int>(std::ceil(shrink)), 1, 8);

            glm::dmat2 turn(1.0);  // old tangent space -> new tangent space
            if (is_normal) {
                glm::dvec3 n(0.0);
                for (int k = 0; k < 3; ++k) n += glm::dvec3(normals[t[k]]);
                n = glm::length(n) > 0.0 ? glm::normalize(n) : glm::dvec3(0, 1, 0);
                std::array<glm::dvec2, 3> a, b;
                for (int k = 0; k < 3; ++k) { a[k] = {from[k].x, -from[k].y}; b[k] = {to[k].x, -to[k].y}; }
                const auto o = detail::TangentFrame(pos, a, n), w = detail::TangentFrame(pos, b, n);
                turn = glm::dmat2(glm::dot(o[0], w[0]), glm::dot(o[0], w[1]), glm::dot(o[1], w[0]), glm::dot(o[1], w[1]));
            }
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({to[0].x, to[1].x, to[2].x}))));
            const int x1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({to[0].x, to[1].x, to[2].x}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({to[0].y, to[1].y, to[2].y}))));
            const int y1 = std::min(size - 1, static_cast<int>(std::ceil(std::max({to[0].y, to[1].y, to[2].y}))));
            for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
                auto old_uv = [&](double qx, double qy, bool& inside) {
                    const double b = ((qx - to[0].x) * (to[2].y - to[0].y) - (to[2].x - to[0].x) * (qy - to[0].y)) / det;
                    const double c = ((to[1].x - to[0].x) * (qy - to[0].y) - (qx - to[0].x) * (to[1].y - to[0].y)) / det;
                    inside = b >= -1e-9 && c >= -1e-9 && b + c <= 1.0 + 1e-9;
                    return from[0] + b * f1 + c * f2;
                };
                bool inside = false;
                old_uv(x + 0.5, y + 0.5, inside);
                if (!inside) continue;
                glm::dvec4 sum(0.0);
                int hits = 0;
                for (int j = 0; j < taps; ++j) for (int i = 0; i < taps; ++i) {
                    const auto st = old_uv(x + (i + 0.5) / taps, y + (j + 0.5) / taps, inside);
                    if (inside) { sum += use.Sample(st); ++hits; }
                }
                if (!hits) { sum = use.Sample(old_uv(x + 0.5, y + 0.5, inside)); hits = 1; }
                sum /= hits;
                if (is_normal) {
                    glm::dvec2 xy = turn * (glm::dvec2(sum) / 127.5 - 1.0);
                    sum.x = (xy.x + 1.0) * 127.5;
                    sum.y = (xy.y + 1.0) * 127.5;
                }
                const size_t i = static_cast<size_t>(y) * size + x;
                px[i] = glm::vec4(sum);
                painted[i] = 1.0f;
            }
        }
        detail::FillGaps(px, painted, size);
        Image image{size, size, std::vector<uint8_t>(pixels * 4)};
        for (size_t i = 0; i < pixels; ++i) for (int k = 0; k < 4; ++k) image.rgba[4 * i + k] = static_cast<uint8_t>(std::clamp(px[i][k] + 0.5f, 0.0f, 255.0f));
        return Painted{EncodePng(image), area_all, area_sharp};
    };
    std::vector<std::future<Painted>> jobs;
    for (const auto& slot : slots) jobs.push_back(std::async(std::launch::async, [&paint, &slot] { return paint(slot.first, slot.second); }));
    double area_all = 0.0, area_sharp = 0.0;
    size_t next = 0;
    for (const auto& slot : slots) {
        Painted done = jobs[next++].get();
        area_all += done.area_all;
        area_sharp += done.area_sharp;
        slot_index[slot.first] = static_cast<int>(set->images.Size());
        set->textures.items.push_back(Json::Parse("{\"sampler\":0,\"source\":" + std::to_string(set->images.Size()) + "}"));
        set->images.items.push_back(Json::Parse(R"({"mimeType":"image/png"})"));
        set->image_bytes.push_back(std::move(done.png));
    }
    for (auto& m : set->materials.items) detail::PointSlotsAt(m, "", slot_index);
    fresh.materials = set;
    mesh = std::move(fresh);
    res.texture_size = size;
    res.sharp = area_all > 0.0 ? area_sharp / area_all : 1.0;
    return res;
}

} // namespace bwgf
