// bwgf_modeler_cli: scriptable mesh editing and conversion between .bdb, .glb and .obj.
#include "bdb_crystal_loader.hpp"
#include "bwgf/io_bridges.hpp"
#include "bwgf/modifiers.hpp"
#include "bwgf/texture_bake.hpp"
#include "conformal_uv_bdb.hpp"
#include "bwgf/sculpt_brush.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>

using namespace bwgf;

namespace {

const char* kUsage = R"(bwgf_modeler_cli - mesh editing and conversion for .bdb, .glb and .obj

Usage:
  bwgf_modeler_cli <INPUT | --shape NAME> [steps...] [-o OUTPUT]...
  bwgf_modeler_cli --import-bdb FILE     summarize a BDB1 manifold
  bwgf_modeler_cli --self-test           check sculpting, fairing, UVs and file formats

Shapes: box, sphere, cylinder, cone, torus, grid

Steps run in the order given:
  --subdivide N          Catmull-Clark subdivision, N levels (1-5)
  --bevel W              bevel every edge; W is a fraction of edge length (0.01-0.45)
  --mirror AXIS          keep the positive side and mirror it across x, y or z
  --extrude FACE DIST    extrude one face along its normal
  --fair T               implicit Laplacian fairing, T in mean vertex areas (e.g. 5)
  --brush X Y Z R S      push out (S > 0) or in (S < 0) around a point, radius R
  --scale S              uniform scale
  --unwrap               harmonic UV unwrap; textures are repainted to match
  --strip-materials      remove materials and textures
  --info                 print mesh statistics
  -o OUTPUT              save here; the extension picks the format
)";

void PrintInfo(const HalfEdgeMesh& m) {
    const auto [lo, hi] = m.Bounds();
    const auto c = ComputeCurvature(m);
    std::cout << "vertices " << m.vertices.size() << " | edges " << m.EdgeCount() << " | faces " << m.faces.size()
              << " | triangles " << m.Triangles().size() << "\nboundary edges " << m.BoundaryEdgeCount()
              << " | Euler characteristic " << m.EulerCharacteristic() << " | UVs " << (m.HasUVs() ? "yes" : "no")
              << "\narea " << m.SurfaceArea();
    if (m.IsClosed()) std::cout << " | volume " << m.Volume();
    if (m.materials) std::cout << " | materials " << m.materials->materials.Size() << ", images " << m.materials->images.Size();
    if (m.rig) std::cout << " | joints " << m.rig->joints.size() << ", animations " << m.rig->animations.size();
    std::cout << " | total angle defect / 2pi " << c.total_angle_defect / (2.0 * kPi)
              << "\nbounds [" << lo.x << ", " << lo.y << ", " << lo.z << "] .. [" << hi.x << ", " << hi.y << ", " << hi.z << "]\n";
}

int SelfTest() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << what << '\n';
        if (!ok) ++failures;
    };
    using namespace bwgf::modeler;
    SculptMesh oct{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}},
                   {{0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4}, {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5}}};
    DdgMeshSculptor::apply_brush_stroke(oct, {0, 1, 0}, 0.5f, 0.4f);
    check(std::abs(oct.vertices[2].y - 1.4f) < 1e-5f, "DDG brush sculpting");
    DdgMeshSculptor::laplacian_smooth_step(oct, 0.25f);
    check(oct.vertices[2].y < 1.4f && oct.vertices[2].y > 0.9f, "cotangent Laplacian smoothing");

    HalfEdgeMesh m = ConformalUvAndBdbExporter::to_half_edge(oct);
    const auto uv = UnwrapHarmonic(m);
    check(uv.ok && uv.flipped == 0, "harmonic UV unwrapping without flipped triangles");
    const auto back = BriansDBBridge::Decode(BriansDBBridge::Encode(m));
    bool same = back.vertices.size() == 6 && back.faces.size() == 8 && back.HasUVs();
    for (size_t i = 0; same && i < 6; ++i) same = glm::length(back.vertices[i].position - m.vertices[i].position) < 1e-6f;
    check(same,
          "BriansDB BDB1 export and import");
    check(GLBBridge::Decode(GLBBridge::Encode(m)).EulerCharacteristic() == 2, "GLB export and import");
    check(CatmullClarkModifier().Apply(BevelEdgeModifier().Apply(HalfEdgeMesh::CreateBox())).IsClosed(), "bevel and subdivision");
    return failures ? 1 : 0;
}

float Number(const std::string& s) {
    size_t used = 0;
    float v = 0.0f;
    try { v = std::stof(s, &used); } catch (const std::exception&) {}
    if (used == 0 || used != s.size() || !std::isfinite(v)) throw std::runtime_error("'" + s + "' is not a number");
    return v;
}

int Run(const std::vector<std::string>& a) {
    size_t i = 0;
    auto next = [&](const std::string& opt) -> const std::string& {
        if (++i >= a.size()) throw std::runtime_error(opt + " needs a value");
        return a[i];
    };
    HalfEdgeMesh m;
    if (a[0] == "--shape") {
        const auto& s = next(a[0]);
        if (s == "box") m = HalfEdgeMesh::CreateBox();
        else if (s == "sphere") m = HalfEdgeMesh::CreateIcosphere();
        else if (s == "cylinder") m = HalfEdgeMesh::CreateCylinder();
        else if (s == "cone") m = HalfEdgeMesh::CreateCylinder(0.5f, 1.0f, 24, 0.0f);
        else if (s == "torus") m = HalfEdgeMesh::CreateTorus();
        else if (s == "grid") m = HalfEdgeMesh::CreateGrid();
        else throw std::runtime_error("unknown shape '" + s + "'");
    } else {
        if (a[0][0] == '-') throw std::runtime_error("unknown option '" + a[0] + "' (see --help)");
        std::string error, notes;
        if (!LoadMesh(a[0], m, &error, &notes)) throw std::runtime_error(a[0] + ": " + error);
        if (!notes.empty()) std::cout << notes << '\n';
    }
    bool reported = false;
    for (++i; i < a.size(); ++i) {
        const std::string opt = a[i];
        if (opt == "--subdivide") {
            CatmullClarkModifier mod;
            const float n = Number(next(opt));
            if (n < 1 || n > 5 || n != std::floor(n)) throw std::runtime_error("--subdivide takes 1 to 5");
            mod.levels = static_cast<int>(n);
            m = mod.Apply(m);
        } else if (opt == "--bevel") {
            BevelEdgeModifier mod;
            mod.width = Number(next(opt));
            if (mod.width < 0.01f || mod.width > 0.45f) throw std::runtime_error("--bevel takes 0.01 to 0.45");
            m = mod.Apply(m);
        } else if (opt == "--mirror") {
            MirrorModifier mod;
            const auto& axis = next(opt);
            if (axis != "x" && axis != "y" && axis != "z") throw std::runtime_error("--mirror takes x, y or z");
            mod.axis = axis[0] - 'x';
            m = mod.Apply(m);
        } else if (opt == "--extrude") {
            ExtrudeFaceModifier mod;
            const float f = Number(next(opt));
            if (f < 0 || f >= static_cast<float>(m.faces.size()) || f != std::floor(f)) throw std::runtime_error("no face " + a[i]);
            mod.target_face = static_cast<int32_t>(f);
            mod.distance = Number(next(opt));
            m = mod.Apply(m);
        } else if (opt == "--fair") {
            FairSettings cfg;
            cfg.strength = Number(next(opt));
            if (!FairImplicit(m, cfg)) throw std::runtime_error("fairing did not converge");
        } else if (opt == "--brush") {
            float v[5];
            for (float& x : v) x = Number(next(opt));
            SculptSettings cfg;
            cfg.brush = BrushType::Inflate;
            cfg.radius = v[3];
            cfg.strength = v[4];
            cfg.mirror_x = false;
            if (!SculptEngine::ApplyStroke(m, {v[0], v[1], v[2]}, glm::vec3(0, 1, 0), glm::vec3(0), cfg)) {
                std::cerr << "warning: --brush touched no vertices\n";
            }
        } else if (opt == "--scale") {
            m.Transform(glm::scale(glm::mat4(1.0f), glm::vec3(Number(next(opt)))));
        } else if (opt == "--unwrap") {
            const auto r = UnwrapAndRebake(m);
            if (!r.ok) throw std::runtime_error("unwrap failed: " + r.message);
            std::cout << "unwrapped " << r.charts << " chart(s), " << r.seam_edges << " seam edges, " << r.flipped << " flipped triangles\n";
            if (r.texture_size) {
                std::cout << "repainted textures at " << r.texture_size << " x " << r.texture_size << "; "
                          << static_cast<int>(100.0 * r.sharp) << "% of the surface keeps at least half its detail\n";
            }
        } else if (opt == "--strip-materials") {
            m.RemoveMaterials();
        } else if (opt == "--info") {
            PrintInfo(m);
            reported = true;
        } else if (opt == "-o") {
            const auto& path = next(opt);
            std::string error;
            if (!SaveMesh(m, path, &error)) throw std::runtime_error(error);
            std::cout << "wrote " << path << ((m.materials || m.rig) && LowerExtension(path) != "glb" ? " (without materials or animation; use .glb to keep them)" : "") << '\n';
            reported = true;
        } else {
            throw std::runtime_error("unknown option '" + opt + "' (see --help)");
        }
    }
    if (!reported) PrintInfo(m);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    try {
        if (args.empty() || args[0] == "--help" || args[0] == "-h") { std::cout << kUsage; return args.empty() ? 2 : 0; }
        if (args[0] == "--self-test") return SelfTest();
        if (args[0] == "--import-bdb") {
            if (args.size() != 2) throw std::runtime_error("--import-bdb needs one file");
            const auto m = modeler::BdbManifoldImporter::load_bdb_file(args[1]);
            std::cout << "[BWGF3DModelingTool] Imported BDB1 Manifold: " << args[1] << " | Vertices=" << m.vertices.size()
                      << " | Faces=" << m.faces.size() << " | BBox=[" << m.bbox_min[0] << "," << m.bbox_min[1] << ","
                      << m.bbox_min[2] << "]..[" << m.bbox_max[0] << "," << m.bbox_max[1] << "," << m.bbox_max[2] << "]\n";
            return 0;
        }
        return Run(args);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}
