# Dear ImGui (MIT, https://github.com/ocornut/imgui), docking branch, pinned by tag and SHA-256: core, imgui_stdlib and the
# SDL3 / Vulkan / OpenGL 3 backends as the static library ou_imgui. Only the editor links it; the game never does.
include(FetchContent)
FetchContent_Declare(ou_imgui_src
  URL https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1-docking.tar.gz
  URL_HASH SHA256=055a0b9023905e7ad9c0852706a7b19ca4cc8a34e56f4b25732edb9d8efda961
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(ou_imgui_src)
set(_im ${ou_imgui_src_SOURCE_DIR})

find_package(SDL3 REQUIRED CONFIG)
find_package(Vulkan REQUIRED)
add_library(ou_imgui STATIC
  ${_im}/imgui.cpp ${_im}/imgui_draw.cpp ${_im}/imgui_tables.cpp ${_im}/imgui_widgets.cpp
  ${_im}/misc/cpp/imgui_stdlib.cpp
  ${_im}/backends/imgui_impl_sdl3.cpp ${_im}/backends/imgui_impl_vulkan.cpp ${_im}/backends/imgui_impl_opengl3.cpp)
target_include_directories(ou_imgui SYSTEM PUBLIC ${_im} ${_im}/backends ${_im}/misc/cpp)
# The system Vulkan loader with its prototypes, as the engine's renderer uses it (no VK_NO_PROTOTYPES, no volk).
# imgui_impl_opengl3 loads GL through its bundled loader (imgui_impl_opengl3_loader.h) in the context the engine made.
target_link_libraries(ou_imgui PUBLIC SDL3::SDL3 Vulkan::Vulkan ${CMAKE_DL_LIBS})
target_compile_definitions(ou_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
