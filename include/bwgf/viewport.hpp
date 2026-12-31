#pragma once
// OpenGL 2.1 viewport: runs on every desktop, including macOS, without a GL loader.
#include "bwgf/ddg.hpp"
#include "bwgf/picking.hpp"
#include <GLFW/glfw3.h>
#include <glm/gtc/type_ptr.hpp>

namespace bwgf {

enum class ShadeMode { Smooth = 0, Flat, MeanCurvature, GaussianCurvature };

// Triangles and edges prepared once per change to the mesh, then drawn every frame.
class ViewportMesh {
public:
    void Update(const HalfEdgeMesh& m, ShadeMode mode) {
        tri_pos_.clear();
        tri_normal_.clear();
        tri_color_.clear();
        lines_.clear();
        std::vector<glm::vec3> color;
        if (mode == ShadeMode::MeanCurvature || mode == ShadeMode::GaussianCurvature) color = CurvatureColors(m, mode);
        const auto normals = m.CornerNormals();
        for (const auto& c : m.TriangleCorners()) {
            for (int32_t h : c) {
                const int32_t v = m.Origin(h);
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

    void Draw(bool wireframe) const {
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
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(tri_pos_.size()));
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
