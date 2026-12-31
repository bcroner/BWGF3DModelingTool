#include "bdb_crystal_loader.hpp"
#include "bwgf/bag_client.hpp"
#include "bwgf/document.hpp"
#include "bwgf/io_bridges.hpp"
#include "bwgf/picking.hpp"
#include "bwgf/sculpt_brush.hpp"
#include "bwgf/texture_bake.hpp"
#include "conformal_uv_bdb.hpp"
#include <functional>
#include <iostream>

using namespace bwgf;

// Not assert(): that compiles to nothing in Release builds.
static int g_checks = 0, g_failures = 0;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #x "\n"; } } while (0)
#define CHECK_NEAR(a, b, tol) do { ++g_checks; const double x_ = (a), y_ = (b); if (!(std::abs(x_ - y_) <= (tol))) { \
    ++g_failures; std::cerr << __FILE__ << ':' << __LINE__ << ": " #a " = " << x_ << ", expected " << y_ << '\n'; } } while (0)

static bool Throws(const std::function<void()>& f) {
    try { f(); } catch (const std::runtime_error&) { return true; }
    return false;
}

static std::vector<std::pair<const char*, HalfEdgeMesh>> Shapes() {
    return {{"box", HalfEdgeMesh::CreateBox()}, {"sphere", HalfEdgeMesh::CreateIcosphere(1.0f, 3)},
            {"cylinder", HalfEdgeMesh::CreateCylinder()}, {"cone", HalfEdgeMesh::CreateCylinder(0.5f, 1.0f, 24, 0.0f)},
            {"torus", HalfEdgeMesh::CreateTorus()}, {"grid", HalfEdgeMesh::CreateGrid()}};
}

static HalfEdgeMesh Tetrahedron() {
    return HalfEdgeMesh::Build({{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {{0, 2, 1}, {0, 3, 2}, {0, 1, 3}, {1, 2, 3}});
}

static void TestPrimitives() {
    for (const auto& [name, m] : Shapes()) {
        CHECK(m.Validate().empty());
        const bool grid = std::string(name) == "grid", torus = std::string(name) == "torus";
        CHECK(m.IsClosed() == !grid);
        CHECK(m.EulerCharacteristic() == (torus ? 0 : grid ? 1 : 2));
        if (!grid) CHECK(m.Volume() > 0.0);  // faces point outward
        CHECK_NEAR(ComputeCurvature(m).total_angle_defect, 2.0 * kPi * m.EulerCharacteristic(), 1e-4);  // Gauss-Bonnet
    }
    const auto box = HalfEdgeMesh::CreateBox(1.0f);
    CHECK(box.vertices.size() == 8 && box.faces.size() == 6 && box.half_edges.size() == 24 && box.EdgeCount() == 12);
    CHECK_NEAR(box.Volume(), 1.0, 1e-6);
    CHECK_NEAR(box.SurfaceArea(), 6.0, 1e-6);
    CHECK(HalfEdgeMesh::CreateGrid().faces[0].normal.y > 0.99f);
    // A polygon with more than 64 corners is walked completely.
    CHECK(HalfEdgeMesh::CreateCylinder(1, 1, 200).GetFaceVertices(0).size() == 200);
}

static void TestTopology() {
    HalfEdgeMesh m;
    for (int i = 0; i < 5; ++i) m.AddVertex({float(i), float(i * i), 0});
    CHECK(m.AddPolygonFace({0, 1}) == -1);
    CHECK(m.AddPolygonFace({0, 1, 1}) == -1);
    CHECK(m.AddPolygonFace({0, 1, 9}) == -1);
    m.AddPolygonFace({0, 1, 2});
    m.AddPolygonFace({1, 0, 3});
    m.AddPolygonFace({1, 0, 4});  // third face on one edge
    CHECK(m.LinkTwins() == 1);
    CHECK(m.Validate().empty());

    auto box = HalfEdgeMesh::CreateBox();
    box.DeleteFace(2);
    CHECK(box.faces.size() == 5 && box.BoundaryEdgeCount() == 4 && box.EulerCharacteristic() == 1 && box.Validate().empty());
    auto flipped = HalfEdgeMesh::CreateBox();
    flipped.Transform(glm::scale(glm::mat4(1.0f), glm::vec3(-2, 1, 1)));
    CHECK_NEAR(flipped.Volume(), 2.0, 1e-5);  // still outward after a mirroring transform
}

static void TestShadingNormals() {
    CHECK(HalfEdgeMesh::CreateBox().BuildRenderBuffers().positions.size() == 24);  // hard edges stay hard
    const auto sphere = HalfEdgeMesh::CreateIcosphere(1.0f, 3);
    CHECK(sphere.BuildRenderBuffers().positions.size() == sphere.vertices.size());  // smooth stays shared
}

static void TestCurvature() {
    const auto s = HalfEdgeMesh::CreateIcosphere(2.0f, 4);
    const auto c = ComputeCurvature(s);
    double h = 0, k = 0, a = 0;
    for (size_t i = 0; i < c.mean.size(); ++i) { h += c.mean[i] * c.dual_area[i]; k += c.gaussian[i] * c.dual_area[i]; a += c.dual_area[i]; }
    CHECK_NEAR(h / a, 0.5, 0.01);   // 1/r
    CHECK_NEAR(k / a, 0.25, 0.01);  // 1/r^2
}

static void TestFairing() {
    auto m = HalfEdgeMesh::CreateIcosphere(1.0f, 4);
    for (size_t i = 0; i < m.vertices.size(); ++i) m.vertices[i].position *= 1.0f + 0.05f * std::sin(37.0f * float(i));
    auto roughness = [](const HalfEdgeMesh& x) {
        double mean = 0, var = 0;
        for (const auto& v : x.vertices) mean += glm::length(v.position);
        mean /= double(x.vertices.size());
        for (const auto& v : x.vertices) var += std::pow(glm::length(v.position) - mean, 2);
        return std::sqrt(var / double(x.vertices.size()));
    };
    const double r0 = roughness(m), v0 = m.Volume();
    CHECK(FairImplicit(m, {10.0f, 1, true, true}));
    CHECK(roughness(m) < 0.25 * r0);
    CHECK_NEAR(m.Volume() / v0, 1.0, 1e-4);
    CHECK(FairImplicit(m, {1e5f, 3, true, true}) && m.Validate().empty());  // stable at any strength

    auto g = HalfEdgeMesh::CreateGrid(2.0f, 10);
    g.vertices[60].position.y = 1.0f;
    const glm::vec3 rim = g.vertices[0].position;
    CHECK(FairImplicit(g, {1e6f, 3, true, true}));
    CHECK(g.vertices[0].position == rim);
    CHECK_NEAR(g.vertices[60].position.y, 0.0, 0.01);
}

static void TestModifiers() {
    for (const auto& [name, m] : Shapes()) {
        const int64_t chi = m.EulerCharacteristic();
        for (float w : {0.05f, 0.3f}) {
            BevelEdgeModifier b;
            b.width = w;
            const auto out = b.Apply(m);
            CHECK(out.Validate().empty() && out.IsClosed() == m.IsClosed() && out.EulerCharacteristic() == chi);
            if (m.IsClosed()) CHECK(out.Volume() > 0.4 * m.Volume() && out.Volume() < m.Volume());
        }
        CatmullClarkModifier cc;
        cc.levels = 2;
        const auto s = cc.Apply(m);
        CHECK(s.Validate().empty() && s.IsClosed() == m.IsClosed() && s.EulerCharacteristic() == chi);
        CHECK(s.faces.size() == m.half_edges.size() * 4);
        for (int f = 0; f < 3; ++f) {
            ExtrudeFaceModifier e;
            e.target_face = f;
            const auto x = e.Apply(m);
            CHECK(x.Validate().empty() && x.IsClosed() == m.IsClosed() && x.EulerCharacteristic() == chi);
            if (m.IsClosed()) CHECK(x.Volume() > m.Volume());
        }
    }
    // Bevel: 6 faces + 12 edge strips + 8 corners, every face still parallel to its original.
    BevelEdgeModifier bevel;
    bevel.width = 0.25f;
    const auto b = bevel.Apply(HalfEdgeMesh::CreateBox());
    CHECK(b.faces.size() == 26);
    const auto box = HalfEdgeMesh::CreateBox();
    for (int f = 0; f < 6; ++f) {
        CHECK_NEAR(glm::dot(b.faces[f].normal, box.faces[f].normal), 1.0, 1e-5);
        const auto v = b.GetFaceVertices(f), o = box.GetFaceVertices(f);
        CHECK_NEAR(std::abs(glm::dot(glm::normalize(b.vertices[v[1]].position - b.vertices[v[0]].position),
                                     box.vertices[o[1]].position - box.vertices[o[0]].position)), 1.0, 1e-5);  // not twisted
    }
    ExtrudeFaceModifier ex;
    ex.target_face = 0;
    ex.distance = 0.5f;
    CHECK_NEAR(ex.Apply(box).Volume(), 1.5, 1e-6);

    for (int axis = 0; axis < 3; ++axis) {
        MirrorModifier mir;
        mir.axis = axis;
        const auto same = mir.Apply(box);  // a centred box is cut and mirrored back to itself
        CHECK(same.IsClosed() && same.Validate().empty());
        CHECK_NEAR(same.Volume(), 1.0, 1e-6);
        auto shifted = HalfEdgeMesh::CreateBox();
        glm::vec3 d(0.0f);
        d[axis] = 0.5f;  // one face lies in the mirror plane
        shifted.Transform(glm::translate(glm::mat4(1.0f), d));
        const auto two = mir.Apply(shifted);
        CHECK(two.IsClosed() && two.EulerCharacteristic() == 2);
        CHECK_NEAR(two.Volume(), 2.0, 1e-6);
        const auto t = mir.Apply(HalfEdgeMesh::CreateIcosphere(1.0f, 3));
        CHECK(t.IsClosed() && t.Validate().empty() && t.EulerCharacteristic() == 2);
    }
}

static void TestSculpt() {
    for (int k = 0; k < 6; ++k) {
        auto m = HalfEdgeMesh::CreateIcosphere(1.0f, 4);
        SculptSettings cfg;
        cfg.brush = static_cast<BrushType>(k);
        cfg.radius = 0.5f;
        cfg.mirror_x = cfg.mirror_y = true;
        const glm::vec3 hit = glm::normalize(glm::vec3(0.1f, 0.4f, 1.0f));
        CHECK(SculptEngine::ApplyStroke(m, hit, hit, {0.1f, 0.05f, 0.1f}, cfg));
        CHECK(m.Validate().empty());
        // Every vertex still has its mirror image, even where the mirrored dabs overlap.
        double worst = 0;
        for (const auto& v : m.vertices) {
            double best = 1e9;
            for (const auto& w : m.vertices) best = std::min(best, double(glm::length(w.position - v.position * glm::vec3(-1, 1, 1))));
            worst = std::max(worst, best);
        }
        CHECK(worst < 1e-4);
    }
    auto grid = HalfEdgeMesh::CreateGrid(2.0f, 8);
    SculptSettings cfg;
    cfg.strength = 0.1f;
    SculptEngine::ApplyStroke(grid, {0, 0, 0}, {0, 1, 0}, {}, cfg);
    CHECK_NEAR(grid.vertices[40].position.y, 0.1, 1e-6);  // on the mirror plane: applied once, not twice
    CHECK(!SculptEngine::ApplyStroke(grid, {50, 0, 0}, {0, 1, 0}, {}, cfg));
}

static void TestUnwrap() {
    auto shapes = Shapes();
    shapes.emplace_back("tetrahedron", Tetrahedron());
    auto open = HalfEdgeMesh::CreateTorus();
    open.DeleteFace(5);
    open.DeleteFace(200);
    shapes.emplace_back("torus with two holes", open);
    HalfEdgeMesh pair;  // two separate pieces
    for (float x : {0.0f, 3.0f}) {
        const auto s = HalfEdgeMesh::CreateIcosphere(1.0f, 2);
        const auto base = static_cast<int32_t>(pair.vertices.size());
        for (const auto& v : s.vertices) pair.AddVertex(v.position + glm::vec3(x, 0, 0));
        for (int f = 0; f < int(s.faces.size()); ++f) { auto l = s.GetFaceVertices(f); for (auto& v : l) v += base; pair.AddPolygonFace(l); }
    }
    pair.Finalize();
    shapes.emplace_back("two spheres", pair);
    for (auto& [name, m] : shapes) {
        const auto r = UnwrapHarmonic(m);
        if (!r.ok || r.flipped) std::cerr << name << ": " << r.message << ' ' << r.flipped << " flipped\n";
        CHECK(r.ok);
        CHECK(r.flipped == 0);
        CHECK(r.charts == (std::string(name) == "two spheres" ? 2 : 1));
        CHECK((r.seam_edges == 0) == (std::string(name) == "grid"));
        for (const auto& h : m.half_edges) CHECK(h.uv.x >= 0 && h.uv.x <= 1 && h.uv.y >= 0 && h.uv.y <= 1);
        // GLB splits the seams and welds them again without opening the surface.
        const auto back = GLBBridge::Decode(GLBBridge::Encode(m));
        CHECK(back.vertices.size() == m.vertices.size() && back.EulerCharacteristic() == m.EulerCharacteristic() && back.HasUVs());
    }
}

static void TestFiles() {
    const std::string dir = std::filesystem::temp_directory_path().string() + "/bwgf_test_" + std::to_string(std::random_device{}());
    std::filesystem::create_directory(dir);
    for (auto [name, m] : Shapes()) {
        UnwrapHarmonic(m);
        m.vertices[1].atomic_number = 48;
        for (const char* ext : {"bdb", "glb", "obj"}) {
            const std::string p = dir + "/" + name + "." + ext;
            std::string error;
            HalfEdgeMesh b;
            CHECK(SaveMesh(m, p, &error) && LoadMesh(p, b, &error));
            CHECK(b.Validate().empty() && b.vertices.size() == m.vertices.size());
            CHECK(b.EulerCharacteristic() == m.EulerCharacteristic());
            CHECK_NEAR(b.SurfaceArea(), m.SurfaceArea(), 1e-4);
            if (std::string(ext) == "glb") { CHECK(b.faces.size() == m.Triangles().size()); continue; }
            CHECK(b.faces.size() == m.faces.size());  // polygons survive
            float worst_uv = 0, worst_p = 0;
            for (size_t h = 0; h < m.half_edges.size(); ++h) worst_uv = std::max(worst_uv, glm::length(b.half_edges[h].uv - m.half_edges[h].uv));
            for (size_t v = 0; v < m.vertices.size(); ++v) worst_p = std::max(worst_p, glm::length(b.vertices[v].position - m.vertices[v].position));
            CHECK(worst_uv == 0.0f && worst_p < 1e-6f);
            if (std::string(ext) == "bdb") CHECK(b.vertices[1].atomic_number == 48 && b.vertices[0].atomic_number == 0);
        }
    }
    {
        HalfEdgeMesh b;
        const std::string p = dir + "/mod\xc3\xa8le \xe6\xa8\xa1\xe5\x9e\x8b.bdb";  // UTF-8 name with spaces
        CHECK(SaveMesh(HalfEdgeMesh::CreateBox(), p) && LoadMesh(p, b) && b.faces.size() == 6);
    }
    // The header layout the sibling projects read.
    const auto tet = BriansDBBridge::Encode(Tetrahedron());
    CHECK(tet.size() == 44 + 4 * 12 + 4 * 12 + 6 * 12);
    CHECK(std::memcmp(tet.data(), "BDB1\x44\x00\x03\x00", 8) == 0);
    // The plain-struct exporter's output is accepted by the plain-struct importer.
    modeler::SculptMesh sm{{{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {{0, 2, 1}, {0, 3, 2}, {0, 1, 3}, {1, 2, 3}}};
    const auto uv = modeler::ConformalUvAndBdbExporter::unwrap_harmonic_uv(sm);
    WriteFileBytes(dir + "/sculpt.bdb", modeler::ConformalUvAndBdbExporter::export_bdb_asset(sm, uv));
    const auto loaded = modeler::BdbManifoldImporter::load_bdb_file(dir + "/sculpt.bdb");
    CHECK(loaded.vertices.size() == 4 && loaded.faces.size() == 4 && loaded.bbox_max[2] == 1.0f);

    // Every truncation is refused, and no single corrupted byte crashes or yields a broken mesh.
    auto box = HalfEdgeMesh::CreateBox();
    UnwrapHarmonic(box);
    const auto bdb = BriansDBBridge::Encode(box), glb = GLBBridge::Encode(box);
    for (size_t n = 0; n < bdb.size(); ++n) CHECK(Throws([&] { BriansDBBridge::Decode({bdb.begin(), bdb.begin() + long(n)}); }));
    for (size_t n = 0; n < glb.size(); ++n) CHECK(Throws([&] { GLBBridge::Decode({glb.begin(), glb.begin() + long(n)}); }));
    for (const auto* src : {&bdb, &glb}) {
        for (size_t i = 0; i < src->size(); ++i) for (int bit : {0, 6, 7}) {
            auto bad = *src;
            bad[i] ^= static_cast<uint8_t>(1 << bit);
            try { CHECK((src == &bdb ? BriansDBBridge::Decode(bad) : GLBBridge::Decode(bad)).Validate().empty()); }
            catch (const std::runtime_error&) {}
        }
    }
    CHECK(Throws([] { OBJBridge::Decode("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 4\n"); }));
    CHECK(Throws([] { OBJBridge::Decode("f 1 2 3\n"); }));
    CHECK(OBJBridge::Decode("v 0 0 0\r\nv 1 0 0\r\nv 0 1 0\r\nvt 0 0\r\nf -3/1/ -2//5 -1\r\n").faces.size() == 1);
    HalfEdgeMesh keep = box;
    std::string error;
    CHECK(!LoadMesh(dir + "/missing.bdb", keep, &error) && !error.empty() && keep.faces.size() == 6);
    CHECK(!SaveMesh(box, dir + "/model.xyz", &error));
    std::filesystem::remove_all(dir);
}

static HalfEdgeMesh TexturedBox() {
    auto set = std::make_shared<MaterialSet>();
    set->materials = Json::Parse(R"([{"name":"wood","pbrMetallicRoughness":{"baseColorTexture":{"index":0},"roughnessFactor":0.65},
        "normalTexture":{"index":1,"scale":0.5}},{"name":"steel \"A\"","pbrMetallicRoughness":{"baseColorFactor":[0.1,0.2,0.3,1]}}])");
    set->textures = Json::Parse(R"([{"source":0,"sampler":0},{"source":1}])");
    set->samplers = Json::Parse(R"([{"magFilter":9729}])");
    set->images = Json::Parse(R"([{"mimeType":"image/png"},{"mimeType":"image/jpeg"}])");
    set->image_bytes = {{1, 2, 3, 4, 5}, {9, 8, 7}};
    HalfEdgeMesh m = HalfEdgeMesh::CreateBox();
    UnwrapHarmonic(m);
    m.materials = set;
    for (int f = 0; f < 6; ++f) m.faces[f].material = f < 2 ? 0 : f < 5 ? 1 : -1;
    return m;
}

static void TestMaterials() {
    const auto box = TexturedBox();
    auto counts = [](const HalfEdgeMesh& m) {
        std::array<int, 3> n{};
        for (const auto& f : m.faces) ++n[f.material + 1];
        return n;
    };
    const auto back = GLBBridge::Decode(GLBBridge::Encode(box));
    CHECK(back.materials && counts(back) == (std::array<int, 3>{2, 4, 6}));
    CHECK(back.materials->materials.Dump() == box.materials->materials.Dump());
    CHECK(back.materials->textures.Dump() == box.materials->textures.Dump());
    CHECK(back.materials->samplers.Dump() == box.materials->samplers.Dump());
    CHECK(back.materials->images.Dump() == box.materials->images.Dump());
    CHECK(back.materials->image_bytes == box.materials->image_bytes);  // image files are untouched
    CHECK(back.materials->BaseColorImage(0) == 0 && back.materials->BaseColorImage(1) == -1);

    // Every modifier hands materials on; none invents or loses one.
    std::vector<std::unique_ptr<MeshModifier>> mods;
    mods.push_back(std::make_unique<MirrorModifier>());
    mods.push_back(std::make_unique<BevelEdgeModifier>());
    mods.push_back(std::make_unique<CatmullClarkModifier>());
    mods.push_back(std::make_unique<FairModifier>());
    mods.push_back(std::make_unique<ExtrudeFaceModifier>());
    mods.push_back(std::make_unique<UnwrapModifier>());
    for (const auto& mod : mods) {
        const auto out = mod->Apply(box);
        const auto n = counts(out);
        CHECK(out.materials == box.materials && n[0] > 0 && n[1] > 0 && n[2] > 0);
    }
    CHECK(counts(CatmullClarkModifier().Apply(box)) == (std::array<int, 3>{4, 8, 12}));
    auto edited = box;
    edited.FlipOrientation();
    edited.WeldCoincident();
    edited.DeleteFace(5);
    CHECK(edited.materials == box.materials && counts(edited) == (std::array<int, 3>{0, 2, 3}));

    // Bevelling a box whose six faces each use a small, separate patch of texture must not sample between patches.
    auto patches = HalfEdgeMesh::CreateBox();
    for (int f = 0; f < 6; ++f) {
        const glm::vec2 q[4] = {{0, 0}, {0.1f, 0}, {0.1f, 0.1f}, {0, 0.1f}};
        const auto hs = patches.GetFaceHalfEdges(f);
        for (int k = 0; k < 4; ++k) patches.half_edges[hs[k]].uv = q[k] + glm::vec2(0.15f * f, 0.3f);
    }
    const auto bevelled = BevelEdgeModifier().Apply(patches);
    for (int f = 0; f < int(bevelled.faces.size()); ++f) {
        float lo = 1, hi = 0;
        for (const auto& t : bevelled.GetFaceUVs(f)) { lo = std::min(lo, t.x); hi = std::max(hi, t.x); }
        CHECK(hi - lo < 0.1001f);
    }

    // New UVs would scramble a texture, so unwrapping refuses until the materials are removed.
    const glm::vec2 before = edited.half_edges[5].uv;
    CHECK(!UnwrapHarmonic(edited).ok && edited.half_edges[5].uv == before);
    edited.RemoveMaterials();
    CHECK(UnwrapHarmonic(edited).ok && !edited.materials);

    const auto glb = GLBBridge::Encode(box);
    for (size_t i = 0; i < glb.size(); ++i) for (int bit : {0, 6, 7}) {
        auto bad = glb;
        bad[i] ^= static_cast<uint8_t>(1 << bit);
        try {
            const auto m = GLBBridge::Decode(bad);
            CHECK(m.Validate().empty());
            if (m.materials) for (size_t k = 0; k < m.materials->materials.Size(); ++k) m.materials->BaseColorImage(k);
            GLBBridge::Encode(m);
        } catch (const std::runtime_error&) {}
    }
    const auto j = Json::Parse(R"({"a":[1,0.1,-3e-7,true,false,null,"q\"\n"],"b":{}})");
    CHECK(Json::Parse(j.Dump()).Dump() == j.Dump() && j["a"][1].Num() == Json::Parse(j.Dump())["a"][1].Num());
}

// A box and a bar hinged beside it: two joints under a root, one swinging, the box's face shared between them.
static HalfEdgeMesh RiggedModel() {
    auto rig = std::make_shared<Rig>();
    rig->nodes = Json::Parse(R"([{"name":"Root","children":[1,2]},{"name":"Left","translation":[-0.5,0,0]},{"name":"Right","translation":[0.5,0,0]}])");
    rig->parents = {-1, 0, 0};
    rig->roots = {0};
    for (int j = 1; j <= 2; ++j) rig->joints.push_back({j, glm::translate(glm::mat4(1.0f), {j == 1 ? 0.5f : -0.5f, 0, 0})});
    PackedAccessor time, turn;
    time.count = 3; time.type = "SCALAR";
    time.min = Json::Parse("[0]"); time.max = Json::Parse("[2]");
    turn.count = 3; turn.type = "VEC4"; turn.width = 4;
    ByteWriter a, b;
    for (float t : {0.0f, 1.0f, 2.0f}) a.Put(t);
    for (float angle : {0.0f, 1.0f, -0.5f}) for (float x : {0.0f, 0.0f, std::sin(angle / 2), std::cos(angle / 2)}) b.Put(x);
    time.bytes = a.bytes;
    turn.bytes = b.bytes;
    rig->data = {time, turn};
    rig->animations.push_back({"Swing", {{0, 1, "LINEAR"}}, {{0, 1, Rig::Path::Rotation}}});
    HalfEdgeMesh m = CatmullClarkModifier().Apply(HalfEdgeMesh::CreateBox(2.0f));
    m.rig = rig;
    for (auto& v : m.vertices) {
        const float right = std::clamp(0.5f + 0.5f * v.position.x, 0.0f, 1.0f);
        v.skin = {{0, 1, 0, 0}, {1.0f - right, right, 0.0f, 0.0f}};
    }
    return m;
}

static float Farthest(const HalfEdgeMesh& a, const HalfEdgeMesh& b) {  // largest distance from a vertex of a to the nearest of b
    float worst = 0.0f;
    for (const auto& v : a.vertices) {
        float best = 1e9f;
        for (const auto& w : b.vertices) best = std::min(best, glm::length(v.position - w.position));
        worst = std::max(worst, best);
    }
    return worst;
}

static void TestRig() {
    const auto m = RiggedModel();
    CHECK(Farthest(m.Posed(-1, 0), m) < 1e-6f && Farthest(m.Posed(0, 0), m) < 1e-6f);
    CHECK(Farthest(m.Posed(0, 1.0f), m) > 0.3f);
    CHECK_NEAR(m.rig->Duration(0), 2.0, 1e-6);

    // Saved and reopened, every moment of the animation is the same.
    const auto back = GLBBridge::Decode(GLBBridge::Encode(m));
    CHECK(back.rig && back.rig->joints.size() == 2 && back.rig->animations.size() == 1 && back.rig->animations[0].name == "Swing");
    CHECK(back.vertices.size() == m.vertices.size() && back.EulerCharacteristic() == 2);
    for (float t : {0.0f, 0.4f, 1.0f, 1.7f, 5.0f}) CHECK(Farthest(back.Posed(0, t), m.Posed(0, t)) < 1e-5f);

    // Moving, scaling or mirroring the model does the same to its animation.
    const glm::mat4 place = glm::scale(glm::rotate(glm::translate(glm::mat4(1.0f), {3, 1, -2}), 0.7f, {0, 1, 0}), {-2.0f, 2.0f, 2.0f});
    auto moved = m;
    moved.Transform(place);
    const auto moved_back = GLBBridge::Decode(GLBBridge::Encode(moved));
    for (float t : {0.0f, 0.6f, 1.5f}) {
        auto want = m.Posed(0, t);
        want.rig.reset();
        want.Transform(place);
        CHECK(Farthest(moved.Posed(0, t), want) < 1e-4f && Farthest(moved_back.Posed(0, t), want) < 1e-4f);
    }

    // Every modifier leaves all vertices attached, with weights that add up to one.
    std::vector<std::unique_ptr<MeshModifier>> mods;
    mods.push_back(std::make_unique<MirrorModifier>());
    mods.push_back(std::make_unique<BevelEdgeModifier>());
    mods.push_back(std::make_unique<CatmullClarkModifier>());
    mods.push_back(std::make_unique<FairModifier>());
    mods.push_back(std::make_unique<ExtrudeFaceModifier>());
    mods.push_back(std::make_unique<UnwrapModifier>());
    for (const auto& mod : mods) {
        const auto out = mod->Apply(m);
        CHECK(out.rig == m.rig);
        float worst = 0.0f;
        for (const auto& v : out.vertices) {
            float sum = 0.0f;
            for (float w : v.skin.weights) sum += w;
            worst = std::max(worst, std::abs(sum - 1.0f));
        }
        CHECK(worst < 1e-5f);
    }
    // Weights that vary linearly stay linear on new vertices.
    for (const auto& v : BevelEdgeModifier().Apply(HalfEdgeMesh(m)).vertices) {
        float right = 0.0f;
        for (int k = 0; k < 4; ++k) if (v.skin.joints[k] == 1) right += v.skin.weights[k];
        CHECK_NEAR(right, 0.5 + 0.5 * v.position.x, 0.02);
    }
    // Mirrored halves follow the joint on their own side.
    CHECK(m.rig->MirroredJoints(0) == (std::vector<uint16_t>{1, 0}) && m.rig->MirroredJoints(1) == (std::vector<uint16_t>{0, 1}));

    const auto glb = GLBBridge::Encode(m);
    for (size_t i = 0; i < glb.size(); i += (i < 2500 ? 1 : 13)) for (int bit : {0, 6, 7}) {
        auto bad = glb;
        bad[i] ^= static_cast<uint8_t>(1 << bit);
        try { const auto x = GLBBridge::Decode(bad); CHECK(x.Validate().empty()); x.Posed(0, 0.5f); GLBBridge::Encode(x); }
        catch (const std::runtime_error&) {}
    }
}

static void TestRebake() {
    // Six faces that share one gradient image, plus a normal map leaning towards +U.
    Image color{64, 64, {}}, bump{64, 64, {}};
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
        for (int c : {4 * x, 4 * y, 128, 255}) color.rgba.push_back(static_cast<uint8_t>(c));
        for (int c : {204, 128, 230, 255}) bump.rgba.push_back(static_cast<uint8_t>(c));
    }
    CHECK(DecodeImage(EncodePng(color)).rgba == color.rgba && DecodeImage({1, 2, 3}).Empty());
    auto set = std::make_shared<MaterialSet>();
    set->materials = Json::Parse(R"([{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}},"normalTexture":{"index":1,"scale":2}},{"name":"plain"}])");
    set->textures = Json::Parse(R"([{"source":0},{"source":1}])");
    set->images = Json::Parse(R"([{"mimeType":"image/png"},{"mimeType":"image/png"}])");
    set->image_bytes = {EncodePng(color), EncodePng(bump)};
    HalfEdgeMesh box = HalfEdgeMesh::CreateBox();
    box.materials = set;
    for (int f = 0; f < 6; ++f) {
        box.faces[f].material = f == 5 ? 1 : 0;
        const glm::vec2 q[4] = {{0.1f, 0.1f}, {0.9f, 0.1f}, {0.9f, 0.9f}, {0.1f, 0.9f}};
        const auto hs = box.GetFaceHalfEdges(f);
        for (int k = 0; k < 4; ++k) box.half_edges[hs[k]].uv = q[(k + f) % 4];
    }
    auto out = box;
    const auto r = UnwrapAndRebake(out, 512);
    CHECK(r.ok && r.flipped == 0 && r.texture_size == 512 && r.sharp > 0.99);
    CHECK(out.materials != box.materials && out.materials->images.Size() == 2);
    CHECK(out.materials->materials[0]["normalTexture"]["scale"].Num() == 2.0 && out.materials->materials[1]["name"].string == "plain");
    CHECK(GLBBridge::Decode(GLBBridge::Encode(out)).HasTextures());

    const auto pick = [](const MaterialSet& s, const char* slot, glm::vec2 uv) {
        const auto& info = std::string(slot) == "normal" ? s.materials[0]["normalTexture"] : s.materials[0]["pbrMetallicRoughness"]["baseColorTexture"];
        const Image img = DecodeImage(s.image_bytes[s.textures[info["index"].Index()]["source"].Index()]);
        detail::TextureUse use;
        use.image = &img;
        return use.Sample(use.Map(uv));
    };
    const auto lean = [&](const HalfEdgeMesh& m, const std::array<int32_t, 3>& t, const glm::dvec4& c) {  // normal map color -> direction in space
        std::array<glm::dvec3, 3> p;
        std::array<glm::dvec2, 3> u;
        for (int k = 0; k < 3; ++k) { p[k] = m.vertices[m.Origin(t[k])].position; u[k] = m.half_edges[t[k]].uv; }
        const glm::dvec3 n = m.faces[m.half_edges[t[0]].face].normal;
        const auto frame = detail::TangentFrame(p, u, n);
        return glm::normalize(frame[0] * (c.x / 127.5 - 1) + frame[1] * (c.y / 127.5 - 1) + n * (c.z / 127.5 - 1));
    };
    const auto tris = box.TriangleCorners();
    for (const auto& t : tris) {
        if (box.faces[box.half_edges[t[0]].face].material != 0) continue;
        glm::vec2 a(0.0f), b(0.0f);
        const float w[3] = {0.2f, 0.5f, 0.3f};
        for (int k = 0; k < 3; ++k) { a += w[k] * box.half_edges[t[k]].uv; b += w[k] * out.half_edges[t[k]].uv; }
        const auto d = glm::abs(pick(*box.materials, "color", a) - pick(*out.materials, "color", b));
        CHECK(std::max({d.x, d.y, d.z}) < 4.0);
        CHECK(glm::dot(lean(box, t, pick(*box.materials, "normal", a)), lean(out, t, pick(*out.materials, "normal", b))) > 0.999);
    }

    // An image that cannot be read leaves the model exactly as it was.
    auto broken = std::make_shared<MaterialSet>(*set);
    broken->image_bytes[1] = {1, 2, 3};
    auto same = box;
    same.materials = broken;
    CHECK(!UnwrapAndRebake(same).ok && same.materials == broken && same.half_edges[3].uv == box.half_edges[3].uv);
    auto plain = HalfEdgeMesh::CreateTorus();
    CHECK(UnwrapAndRebake(plain).ok && plain.HasUVs());

    // A very long tube squeezes one chart beyond float precision; the unwrap has to recover by itself.
    std::vector<glm::vec3> points;
    std::vector<std::vector<int32_t>> polygons = {{7, 6, 5, 4, 3, 2, 1, 0}};  // closed at one end, so it all hangs off the other rim
    for (int i = 0; i <= 200; ++i) for (int k = 0; k < 8; ++k) {
        const float t = 6.2831853f * k / 8;
        points.emplace_back(0.05f * std::cos(t), 0.05f * std::sin(t), 0.1f * i);
        if (i) polygons.push_back({(i - 1) * 8 + k, (i - 1) * 8 + (k + 1) % 8, i * 8 + (k + 1) % 8, i * 8 + k});
    }
    auto tube = HalfEdgeMesh::Build(points, polygons);
    CHECK(tube.faces.size() == 1601 && tube.BoundaryEdgeCount() == 8 && tube.EulerCharacteristic() == 1);
    const auto long_one = UnwrapHarmonic(tube);
    CHECK(long_one.ok && long_one.flipped == 0 && long_one.charts > 1);

    // Flat patches stay valid on every shape.
    for (auto [name, m] : Shapes()) {
        const auto p = UnwrapHarmonic(m, {true});
        CHECK(p.ok && p.flipped == 0 && m.Validate().empty());
    }
}

static void TestJsonAndServer() {
    const auto j = Json::Parse(R"( {"a":[1,-2.5e1,{"b":"x\"\\\u00e9\ud83d\ude00"}],"t":true,"n":null} )");
    CHECK(j["a"].Size() == 3 && j["a"][1].Num() == -25.0 && j["a"][2]["b"].string == "x\"\\\xc3\xa9\xf0\x9f\x98\x80");
    CHECK(!j["missing"]["deeper"][4]);
    for (const char* bad : {"", "{", "[1,]", "{\"a\" 1}", "nan", "\"\\x\"", "1 2"}) CHECK(Throws([&] { Json::Parse(bad); }));
    const std::string odd = "a \"b\" \\ $(id) `id` 'q'\n\x01";
    CHECK(Json::Parse(Json::Quote(odd)).string == odd);
    CHECK(BagServerClient::IsPlainHttpUrl(BagServerClient::kDefaultUrl) && BagServerClient::IsPlainHttpUrl("https://host.example/bag"));
    for (const char* bad : {"", "http://", "ftp://x", "http://x\" ; touch /tmp/x ; \"", "http://$(id)", "http://a b"}) {
        CHECK(!BagServerClient::IsPlainHttpUrl(bad));
    }
}

static void TestDocument() {
    ModifierStack uv;
    uv.modifiers.push_back(std::make_unique<BevelEdgeModifier>());
    uv.modifiers.push_back(std::make_unique<UnwrapModifier>());
    const auto unwrapped = uv.Evaluate(HalfEdgeMesh::CreateBox());
    for (const auto& t : unwrapped.TriangleCorners()) {
        const glm::vec2 p = unwrapped.half_edges[t[0]].uv, q = unwrapped.half_edges[t[1]].uv, r = unwrapped.half_edges[t[2]].uv;
        CHECK((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x) > 0.0f);
    }
    Document d;
    d.base = HalfEdgeMesh::CreateBox();
    History h(d);
    d.stack.modifiers.push_back(std::make_unique<CatmullClarkModifier>());
    h.Commit(d);
    d.stack.modifiers.push_back(std::make_unique<BevelEdgeModifier>());
    d.transform = glm::scale(glm::mat4(1.0f), glm::vec3(2.0f));
    h.Commit(d);
    const auto full = d.Evaluate();
    CHECK_NEAR(d.Baked().Volume(), 8.0 * full.Volume(), 1e-4);
    Document applied = d;
    applied.ApplyThrough(0);
    CHECK(applied.stack.modifiers.size() == 1 && applied.Evaluate().faces.size() == full.faces.size());
    CHECK(h.Undo(d) && d.stack.modifiers.size() == 1 && d.transform == glm::mat4(1.0f));
    CHECK(h.Undo(d) && d.stack.modifiers.empty() && !h.Undo(d));
    CHECK(h.Redo(d) && h.Redo(d) && d.stack.modifiers.size() == 2 && !h.Redo(d));
    static_cast<CatmullClarkModifier&>(*d.stack.modifiers[0]).levels = 4;  // history must not share modifiers
    h.Undo(d);
    CHECK(static_cast<CatmullClarkModifier&>(*d.stack.modifiers[0]).levels == 1);
}

static void TestPicking() {
    OrbitCamera cam;
    cam.yaw = cam.pitch = 0.0f;  // looking down -Z
    const auto box = HalfEdgeMesh::CreateBox(2.0f);
    const glm::mat4 v = cam.ViewMatrix(), p = cam.ProjMatrix(1.5f);
    const auto hit = PickFace(box, MakeRay({0.0f, 0.0f}, v, p, glm::mat4(1.0f)));
    CHECK(hit.face == 0);
    CHECK_NEAR(hit.position.z, 1.0, 1e-4);
    const Ray corner = MakeRay({0.3f, 0.5f}, v, p, glm::mat4(1.0f));
    CHECK(PickVertex(box, corner) == 2);
    CHECK(PickEdge(box, MakeRay({0.0f, 0.5f}, v, p, glm::mat4(1.0f))) == 2);
    CHECK(PickFace(box, MakeRay({0.95f, 0.95f}, v, p, glm::mat4(1.0f))).face == -1);
    CHECK(PickVertex(box, MakeRay({0.95f, 0.95f}, v, p, glm::mat4(1.0f))) == -1);
    CHECK(PickFace(box, MakeRay({0, 0}, v, p, glm::translate(glm::mat4(1.0f), glm::vec3(9, 0, 0)))).face == -1);
}

int main() {
    TestPrimitives();
    TestTopology();
    TestShadingNormals();
    TestCurvature();
    TestFairing();
    TestModifiers();
    TestSculpt();
    TestUnwrap();
    TestFiles();
    TestMaterials();
    TestRig();
    TestRebake();
    TestJsonAndServer();
    TestDocument();
    TestPicking();
    std::cout << g_checks - g_failures << " of " << g_checks << " checks passed\n";
    return g_failures ? 1 : 0;
}
