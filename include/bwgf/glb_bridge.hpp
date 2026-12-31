#pragma once
// Binary glTF 2.0: positions, normals, UVs, materials, textures, skeletons and animation. Vertex colors
// and morph targets are not kept.
#include "bwgf/binary_io.hpp"
#include "bwgf/half_edge_mesh.hpp"
#include "bwgf/json.hpp"
#include <limits>
#include <locale>
#include <sstream>

namespace bwgf {

class GLBBridge {
public:
    static std::vector<uint8_t> Encode(const HalfEdgeMesh& mesh) {
        const auto rb = mesh.BuildRenderBuffers();
        if (rb.indices.empty()) throw std::runtime_error("mesh has no faces to export");
        const MaterialSet* mats = mesh.materials.get();
        const bool uvs = mesh.HasUVs() || mesh.HasTextures();
        const size_t nv = rb.positions.size();
        const int32_t nm = mats ? static_cast<int32_t>(mats->materials.Size()) : 0;
        glm::vec3 lo = rb.positions[0], hi = lo;
        for (const auto& p : rb.positions) { lo = glm::min(lo, p); hi = glm::max(hi, p); }

        ByteWriter bin;
        std::ostringstream views, accessors, prims;
        for (auto* o : {&views, &accessors, &prims}) {
            o->imbue(std::locale::classic());
            o->precision(std::numeric_limits<float>::max_digits10);
        }
        int view_count = 0, accessor_count = 0;
        size_t view_start = 0;
        auto end_view = [&](int target) {
            views << (view_count ? "," : "") << R"({"buffer":0,"byteOffset":)" << view_start << R"(,"byteLength":)"
                  << bin.bytes.size() - view_start;
            if (target) views << R"(,"target":)" << target;
            views << '}';
            while (bin.bytes.size() % 4) bin.bytes.push_back(0);
            view_start = bin.bytes.size();
            return view_count++;
        };
        auto accessor = [&](int view, int component, size_t count, const char* type) -> std::ostream& {
            accessors << (accessor_count++ ? "," : "") << R"({"bufferView":)" << view << R"(,"componentType":)" << component
                      << R"(,"count":)" << count << R"(,"type":")" << type << '"';
            return accessors;
        };
        for (const auto& p : rb.positions) for (int k = 0; k < 3; ++k) bin.Put(p[k]);
        accessor(end_view(34962), 5126, nv, "VEC3") << R"(,"min":[)" << lo.x << ',' << lo.y << ',' << lo.z << R"(],"max":[)"
                                                   << hi.x << ',' << hi.y << ',' << hi.z << "]}";
        for (const auto& n : rb.normals) for (int k = 0; k < 3; ++k) bin.Put(n[k]);
        accessor(end_view(34962), 5126, nv, "VEC3") << '}';
        if (uvs) {
            for (const auto& t : rb.uvs) { bin.Put(t.x); bin.Put(1.0f - t.y); }  // glTF's V axis points down
            accessor(end_view(34962), 5126, nv, "VEC2") << '}';
        }
        const Rig* rig = mesh.rig && !mesh.rig->joints.empty() ? mesh.rig.get() : nullptr;
        const int skin_accessor = accessor_count;
        if (rig) {
            std::vector<SkinWeights> skins;
            for (int32_t v : rb.source_vertex) {
                SkinWeights s = mesh.vertices[v].skin;
                if (!s.Any()) { s = {}; s.weights[0] = 1.0f; }  // unattached parts follow the first joint
                for (int k = 0; k < 4; ++k) if (s.weights[k] <= 0.0f) s.joints[k] = 0;
                skins.push_back(s);
            }
            for (const auto& s : skins) for (uint16_t j : s.joints) bin.Put(j);
            accessor(end_view(34962), 5123, nv, "VEC4") << '}';
            for (const auto& s : skins) for (float w : s.weights) bin.Put(w);
            accessor(end_view(34962), 5126, nv, "VEC4") << '}';
        }
        // One primitive per material in use, all sharing the vertex data.
        std::map<int32_t, std::vector<uint32_t>> groups;
        for (size_t t = 0; t < rb.triangle_material.size(); ++t) {
            const int32_t m = rb.triangle_material[t];
            auto& g = groups[m >= 0 && m < nm ? m : -1];
            g.insert(g.end(), rb.indices.begin() + static_cast<std::ptrdiff_t>(3 * t), rb.indices.begin() + static_cast<std::ptrdiff_t>(3 * t + 3));
        }
        for (const auto& [m, idx] : groups) {
            for (uint32_t i : idx) bin.Put(i);
            prims << (prims.tellp() > 0 ? "," : "") << R"({"attributes":{"POSITION":0,"NORMAL":1)" << (uvs ? R"(,"TEXCOORD_0":2)" : "");
            if (rig) prims << R"(,"JOINTS_0":)" << skin_accessor << R"(,"WEIGHTS_0":)" << skin_accessor + 1;
            prims << R"(},"indices":)" << accessor_count;
            if (m >= 0) prims << R"(,"material":)" << m;
            prims << '}';
            accessor(end_view(34963), 5125, idx.size(), "SCALAR") << '}';
        }
        std::string extra;
        if (nm) {
            extra += ",\"materials\":" + mats->materials.Dump();
            if (mats->textures.Size()) extra += ",\"textures\":" + mats->textures.Dump();
            if (mats->samplers.Size()) extra += ",\"samplers\":" + mats->samplers.Dump();
            if (mats->extensions_used.Size()) extra += ",\"extensionsUsed\":" + mats->extensions_used.Dump();
            Json images = mats->images;
            for (size_t i = 0; i < images.items.size(); ++i) {
                if (mats->image_bytes[i].empty()) continue;
                bin.bytes.insert(bin.bytes.end(), mats->image_bytes[i].begin(), mats->image_bytes[i].end());
                images.items[i].members["bufferView"] = Json::Number(end_view(0));
            }
            if (images.Size()) extra += ",\"images\":" + images.Dump();
        }
        std::string scene = R"("scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}])";
        if (rig) {
            Json nodes = rig->nodes;
            std::vector<int> top = rig->roots;
            if (top.size() != 1 || rig->root != glm::mat4(1.0f)) {  // joints need one common ancestor
                Json wrap;
                wrap.type = Json::Type::Object;
                wrap.members["name"] = Json::String("Model");
                wrap.members["children"].type = Json::Type::Array;
                for (int r : top) wrap.members["children"].items.push_back(Json::Number(r));
                if (rig->root != glm::mat4(1.0f)) {
                    auto& m = wrap.members["matrix"];
                    m.type = Json::Type::Array;
                    for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) m.items.push_back(Json::Number(rig->root[c][k]));
                }
                top = {static_cast<int>(nodes.Size())};
                nodes.items.push_back(wrap);
            }
            nodes.items.push_back(Json::Parse(R"({"name":"Mesh","mesh":0,"skin":0})"));
            scene = R"("scene":0,"scenes":[{"nodes":[)" + std::to_string(top[0]) + "," + std::to_string(nodes.Size() - 1) +
                    R"(]}],"nodes":)" + nodes.Dump();

            for (const auto& j : rig->joints) for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) bin.Put(k == 3 ? (c == 3 ? 1.0f : 0.0f) : j.inverse_bind[c][k]);
            extra += R"(,"skins":[{"inverseBindMatrices":)" + std::to_string(accessor_count) + R"(,"joints":[)";
            accessor(end_view(0), 5126, rig->joints.size(), "MAT4") << '}';
            for (size_t i = 0; i < rig->joints.size(); ++i) extra += (i ? "," : "") + std::to_string(rig->joints[i].node);
            extra += "]}]";

            const int first = accessor_count;
            for (const auto& d : rig->data) {
                bin.bytes.insert(bin.bytes.end(), d.bytes.begin(), d.bytes.end());
                auto& a = accessor(end_view(0), static_cast<int>(d.component), d.count, d.type.c_str());
                if (d.normalized) a << R"(,"normalized":true)";
                if (d.min) a << R"(,"min":)" << d.min.Dump();
                if (d.max) a << R"(,"max":)" << d.max.Dump();
                a << '}';
            }
            static constexpr const char* kPaths[] = {"translation", "rotation", "scale"};
            std::string anims;
            for (const auto& a : rig->animations) {
                std::string channels, samplers;
                for (const auto& c : a.channels) {
                    channels += (channels.empty() ? "" : ",") + (R"({"sampler":)" + std::to_string(c.sampler)) + R"(,"target":{"node":)" +
                                std::to_string(c.node) + R"(,"path":")" + kPaths[static_cast<int>(c.path)] + "\"}}";
                }
                for (const auto& s : a.samplers) {
                    samplers += (samplers.empty() ? "" : ",") + (R"({"input":)" + std::to_string(first + s.input)) + R"(,"output":)" +
                                std::to_string(first + s.output) + R"(,"interpolation":")" + s.interpolation + "\"}";
                }
                anims += (anims.empty() ? "" : ",") + ("{" + (a.name.empty() ? "" : "\"name\":" + Json::Quote(a.name) + ",")) + "\"channels\":[" +
                         channels + "],\"samplers\":[" + samplers + "]}";
            }
            if (!anims.empty()) extra += ",\"animations\":[" + anims + "]";
        }
        if (bin.bytes.size() > 0xF0000000u) throw std::runtime_error("mesh is too large for a GLB file");
        std::string json = R"({"asset":{"version":"2.0","generator":"BWGF3DModelingTool"},)" + scene +
                           R"(,"meshes":[{"primitives":[)" + prims.str() +
                           R"(]}],"buffers":[{"byteLength":)" + std::to_string(bin.bytes.size()) + R"(}],"bufferViews":[)" +
                           views.str() + R"(],"accessors":[)" + accessors.str() + "]" + extra + "}";
        while (json.size() % 4) json += ' ';

        ByteWriter w;
        w.Put(uint32_t{0x46546C67});
        w.Put(uint32_t{2});
        w.Put(static_cast<uint32_t>(12 + 8 + json.size() + 8 + bin.bytes.size()));
        w.Put(static_cast<uint32_t>(json.size()));
        w.Put(uint32_t{0x4E4F534A});
        w.bytes.insert(w.bytes.end(), json.begin(), json.end());
        w.Put(static_cast<uint32_t>(bin.bytes.size()));
        w.Put(uint32_t{0x004E4942});
        w.bytes.insert(w.bytes.end(), bin.bytes.begin(), bin.bytes.end());
        return w.bytes;
    }

    // Loads every triangle primitive in the scene, applies node transforms, and welds UV-seam vertices.
    // `notes`, if given, receives a sentence about anything in the file that is not kept.
    static HalfEdgeMesh Decode(const std::vector<uint8_t>& bytes, std::string* notes = nullptr) {
        ByteReader r(bytes);
        if (r.Get<uint32_t>() != 0x46546C67) throw std::runtime_error("not a GLB file");
        if (r.Get<uint32_t>() != 2) throw std::runtime_error("only glTF 2.0 is supported");
        r.Get<uint32_t>();
        std::string text;
        std::vector<uint8_t> bin;
        size_t at = 12;
        while (at + 8 <= bytes.size()) {
            uint32_t len = 0, type = 0;
            std::memcpy(&len, bytes.data() + at, 4);
            std::memcpy(&type, bytes.data() + at + 4, 4);
            at += 8;
            if (len > bytes.size() - at) throw std::runtime_error("file is truncated");
            const auto b = bytes.begin() + static_cast<std::ptrdiff_t>(at);
            if (type == 0x4E4F534A && text.empty()) text.assign(b, b + len);
            if (type == 0x004E4942 && bin.empty()) bin.assign(b, b + len);
            at += len;
        }
        const Json doc = Json::Parse(text);
        for (const auto& e : doc["extensionsRequired"].items) {
            if (e.string == "KHR_draco_mesh_compression" || e.string == "EXT_meshopt_compression" ||
                e.string == "KHR_mesh_quantization") throw std::runtime_error("unsupported glTF extension " + e.string);
        }
        HalfEdgeMesh mesh;
        mesh.materials = Materials(doc, bin);
        const auto& nodes = doc["nodes"];
        const auto& scene = doc["scenes"][doc["scene"].Index()];
        RigBuilder rig(doc, bin);
        if (scene["nodes"].Size()) for (const auto& n : scene["nodes"].items) Node(doc, bin, n.Index(), glm::mat4(1.0f), 0, mesh, rig);
        else if (!nodes.Size()) for (const auto& m : doc["meshes"].items) Mesh(doc, bin, m, glm::mat4(1.0f), mesh, {});
        mesh.rig = rig.Finish();
        if (notes) *notes = NotKept(doc);
        if (mesh.faces.empty()) throw std::runtime_error("no triangles found in GLB");
        mesh.WeldCoincident();
        return mesh;
    }

    static bool ExportGLB(const HalfEdgeMesh& mesh, const std::string& path, std::string* error = nullptr) {
        try { WriteFileBytes(path, Encode(mesh)); return true; }
        catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    }
    static bool ImportGLB(const std::string& path, HalfEdgeMesh& mesh, std::string* error = nullptr, std::string* notes = nullptr) {
        try { mesh = Decode(ReadFileBytes(path), notes); return true; }
        catch (const std::exception& e) { if (error) *error = e.what(); return false; }
    }

private:
    struct View { const uint8_t* data; size_t count, stride, component; bool normalized; };

    static View Accessor(const Json& doc, const std::vector<uint8_t>& bin, size_t i, const std::string& type) {
        const auto& a = doc["accessors"][i];
        if (!a || !a.Has("bufferView") || a.Has("sparse")) throw std::runtime_error("unsupported accessor in GLB");
        const auto& v = doc["bufferViews"][a["bufferView"].Index()];
        if (!v || v["buffer"].Index() != 0 || doc["buffers"][0].Has("uri")) throw std::runtime_error("GLB uses an external buffer");
        View out{};
        out.component = a["componentType"].Index();
        out.normalized = a["normalized"].number != 0.0;
        const size_t size = PackedAccessor::ComponentSize(out.component);
        if (!size) throw std::runtime_error("unsupported component type in GLB");
        if (a["type"].string != type) throw std::runtime_error("unexpected accessor type in GLB");
        out.count = a["count"].Index();
        const size_t elem = size * Width(type), off = v["byteOffset"].Index() + a["byteOffset"].Index();
        out.stride = v["byteStride"].Index(elem);
        if (out.stride < elem || off > bin.size() || (out.count && (bin.size() - off < elem ||
            (out.count - 1) > (bin.size() - off - elem) / out.stride))) throw std::runtime_error("GLB accessor runs past its data");
        out.data = bin.data() + off;
        return out;
    }

    static size_t Width(const std::string& type) {
        return type == "SCALAR" ? 1 : type == "VEC2" ? 2 : type == "VEC3" ? 3 : type == "VEC4" ? 4 : type == "MAT4" ? 16 : 0;
    }

    // Copies an accessor out whole. A null `type` accepts any supported one.
    static PackedAccessor Read(const Json& doc, const std::vector<uint8_t>& bin, size_t i, const char* type) {
        const auto& a = doc["accessors"][i];
        PackedAccessor out;
        out.type = type ? type : a["type"].string;
        out.width = Width(out.type);
        if (!out.width) throw std::runtime_error("unsupported accessor type in GLB");
        const View v = Accessor(doc, bin, i, out.type);
        out.component = v.component;
        out.count = v.count;
        out.normalized = v.normalized;
        out.min = a["min"];
        out.max = a["max"];
        const size_t elem = PackedAccessor::ComponentSize(v.component) * out.width;
        out.bytes.reserve(elem * v.count);
        for (size_t k = 0; k < v.count; ++k) out.bytes.insert(out.bytes.end(), v.data + k * v.stride, v.data + k * v.stride + elem);
        return out;
    }

    // Collects the skeleton while the scene is walked, turning every skin and every separately moving
    // part into joints of one shared rig.
    class RigBuilder {
    public:
        struct Placement { glm::mat4 placement{1.0f}; std::vector<uint16_t> joints; };

        RigBuilder(const Json& doc, const std::vector<uint8_t>& bin) : doc_(doc), bin_(bin) {
            if (!doc["skins"].Size() && !doc["animations"].Size()) return;
            rig_ = std::make_shared<Rig>();
            rig_->nodes = doc["nodes"];
            const size_t n = rig_->nodes.Size();
            rig_->parents.assign(n, -1);
            for (size_t i = 0; i < n; ++i) {
                for (const auto& c : rig_->nodes[i]["children"].items) {
                    if (c.Index() >= n || rig_->parents[c.Index()] >= 0 || c.Index() == i) throw std::runtime_error("bad node hierarchy in GLB");
                    rig_->parents[c.Index()] = static_cast<int>(i);
                }
            }
            for (size_t i = 0; i < n; ++i) {
                size_t steps = 0;
                for (int j = static_cast<int>(i); j >= 0; j = rig_->parents[j]) if (++steps > n) throw std::runtime_error("bad node hierarchy in GLB");
                if (rig_->parents[i] < 0) rig_->roots.push_back(static_cast<int>(i));
                for (const char* gone : {"mesh", "skin", "camera", "weights", "extensions"}) rig_->nodes.items[i].members.erase(gone);
            }
            rest_ = rig_->NodeMatrices();
        }

        bool Active() const { return rig_ != nullptr; }

        // A skin's vertices are placed where its first joint puts them, so the model opens in position.
        Placement Skin(size_t index) {
            const auto& skin = doc_["skins"][index];
            Placement out;
            std::vector<glm::mat4> inverse_bind(skin["joints"].Size(), glm::mat4(1.0f));
            if (skin.Has("inverseBindMatrices")) {
                const auto a = Read(doc_, bin_, skin["inverseBindMatrices"].Index(), "MAT4");
                if (a.component != 5126 || a.count < inverse_bind.size()) throw std::runtime_error("bad skin in GLB");
                for (size_t j = 0; j < inverse_bind.size(); ++j) for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) inverse_bind[j][c][k] = a.At(j, c * 4 + k);
            }
            glm::mat4 undo(1.0f);
            for (size_t j = 0; j < inverse_bind.size(); ++j) {
                const size_t node = skin["joints"][j].Index();
                if (node >= rest_.size()) throw std::runtime_error("bad skin in GLB");
                if (j == 0) {
                    const glm::mat4 g = rest_[node] * inverse_bind[0];
                    if (Invertible(g)) { out.placement = g; undo = glm::inverse(g); }
                }
                out.joints.push_back(AddJoint(static_cast<int>(node), inverse_bind[j] * undo));
            }
            if (out.joints.empty()) throw std::runtime_error("bad skin in GLB");
            return out;
        }

        // A mesh without a skin follows its own node.
        Placement Part(int node, const glm::mat4& world) {
            if (!Invertible(world)) return {glm::mat4(1.0f), {AddJoint(node, glm::mat4(1.0f))}};  // hidden at rest by a zero scale
            return {world, {AddJoint(node, glm::inverse(world))}};
        }

        RigPtr Finish() {
            if (!rig_ || rig_->joints.empty()) return nullptr;
            std::map<size_t, int> loaded;
            auto load = [&](const Json& index) {
                auto [it, fresh] = loaded.try_emplace(index.Index(), static_cast<int>(rig_->data.size()));
                if (fresh) rig_->data.push_back(Read(doc_, bin_, index.Index(), nullptr));
                return it->second;
            };
            for (const auto& a : doc_["animations"].items) {
                Rig::Animation out;
                out.name = a["name"].string;
                for (const auto& c : a["channels"].items) {
                    const std::string& path = c["target"]["path"].string;
                    if (!c["target"].Has("node") || (path != "translation" && path != "rotation" && path != "scale")) continue;
                    const auto& s = a["samplers"][c["sampler"].Index()];
                    if (!s || c["target"]["node"].Index() >= rest_.size()) throw std::runtime_error("bad animation in GLB");
                    Rig::Sampler sampler{load(s["input"]), load(s["output"]), s["interpolation"].string};
                    if (sampler.interpolation.empty()) sampler.interpolation = "LINEAR";
                    if (sampler.interpolation != "LINEAR" && sampler.interpolation != "STEP" && sampler.interpolation != "CUBICSPLINE") throw std::runtime_error("bad animation in GLB");
                    const auto &in = rig_->data[sampler.input], &val = rig_->data[sampler.output];
                    if (!in.count || in.width != 1 || in.component != 5126 || val.width != (path == "rotation" ? 4u : 3u) ||
                        val.count < in.count * (sampler.interpolation == "CUBICSPLINE" ? 3 : 1)) throw std::runtime_error("bad animation in GLB");
                    out.channels.push_back({static_cast<int>(out.samplers.size()), static_cast<int>(c["target"]["node"].Index()),
                                            path == "translation" ? Rig::Path::Translation : path == "rotation" ? Rig::Path::Rotation : Rig::Path::Scale});
                    out.samplers.push_back(std::move(sampler));
                }
                if (!out.channels.empty()) rig_->animations.push_back(std::move(out));
            }
            if (rig_->animations.empty() && !doc_["skins"].Size()) return nullptr;
            return rig_;
        }

    private:
        static bool Invertible(const glm::mat4& m) {
            const float d = glm::determinant(m);
            return std::isfinite(d) && std::abs(d) > 1e-30f;
        }

        // glTF allows a node only once per skin. The same node with a different bind gets a stand-in child.
        uint16_t AddJoint(int node, const glm::mat4& inverse_bind) {
            bool taken = false;
            for (size_t j = 0; j < rig_->joints.size(); ++j) {
                const auto& have = rig_->joints[j];
                if (stand_in_for_[j] != node) continue;
                float diff = 0.0f, size = 0.0f;
                for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) {
                    diff = std::max(diff, std::abs(have.inverse_bind[c][k] - inverse_bind[c][k]));
                    size = std::max(size, std::abs(inverse_bind[c][k]));
                }
                if (diff <= 1e-5f * size) return static_cast<uint16_t>(j);
                taken = true;
            }
            if (rig_->joints.size() >= 65535) throw std::runtime_error("GLB has too many joints");
            int used = node;
            if (taken) {
                used = static_cast<int>(rig_->nodes.Size());
                Json child;
                child.type = Json::Type::Object;
                child.members["name"] = Json::String(rig_->nodes[node]["name"].string + "_part" + std::to_string(used));
                rig_->nodes.items.push_back(child);
                rig_->parents.push_back(node);
                auto& kids = rig_->nodes.items[node].members["children"];
                kids.type = Json::Type::Array;
                kids.items.push_back(Json::Number(used));
            }
            rig_->joints.push_back({used, inverse_bind});
            stand_in_for_.push_back(node);
            return static_cast<uint16_t>(rig_->joints.size() - 1);
        }

        const Json& doc_;
        const std::vector<uint8_t>& bin_;
        std::shared_ptr<Rig> rig_;
        std::vector<glm::mat4> rest_;
        std::vector<int> stand_in_for_;
    };

    static void Node(const Json& doc, const std::vector<uint8_t>& bin, size_t i, const glm::mat4& parent, int depth,
                     HalfEdgeMesh& out, RigBuilder& rig) {
        if (depth > 64 || i >= doc["nodes"].Size()) throw std::runtime_error("bad node hierarchy in GLB");
        const auto& n = doc["nodes"][i];
        const glm::mat4 world = parent * Rig::LocalMatrix(n);
        if (n.Has("mesh")) {
            const auto& m = doc["meshes"][n["mesh"].Index()];
            if (n.Has("skin")) {
                const auto skin = rig.Skin(n["skin"].Index());
                Mesh(doc, bin, m, skin.placement, out, skin.joints);
            } else if (rig.Active()) {
                const auto part = rig.Part(static_cast<int>(i), world);
                Mesh(doc, bin, m, part.placement, out, part.joints);
            } else Mesh(doc, bin, m, world, out, {});
        }
        for (const auto& c : n["children"].items) Node(doc, bin, c.Index(), world, depth + 1, out, rig);
    }

    static std::string NotKept(const Json& doc) {
        bool colors = false, morphs = false, uv_sets = false;
        for (const auto& m : doc["meshes"].items) for (const auto& p : m["primitives"].items) {
            colors |= p["attributes"].Has("COLOR_0");
            uv_sets |= p["attributes"].Has("TEXCOORD_1");
            morphs |= p["targets"].Size() > 0;
        }
        std::string s;
        for (const auto& [on, name] : {std::pair{colors, "vertex colors"}, std::pair{morphs, "morph targets"}, std::pair{uv_sets, "extra UV sets"}}) {
            if (on) s += (s.empty() ? "" : ", ") + std::string(name);
        }
        return s.empty() ? s : "Not kept: " + s;
    }

    static MaterialSetPtr Materials(const Json& doc, const std::vector<uint8_t>& bin) {
        if (!doc["materials"].Size()) return nullptr;
        auto set = std::make_shared<MaterialSet>();
        set->materials = doc["materials"];
        for (auto& m : set->materials.items) DropOtherUvSets(m);
        set->textures = doc["textures"];
        set->samplers = doc["samplers"];
        set->images = doc["images"];
        for (auto& image : set->images.items) {
            std::vector<uint8_t> bytes;
            if (image.Has("bufferView")) {
                const auto& v = doc["bufferViews"][image["bufferView"].Index()];
                const size_t off = v["byteOffset"].Index(), len = v["byteLength"].Index();
                if (v["buffer"].Index() != 0 || off > bin.size() || len > bin.size() - off) throw std::runtime_error("GLB image runs past its data");
                bytes.assign(bin.begin() + static_cast<std::ptrdiff_t>(off), bin.begin() + static_cast<std::ptrdiff_t>(off + len));
                image.members.erase("bufferView");
            }
            set->image_bytes.push_back(std::move(bytes));
        }
        for (const auto& e : doc["extensionsUsed"].items) {
            if (e.string.find("_materials_") == std::string::npos && e.string.find("_texture_") == std::string::npos) continue;
            set->extensions_used.type = Json::Type::Array;
            set->extensions_used.items.push_back(e);
        }
        return set;
    }

    // Only the first UV set is kept, so a map that needs another one cannot be shown correctly.
    static void DropOtherUvSets(Json& j) {
        for (auto it = j.members.begin(); it != j.members.end();) {
            if (it->second.Has("index") && it->second["texCoord"].Num() != 0.0) it = j.members.erase(it);
            else DropOtherUvSets((it++)->second);
        }
        for (auto& i : j.items) DropOtherUvSets(i);
    }

    static void Mesh(const Json& doc, const std::vector<uint8_t>& bin, const Json& m, const glm::mat4& world, HalfEdgeMesh& out,
                     const std::vector<uint16_t>& joints) {
        const bool flip = glm::determinant(glm::mat3(world)) < 0.0f;
        for (const auto& prim : m["primitives"].items) {
            if (prim["mode"].Index(4) != 4 || !prim["attributes"].Has("POSITION")) continue;
            const auto pos = Accessor(doc, bin, prim["attributes"]["POSITION"].Index(), "VEC3");
            if (pos.component != 5126) throw std::runtime_error("GLB positions are not 32-bit floats");
            const int32_t base = static_cast<int32_t>(out.vertices.size());
            int32_t material = -1;
            if (prim.Has("material")) {
                if (prim["material"].Index() >= doc["materials"].Size()) throw std::runtime_error("GLB material is missing");
                material = static_cast<int32_t>(prim["material"].Index());
            }
            for (size_t i = 0; i < pos.count; ++i) {
                float p[3];
                std::memcpy(p, pos.data + i * pos.stride, 12);
                const glm::vec3 x(world * glm::vec4(p[0], p[1], p[2], 1.0f));
                if (!std::isfinite(x.x) || !std::isfinite(x.y) || !std::isfinite(x.z)) throw std::runtime_error("GLB vertex is not finite");
                out.AddVertex(x);
            }
            std::vector<glm::vec2> uv;
            if (prim["attributes"].Has("TEXCOORD_0")) {
                const auto t = Read(doc, bin, prim["attributes"]["TEXCOORD_0"].Index(), "VEC2");
                if (t.count == pos.count) for (size_t i = 0; i < t.count; ++i) uv.emplace_back(t.At(i, 0), 1.0f - t.At(i, 1));
            }
            if (joints.size() == 1) {
                for (size_t i = 0; i < pos.count; ++i) out.vertices[base + i].skin = {{joints[0], 0, 0, 0}, {1.0f, 0.0f, 0.0f, 0.0f}};
            }
            if (joints.size() > 1 || (joints.size() == 1 && prim["attributes"].Has("JOINTS_0"))) {
                std::vector<SkinWeights::Blend> blend(pos.count);
                for (int set = 0; prim["attributes"].Has("JOINTS_" + std::to_string(set)); ++set) {  // four joints per set
                    const auto jt = Read(doc, bin, prim["attributes"]["JOINTS_" + std::to_string(set)].Index(), "VEC4");
                    const auto wt = Read(doc, bin, prim["attributes"]["WEIGHTS_" + std::to_string(set)].Index(), "VEC4");
                    if (jt.count < pos.count || wt.count < pos.count || (jt.component != 5121 && jt.component != 5123)) throw std::runtime_error("bad skin in GLB");
                    for (size_t i = 0; i < pos.count; ++i) for (int k = 0; k < 4; ++k) {
                        const float w = wt.At(i, k);
                        if (!(w > 0.0f) || !std::isfinite(w)) continue;
                        const size_t j = static_cast<size_t>(jt.At(i, k));
                        if (j >= joints.size()) throw std::runtime_error("bad skin in GLB");
                        blend[i].Add(joints[j], w);
                    }
                }
                for (size_t i = 0; i < pos.count; ++i) out.vertices[base + i].skin = blend[i].Result();
            }
            View idx{};
            const bool indexed = prim.Has("indices");
            if (indexed) idx = Accessor(doc, bin, prim["indices"].Index(), "SCALAR");
            if (indexed && idx.component != 5121 && idx.component != 5123 && idx.component != 5125) throw std::runtime_error("GLB indices are not integers");
            const size_t n = indexed ? idx.count : pos.count;
            auto fetch = [&](size_t i) -> size_t {
                if (!indexed) return i;
                uint32_t v = 0;
                std::memcpy(&v, idx.data + i * idx.stride, idx.component == 5121 ? 1 : idx.component == 5123 ? 2 : 4);
                return v;
            };
            for (size_t i = 0; i + 2 < n; i += 3) {
                size_t t[3] = {fetch(i), fetch(i + 1), fetch(i + 2)};
                for (size_t v : t) if (v >= pos.count) throw std::runtime_error("GLB index is out of range");
                if (flip) std::swap(t[1], t[2]);
                std::vector<glm::vec2> c;
                if (!uv.empty()) c = {uv[t[0]], uv[t[1]], uv[t[2]]};
                out.AddPolygonFace({base + static_cast<int32_t>(t[0]), base + static_cast<int32_t>(t[1]),
                                    base + static_cast<int32_t>(t[2])}, c, material);
            }
        }
    }
};

} // namespace bwgf
