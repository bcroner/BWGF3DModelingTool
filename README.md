# BWGF3DModelingTool

**Discrete Differential Geometry (DDG) 3D Mesh Sculpting, Laplacian Fairing, Harmonic UV Unwrapping & BriansDB (`.bdb`) Exporter**

`BWGF3DModelingTool` provides a lightweight C++20 DDG modeling and sculpting core designed to integrate with `BDECAD`, [BWGFGraphics](https://github.com), [BriansAssetGenerator](https://github.com), and [BriansDB](https://github.com).

## Build & Verify

```bash
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j
./bwgf_modeler_cli --self-test
```
