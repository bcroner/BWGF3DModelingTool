# CMake generated Testfile for 
# Source directory: /Users/briancroner/Documents/GitHub/BWGF3DModelingTool
# Build directory: /Users/briancroner/Documents/GitHub/BWGF3DModelingTool/build
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test([=[HalfEdgeManifoldTest]=] "/Users/briancroner/Documents/GitHub/BWGF3DModelingTool/build/test_mesh")
set_tests_properties([=[HalfEdgeManifoldTest]=] PROPERTIES  _BACKTRACE_TRIPLES "/Users/briancroner/Documents/GitHub/BWGF3DModelingTool/CMakeLists.txt;76;add_test;/Users/briancroner/Documents/GitHub/BWGF3DModelingTool/CMakeLists.txt;0;")
subdirs("_deps/glm-build")
subdirs("_deps/glfw-build")
subdirs("_deps/imguizmo-build")
