#pragma once
#include "bwgf/glb_bridge.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

namespace bwgf {

class BagServerClient {
public:
    static bool GenerateAndImport(const std::string& server_url,
                                  const std::string& prompt,
                                  const std::string& out_glb_path,
                                  HalfEdgeMesh& out_mesh,
                                  std::string& status_out) {
        std::string safe_prompt = prompt;
        for (char& c : safe_prompt) {
            if (c == '"' || c == '\\' || c == '\'' || c == '`' || c == '$') c = ' ';
        }

        std::string resp_file = ".bag_response.json";
        std::string cmd = "curl -s -X POST \"" + server_url + "/generate\" "
                          "-H \"Content-Type: application/json\" "
                          "-d '{\"prompt\":\"" + safe_prompt + "\",\"export_format\":\"glb\",\"output_path\":\"" + out_glb_path + "\"}' "
                          "-o " + resp_file;

        int rc = std::system(cmd.c_str());
        if (rc != 0) {
            status_out = "Error: curl failed to reach bag-server at " + server_url;
            return false;
        }

        std::ifstream in(resp_file);
        std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        std::remove(resp_file.c_str());

        // Check if server returned a custom glb_path in JSON, otherwise use out_glb_path
        std::string resolved_glb = out_glb_path;
        size_t key_pos = body.find("\"glb_path\"");
        if (key_pos != std::string::npos) {
            size_t q1 = body.find('"', key_pos + 10);
            size_t q2 = (q1 != std::string::npos) ? body.find('"', q1 + 1) : std::string::npos;
            if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
                resolved_glb = body.substr(q1 + 1, q2 - q1 - 1);
            }
        }

        if (GLBBridge::ImportGLB(resolved_glb, out_mesh)) {
            status_out = "Generated & imported from bag-server: " + resolved_glb;
            return true;
        }

        status_out = "bag-server responded, but could not load GLB at: " + resolved_glb;
        return false;
    }
};

} // namespace bwgf
