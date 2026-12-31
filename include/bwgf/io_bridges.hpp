#pragma once
#include "bwgf/bdb_bridge.hpp"
#include "bwgf/glb_bridge.hpp"
#include "bwgf/obj_bridge.hpp"
#include <cctype>

namespace bwgf {

inline std::string LowerExtension(const std::string& path) {
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    std::string e = path.substr(dot + 1);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

// Chooses the format from the file extension: .bdb, .glb or .obj.
inline bool LoadMesh(const std::string& path, HalfEdgeMesh& mesh, std::string* error = nullptr, std::string* notes = nullptr) {
    if (notes) notes->clear();
    const auto e = LowerExtension(path);
    if (e == "bdb") return BriansDBBridge::ImportBDB(path, mesh, error);
    if (e == "glb") return GLBBridge::ImportGLB(path, mesh, error, notes);
    if (e == "obj") return OBJBridge::ImportOBJ(path, mesh, error);
    if (error) *error = "unknown file type '" + path + "' (use .bdb, .glb or .obj)";
    return false;
}

inline bool SaveMesh(const HalfEdgeMesh& mesh, const std::string& path, std::string* error = nullptr) {
    const auto e = LowerExtension(path);
    if (e == "bdb") return BriansDBBridge::ExportBDB(mesh, path, error);
    if (e == "glb") return GLBBridge::ExportGLB(mesh, path, error);
    if (e == "obj") return OBJBridge::ExportOBJ(mesh, path, error);
    if (error) *error = "unknown file type '" + path + "' (use .bdb, .glb or .obj)";
    return false;
}

} // namespace bwgf
