#include "bwgf/half_edge_mesh.hpp"
#include "bwgf/modifiers.hpp"
#include "bwgf/io_bridges.hpp"
#include "bwgf/viewport.hpp"
#include "bwgf/sculpt_brush.hpp"
#include "bwgf/bag_client.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <ImGuizmo.h>
#include <string>

int main() {
    if (!glfwInit()) return -1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);

    GLFWwindow* window = glfwCreateWindow(1440, 900, "BWGF3DModelingTool v0.3.0", nullptr, nullptr);
    if (!window) { glfwTerminate(); return -1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::StyleColorsDark();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 120");

    bwgf::HalfEdgeMesh base_mesh = bwgf::HalfEdgeMesh::CreateBox(1.5f);
    bwgf::ModifierStack mod_stack;
    bwgf::HalfEdgeMesh eval_mesh = mod_stack.Evaluate(base_mesh);

    bwgf::OrbitCamera cam;
    bwgf::SelectMode select_mode = bwgf::SelectMode::Object;
    ImGuizmo::OPERATION gizmo_op = ImGuizmo::TRANSLATE;
    bwgf::SculptSettings sculpt_cfg;

    glm::mat4 object_xform(1.0f);
    glm::mat4 element_xform(1.0f);
    int32_t selected_vertex = -1;
    int32_t selected_edge = -1;
    int32_t selected_face = -1;

    char asset_path[256] = "asset_export";
    char bag_url[256] = "http://127.0.0.1:8000";
    char bag_prompt[512] = "low-poly sci-fi crystal monolith";
    std::string status_msg = "Middle-drag: Orbit | Left-click: Select/Sculpt | W/E/R: Gizmo";

    double last_mx = 0.0, last_my = 0.0;
    bool orbiting = false;
    bool was_left_down = false;
    glm::vec3 prev_sculpt_hit(0.0f);
    bool has_prev_hit = false;

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        int win_w, win_h;
        glfwGetFramebufferSize(window, &win_w, &win_h);
        if (win_h == 0) win_h = 1;
        float aspect = static_cast<float>(win_w) / static_cast<float>(win_h);

        double mx, my;
        glfwGetCursorPos(window, &mx, &my);
        bool alt_down = glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS;
        bool mid_down = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS;
        bool left_down = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;

        if (!io.WantCaptureMouse && (mid_down || (alt_down && left_down))) {
            if (!orbiting) { orbiting = true; last_mx = mx; last_my = my; }
            cam.yaw -= static_cast<float>(mx - last_mx) * 0.007f;
            cam.pitch = std::clamp(cam.pitch + static_cast<float>(my - last_my) * 0.007f, -1.5f, 1.5f);
            last_mx = mx; last_my = my;
        } else {
            orbiting = false;
        }

        if (!io.WantCaptureMouse && io.MouseWheel != 0.0f) {
            cam.distance = std::clamp(cam.distance - io.MouseWheel * 0.4f, 0.8f, 50.0f);
        }

        if (!io.WantCaptureKeyboard) {
            if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) gizmo_op = ImGuizmo::TRANSLATE;
            if (glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS) gizmo_op = ImGuizmo::ROTATE;
            if (glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS) gizmo_op = ImGuizmo::SCALE;
        }

        glm::mat4 view = cam.ViewMatrix();
        glm::mat4 proj = cam.ProjMatrix(aspect);
        bool mesh_dirty = false;

        // Build world-to-object ray
        int sw, sh;
        glfwGetWindowSize(window, &sw, &sh);
        float ndc_x = (2.0f * static_cast<float>(mx)) / static_cast<float>(sw) - 1.0f;
        float ndc_y = 1.0f - (2.0f * static_cast<float>(my)) / static_cast<float>(sh);
        glm::mat4 inv_vp = glm::inverse(proj * view);
        glm::vec4 near_w = inv_vp * glm::vec4(ndc_x, ndc_y, -1.0f, 1.0f);
        glm::vec4 far_w  = inv_vp * glm::vec4(ndc_x, ndc_y,  1.0f, 1.0f);
        near_w /= near_w.w;
        far_w  /= far_w.w;
        glm::mat4 inv_obj = glm::inverse(object_xform);
        glm::vec3 ray_o = glm::vec3(inv_obj * near_w);
        glm::vec3 ray_d = glm::normalize(glm::vec3(inv_obj * far_w) - ray_o);

        // Sculpting Brush Stroke or Sub-Element Raycast Selection
        if (!io.WantCaptureMouse && !alt_down && left_down && !ImGuizmo::IsOver()) {
            if (sculpt_cfg.enabled) {
                float best_t = std::numeric_limits<float>::max();
                int32_t hit_face = -1;
                for (int32_t f = 0; f < static_cast<int32_t>(base_mesh.faces.size()); ++f) {
                    auto fv = base_mesh.GetFaceVertices(f);
                    for (size_t i = 1; i + 1 < fv.size(); ++i) {
                        float t = 0.0f;
                        if (bwgf::RayTriangleIntersect(ray_o, ray_d,
                                                       base_mesh.vertices[fv[0]].position,
                                                       base_mesh.vertices[fv[i]].position,
                                                       base_mesh.vertices[fv[i + 1]].position, t)) {
                            if (t < best_t) { best_t = t; hit_face = f; }
                        }
                    }
                }
                if (hit_face >= 0) {
                    glm::vec3 hit_pt = ray_o + ray_d * best_t;
                    glm::vec3 drag_delta = has_prev_hit ? (hit_pt - prev_sculpt_hit) : glm::vec3(0.0f);
                    prev_sculpt_hit = hit_pt;
                    has_prev_hit = true;
                    if (bwgf::SculptEngine::ApplyStroke(base_mesh, hit_pt, base_mesh.faces[hit_face].normal, drag_delta, sculpt_cfg)) {
                        mesh_dirty = true;
                    }
                }
            } else if (!was_left_down) {
                if (select_mode == bwgf::SelectMode::Vertex) {
                    float best_d2 = 0.04f;
                    selected_vertex = -1;
                    for (int32_t i = 0; i < static_cast<int32_t>(base_mesh.vertices.size()); ++i) {
                        float d2 = bwgf::RayPointDistSq(ray_o, ray_d, base_mesh.vertices[i].position);
                        if (d2 < best_d2) { best_d2 = d2; selected_vertex = i; }
                    }
                    if (selected_vertex >= 0) element_xform = glm::translate(glm::mat4(1.0f), base_mesh.vertices[selected_vertex].position);
                } else if (select_mode == bwgf::SelectMode::Edge) {
                    float best_d2 = 0.05f;
                    selected_edge = -1;
                    for (int32_t he = 0; he < static_cast<int32_t>(base_mesh.half_edges.size()); ++he) {
                        int32_t u = base_mesh.half_edges[base_mesh.half_edges[he].prev].vertex;
                        int32_t v = base_mesh.half_edges[he].vertex;
                        glm::vec3 mid = (base_mesh.vertices[u].position + base_mesh.vertices[v].position) * 0.5f;
                        float d2 = bwgf::RayPointDistSq(ray_o, ray_d, mid);
                        if (d2 < best_d2) { best_d2 = d2; selected_edge = he; }
                    }
                    if (selected_edge >= 0) {
                        int32_t u = base_mesh.half_edges[base_mesh.half_edges[selected_edge].prev].vertex;
                        int32_t v = base_mesh.half_edges[selected_edge].vertex;
                        element_xform = glm::translate(glm::mat4(1.0f), (base_mesh.vertices[u].position + base_mesh.vertices[v].position) * 0.5f);
                    }
                } else if (select_mode == bwgf::SelectMode::Face) {
                    float best_t = std::numeric_limits<float>::max();
                    selected_face = -1;
                    for (int32_t f = 0; f < static_cast<int32_t>(base_mesh.faces.size()); ++f) {
                        auto fv = base_mesh.GetFaceVertices(f);
                        for (size_t i = 1; i + 1 < fv.size(); ++i) {
                            float t = 0.0f;
                            if (bwgf::RayTriangleIntersect(ray_o, ray_d,
                                                           base_mesh.vertices[fv[0]].position,
                                                           base_mesh.vertices[fv[i]].position,
                                                           base_mesh.vertices[fv[i + 1]].position, t)) {
                                if (t < best_t) { best_t = t; selected_face = f; }
                            }
                        }
                    }
                    if (selected_face >= 0) element_xform = glm::translate(glm::mat4(1.0f), base_mesh.GetFaceCentroid(selected_face));
                }
            }
        }
        if (!left_down) has_prev_hit = false;
        was_left_down = left_down;
        glViewport(0, 0, win_w, win_h);
        glClearColor(0.11f, 0.12f, 0.14f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);

        bwgf::RenderViewportScene(eval_mesh, base_mesh, object_xform, view, proj,
                                  select_mode, selected_vertex, selected_edge, selected_face);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();
        ImGuizmo::SetRect(0, 0, io.DisplaySize.x, io.DisplaySize.y);

        if (!sculpt_cfg.enabled) {
            if (select_mode == bwgf::SelectMode::Object) {
                ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                                     gizmo_op, ImGuizmo::WORLD, glm::value_ptr(object_xform));
            } else if (select_mode == bwgf::SelectMode::Vertex && selected_vertex >= 0) {
                glm::mat4 world_el = object_xform * element_xform;
                if (ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                                         ImGuizmo::TRANSLATE, ImGuizmo::LOCAL, glm::value_ptr(world_el))) {
                    element_xform = glm::inverse(object_xform) * world_el;
                    base_mesh.vertices[selected_vertex].position = glm::vec3(element_xform[3]);
                    mesh_dirty = true;
                }
            } else if (select_mode == bwgf::SelectMode::Edge && selected_edge >= 0) {
                glm::mat4 prev_el = element_xform;
                glm::mat4 world_el = object_xform * element_xform;
                if (ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                                         ImGuizmo::TRANSLATE, ImGuizmo::LOCAL, glm::value_ptr(world_el))) {
                    element_xform = glm::inverse(object_xform) * world_el;
                    glm::vec3 delta = glm::vec3(element_xform[3]) - glm::vec3(prev_el[3]);
                    int32_t u = base_mesh.half_edges[base_mesh.half_edges[selected_edge].prev].vertex;
                    int32_t v = base_mesh.half_edges[selected_edge].vertex;
                    base_mesh.vertices[u].position += delta;
                    base_mesh.vertices[v].position += delta;
                    mesh_dirty = true;
                }
            } else if (select_mode == bwgf::SelectMode::Face && selected_face >= 0) {
                glm::mat4 prev_el = element_xform;
                glm::mat4 world_el = object_xform * element_xform;
                if (ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                                         ImGuizmo::TRANSLATE, ImGuizmo::LOCAL, glm::value_ptr(world_el))) {
                    element_xform = glm::inverse(object_xform) * world_el;
                    glm::vec3 delta = glm::vec3(element_xform[3]) - glm::vec3(prev_el[3]);
                    for (int32_t vi : base_mesh.GetFaceVertices(selected_face)) {
                        base_mesh.vertices[vi].position += delta;
                    }
                    mesh_dirty = true;
                }
            }
        }
        ImGui::SetNextWindowPos(ImVec2(16, 16), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(370, 820), ImGuiCond_FirstUseEver);
        ImGui::Begin("BWGF Modeler Inspector");

        ImGui::Checkbox("Enable Sculpt Mode", &sculpt_cfg.enabled);
        if (sculpt_cfg.enabled) {
            int b_int = static_cast<int>(sculpt_cfg.brush);
            ImGui::Combo("Brush", &b_int, "Clay\0Smooth\0Inflate\0Grab\0");
            sculpt_cfg.brush = static_cast<bwgf::BrushType>(b_int);
            ImGui::SliderFloat("Radius", &sculpt_cfg.radius, 0.05f, 2.0f);
            ImGui::SliderFloat("Strength", &sculpt_cfg.strength, 0.005f, 0.4f);
            ImGui::Checkbox("Sym X", &sculpt_cfg.mirror_x); ImGui::SameLine();
            ImGui::Checkbox("Sym Y", &sculpt_cfg.mirror_y); ImGui::SameLine();
            ImGui::Checkbox("Sym Z", &sculpt_cfg.mirror_z);
        } else {
            ImGui::Text("Selection Mode");
            int mode_int = static_cast<int>(select_mode);
            ImGui::RadioButton("Object", &mode_int, 0); ImGui::SameLine();
            ImGui::RadioButton("Vertex", &mode_int, 1); ImGui::SameLine();
            ImGui::RadioButton("Edge", &mode_int, 2); ImGui::SameLine();
            ImGui::RadioButton("Face", &mode_int, 3);
            select_mode = static_cast<bwgf::SelectMode>(mode_int);

            ImGui::Text("Gizmo (W / E / R)");
            if (ImGui::RadioButton("Translate", gizmo_op == ImGuizmo::TRANSLATE)) gizmo_op = ImGuizmo::TRANSLATE;
            ImGui::SameLine();
            if (ImGui::RadioButton("Rotate", gizmo_op == ImGuizmo::ROTATE)) gizmo_op = ImGuizmo::ROTATE;
            ImGui::SameLine();
            if (ImGui::RadioButton("Scale", gizmo_op == ImGuizmo::SCALE)) gizmo_op = ImGuizmo::SCALE;
        }

        ImGui::Separator();
        ImGui::Text("Non-Destructive Modifier Stack");
        if (ImGui::Button("+ Catmull-Clark")) {
            mod_stack.modifiers.push_back(std::make_shared<bwgf::CatmullClarkModifier>());
            mesh_dirty = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Extrude")) {
            auto m = std::make_shared<bwgf::ExtrudeFaceModifier>();
            m->target_face = std::max(0, selected_face);
            mod_stack.modifiers.push_back(m);
            mesh_dirty = true;
        }
        if (ImGui::Button("+ Bevel")) {
            mod_stack.modifiers.push_back(std::make_shared<bwgf::BevelEdgeModifier>());
            mesh_dirty = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Mirror")) {
            mod_stack.modifiers.push_back(std::make_shared<bwgf::MirrorModifier>());
            mesh_dirty = true;
        }

        for (size_t i = 0; i < mod_stack.modifiers.size(); ++i) {
            auto& mod = mod_stack.modifiers[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::CollapsingHeader(mod->Name().c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Checkbox("Enabled", &mod->enabled)) mesh_dirty = true;
                if (auto* cc = dynamic_cast<bwgf::CatmullClarkModifier*>(mod.get())) {
                    if (ImGui::SliderInt("Levels", &cc->levels, 1, 3)) mesh_dirty = true;
                } else if (auto* ex = dynamic_cast<bwgf::ExtrudeFaceModifier*>(mod.get())) {
                    int max_f = std::max(0, static_cast<int>(base_mesh.faces.size()) - 1);
                    if (ImGui::SliderInt("Face Index", &ex->target_face, 0, max_f)) mesh_dirty = true;
                    if (ImGui::SliderFloat("Distance", &ex->distance, -1.5f, 2.5f)) mesh_dirty = true;
                    if (ImGui::SliderFloat("Inset", &ex->inset, 0.0f, 0.85f)) mesh_dirty = true;
                } else if (auto* bv = dynamic_cast<bwgf::BevelEdgeModifier*>(mod.get())) {
                    if (ImGui::SliderFloat("Width", &bv->width, 0.02f, 0.40f)) mesh_dirty = true;
                } else if (auto* mr = dynamic_cast<bwgf::MirrorModifier*>(mod.get())) {
                    if (ImGui::Combo("Axis", &mr->axis, "X\0Y\0Z\0")) mesh_dirty = true;
                }
                if (ImGui::Button("Remove")) {
                    mod_stack.modifiers.erase(mod_stack.modifiers.begin() + i);
                    mesh_dirty = true;
                    ImGui::PopID();
                    break;
                }
            }
            ImGui::PopID();
        }

        if (ImGui::Button("Apply Stack to Base")) {
            base_mesh = eval_mesh;
            mod_stack.modifiers.clear();
            mesh_dirty = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset Box")) {
            base_mesh = bwgf::HalfEdgeMesh::CreateBox(1.5f);
            mod_stack.modifiers.clear();
            object_xform = glm::mat4(1.0f);
            mesh_dirty = true;
        }
        ImGui::Separator();
        ImGui::Text("BriansAssetGenerator (bag-server HTTP)");
        ImGui::InputText("Server URL", bag_url, sizeof(bag_url));
        ImGui::InputText("Prompt", bag_prompt, sizeof(bag_prompt));
        if (ImGui::Button("Generate & Import GLB")) {
            bwgf::HalfEdgeMesh gen_mesh;
            if (bwgf::BagServerClient::GenerateAndImport(bag_url, bag_prompt, "bag_generated.glb", gen_mesh, status_msg)) {
                base_mesh = gen_mesh;
                mod_stack.modifiers.clear();
                mesh_dirty = true;
            }
        }

        ImGui::Separator();
        ImGui::Text("File Bridges (.bdb & .glb)");
        ImGui::InputText("Base Filename", asset_path, sizeof(asset_path));
        if (ImGui::Button("Export .bdb")) {
            std::string p = std::string(asset_path) + ".bdb";
            if (bwgf::BriansDBBridge::ExportBDB(eval_mesh, p)) status_msg = "Exported " + p;
        }
        ImGui::SameLine();
        if (ImGui::Button("Import .bdb")) {
            std::string p = std::string(asset_path) + ".bdb";
            if (bwgf::BriansDBBridge::ImportBDB(p, base_mesh)) {
                mod_stack.modifiers.clear();
                mesh_dirty = true;
                status_msg = "Imported " + p;
            }
        }
        if (ImGui::Button("Export .glb")) {
            std::string p = std::string(asset_path) + ".glb";
            if (bwgf::GLBBridge::ExportGLB(eval_mesh, p)) status_msg = "Exported " + p;
        }
        ImGui::SameLine();
        if (ImGui::Button("Import .glb")) {
            std::string p = std::string(asset_path) + ".glb";
            if (bwgf::GLBBridge::ImportGLB(p, base_mesh)) {
                mod_stack.modifiers.clear();
                mesh_dirty = true;
                status_msg = "Imported " + p;
            }
        }

        ImGui::Separator();
        ImGui::Text("Stats: %zu V | %zu F | %zu HE",
                    eval_mesh.vertices.size(), eval_mesh.faces.size(), eval_mesh.half_edges.size());
        ImGui::TextWrapped("%s", status_msg.c_str());
        ImGui::End();

        if (mesh_dirty) {
            base_mesh.RecomputeNormals();
            eval_mesh = mod_stack.Evaluate(base_mesh);
        }

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
