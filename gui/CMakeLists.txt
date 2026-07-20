# gui/ — the desktop dual-display client (Phase 3). Windows-only for now.
#
# First deliverable: two_window_spike — the architecture proof that one
# process can drive TWO OS windows with TWO engine Renderers (salesman +
# client display). The real GUI grows from this.

add_subdirectory(${CMAKE_SOURCE_DIR}/framework/vk_canvas/core
                 ${CMAKE_BINARY_DIR}/vk_canvas_core)

# Shaders next to the exe: FileAssetReader reads <exe dir>/assets/.
# Same split as every consumer: shared shaders come from the font engine's
# shaders_src (msdf_vert/frag included — we will call initMsdf eventually).
include(${CMAKE_SOURCE_DIR}/framework/vk_canvas/cmake/VceShaders.cmake)
vce_compile_slang(gui_shared_shaders
    ${CMAKE_CURRENT_BINARY_DIR}/assets/shaders
    ${CMAKE_SOURCE_DIR}/framework/vk_canvas/first_party/vulkan_font_engine/shaders_src
    composite_vert
    composite_frag
    tiling
    coverage
    msdf_vert
    msdf_frag
)
vce_compile_slang(gui_shaders
    ${CMAKE_CURRENT_BINARY_DIR}/assets/shaders
    ${CMAKE_SOURCE_DIR}/framework/vk_canvas/shaders_src
    overlay_vert
    overlay_frag
    image_vert
    image_frag
    shape_vert
    shape_frag
)

# Dev tooling only: the dual-renderer regression check. Not part of a
# Release build — rerun it (Debug) after engine submodule updates.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_executable(two_window_spike
        spike/two_window_spike.cc
        ${CMAKE_SOURCE_DIR}/framework/vk_canvas/platform/windows/win32_platform.cc
    )
    add_dependencies(two_window_spike gui_shared_shaders gui_shaders)

    set_target_properties(two_window_spike PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

    target_include_directories(two_window_spike PRIVATE
        ${CMAKE_SOURCE_DIR}/framework/vk_canvas/platform/windows)

    target_link_libraries(two_window_spike vk_canvas_core user32)
    if(MSVC)
        target_compile_options(two_window_spike PRIVATE /utf-8)
    endif()
endif()

# ---- the real dual-display sale point --------------------------------------
add_executable(scanersito_gui
    src/gui_main.cc
    src/views.cc
    src/sale_controller.cc
    src/intake_controller.cc
    ${CMAKE_SOURCE_DIR}/framework/vk_canvas/platform/windows/win32_platform.cc
    ${CMAKE_SOURCE_DIR}/cli/src/os/paths.cpp   # shared desktop data-dir logic
)
add_dependencies(scanersito_gui gui_shared_shaders gui_shaders)

set_target_properties(scanersito_gui PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

target_include_directories(scanersito_gui PRIVATE
    ${CMAKE_SOURCE_DIR}/framework/vk_canvas/platform/windows)

target_link_libraries(scanersito_gui
    vk_canvas_core
    scanersito_core
    scanersito_net
    scanersito_scanner
    user32
)
if(MSVC)
    target_compile_options(scanersito_gui PRIVATE /utf-8)
endif()

# Fonts next to the exe (FileAssetReader reads <exe>/assets/), like shaders.
add_custom_command(TARGET scanersito_gui POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory
        ${CMAKE_CURRENT_BINARY_DIR}/assets/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/assets/fonts/newcomputermodern/NewCM10-Book.otf
        ${CMAKE_SOURCE_DIR}/assets/fonts/newcomputermodern/NewCM10-Bold.otf
        ${CMAKE_SOURCE_DIR}/assets/fonts/newcomputermodern/NewCM10-BookItalic.otf
        ${CMAKE_CURRENT_BINARY_DIR}/assets/fonts/
)
