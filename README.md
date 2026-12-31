# BWGF3DModelingTool

A 3D modeling and sculpting tool built on discrete differential geometry (DDG). It has an interactive window, a scriptable command line, and a header-only C++20 core. It reads and writes the same BriansDB `.bdb` manifolds as [BDECAD](https://github.com/bcroner/BDECAD), [BWGFGraphics](https://github.com/bcroner/BWGFGraphics) and [BriansAssetGenerator](https://github.com/bcroner/BriansAssetGenerator).

![A sphere with two mirrored horns, shaded by mean curvature](docs/modeler.png)

## Build

Needs CMake 3.20+, a C++20 compiler and git. Other dependencies download on the first build. On Ubuntu, first run `sudo apt install xorg-dev libgl-dev`.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

On Windows, use Visual Studio 2022 or its Build Tools, and add `--config Release` to the build line and `-C Release` to the test line. The programs land in `build\Release`. Every CI run also attaches ready-to-run Windows programs for PCs (`windows-latest`) and ARM (`windows-11-arm`, including Parallels on a Mac).

Add `-DBWGF_BUILD_GUI=OFF` to build only the command line and core. If you have a `build` folder from an earlier version, delete it first.

## The modeler

```bash
./build/bwgf_modeler [model.bdb | model.glb | model.obj]
```

- **Model**: six starting shapes; move, rotate and scale the object, a vertex, an edge or a face; extrude, inset and delete faces.
- **Modifiers**: mirror, bevel, Catmull-Clark subdivision, fairing, extrude and UV unwrap, in a stack you can reorder, switch off or apply.
- **Sculpt**: clay, smooth, inflate, grab, flatten and pinch brushes, with X/Y/Z symmetry.
- **Animation**: play the animations in a `.glb`.
- **DDG**: implicit cotangent fairing, harmonic UV unwrapping, and mean or Gaussian curvature shading.
- **Generate**: text to 3D through a running BriansAssetGenerator `bag-server`.

| Input | Action |
|---|---|
| Right-drag, or Alt + left-drag | Orbit |
| Middle-drag, or Shift + right-drag | Pan |
| Scroll | Zoom |
| F | Frame the model |
| 1 2 3 4 | Select object, vertex, edge, face |
| W E R | Move, rotate, scale handle |
| X / Delete | Extrude / delete the selected face |
| B | Sculpt mode; hold Ctrl to carve, Shift to smooth |
| Ctrl+Z, Ctrl+Shift+Z, Ctrl+S | Undo, redo, save |

On a Mac, use Cmd in place of Ctrl.

## The command line

Steps run in the order given:

```bash
./build/bwgf_modeler_cli --shape box --bevel 0.2 --subdivide 2 --unwrap -o part.bdb -o part.glb
./build/bwgf_modeler_cli scan.obj --fair 5 --info -o smooth.bdb
./build/bwgf_modeler_cli --import-bdb crystal.bdb
./build/bwgf_modeler_cli --help
```

## Use the core in another project

```cmake
set(BWGF_BUILD_GUI OFF)
add_subdirectory(BWGF3DModelingTool)
target_link_libraries(your_target PRIVATE bwgf_model_core)
```

```cpp
#include "bwgf/io_bridges.hpp"
#include "bwgf/modifiers.hpp"

bwgf::HalfEdgeMesh mesh = bwgf::HalfEdgeMesh::CreateBox();
mesh = bwgf::BevelEdgeModifier().Apply(mesh);
bwgf::UnwrapHarmonic(mesh);
bwgf::SaveMesh(mesh, "part.bdb");
```

## File formats

| Format | Kept | Not kept |
|---|---|---|
| `.bdb` (BDB1, type `0x0044`) | Polygons, per-corner UVs, atomic numbers | Materials, animation |
| `.glb` | Triangles, normals, UVs, materials, textures, skeletons, animation | Vertex colors, morph targets, extra UV sets |
| `.obj` | Polygons, per-corner UVs | Materials, groups |

The byte layout of BDB1 is documented in [`include/bwgf/bdb_bridge.hpp`](include/bwgf/bdb_bridge.hpp). This tool adds two optional sections, for corner UVs and polygons, after the data the other projects read, so their loaders ignore them.

GLB materials and image files are kept exactly as loaded, through every modifier and sculpt stroke. The window shows base color; other maps are saved but not drawn.

Skeletons and animations are kept too. New vertices blend the bones of the ones around them, and moving, scaling or mirroring the model does the same to its animation. Choose an animation under "Animation" to preview it; choose "None" to edit. On export, everything animated becomes one mesh with one skin, using up to four bones per vertex.

Unwrapping a textured model repaints every texture onto the new layout, normal maps included. The surface is split into nearly flat patches so that textures stay sharp. The new images are larger, so the file grows.

## Limits

- Repainting resamples the images, so fine detail softens slightly. The tool reports how much of the surface keeps at least half its detail. It needs PNG or JPEG textures stored inside the file.
- Unwrapping an untextured model favours few seams over even scale: long, thin parts come out small in the UV layout.
- Bevel works on every edge at once.
- Sculpting does not add detail by itself. Use "Subdivide base mesh" first.

## License

See [LICENSE](LICENSE).
