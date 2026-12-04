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

# VU1 microprogram (src/vu1_draw.vsm), assembled with dvp-as of the PS2SDK
# toolchain; without it the VU1 path is left out (the EE draws everything)
find_program(DVP_AS dvp-as HINTS "$ENV{PS2DEV}/dvp/bin")
if (DVP_AS)
    set(PS2GL_VU1_OBJECT "${CMAKE_CURRENT_BINARY_DIR}/vu1_draw.o")
    add_custom_command(
        OUTPUT "${PS2GL_VU1_OBJECT}"
        COMMAND "${DVP_AS}" "${CMAKE_CURRENT_SOURCE_DIR}/src/vu1_draw.vsm"
                -o "${PS2GL_VU1_OBJECT}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/vu1_draw.vsm"
        VERBATIM)
    set_source_files_properties("${PS2GL_VU1_OBJECT}"
        PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(ps2gl PRIVATE "${PS2GL_VU1_OBJECT}")
    target_compile_definitions(ps2gl PRIVATE PS2GL_VU1=1)
else ()
    message(WARNING "dvp-as not found: ps2gl is built without the VU1 path")
endif ()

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
