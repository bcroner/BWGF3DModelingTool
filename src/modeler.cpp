// bwgf_modeler: the interactive modeling and sculpting window.
#include "bwgf/bag_client.hpp"
#include "bwgf/document.hpp"
#include "bwgf/io_bridges.hpp"
#include "bwgf/sculpt_brush.hpp"
#include "bwgf/texture_bake.hpp"
#include "bwgf/viewport.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <ImGuizmo.h>

#include <atomic>
#include <iostream>
#include <thread>

using namespace bwgf;

namespace {

struct Job {
    std::atomic<bool> done{false};
    bool ok = false;
    HalfEdgeMesh mesh;
    std::string status;
};

struct App {
    Document doc;
    History history;
    HalfEdgeMesh shown;
    ViewportMesh drawable;
    OrbitCamera camera;
    SculptSettings sculpt;
    FairSettings fair;
    SelectMode select = SelectMode::Object;
    int32_t selected = -1;
    ShadeMode shade = ShadeMode::Smooth;
    ImGuizmo::OPERATION gizmo = ImGuizmo::TRANSLATE;
    bool wireframe = true;
    bool textured = true;
    bool show_uv = false;
    int animation = -1;         // the one being previewed, or -1 while editing
    bool playing = true;
    float time = 0.0f;
    bool uncommitted = false;   // edits since the last undo step
    bool stale = true;          // `shown` and `drawable` need rebuilding
    std::string status = "Ready";
    char path[1024] = "model.bdb";
    char bag_url[256] = "http://127.0.0.1:8420";
    char bag_prompt[512] = "";
    std::shared_ptr<Job> job;      // text-to-3D request in progress
    std::shared_ptr<Job> repaint;  // unwrap of a textured model in progress
    float extrude_distance = 0.4f, extrude_inset = 0.0f;

    // Active stroke or element drag
    bool stroking = false;
    MeshHit hover, stroke_start;
    glm::vec3 last_dab{0.0f};
    HalfEdgeMesh grab_base;
    bool gizmo_active = false;
    glm::mat4 gizmo_matrix{1.0f};

    App() { Reset(HalfEdgeMesh::CreateBox(2.0f), "Ready"); history = History(doc); uncommitted = false; }

    bool Previewing() const { return animation >= 0; }

    void Edited() { uncommitted = stale = true; }

    void Reset(HalfEdgeMesh mesh, const std::string& message) {
        doc = Document{};
        doc.base = std::move(mesh);
        selected = -1;
        animation = -1;
        const auto [lo, hi] = doc.base.Bounds();
        camera.Frame(lo, hi);
        sculpt.radius = std::max(0.1f * glm::length(hi - lo), 1e-6f);
        sculpt.strength = 0.09f * sculpt.radius;
        status = message;
        Edited();
    }

    void Load(const std::string& file) {
        HalfEdgeMesh m;
        std::string error, notes;
        if (LoadMesh(file, m, &error, &notes)) {
            const std::string note = "Opened " + file + (notes.empty() ? "" : ". " + notes);
            Reset(std::move(m), note);
            // A GLB can hold things that are not kept (morph targets, vertex colors), so never default to overwriting the original.
            const bool glb = LowerExtension(file) == "glb";
            const std::string stem = glb ? file.substr(0, file.size() - 4) : file;
            const bool ours = stem.size() >= 7 && stem.compare(stem.size() - 7, 7, "_edited") == 0;
            const std::string save_as = glb && !ours ? stem + "_edited.glb" : file;
            std::snprintf(path, sizeof path, "%s", save_as.c_str());
        } else status = "Could not open: " + error;
    }

    void Save() {
        std::string error;
        const HalfEdgeMesh baked = doc.Baked();
        status = SaveMesh(baked, path, &error) ? std::string("Saved ") + path : "Could not save: " + error;
        if (error.empty() && (baked.materials || baked.rig) && LowerExtension(path) != "glb") status += " (without materials or animation; use .glb to keep them)";
    }

    void StepHistory(bool undo) {
        CommitPending();
        if (undo ? history.Undo(doc) : history.Redo(doc)) {
            selected = -1;
            stale = true;
            status = undo ? "Undo" : "Redo";
        }
    }

    void CommitPending() {
        if (uncommitted) history.Commit(doc);
        uncommitted = false;
    }

    void Refresh() {
        if (stale) shown = sculpt.enabled ? doc.base : doc.Evaluate();
        if (Previewing() && (!shown.rig || animation >= static_cast<int>(shown.rig->animations.size()))) { animation = -1; stale = true; }
        if (Previewing()) drawable.Update(shown.Posed(animation, time), shade);
        else if (stale) drawable.Update(shown, shade);
        stale = false;
    }

    void Extrude() {
        if (select != SelectMode::Face || selected < 0) return;
        ExtrudeFaceModifier e;
        e.target_face = selected;
        e.distance = extrude_distance;
        e.inset = extrude_inset;
        doc.base = e.Apply(doc.base);
        status = "Extruded face";
        Edited();
    }

    void DeleteSelectedFace() {
        if (select != SelectMode::Face || selected < 0) return;
        if (doc.base.faces.size() == 1) { status = "Cannot delete the last face"; return; }
        doc.base.DeleteFace(selected);
        selected = -1;
        status = "Deleted face";
        Edited();
    }
};

App* g_app = nullptr;


bool ModifierControls(MeshModifier& mod) {
    bool changed = false;
    if (auto* m = dynamic_cast<MirrorModifier*>(&mod)) {
        const char* axes[] = {"X", "Y", "Z"};
        changed |= ImGui::Combo("Axis", &m->axis, axes, 3);
        changed |= ImGui::Checkbox("Cut at the mirror plane", &m->bisect);
        changed |= ImGui::SliderFloat("Merge distance", &m->merge_threshold, 0.0f, 0.1f, "%.4f");
    } else if (auto* e = dynamic_cast<ExtrudeFaceModifier*>(&mod)) {
        changed |= ImGui::InputInt("Face", &e->target_face);
        changed |= ImGui::SliderFloat("Distance", &e->distance, -2.0f, 2.0f);
        changed |= ImGui::SliderFloat("Inset", &e->inset, 0.0f, 0.95f);
    } else if (auto* b = dynamic_cast<BevelEdgeModifier*>(&mod)) {
        changed |= ImGui::SliderFloat("Width", &b->width, 0.01f, 0.45f);
    } else if (auto* c = dynamic_cast<CatmullClarkModifier*>(&mod)) {
        changed |= ImGui::SliderInt("Levels", &c->levels, 1, 5, "%d", ImGuiSliderFlags_AlwaysClamp);
    } else if (auto* f = dynamic_cast<FairModifier*>(&mod)) {
        changed |= ImGui::SliderFloat("Strength", &f->settings.strength, 0.1f, 100.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
        changed |= ImGui::Checkbox("Keep volume", &f->settings.keep_volume);
    }
    return changed;
}

void DrawModelPanel(App& a, ImVec2 size) {
    ImGui::SetNextWindowPos({10, 10}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({300, size.y - 20}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Model")) { ImGui::End(); return; }
    ImGui::PushItemWidth(-110);

    ImGui::SeparatorText("New");
    const char* names[] = {"Box", "Sphere", "Cylinder", "Cone", "Torus", "Grid"};
    for (int i = 0; i < 6; ++i) {
        if (i % 3) ImGui::SameLine();
        if (ImGui::Button(names[i], {88, 0})) {
            HalfEdgeMesh m = i == 0 ? HalfEdgeMesh::CreateBox(2.0f) : i == 1 ? HalfEdgeMesh::CreateIcosphere(1.0f, 5)
                           : i == 2 ? HalfEdgeMesh::CreateCylinder(0.8f, 2.0f) : i == 3 ? HalfEdgeMesh::CreateCylinder(0.9f, 2.0f, 24, 0.0f)
                           : i == 4 ? HalfEdgeMesh::CreateTorus(1.0f, 0.35f) : HalfEdgeMesh::CreateGrid(2.0f, 16);
            a.Reset(std::move(m), std::string("New ") + names[i]);
        }
    }

    ImGui::SeparatorText("File (.bdb, .glb, .obj)");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##path", a.path, sizeof a.path);
    if (ImGui::Button("Open", {134, 0})) a.Load(a.path);
    ImGui::SameLine();
    if (ImGui::Button("Save", {134, 0})) a.Save();
    ImGui::TextDisabled("Or drop a file onto the window");

    ImGui::SeparatorText("Edit");
    ImGui::BeginDisabled(!a.history.CanUndo() && !a.uncommitted);
    if (ImGui::Button("Undo", {134, 0})) a.StepHistory(true);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!a.history.CanRedo());
    if (ImGui::Button("Redo", {134, 0})) a.StepHistory(false);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(a.sculpt.enabled);
    int mode = static_cast<int>(a.select);
    const char* modes[] = {"Object", "Vertex", "Edge", "Face"};
    if (ImGui::Combo("Select", &mode, modes, 4)) { a.select = static_cast<SelectMode>(mode); a.selected = -1; }
    int op = a.gizmo == ImGuizmo::TRANSLATE ? 0 : a.gizmo == ImGuizmo::ROTATE ? 1 : 2;
    const char* ops[] = {"Move", "Rotate", "Scale"};
    if (ImGui::Combo("Handle", &op, ops, 3)) a.gizmo = op == 0 ? ImGuizmo::TRANSLATE : op == 1 ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
    if (a.select == SelectMode::Face) {
        ImGui::BeginDisabled(a.selected < 0);
        ImGui::SliderFloat("Extrude", &a.extrude_distance, -2.0f, 2.0f);
        ImGui::SliderFloat("Inset", &a.extrude_inset, 0.0f, 0.95f);
        if (ImGui::Button("Extrude face", {134, 0})) a.Extrude();
        ImGui::SameLine();
        if (ImGui::Button("Delete face", {134, 0})) a.DeleteSelectedFace();
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();

    ImGui::SeparatorText("Modifiers");
    if (a.sculpt.enabled && !a.doc.stack.modifiers.empty()) ImGui::TextDisabled("Hidden while sculpting");
    const char* kinds[] = {"Mirror", "Bevel", "Subdivision", "Fairing", "Extrude face", "UV unwrap"};
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##add", "Add modifier...")) {
        for (int k = 0; k < 6; ++k) {
            if (!ImGui::Selectable(kinds[k])) continue;
            std::unique_ptr<MeshModifier> m;
            if (k == 0) m = std::make_unique<MirrorModifier>();
            if (k == 1) m = std::make_unique<BevelEdgeModifier>();
            if (k == 2) m = std::make_unique<CatmullClarkModifier>();
            if (k == 3) m = std::make_unique<FairModifier>();
            if (k == 4) m = std::make_unique<ExtrudeFaceModifier>();
            if (k == 5) m = std::make_unique<UnwrapModifier>();
            a.doc.stack.modifiers.push_back(std::move(m));
            a.Edited();
        }
        ImGui::EndCombo();
    }
    auto& mods = a.doc.stack.modifiers;
    for (size_t i = 0; i < mods.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Checkbox("##on", &mods[i]->enabled)) a.Edited();
        ImGui::SameLine();
        const bool open = ImGui::TreeNodeEx(mods[i]->Name().c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        bool gone = false;
        if (open) {
            if (ModifierControls(*mods[i])) a.Edited();
            if (i > 0) { if (ImGui::SmallButton("Up")) { std::swap(mods[i], mods[i - 1]); a.Edited(); } ImGui::SameLine(); }
            if (ImGui::SmallButton(i ? "Apply down to here" : "Apply")) { a.doc.ApplyThrough(i); a.selected = -1; a.Edited(); gone = true; }
            ImGui::SameLine();
            if (!gone && ImGui::SmallButton("Remove")) { mods.erase(mods.begin() + static_cast<std::ptrdiff_t>(i)); a.Edited(); gone = true; }
            ImGui::TreePop();
        }
        ImGui::PopID();
        if (gone) break;
    }
    ImGui::PopItemWidth();
    ImGui::End();
}

void DrawAnimationControls(App& a) {
    if (!a.shown.rig || a.shown.rig->animations.empty()) return;
    const Rig& rig = *a.shown.rig;
    ImGui::SeparatorText("Animation");
    auto name = [&](int i) { return i < 0 ? std::string("None (edit)") : rig.animations[i].name.empty() ? "Animation " + std::to_string(i + 1) : rig.animations[i].name; };
    if (ImGui::BeginCombo("Preview", name(a.animation).c_str())) {
        for (int i = -1; i < static_cast<int>(rig.animations.size()); ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(name(i).c_str(), i == a.animation)) { a.animation = i; a.time = 0.0f; a.playing = true; a.stale = true; }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (!a.Previewing()) return;
    const float end = rig.Duration(a.animation);
    if (a.playing && end > 0.0f) a.time = std::fmod(a.time + ImGui::GetIO().DeltaTime, end);
    if (ImGui::Button(a.playing ? "Pause" : "Play", {60, 0})) a.playing = !a.playing;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##time", &a.time, 0.0f, end, "%.2f s")) a.playing = false;
    ImGui::TextDisabled("Choose None to go back to editing");
}

// Unwraps in the background, since repainting large textures takes a few seconds.
void StartRepaint(App& a) {
    a.repaint = std::make_shared<Job>();
    a.repaint->mesh = a.doc.Evaluate();
    a.status = "Repainting textures...";
    std::thread([job = a.repaint] {
        try {
            const auto r = UnwrapAndRebake(job->mesh);
            job->ok = r.ok;
            job->status = r.ok ? "Unwrapped into " + std::to_string(r.charts) + " chart(s) and repainted the textures at " + std::to_string(r.texture_size) +
                                     " px; " + std::to_string(static_cast<int>(100.0 * r.sharp)) + "% of the surface keeps at least half its detail"
                               : "Unwrap failed: " + r.message;
        } catch (const std::exception& e) { job->status = std::string("Unwrap failed: ") + e.what(); }
        job->done = true;
    }).detach();
}

void DrawToolsPanel(App& a, ImVec2 size) {
    ImGui::SetNextWindowPos({size.x - 310, 10}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({300, size.y - 20}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Tools")) { ImGui::End(); return; }
    ImGui::PushItemWidth(-110);

    ImGui::SeparatorText("Sculpt");
    if (ImGui::Checkbox("Sculpt mode", &a.sculpt.enabled)) { a.selected = -1; a.stale = true; }
    int brush = static_cast<int>(a.sculpt.brush);
    if (ImGui::Combo("Brush", &brush, kBrushNames, IM_ARRAYSIZE(kBrushNames))) a.sculpt.brush = static_cast<BrushType>(brush);
    const auto [lo, hi] = a.doc.base.Bounds();
    const float extent = std::max(glm::length(hi - lo), 1e-6f);
    ImGui::SliderFloat("Radius", &a.sculpt.radius, extent * 0.005f, extent * 0.5f, "%.3f", ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Strength", &a.sculpt.strength, extent * 0.0005f, extent * 0.1f, "%.4f", ImGuiSliderFlags_Logarithmic);
    ImGui::Checkbox("Mirror X", &a.sculpt.mirror_x); ImGui::SameLine();
    ImGui::Checkbox("Y", &a.sculpt.mirror_y); ImGui::SameLine();
    ImGui::Checkbox("Z", &a.sculpt.mirror_z);
#ifdef __APPLE__
    ImGui::TextDisabled("Hold Cmd to carve, Shift to smooth");
#else
    ImGui::TextDisabled("Hold Ctrl to carve, Shift to smooth");
#endif
    if (ImGui::Button("Subdivide base mesh", {-1, 0})) {
        if (a.doc.base.faces.size() > 400000) a.status = "Mesh is already very dense";
        else {
            a.doc.base = CatmullClarkModifier().Apply(a.doc.base);
            a.selected = -1;
            a.status = "Subdivided";
            a.Edited();
        }
    }

    ImGui::SeparatorText("Fairing");
    ImGui::SliderFloat("Amount", &a.fair.strength, 0.1f, 100.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
    ImGui::Checkbox("Keep volume", &a.fair.keep_volume);
    if (ImGui::Button("Fair base mesh", {-1, 0})) {
        HalfEdgeMesh m = a.doc.base;
        if (FairImplicit(m, a.fair)) { a.doc.base = std::move(m); a.status = "Faired"; a.Edited(); }
        else a.status = "Fairing did not converge";
    }

    ImGui::SeparatorText("UVs");
    const bool unwrap = ImGui::Button("Unwrap (harmonic)", {-1, 0});
    if (unwrap && a.doc.base.HasTextures()) StartRepaint(a);
    else if (unwrap) {
        HalfEdgeMesh m = a.doc.Evaluate();
        const auto r = UnwrapHarmonic(m);
        a.status = r.ok ? "Unwrapped into " + std::to_string(r.charts) + " chart(s), " + std::to_string(r.seam_edges) + " seam edges"
                        : "Unwrap failed: " + r.message;
        if (r.ok) {
            auto& mods = a.doc.stack.modifiers;
            if (mods.empty()) a.doc.base = std::move(m);
            else {  // keep the stack editable: unwrap its result as the last step
                std::erase_if(mods, [](const auto& x) { return dynamic_cast<UnwrapModifier*>(x.get()) != nullptr; });
                mods.push_back(std::make_unique<UnwrapModifier>());
            }
            a.show_uv = true;
            a.Edited();
        }
    }
    if (a.doc.base.materials && ImGui::Button("Remove materials", {-1, 0})) {
        a.doc.base.RemoveMaterials();
        a.status = "Removed materials";
        a.Edited();
    }
    ImGui::Checkbox("Show UV layout", &a.show_uv);

    ImGui::SeparatorText("View");
    int shade = static_cast<int>(a.shade);
    const char* shades[] = {"Smooth", "Flat", "Mean curvature", "Gaussian curvature"};
    if (ImGui::Combo("Shading", &shade, shades, 4)) { a.shade = static_cast<ShadeMode>(shade); a.stale = true; }
    ImGui::Checkbox("Wireframe", &a.wireframe);
    if (a.shown.materials) { ImGui::SameLine(); ImGui::Checkbox("Materials", &a.textured); }
    if (ImGui::Button("Frame model (F)", {-1, 0})) { const auto [l, h] = a.doc.Baked().Bounds(); a.camera.Frame(l, h); }

    DrawAnimationControls(a);

    ImGui::SeparatorText("Generate (BriansAssetGenerator)");
    ImGui::InputText("Server", a.bag_url, sizeof a.bag_url);
    ImGui::InputText("Prompt", a.bag_prompt, sizeof a.bag_prompt);
    ImGui::BeginDisabled(a.job != nullptr || !a.bag_prompt[0]);
    if (ImGui::Button(a.job ? "Generating..." : "Generate", {-1, 0})) {
        a.job = std::make_shared<Job>();
        a.status = "Waiting for bag-server...";
        // Detached so that closing the window never waits for the server.
        std::thread([job = a.job, url = std::string(a.bag_url), prompt = std::string(a.bag_prompt)] {
            job->ok = BagServerClient::GenerateAndImport(url, prompt, "generated_asset.glb", job->mesh, job->status);
            job->done = true;
        }).detach();
    }
    ImGui::EndDisabled();

    ImGui::SeparatorText("Info");
    ImGui::Text("%zu vertices, %zu faces", a.shown.vertices.size(), a.shown.faces.size());
    ImGui::Text("%s, Euler characteristic %lld", a.shown.IsClosed() ? "Closed" : "Open", static_cast<long long>(a.shown.EulerCharacteristic()));
    ImGui::TextWrapped("%s", a.status.c_str());
    ImGui::PopItemWidth();
    ImGui::End();
}

void FinishRepaint(App& a) {
    if (!a.repaint) return;
    if (!a.repaint->done) {
        ImGui::OpenPopup("Repainting textures");
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
        if (ImGui::BeginPopupModal("Repainting textures", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Fitting the textures to the new layout...");
            ImGui::EndPopup();
        }
        return;
    }
    if (a.repaint->ok) {
        a.doc.base = std::move(a.repaint->mesh);  // modifiers are part of the result now
        a.doc.stack.modifiers.clear();
        a.selected = -1;
        a.show_uv = true;
        a.Edited();
    }
    a.status = a.repaint->status;
    a.repaint.reset();
}

void DrawUvPanel(App& a) {
    if (!a.show_uv) return;
    ImGui::SetNextWindowPos({320, 10}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({300, 330}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("UV layout", &a.show_uv)) {
        const ImVec2 avail = ImGui::GetContentRegionAvail(), o = ImGui::GetCursorScreenPos();
        const float s = std::max(32.0f, std::min(avail.x, avail.y));
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(o, {o.x + s, o.y + s}, IM_COL32(25, 27, 31, 255));
        const auto& H = a.shown.half_edges;
        if (!a.shown.HasUVs()) dl->AddText({o.x + 8, o.y + 8}, IM_COL32(170, 170, 170, 255), "No UVs yet");
        else {
            const size_t step = H.size() / 60000 + 1;  // thin out very dense meshes
            for (size_t h = 0; h < H.size(); h += step) {
                const auto p = H[h].uv, q = H[H[h].next].uv;
                dl->AddLine({o.x + p.x * s, o.y + (1 - p.y) * s}, {o.x + q.x * s, o.y + (1 - q.y) * s}, IM_COL32(120, 190, 255, 150));
            }
        }
        ImGui::Dummy({s, s});
    }
    ImGui::End();
}

void HandleGizmo(App& a, const glm::mat4& view, const glm::mat4& proj, ImVec2 size) {
    if (a.sculpt.enabled || a.Previewing() || a.repaint) { a.gizmo_active = false; return; }
    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
    ImGuizmo::SetRect(0, 0, size.x, size.y);
    if (a.select == SelectMode::Object) {
        if (ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj), a.gizmo, ImGuizmo::LOCAL, glm::value_ptr(a.doc.transform))) a.Edited();
        return;
    }
    const auto verts = SelectedVertices(a.doc.base, a.select, a.selected);
    if (verts.empty()) { a.gizmo_active = false; return; }
    if (!a.gizmo_active) {
        glm::vec3 c(0.0f);
        for (int32_t v : verts) c += a.doc.base.vertices[v].position;
        a.gizmo_matrix = glm::translate(glm::mat4(1.0f), glm::vec3(a.doc.transform * glm::vec4(c / static_cast<float>(verts.size()), 1.0f)));
    }
    const glm::mat4 before = a.gizmo_matrix;
    if (ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj), a.gizmo, ImGuizmo::WORLD, glm::value_ptr(a.gizmo_matrix))) {
        const glm::mat4 d = glm::inverse(a.doc.transform) * a.gizmo_matrix * glm::inverse(before) * a.doc.transform;
        bool finite = true;
        for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) finite &= std::isfinite(d[c][k]);
        if (finite) {
            for (int32_t v : verts) a.doc.base.vertices[v].position = glm::vec3(d * glm::vec4(a.doc.base.vertices[v].position, 1.0f));
            a.doc.base.RecomputeNormals();
            a.Edited();
        } else a.gizmo_matrix = before;
    }
    a.gizmo_active = ImGuizmo::IsUsing();
}

void Sculpt(App& a, const Ray& ray, bool pressed, bool down) {
    const ImGuiIO& io = ImGui::GetIO();
    if (!a.stroking) a.hover = PickFace(a.doc.base, ray);
    if (pressed && a.hover.face >= 0) {
        a.stroking = true;
        a.stroke_start = a.hover;
        a.status = "Sculpting";
        a.last_dab = glm::vec3(std::numeric_limits<float>::max());
        if (a.sculpt.brush == BrushType::Grab) a.grab_base = a.doc.base;
    }
    if (!down) a.stroking = false;
    if (!a.stroking) return;

    SculptSettings cfg = a.sculpt;
    cfg.invert = io.KeyCtrl;
    if (io.KeyShift) cfg.brush = BrushType::Smooth;
    if (a.sculpt.brush == BrushType::Grab && !io.KeyShift) {
        // Drag in the plane through the grabbed point, facing the camera; always from the stroke's start.
        const glm::vec3 n = glm::normalize(glm::vec3(glm::transpose(a.doc.transform) * glm::vec4(a.camera.target - a.camera.Position(), 0.0f)));
        const float denom = glm::dot(ray.dir, n);
        if (std::abs(denom) < 1e-6f) return;
        const glm::vec3 p = ray.origin + ray.dir * (glm::dot(a.stroke_start.position - ray.origin, n) / denom);
        a.doc.base = a.grab_base;
        SculptEngine::ApplyStroke(a.doc.base, a.stroke_start.position, a.stroke_start.normal, p - a.stroke_start.position, cfg);
        a.hover.position = p;
        a.Edited();
        return;
    }
    a.hover = PickFace(a.doc.base, ray);
    // Dabs are spaced by distance, so a stroke does not depend on the frame rate.
    if (a.hover.face < 0 || glm::length(a.hover.position - a.last_dab) < cfg.radius * 0.2f) return;
    if (SculptEngine::ApplyStroke(a.doc.base, a.hover.position, a.hover.normal, glm::vec3(0.0f), cfg)) a.Edited();
    a.last_dab = a.hover.position;
}

void HandleInput(App& a, const glm::mat4& view, const glm::mat4& proj, ImVec2 size) {
    const ImGuiIO& io = ImGui::GetIO();
    if (a.repaint) return;
    if (!io.WantTextInput) {
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) a.StepHistory(!io.KeyShift);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) a.StepHistory(false);
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) a.Save();
        if (!io.KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_F, false)) { const auto [l, h] = a.doc.Baked().Bounds(); a.camera.Frame(l, h); }
            if (ImGui::IsKeyPressed(ImGuiKey_B, false)) { a.sculpt.enabled = !a.sculpt.enabled; a.selected = -1; a.stale = true; }
        }
        if (!io.KeyCtrl && !a.sculpt.enabled && !a.Previewing()) {
            for (int k = 0; k < 4; ++k) if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_1 + k), false)) { a.select = static_cast<SelectMode>(k); a.selected = -1; }
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) a.gizmo = ImGuizmo::TRANSLATE;
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) a.gizmo = ImGuizmo::ROTATE;
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) a.gizmo = ImGuizmo::SCALE;
            if (ImGui::IsKeyPressed(ImGuiKey_X, false)) a.Extrude();
            if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false)) a.DeleteSelectedFace();
        }
    }
    const glm::vec2 ndc(2.0f * io.MousePos.x / size.x - 1.0f, 1.0f - 2.0f * io.MousePos.y / size.y);
    const bool blocked = io.WantCaptureMouse || ImGuizmo::IsUsing();
    const bool pressed = !blocked && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if (!blocked) {
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) || (io.KeyShift && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f))) {
            a.camera.Pan(io.MouseDelta.x, io.MouseDelta.y, size.y);
        } else if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f) || (io.KeyAlt && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f))) {
            a.camera.Orbit(io.MouseDelta.x, io.MouseDelta.y);
        }
        if (io.MouseWheel != 0.0f) a.camera.Zoom(io.MouseWheel);
    }
    if (a.Previewing()) { a.stroking = false; a.hover.face = -1; return; }
    if (a.sculpt.enabled) {
        if (blocked && !a.stroking) a.hover.face = -1;
        else Sculpt(a, MakeRay(ndc, view, proj, a.doc.transform), pressed, ImGui::IsMouseDown(ImGuiMouseButton_Left));
    } else {
        a.stroking = false;
        if (pressed && !ImGuizmo::IsOver() && a.select != SelectMode::Object) {
            const Ray ray = MakeRay(ndc, view, proj, a.doc.transform);
            a.selected = a.select == SelectMode::Vertex ? PickVertex(a.doc.base, ray)
                       : a.select == SelectMode::Edge ? PickEdge(a.doc.base, ray) : PickFace(a.doc.base, ray).face;
        }
    }
}

bool WriteScreenshot(const std::string& path, int w, int h) {
    std::vector<uint8_t> px(static_cast<size_t>(w) * h * 3), out;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    const std::string head = "P6\n" + std::to_string(w) + " " + std::to_string(h) + "\n255\n";
    out.assign(head.begin(), head.end());
    for (int y = h - 1; y >= 0; --y) out.insert(out.end(), px.begin() + static_cast<std::ptrdiff_t>(y) * w * 3, px.begin() + static_cast<std::ptrdiff_t>(y + 1) * w * 3);
    try { WriteFileBytes(path, out); return true; } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return false; }
}

} // namespace

int main(int argc, char** argv) {
    std::string open_path, screenshot;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            std::cout << "Usage: bwgf_modeler [FILE.bdb|.glb|.obj] [--screenshot OUT.ppm]\n";
            return 0;
        }
        if (arg == "--screenshot" && i + 1 < argc) screenshot = argv[++i];
        else open_path = arg;
    }
    glfwSetErrorCallback([](int code, const char* text) { std::cerr << "GLFW error " << code << ": " << text << '\n'; });
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_SAMPLES, 4);
    GLFWwindow* window = glfwCreateWindow(1360, 860, "BWGF 3D Modeling Tool", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    App app;
    g_app = &app;
    if (!open_path.empty()) {
        app.Load(open_path);
        if (!screenshot.empty() && app.status.rfind("Could not", 0) == 0) { std::cerr << app.status << '\n'; return 1; }
        app.history = History(app.doc);
        app.uncommitted = false;
    }
    glfwSetDropCallback(window, [](GLFWwindow*, int n, const char** paths) { if (n > 0) g_app->Load(paths[0]); });

    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui::GetStyle().WindowRounding = 6.0f;
    ImGui::GetStyle().FrameRounding = 4.0f;
    if (!screenshot.empty()) ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 120");

    int result = 0;
    for (int frame = 0; !glfwWindowShouldClose(window); ++frame) {
        glfwPollEvents();
        int fb_w = 0, fb_h = 0;
        glfwGetFramebufferSize(window, &fb_w, &fb_h);
        if (fb_w == 0 || fb_h == 0) { glfwWaitEventsTimeout(0.1); continue; }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();
        const ImVec2 size = ImGui::GetIO().DisplaySize;

        if (app.job && app.job->done) {
            if (app.job->ok) app.Reset(std::move(app.job->mesh), app.job->status);
            else app.status = app.job->status;
            app.job.reset();
        }
        app.Refresh();
        DrawModelPanel(app, size);
        DrawToolsPanel(app, size);
        DrawUvPanel(app);
        FinishRepaint(app);
        const glm::mat4 view = app.camera.ViewMatrix(), proj = app.camera.ProjMatrix(size.x / size.y);
        HandleGizmo(app, view, proj, size);
        HandleInput(app, view, proj, size);
        // One undo step per finished action: wait until nothing is being dragged or typed.
        if (!ImGui::IsAnyMouseDown() && !ImGui::IsAnyItemActive()) app.CommitPending();
        app.Refresh();

        const float unit = std::pow(10.0f, std::floor(std::log10(std::max(app.camera.distance, 1e-3f) / 2.5f)));
        BeginViewport(fb_w, fb_h, view, proj, unit);
        glPushMatrix();
        glMultMatrixf(glm::value_ptr(app.doc.transform));
        app.drawable.Draw(app.wireframe, app.textured);
        if (app.sculpt.enabled) { if (app.hover.face >= 0) DrawBrushRing(app.hover.position, app.hover.normal, app.sculpt.radius); }
        else if (!app.Previewing()) DrawSelection(app.doc.base, app.select, app.selected);
        glPopMatrix();

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (!screenshot.empty() && frame == 3) {
            result = WriteScreenshot(screenshot, fb_w, fb_h) ? 0 : 1;
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        }
        glfwSwapBuffers(window);
    }
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return result;
}
