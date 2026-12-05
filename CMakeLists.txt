cmake_minimum_required(VERSION 3.16)
project(dizzy2d VERSION 1.0.0 LANGUAGES C)    # 1.0.0-alpha, see DZ_VERSION in dizzy2d.h

# dizzy2d builds one shared library, dizzy2d.dll / libdizzy2d.so / libdizzy2d.dylib,
# with glfw linked in. Its whole API is include/dizzy2d.h.
#
# Use it from another CMake project the way you would use box2d:
#
#   add_subdirectory(vendor/dizzy2d)
#   target_link_libraries(my_game PRIVATE dizzy2d::dizzy2d)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)    # dizzy2d.h stays free of dllexport

# glfw is linked into the library, so there is one file to ship
set(GLFW_LIBRARY_TYPE STATIC CACHE STRING "")
set(GLFW_BUILD_DOCS OFF CACHE BOOL "")
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "")
set(GLFW_BUILD_TESTS OFF CACHE BOOL "")
set(GLFW_INSTALL OFF CACHE BOOL "")
add_subdirectory(vendor/glfw EXCLUDE_FROM_ALL)

add_library(dizzy2d SHARED
    src/window.c
    src/renderer.c
    src/interaction.c
    src/parallel.c
    src/transform.c
    src/node.c
    src/container.c
    src/sprite.c
    src/mesh.c
    src/label.c
    src/font.c
    src/texture.c
)
add_library(dizzy2d::dizzy2d ALIAS dizzy2d)
target_include_directories(dizzy2d PUBLIC include PRIVATE vendor)
target_link_libraries(dizzy2d PRIVATE glfw)
if(UNIX)
    target_link_libraries(dizzy2d PRIVATE m pthread)
endif()

# Install rules only when dizzy2d is built on its own (the Rust crate builds it that way)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    install(TARGETS dizzy2d RUNTIME DESTINATION bin LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)
    install(FILES include/dizzy2d.h DESTINATION include)
endif()
