# Pinned, portable ZIP reader for local packages and image fixups.
include_guard(GLOBAL)
include(FetchContent)
function(studio_pack_dependencies)
  set(BUILD_EXAMPLES OFF)
  set(BUILD_TESTS OFF)
  set(INSTALL_PROJECT OFF)
  FetchContent_Declare(pack_miniz
    URL https://codeload.github.com/richgel999/miniz/tar.gz/refs/tags/3.1.2
    URL_HASH SHA256=98468f8924934b723276680f85238b6c78bf1f8b49b4459cc9b7214a20e2e9fb
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(pack_miniz)
  if(STUDIO_SDL3)
    install(FILES "${pack_miniz_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME miniz-LICENSE.txt)
  endif()
endfunction()
studio_pack_dependencies()
