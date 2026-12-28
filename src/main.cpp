#include "bwgf/half_edge_mesh.hpp"
#include <iostream>

int main() {
    auto box = bwgf::HalfEdgeMesh::CreateBox(2.0f);
    std::cout << "[BWGF3DModelingTool] Initialized manifold box: "
              << box.vertices.size() << " vertices, "
              << box.faces.size() << " faces, "
              << box.half_edges.size() << " half-edges.\n";
    return 0;
}
