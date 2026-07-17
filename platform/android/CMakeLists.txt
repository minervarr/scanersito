# scanersito Android client — native build entry (reached via
# platform/android/app/build.gradle -> externalNativeBuild.cmake.path).
#
# Composes three things into one NativeActivity shared library:
#   * vk_canvas engine core (framework/vk_canvas submodule) + its shaders
#   * scanersito business core + LAN client (core/, net/, vendored sqlite3)
#   * our app host in android/src/ (adapted from the engine's android demo,
#     per the Hybrid Strategy: platform seam impls are reused from the
#     submodule, the app layer is ours)
cmake_minimum_required(VERSION 3.22.1)
project(scanersito_android CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(REPO_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(VK_CANVAS ${REPO_ROOT}/framework/vk_canvas)

# ---- engine ------------------------------------------------------------------
add_subdirectory(${VK_CANVAS}/core ${CMAKE_BINARY_DIR}/vk_canvas_core)

# Slang -> SPIR-V into the Gradle module's assets/ so AGP packs them in the
# APK. Same two-call split as the engine's own android build: shaders shared
# with the font engine come from ITS shaders_src (single source of truth).
include(${VK_CANVAS}/cmake/VceShaders.cmake)
vce_compile_slang(compile_shared_shaders
    ${CMAKE_CURRENT_SOURCE_DIR}/app/src/main/assets/shaders
    ${VK_CANVAS}/first_party/vulkan_font_engine/shaders_src
    composite_vert
    composite_frag
    tiling
    coverage
    msdf_vert    # we call Renderer::initMsdf — consumers must compile these
    msdf_frag    # two themselves (engine demo doesn't; see engine CLAUDE.md)
)
vce_compile_slang(compile_shaders
    ${CMAKE_CURRENT_SOURCE_DIR}/app/src/main/assets/shaders
    ${VK_CANVAS}/shaders_src
    overlay_vert
    overlay_frag
    image_vert
    image_frag
    shape_vert
    shape_frag
)

# ---- scanersito business core + LAN client + scanner --------------------------
add_subdirectory(${REPO_ROOT}/third_party/sqlite3 ${CMAKE_BINARY_DIR}/sqlite3)
add_subdirectory(${REPO_ROOT}/core               ${CMAKE_BINARY_DIR}/scanersito_core)
add_subdirectory(${REPO_ROOT}/net                ${CMAKE_BINARY_DIR}/scanersito_net)
# libusb builds for Android out of the box (usbfs backend, no enumeration —
# devices arrive as fds from the USB host service, see src/usb_host.cc).
add_subdirectory(${REPO_ROOT}/third_party/libusb ${CMAKE_BINARY_DIR}/libusb)
add_subdirectory(${REPO_ROOT}/scanner            ${CMAKE_BINARY_DIR}/scanersito_scanner)

# ---- the app -----------------------------------------------------------------
set(NATIVE_APP_GLUE ${ANDROID_NDK}/sources/android/native_app_glue)

add_library(scanersito SHARED
    src/main.cc
    src/app.cc
    src/usb_host.cc                                    # JNI -> UsbManager fd bridge
    ${VK_CANVAS}/platform/android/android_platform.cc  # engine's platform.hh seams
    ${NATIVE_APP_GLUE}/android_native_app_glue.c
)

add_dependencies(scanersito compile_shared_shaders compile_shaders)

target_include_directories(scanersito PRIVATE
    ${NATIVE_APP_GLUE}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${VK_CANVAS}/platform/android
    ${REPO_ROOT}/gui/src   # theme.hh — the shared "papel y tinta" identity
)

target_compile_options(scanersito PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-std=c++17>
    -O2
)

target_link_libraries(scanersito
    vk_canvas_core
    scanersito_core
    scanersito_net
    scanersito_scanner
    android
    log
    vulkan
)

# Keep the glue's NativeActivity entry point alive against linker GC.
target_link_options(scanersito PRIVATE -u ANativeActivity_onCreate)
