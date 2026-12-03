cmake_minimum_required(VERSION 3.16)

project(ps2gl C)

add_library(ps2gl
    STATIC
    src/matrix.c
    src/context.c
    src/clear.c
    src/viewport.c
    src/draw.c
    src/color.c
    src/vertex.c
    src/common.c
    src/texture.c
    src/framebuffer.c
    src/ps2ext.c
    src/render.c)

target_include_directories(ps2gl PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

# PS2GL_HOT functions are emitted in source order: the 2D path (glEnd, sprites)
# stays next to the raylib/caller hot code in the instruction cache
target_compile_options(ps2gl PRIVATE -fno-toplevel-reorder)

target_link_libraries(ps2gl PRIVATE
    m
    math3d
    gskit
    gskit_toolkit
    -ldebug)  # ps2_screenshot (glReadPixels)

install(
    TARGETS ps2gl
    ARCHIVE DESTINATION lib)

install(
    DIRECTORY include/
    DESTINATION include)

option(PS2GL_BUILD_SAMPLE "Build the sample against the in-tree library" OFF)
if (PS2GL_BUILD_SAMPLE)
    add_subdirectory(sample)
endif ()
