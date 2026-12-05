# dizzy2d

Version **1.0.0-alpha**

A tiny 2D scene graph renderer in C11 on OpenGL 3.3 and GLFW. One shared library, one header
(`include/dizzy2d.h`), runs on Windows, macOS and Linux. It is meant for both games and apps.

```text
stage
└─ container     the only node with children; masks them (rect or mesh) and takes pointer input
   ├─ sprite     textured quad (no texture: a solid quad coloured by tint)
   ├─ mesh       textured triangles
   └─ label      text
```

Every node has position, scale, skew, rotation, alpha, visibility, tint and blend mode
(normal, add, multiply). Textures and colours are premultiplied. The library also owns the
window, the main loop, input events, fonts, cursors and the clipboard.

## Build on its own

```sh
cmake -S . -B build
cmake --build build --config Release
```

This builds `dizzy2d.dll` / `libdizzy2d.so` / `libdizzy2d.dylib`. glfw is linked in, so that
one file is all there is to ship.

## Use it from a project

Copy the code into your project's `vendor/dizzy2d`, the same way as box2d.

From CMake:

```cmake
add_subdirectory(vendor/dizzy2d)
target_link_libraries(my_game PRIVATE dizzy2d::dizzy2d)
```

From Rust: build it with CMake in a `build.rs` (Windows, Linux) and link `dylib=dizzy2d`.
The `dizzy-gl` crate in [dizzy-canvas](https://github.com/salazkin/dizzy-canvas) is a working
wrapper, including a CMake-free macOS build.

## Version

`DZ_VERSION` in `dizzy2d.h` holds the version string, `DZ_VERSION_MAJOR`, `DZ_VERSION_MINOR` and
`DZ_VERSION_PATCH` its numbers. Releases are tagged `v<version>`, e.g. `v1.0.0-alpha`.

## Layout

```text
include/dizzy2d.h   the whole API
src/                the library
vendor/             glfw, glad, stb_image, stb_truetype
```
