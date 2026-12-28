# BWGF3DModelingTool (`bcroner/BWGF3DModelingTool`)

A cross-platform **C++20** 3D polygonal modeling, non-destructive modifier stack, and symmetrical sculpting suite licensed under **GNU AGPL-3.0-or-later**. Engineered for direct interoperability with `bcroner/BWGFGraphics`, `bcroner/BriansGameEngine`, `bcroner/BriansAssetGenerator` (`bag-server`), and `bcroner/BriansDB` (`.bdb`).

---

## Architecture Overview

```mermaid
flowchart LR
    BAG["BriansAssetGenerator<br/>(bag-server HTTP)"] -->|".glb Import"| HEM["HalfEdgeMesh<br/>(Manifold B-Rep Kernel)"]
    HEM --> MOD["Non-Destructive Modifier Stack<br/>(Catmull-Clark, Extrude, Bevel, Mirror)"]
    HEM --> SCULPT["Symmetrical Sculpt Engine<br/>(Clay, Smooth, Inflate, Grab)"]
    MOD --> VP["Interactive 3D Viewport<br/>(GLFW + OpenGL + Dear ImGui + ImGuizmo)"]
    SCULPT --> VP
    MOD -->|".bdb (BDB1)"| BDB["BriansDB Storage"]
    MOD -->|".glb (glTF 2.0)"| BGE["BriansGameEngine / BWGFGraphics"]
```

---

## Key Capabilities

* **Manifold Half-Edge Kernel (`include/bwgf/half_edge_mesh.hpp`)**: Full twin-edge topology linking, per-face/per-vertex smooth normals, and GPU triangulation/wireframe buffer generation.
* **Interactive 3D Viewport & Gizmos (`include/bwgf/viewport.hpp`)**:
  * Orbit camera (`Middle-Drag` or `Alt + Left-Drag`, `Scroll` to zoom).
  * Raycast picking across **Object**, **Vertex**, **Edge**, and **Face** modes.
  * Live **ImGuizmo** `Translate (W)`, `Rotate (E)`, and `Scale (R)` manipulation.
* **Non-Destructive Modifier Stack (`include/bwgf/modifiers.hpp`)**:
  * **Catmull-Clark Subdivision** (up to 3 live levels)
  * **Extrude Face** (distance & inset controls)
  * **Bevel All Edges** (chamfer width control)
  * **Mirror** (X, Y, or Z plane with seam vertex welding)
* **Symmetrical Sculpting Engine (`include/bwgf/sculpt_brush.hpp`)**:
  * **Clay**, **Smooth**, **Inflate**, and **Grab** brushes with smoothstep spherical falloff and real-time **X / Y / Z** mirror symmetry.
* **Ecosystem I/O Bridges (`include/bwgf/io_bridges.hpp` & `include/bwgf/bag_client.hpp`)**:
  * Binary **`.bdb` (`BDB1`)** export/import for `BriansDB`.
  * **`.glb` (glTF 2.0 binary)** export/import for `BriansGameEngine`.
  * Direct **HTTP prompt generation** via `bag-server` (`POST /generate`).

---

## Build & Run

### Prerequisites
* **C++20 compiler** (Clang, GCC, or MSVC)
* **CMake 3.20+**
* **OpenGL** development libraries (on Ubuntu/Debian: `sudo apt install libgl1-mesa-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev`)

### Compile, Test & Launch
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/bwgf_modeler
```

---

## License

Copyright (C) 2026 Brian Croner (`bcroner`).  
Distributed under the **GNU Affero General Public License v3.0 or later (`AGPL-3.0-or-later`)**. See [`LICENSE`](LICENSE) for full terms.
