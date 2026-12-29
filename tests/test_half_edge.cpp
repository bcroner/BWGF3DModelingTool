#include "bwgf/half_edge_mesh.hpp"
#include <cassert>

int main() {
    auto box = bwgf::HalfEdgeMesh::CreateBox(1.0f);
    assert(box.vertices.size() == 8);
    assert(box.faces.size() == 6);
    assert(box.half_edges.size() == 24);
    return 0;
}
