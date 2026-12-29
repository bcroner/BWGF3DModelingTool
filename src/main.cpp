#include "bdb_crystal_loader.hpp"
#include "conformal_uv_bdb.hpp"
#include "ddg_sculptor.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
#include <string_view>

using namespace bwgf::modeler;

int main(int argc, char** argv) {
    if (argc >= 3 && std::string_view(argv[1]) == "--import-bdb") {
        auto m = bwgf::modeler::BdbManifoldImporter::load_bdb_file(argv[2]);
        std::cout << "[BWGF3DModelingTool] Imported BDB1 Manifold: " << argv[2]
                  << " | Vertices=" << m.vertices.size()
                  << " | Faces=" << m.faces.size()
                  << " | BBox=[" << m.bbox_min[0] << "," << m.bbox_min[1] << "," << m.bbox_min[2]
                  << "]..[" << m.bbox_max[0] << "," << m.bbox_max[1] << "," << m.bbox_max[2] << "]\n";
        return 0;
    }

    // 1. Initialize base octahedron sculpt mesh
    SculptMesh mesh{
        .vertices = {
            { 1.0f,  0.0f,  0.0f}, {-1.0f,  0.0f,  0.0f},
            { 0.0f,  1.0f,  0.0f}, { 0.0f, -1.0f,  0.0f},
            { 0.0f,  0.0f,  1.0f}, { 0.0f,  0.0f, -1.0f}
        },
        .faces = {
            {0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4},
            {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5}
        }
    };

    // 2. Apply smoothstep brush stroke at top pole (0, 1, 0)
    float y_before = mesh.vertices[2].y;
    DdgMeshSculptor::apply_brush_stroke(mesh, {0.0f, 1.0f, 0.0f}, 0.5f, 0.4f);
    assert(mesh.vertices[2].y > y_before);

    // 3. Run Cotangent Laplace-Beltrami fairing step
    float y_sculpted = mesh.vertices[2].y;
    DdgMeshSculptor::laplacian_smooth_step(mesh, 0.25f);
    assert(mesh.vertices[2].y < y_sculpted);

    // 4. Unwrap harmonic UVs & export BriansDB BDB1 archive
    auto uvs = ConformalUvAndBdbExporter::unwrap_harmonic_uv(mesh);
    assert(uvs.size() == mesh.vertices.size());
    auto bdb = ConformalUvAndBdbExporter::export_bdb_asset(mesh, uvs);
    assert(bdb.size() > 12);

    if (argc > 1 && std::string_view(argv[1]) == "--self-test") {
        std::cout << "[PASS] BWGF3DModelingTool: DDG brush sculpting, cotangent Laplacian smoothing, UV unwrapping & BriansDB BDB1 export verified.\n";
    } else {
        std::cout << "BWGF3DModelingTool Ready (" << bdb.size() << "B BDB1 Asset Exported)\n";
    }
    return 0;
}
