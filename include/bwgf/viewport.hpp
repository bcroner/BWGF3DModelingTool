#pragma once
// OpenGL 2.1 viewport: runs on every desktop, including macOS, without a GL loader.
#include "bwgf/ddg.hpp"
#include "bwgf/picking.hpp"
#include <GLFW/glfw3.h>
#include <glm/gtc/type_ptr.hpp>

namespace bwgf {

// Decodes image files into OpenGL textures; provided by the application (see src/texture_loader.cpp).
struct DecodedImage { int width = 0, height = 0; std::vector<uint8_t> rgba; };
DecodedImage DecodeImage(const std::vector<uint8_t>& file);

enum class ShadeMode { Smooth = 0, Flat, MeanCurvature, GaussianCurvature };

// Triangles and edges prepared once per change to the mesh, then drawn every frame.
class ViewportMesh {
public:
    void Update(const HalfEdgeMesh& m, ShadeMode mode) {
        tri_pos_.clear();
        tri_normal_.clear();
        tri_color_.clear();
        tri_uv_.clear();
        lines_.clear();
        batches_.clear();
        std::vector<glm::vec3> color;
        if (mode == ShadeMode::MeanCurvature || mode == ShadeMode::GaussianCurvature) color = CurvatureColors(m, mode);
        const bool shaded = color.empty();
        if (m.materials != materials_) LoadMaterials(m.materials);
        const auto normals = m.CornerNormals();
        auto corners = m.TriangleCorners();
        auto material = [&](const std::array<int32_t, 3>& c) { return m.faces[m.half_edges[c[0]].face].material; };
        std::stable_sort(corners.begin(), corners.end(), [&](const auto& a, const auto& b) { return material(a) < material(b); });
        for (const auto& c : corners) {
            const int32_t mat = shaded ? material(c) : -1;
            if (batches_.empty() || batches_.back().material != mat) batches_.push_back({mat, static_cast<GLint>(tri_pos_.size()), 0});
            batches_.back().count += 3;
            for (int32_t h : c) {
                const int32_t v = m.Origin(h);
                tri_uv_.push_back(m.half_edges[h].uv);
                tri_pos_.push_back(m.vertices[v].position);
                tri_normal_.push_back(mode == ShadeMode::Flat ? m.faces[m.half_edges[h].face].normal : normals[h]);
                tri_color_.push_back(color.empty() ? glm::vec3(0.62f, 0.67f, 0.75f) : color[v]);
            }
        }
        for (int32_t h = 0; h < static_cast<int32_t>(m.half_edges.size()); ++h) {
            if (m.half_edges[h].twin > h) continue;
            lines_.push_back(m.vertices[m.Origin(h)].position);
            lines_.push_back(m.vertices[m.half_edges[h].vertex].position);
        }
    }

    void Draw(bool wireframe, bool textured) const {
        if (tri_pos_.empty()) return;
        glEnable(GL_LIGHTING);
        glEnable(GL_COLOR_MATERIAL);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.0f, 1.0f);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_NORMAL_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(3, GL_FLOAT, 0, tri_pos_.data());
        glNormalPointer(GL_FLOAT, 0, tri_normal_.data());
        glColorPointer(3, GL_FLOAT, 0, tri_color_.data());
        for (const auto& b : batches_) {
            const Look* look = textured && b.material >= 0 && b.material < static_cast<int32_t>(looks_.size()) ? &looks_[b.material] : nullptr;
            if (look) {
                glDisableClientState(GL_COLOR_ARRAY);
                glColor4fv(glm::value_ptr(look->color));
                if (look->texture) {
                    glEnable(GL_TEXTURE_2D);
                    glBindTexture(GL_TEXTURE_2D, look->texture);
                    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
                    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
                    glTexCoordPointer(2, GL_FLOAT, 0, tri_uv_.data());
                }
                if (look->cutoff > 0.0f) { glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GEQUAL, look->cutoff); }
                if (!look->blend) glDisable(GL_BLEND);
            }
            glDrawArrays(GL_TRIANGLES, b.first, b.count);
            glDisable(GL_TEXTURE_2D);
            glDisable(GL_ALPHA_TEST);
            glDisableClientState(GL_TEXTURE_COORD_ARRAY);
            glEnableClientState(GL_COLOR_ARRAY);
            glEnable(GL_BLEND);
        }
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_NORMAL_ARRAY);
        glDisable(GL_POLYGON_OFFSET_FILL);
        glDisable(GL_LIGHTING);
        if (wireframe) {
            glLineWidth(1.0f);
            glColor4f(0.05f, 0.06f, 0.08f, 0.55f);
            glVertexPointer(3, GL_FLOAT, 0, lines_.data());
            glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines_.size()));
        }
        glDisableClientState(GL_VERTEX_ARRAY);
    }

private:
    struct Batch { int32_t material; GLint first; GLsizei count; };
    struct Look { glm::vec4 color{1.0f}; GLuint texture = 0; float cutoff = 0.0f; bool blend = false; };

    void LoadMaterials(const MaterialSetPtr& set) {
        for (const auto& [image, id] : textures_) glDeleteTextures(1, &id);
        textures_.clear();
        looks_.clear();
        materials_ = set;
        if (!set) return;
        for (size_t i = 0; i < set->materials.Size(); ++i) {
            const auto& m = set->materials[i];
            Look look;
            const auto& factor = m["pbrMetallicRoughness"]["baseColorFactor"];
            // glTF stores this color in linear light; the fixed pipeline draws display values.
            for (int k = 0; k < 4; ++k) {
                const float c = std::clamp(static_cast<float>(factor[k].Num(1.0)), 0.0f, 1.0f);
                look.color[k] = k < 3 ? std::pow(c, 1.0f / 2.2f) : c;
            }
            const std::string& alpha = m["alphaMode"].string;
            look.blend = alpha == "BLEND";
            if (alpha == "MASK") look.cutoff = static_cast<float>(m["alphaCutoff"].Num(0.5));
            const int image = set->BaseColorImage(i);
            if (image >= 0) {
                auto [it, fresh] = textures_.try_emplace(image, 0u);
                if (fresh) it->second = Upload(DecodeImage(set->image_bytes[image]));
                look.texture = it->second;
            }
            looks_.push_back(look);
        }
    }

    static GLuint Upload(const DecodedImage& img) {
        if (img.rgba.empty()) return 0;
        GLint limit = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
        if (img.width > limit || img.height > limit) return 0;
        constexpr GLenum kGenerateMipmap = 0x8191;  // OpenGL 1.4; missing from the Windows header
        GLuint id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, kGenerateMipmap, GL_TRUE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        // Mesh UVs have V pointing up, so the last image row goes first.
        std::vector<uint8_t> flipped(img.rgba.size());
        const size_t row = static_cast<size_t>(img.width) * 4;
        for (int y = 0; y < img.height; ++y) std::copy_n(img.rgba.begin() + static_cast<std::ptrdiff_t>(row * (img.height - 1 - y)), row, flipped.begin() + static_cast<std::ptrdiff_t>(row * y));
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.width, img.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, flipped.data());
        return id;
    }

    // Blue = negative (saddle or hollow), white = flat, red = positive; scaled to the 95th percentile.
    static std::vector<glm::vec3> CurvatureColors(const HalfEdgeMesh& m, ShadeMode mode) {
        const Curvature c = ComputeCurvature(m);
        const auto& k = mode == ShadeMode::MeanCurvature ? c.mean : c.gaussian;
        std::vector<double> mag;
        for (double x : k) mag.push_back(std::abs(x));
        double scale = 1.0;
        if (!mag.empty()) {
            const auto p = mag.begin() + static_cast<std::ptrdiff_t>(mag.size() * 95 / 100);
            std::nth_element(mag.begin(), p, mag.end());
            scale = std::max(*p, 1e-9);
        }
        std::vector<glm::vec3> out;
        for (double x : k) {
            const float t = static_cast<float>(std::clamp(x / scale, -1.0, 1.0));
            const glm::vec3 white(0.93f), hot(0.85f, 0.20f, 0.15f), cold(0.15f, 0.35f, 0.85f);
            out.push_back(glm::mix(white, t > 0 ? hot : cold, std::abs(t)));
        }
        return out;
    }

    MaterialSetPtr materials_;
    std::vector<Look> looks_;
    std::map<int, GLuint> textures_;
    std::vector<Batch> batches_;
    std::vector<glm::vec2> tri_uv_;
    std::vector<glm::vec3> tri_pos_, tri_normal_, tri_color_, lines_;
};

inline void BeginViewport(int width, int height, const glm::mat4& view, const glm::mat4& proj, float grid_unit) {
    glViewport(0, 0, width, height);
    glClearColor(0.13f, 0.14f, 0.16f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);
    glEnable(GL_NORMALIZE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glShadeModel(GL_SMOOTH);

    // Lights are fixed to the camera, so every side of the model stays readable.
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    const float key_dir[] = {0.4f, 0.7f, 0.8f, 0.0f}, key[] = {0.72f, 0.72f, 0.72f, 1.0f};
    const float fill_dir[] = {-0.8f, -0.2f, 0.4f, 0.0f}, fill[] = {0.20f, 0.22f, 0.26f, 1.0f};
    const float ambient[] = {0.26f, 0.26f, 0.28f, 1.0f};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, ambient);
    glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, GL_TRUE);
    glEnable(GL_LIGHT0);
    glLightfv(GL_LIGHT0, GL_POSITION, key_dir);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, key);
    glEnable(GL_LIGHT1);
    glLightfv(GL_LIGHT1, GL_POSITION, fill_dir);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, fill);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);

    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(glm::value_ptr(proj));
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(glm::value_ptr(view));

    glLineWidth(1.0f);
    glBegin(GL_LINES);
    const float r = 10.0f * grid_unit;
    for (int i = -10; i <= 10; ++i) {
        const float x = grid_unit * static_cast<float>(i);
        if (i == 0) glColor3f(0.25f, 0.38f, 0.62f); else glColor3f(0.23f, 0.25f, 0.29f);
        glVertex3f(x, 0.0f, -r); glVertex3f(x, 0.0f, r);
        if (i == 0) glColor3f(0.60f, 0.27f, 0.27f);
        glVertex3f(-r, 0.0f, x); glVertex3f(r, 0.0f, x);
    }
    glEnd();
}

inline void DrawSelection(const HalfEdgeMesh& m, SelectMode mode, int32_t selected) {
    if (mode == SelectMode::Object) return;
    if (mode == SelectMode::Vertex) {
        glPointSize(5.0f);
        glColor3f(0.2f, 0.85f, 1.0f);
        glBegin(GL_POINTS);
        for (const auto& v : m.vertices) glVertex3fv(glm::value_ptr(v.position));
        glEnd();
    }
    const auto sel = SelectedVertices(m, mode, selected);
    if (sel.empty()) return;
    glDisable(GL_DEPTH_TEST);
    if (mode == SelectMode::Face) {
        glColor4f(1.0f, 0.55f, 0.15f, 0.45f);
        glBegin(GL_TRIANGLE_FAN);
        for (int32_t v : sel) glVertex3fv(glm::value_ptr(m.vertices[v].position));
        glEnd();
    }
    glColor3f(1.0f, 0.75f, 0.15f);
    glLineWidth(3.0f);
    glPointSize(10.0f);
    glBegin(mode == SelectMode::Vertex ? GL_POINTS : GL_LINE_LOOP);
    for (int32_t v : sel) glVertex3fv(glm::value_ptr(m.vertices[v].position));
    glEnd();
    glEnable(GL_DEPTH_TEST);
}

inline void DrawBrushRing(const glm::vec3& center, const glm::vec3& normal, float radius) {
    const glm::vec3 a = glm::normalize(glm::cross(normal, std::abs(normal.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
    const glm::vec3 b = glm::cross(normal, a);
    glDisable(GL_DEPTH_TEST);
    glLineWidth(1.5f);
    glColor3f(1.0f, 0.75f, 0.2f);
    glBegin(GL_LINE_LOOP);
    for (int i = 0; i < 48; ++i) {
        const float t = 6.28318530718f * static_cast<float>(i) / 48.0f;
        glVertex3fv(glm::value_ptr(center + radius * (std::cos(t) * a + std::sin(t) * b)));
    }
    glEnd();
    glEnable(GL_DEPTH_TEST);
}

} // namespace bwgf
