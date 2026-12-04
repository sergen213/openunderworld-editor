# ImGuizmo (MIT, https://github.com/CedricGuillemet/ImGuizmo), pinned by commit and SHA-256: the viewport's translate /
# rotate / scale gizmo (ImGuizmo.cpp only) as the static library ou_imguizmo on ou_imgui. Only the editor links it.
include(FetchContent)
FetchContent_Declare(ou_imguizmo_src
  URL https://github.com/CedricGuillemet/ImGuizmo/archive/5b473bc30438dc128520b90b688745bca85c4a91.tar.gz
  URL_HASH SHA256=a266af89749e7098a5c54c93da2ef03631963bf1f6bd5cb4433e39f5dd0fd17c
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  # Its own CMakeLists.txt (target imguizmo) wants a system imgui.h; only ImGuizmo.cpp is built, below.
  SOURCE_SUBDIR no-cmake)
FetchContent_MakeAvailable(ou_imguizmo_src)
add_library(ou_imguizmo STATIC ${ou_imguizmo_src_SOURCE_DIR}/src/ImGuizmo.cpp)
target_include_directories(ou_imguizmo SYSTEM PUBLIC ${ou_imguizmo_src_SOURCE_DIR}/src)
target_link_libraries(ou_imguizmo PUBLIC ou_imgui)
