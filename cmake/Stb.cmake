# stb_image / stb_image_write (public domain or MIT, https://github.com/nothings/stb), pinned by commit and SHA-256:
# PNG / JPEG decoding for texture and model imports, PNG encoding for texture exports (src/edit/Import.cpp). The two
# headers' implementations build into the static library ou_stb; only the editor links it.
include(FetchContent)
FetchContent_Declare(ou_stb_src
  URL https://github.com/nothings/stb/archive/f58f558c120e9b32c217290b80bad1a0729fbb2c.tar.gz
  URL_HASH SHA256=be1a5dad9ac38f42ef8abf00bd7db776101661b77603f832fcc0bae843d82846
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(ou_stb_src)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/ou_stb.c
  "#define STB_IMAGE_IMPLEMENTATION\n#define STB_IMAGE_WRITE_IMPLEMENTATION\n#define STBI_ONLY_PNG\n#define STBI_ONLY_JPEG\n"
  "#include <stb_image.h>\n#include <stb_image_write.h>\n")
add_library(ou_stb STATIC ${CMAKE_CURRENT_BINARY_DIR}/ou_stb.c)
target_include_directories(ou_stb SYSTEM PUBLIC ${ou_stb_src_SOURCE_DIR})
