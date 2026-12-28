#pragma once
#include "bwgf/half_edge_mesh.hpp"
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <limits>
#include <cmath>

namespace bwgf {

enum class SelectMode { Object = 0, Vertex = 1, Edge = 2, Face = 3 };

struct OrbitCamera {
    float yaw = 0.78f;
    float pitch = 0.52f;
    float distance = 4.5f;
    glm::vec3 target{0.0f};

    glm::vec3 Position() const {
        return target + glm::vec3(
            distance * std::cos(pitch) * std::sin(yaw),
            distance * std::sin(pitch),
            distance * std::cos(pitch) * std::cos(yaw)
        );
    }

    glm::mat4 ViewMatrix() const {
        return glm::lookAt(Position(), target, glm::vec3(0.0f, 1.0f, 0.0f));
    }

    glm::mat4 ProjMatrix(float aspect) const {
        return glm::perspective(glm::radians(45.0f), aspect, 0.05f, 200.0f);
    }
};

inline bool RayTriangleIntersect(const glm::vec3& orig, const glm::vec3& dir,
                                 const glm::vec3& v0, const glm::vec3& v1, const glm::vec3& v2,
                                 float& t_out) {
    glm::vec3 e1 = v1 - v0;
    glm::vec3 e2 = v2 - v0;
    glm::vec3 h = glm::cross(dir, e2);
    float a = glm::dot(e1, h);
    if (std::abs(a) < 1e-6f) return false;
    float f = 1.0f / a;
    glm::vec3 s = orig - v0;
    float u = f * glm::dot(s, h);
    if (u < 0.0f || u > 1.0f) return false;
    glm::vec3 q = glm::cross(s, e1);
    float v = f * glm::dot(dir, q);
    if (v < 0.0f || u + v > 1.0f) return false;
    float t = f * glm::dot(e2, q);
    if (t > 1e-4f) { t_out = t; return true; }
    return false;
}

inline float RayPointDistSq(const glm::vec3& orig, const glm::vec3& dir, const glm::vec3& p) {
    glm::vec3 w = p - orig;
    float t = std::max(0.0f, glm::dot(w, dir));
    glm::vec3 closest = orig + dir * t;
    return glm::dot(p - closest, p - closest);
}

inline void RenderViewportScene(const HalfEdgeMesh& eval_mesh,
                                const HalfEdgeMesh& base_mesh,
                                const glm::mat4& object_xform,
                                const glm::mat4& view,
                                const glm::mat4& proj,
                                SelectMode select_mode,
                                int32_t selected_vertex,
                                int32_t selected_edge,
                                int32_t selected_face) {
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(glm::value_ptr(proj));
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(glm::value_ptr(view));

    // Ground Grid
    glBegin(GL_LINES);
    glColor3f(0.24f, 0.26f, 0.30f);
    for (int i = -10; i <= 10; ++i) {
        glVertex3f(static_cast<float>(i), 0.0f, -10.0f);
        glVertex3f(static_cast<float>(i), 0.0f,  10.0f);
        glVertex3f(-10.0f, 0.0f, static_cast<float>(i));
        glVertex3f( 10.0f, 0.0f, static_cast<float>(i));
    }
    glEnd();

    glPushMatrix();
    glMultMatrixf(glm::value_ptr(object_xform));

    // Shaded Polygons
    glm::vec3 light_dir = glm::normalize(glm::vec3(0.5f, 1.0f, 0.7f));
    glBegin(GL_TRIANGLES);
    for (int32_t f = 0; f < static_cast<int32_t>(eval_mesh.faces.size()); ++f) {
        auto fv = eval_mesh.GetFaceVertices(f);
        glm::vec3 n = eval_mesh.faces[f].normal;
        float diff = std::max(0.22f, glm::dot(n, light_dir));
        if (select_mode == SelectMode::Face && f == selected_face) {
            glColor3f(1.0f, 0.55f, 0.15f);
        } else {
            glColor3f(0.45f * diff + 0.15f, 0.52f * diff + 0.18f, 0.65f * diff + 0.22f);
        }
        for (size_t i = 1; i + 1 < fv.size(); ++i) {
            for (size_t k : {size_t(0), i, i + 1}) {
                const auto& p = eval_mesh.vertices[fv[k]].position;
                glVertex3f(p.x, p.y, p.z);
            }
        }
    }
    glEnd();

    // Wireframe Overlay
    auto rb = eval_mesh.BuildRenderBuffers();
    glLineWidth(1.2f);
    glBegin(GL_LINES);
    glColor3f(0.08f, 0.09f, 0.11f);
    for (size_t i = 0; i + 5 < rb.wireframe_pts.size(); i += 6) {
        glVertex3f(rb.wireframe_pts[i], rb.wireframe_pts[i + 1], rb.wireframe_pts[i + 2]);
        glVertex3f(rb.wireframe_pts[i + 3], rb.wireframe_pts[i + 4], rb.wireframe_pts[i + 5]);
    }
    glEnd();

    // Highlight Selected Edge
    if (select_mode == SelectMode::Edge && selected_edge >= 0 &&
        selected_edge < static_cast<int32_t>(base_mesh.half_edges.size())) {
        int32_t u = base_mesh.half_edges[base_mesh.half_edges[selected_edge].prev].vertex;
        int32_t v = base_mesh.half_edges[selected_edge].vertex;
        glLineWidth(3.5f);
        glBegin(GL_LINES);
        glColor3f(1.0f, 0.8f, 0.1f);
        glVertex3fv(glm::value_ptr(base_mesh.vertices[u].position));
        glVertex3fv(glm::value_ptr(base_mesh.vertices[v].position));
        glEnd();
    }

    // Highlight Vertices in Sub-Element Modes
    if (select_mode != SelectMode::Object) {
        glPointSize(7.0f);
        glBegin(GL_POINTS);
        for (int32_t i = 0; i < static_cast<int32_t>(base_mesh.vertices.size()); ++i) {
            if (select_mode == SelectMode::Vertex && i == selected_vertex) {
                glColor3f(1.0f, 0.8f, 0.1f);
            } else {
                glColor3f(0.2f, 0.85f, 1.0f);
            }
            glVertex3fv(glm::value_ptr(base_mesh.vertices[i].position));
        }
        glEnd();
    }

    glPopMatrix();
}

} // namespace bwgf
