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
