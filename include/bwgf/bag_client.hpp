#pragma once
// Client for the BriansAssetGenerator server (bag-server, http://127.0.0.1:8420 by default).
#include "bwgf/glb_bridge.hpp"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>

namespace bwgf {

class BagServerClient {
public:
    static constexpr const char* kDefaultUrl = "http://127.0.0.1:8420";

    // Blocks until the server finishes. The prompt travels in a file, never on the command line.
    static bool GenerateAndImport(const std::string& server_url, const std::string& prompt,
                                  const std::string& out_glb_path, HalfEdgeMesh& out_mesh, std::string& status) {
        namespace fs = std::filesystem;
        if (!IsPlainHttpUrl(server_url)) { status = "Server address must look like http://host:port"; return false; }
        std::error_code ec;
        const fs::path dir = fs::temp_directory_path(ec) / ("bwgf_bag_" + std::to_string(std::random_device{}()));
        if (ec || !fs::create_directory(dir, ec)) { status = "Cannot create a temporary folder"; return false; }
        struct Cleanup { fs::path p; ~Cleanup() { std::error_code e; fs::remove_all(p, e); } } cleanup{dir};
        const std::string req = (dir / "request.json").string(), rep = (dir / "reply.json").string();
        // Absolute, because the server resolves a relative path against its own folder.
        const std::string target = fs::absolute(out_glb_path, ec).string();
        const std::string body = "{\"prompt\":" + Json::Quote(prompt) + ",\"output_path\":" + Json::Quote(target) + "}";
        try { WriteFileBytes(req, {body.begin(), body.end()}); }
        catch (const std::exception& e) { status = e.what(); return false; }

        const std::string cmd = "curl -s --connect-timeout 5 --max-time 1800 -H \"Content-Type: application/json\""
                                " --data-binary \"@" + req + "\" -o \"" + rep + "\" \"" + server_url + "/generate\"";
        if (std::system(cmd.c_str()) != 0) {
            status = "Cannot reach bag-server at " + server_url + " (start it with: bag-server)";
            return false;
        }
        try {
            const auto bytes = ReadFileBytes(rep);
            const Json reply = Json::Parse({bytes.begin(), bytes.end()});
            if (!reply.Has("glb_path")) {
                status = "bag-server error: " + (reply["detail"].string.empty() ? "no model was returned" : reply["detail"].string);
                return false;
            }
            const std::string glb = reply["glb_path"].string;
            std::string error;
            if (!GLBBridge::ImportGLB(glb, out_mesh, &error)) { status = "bag-server replied, but: " + error; return false; }
            status = "Generated " + glb;
            const std::string& fallback = reply["fallback_reason"].string;  // sent by bag-server 0.3 and later
            if (!fallback.empty()) status += " with the simpler '" + reply["model_used"].string + "' method: " + fallback;
            return true;
        } catch (const std::exception& e) {
            status = std::string("Unexpected reply from bag-server: ") + e.what();
            return false;
        }
    }

    static bool IsPlainHttpUrl(const std::string& url) {
        const size_t skip = url.rfind("http://", 0) == 0 ? 7 : url.rfind("https://", 0) == 0 ? 8 : 0;
        if (!skip || url.size() == skip) return false;
        for (const char c : url.substr(skip)) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && std::string(".:/_-[]").find(c) == std::string::npos) return false;
        }
        return true;
    }
};

} // namespace bwgf
