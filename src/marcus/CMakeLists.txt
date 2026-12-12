include(SDL3Dependency)
include(ImGuizmoDependency)
include(CimguiDependency)
include(FreeTypeDependency)
include(EmbedMarcusShaders)

add_library(marcus-player STATIC player.cpp storyboard.cpp storyboard_edit_data.c storyboard_draft.c storyboard_resource.c storyboard_tools.cpp storyboard_export.c colour_picker.cpp camera_guide.c camera_controls.c content.c playback.cpp movie_zip.c sound_recording.c gpu_device.c legacy_scan.c asm_renderer.c renderer_ids.c waveform_core.c text_preview_host.cpp)
target_sources(marcus-player PRIVATE archive_file.c archive_diagnostics.c archive_file_host.cpp storyboard_store.c live_document.c journal_owner.c movie_input.c stock_mounts.c animation_request.c
  animation_timeline.c action_catalog.c
  actor_names.c asset_catalog.c movie_open.c sound_sheet.c sound_edit_core.c sound_catalog.c playback_audio.c playback_scene.c
  playback_services.c
  render_frame.c view_camera.c camera_reframe.c object_clipboard.c actor_membership.c actor_placement.c actor_track_edit.c costume_edit.c text_edit.c
  caption_sample.c caption_catalog.c caption_playback.c asm_worker_loop.c preview_wire.c preview_commands.c
  preview_process.c preview_mounts.c scene_render_snapshot.c frame_preview_worker.c text_preview.c background_preview.c preview_cache.c
  scene_preview.c timing_worker.c timing_request.c timing_result.c timing_analysis.c waveform_media.c movie_font_files.c
  movie_browser_worker.c movie_browser_listing.c movie_browser_media.c movie_browser_bundle.c movie_browser_paths.c
  movie_zip_file.c movie_stage.c)
if(WIN32)
  target_compile_definitions(marcus-player PRIVATE MARCUS_ASM_WORKER_PATH="${PROJECT_SOURCE_DIR}/build/marcus-x86/src/marcus/marcus-asm-worker.exe")
  if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_executable(marcus-asm-worker EXCLUDE_FROM_ALL asm_worker.c)
    target_compile_definitions(marcus-asm-worker PRIVATE MARCUS_X86_ASM=1)
    set_target_properties(marcus-asm-worker PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    target_link_libraries(marcus-asm-worker PRIVATE marcus-player MM::PreviewFrame SDL3::SDL3-static)
    kauai_copy_midi_assets(marcus-asm-worker)
  endif()
endif()
target_compile_features(marcus-player PRIVATE cxx_std_17)
set_target_properties(marcus-player PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_include_directories(marcus-player PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(marcus-player PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${PROJECT_SOURCE_DIR}/bren/inc")
target_link_libraries(marcus-player PRIVATE mm-preview-diagnostics mm-brender-resources mm-native-content mm-managed-pack studio-settings-reader SDL3::SDL3-static
  mm-file-identity mm-native-archive-file mm-native-movie-publish mm-native-input mm-sdl-movie-audio kauai-sdl-wave kauai-sdl-output kauai-sdl-recording kauai-midi-synth kauai-font-host Threads::Threads)
target_link_libraries(marcus-player PUBLIC MM::PreviewFrame mm-engine-c89 mm-movie-content mm-v3dmm-native)
target_compile_definitions(marcus-player PRIVATE MARCUS_MIDI_BANK="${KAUAI_MIDI_BANK_FILE}" $<$<CONFIG:Debug>:DEBUG>)

# Explicitly built, headless playback diagnostic; no UI input simulation.
add_executable(marcus-playback EXCLUDE_FROM_ALL ../../tools/marcus_playback.c)
set_target_properties(marcus-playback PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_link_libraries(marcus-playback PRIVATE marcus-player)

# Playback-quality capture through the C API; never creates an application UI.
foreach(capture_target IN ITEMS marcus-regression marcus-capture)
  add_executable(${capture_target} EXCLUDE_FROM_ALL ../../tools/marcus_regression.cpp)
  target_compile_features(${capture_target} PRIVATE cxx_std_17)
  target_link_libraries(${capture_target} PRIVATE marcus-player SDL3::SDL3-static)
  kauai_copy_midi_assets(${capture_target})
endforeach()

add_executable(marcus-preview preview_helper.c preview_input.c asset_preview.c browser_poster.c timing_snapshot.c)
set_target_properties(marcus-preview PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_link_libraries(marcus-preview PRIVATE marcus-player kauai-sdl-wave SDL3::SDL3-static)
kauai_copy_midi_assets(marcus-preview)

# Use the same indexed bitmaps as the original Studio resource scripts.
set(transport_sprite_code "")
foreach(name fthm fthms stmb sscl)
  set(sprite "${PROJECT_SOURCE_DIR}/src/studio/bmp/${name}.bmp")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sprite}")
  file(READ "${sprite}" bytes HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
  string(APPEND transport_sprite_code "static const unsigned char ${name}_bmp[] = { ${bytes} };\n")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/transport_sprites.h" CONTENT "${transport_sprite_code}" @ONLY)

add_executable(marcus WIN32 main.c media.c media_prepare.c media_pack.c media_installer.c ribbon.c ui.c settings.c dialog_views.c dialog_widgets.c prop_fields.c storyboard_view.c transport_skin.c prop_gizmo.c transform_gizmo.c imgui_bindings.cpp movie_browser.c movie_browser_preferences.c scene_organiser.c background_browser.c text_dialog.c caption_editor.c animation_dialog.c animation_editor.c costume_dialog.c sound_dialog.c camera_picker.c storyboard_editor.c storyboard_editor_backend.cpp)
target_sources(marcus PRIVATE media_installer_sdl.c media_pack_files.c)
add_dependencies(marcus marcus-preview)
find_package(Threads REQUIRED)
target_compile_features(marcus PRIVATE cxx_std_17)
target_include_directories(marcus PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(marcus PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_compile_definitions(marcus PRIVATE MARCUS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(marcus PRIVATE marcus-player cimgui-sdl3 imguizmo SDL3::SDL3-static mm-engine-c89 Threads::Threads)
target_link_libraries(marcus PRIVATE mm-expansion-native mm-zip mm-file-identity mm-native-iso mm-native-movie-publish)
kauai_copy_midi_assets(marcus)
add_custom_command(TARGET marcus POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${PROJECT_SOURCE_DIR}/docs/licenses/imgui-LICENSE.txt"
    "${PROJECT_SOURCE_DIR}/docs/licenses/audio-codecs.txt"
    "${PROJECT_SOURCE_DIR}/docs/licenses/dr-mp3-LICENSE.txt"
    "${PROJECT_SOURCE_DIR}/docs/licenses/libgsm-LICENSE.txt"
    "${PROJECT_SOURCE_DIR}/docs/licenses/freetype-FTL.txt"
    "${PROJECT_SOURCE_DIR}/docs/licenses/freetype-LICENSE.txt"
    "${PROJECT_SOURCE_DIR}/docs/licenses/sqlite-PUBLIC-DOMAIN.txt"
    "${PROJECT_SOURCE_DIR}/docs/licenses/ok-color-LICENSE.txt"
    "$<TARGET_FILE_DIR:marcus>/licenses"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${marcus_cimgui_SOURCE_DIR}/LICENSE" "$<TARGET_FILE_DIR:marcus>/licenses/cimgui-LICENSE.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${PROJECT_SOURCE_DIR}/vendor/ImGuizmo/LICENSE" "$<TARGET_FILE_DIR:marcus>/licenses/ImGuizmo-LICENSE.txt"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${PROJECT_SOURCE_DIR}/vendor/SDL3/LICENSE.txt" "$<TARGET_FILE_DIR:marcus>/licenses/SDL3-LICENSE.txt"
  VERBATIM)
install(FILES "${PROJECT_SOURCE_DIR}/docs/licenses/ok-color-LICENSE.txt" DESTINATION licenses)
# SDL's headers use platform integer/bool extensions. Keep diagnostics on our
# C89 sources strict while treating external declarations as system headers.
target_include_directories(marcus SYSTEM PRIVATE
  "$<TARGET_PROPERTY:SDL3::SDL3-static,INTERFACE_INCLUDE_DIRECTORIES>")
if(NOT WIN32)
  target_link_libraries(marcus PRIVATE m)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(marcus PRIVATE "$<$<COMPILE_LANGUAGE:C>:-pedantic-errors;-Werror=declaration-after-statement>")
endif()
if(BUILD_TESTING)
  # Shared Fly navigation math; no application window or input simulation.
  add_executable(marcus-camera-controls-test EXCLUDE_FROM_ALL ../../tests/marcus_camera_controls_test.c camera_controls.c)
  set_target_properties(marcus-camera-controls-test PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  target_include_directories(marcus-camera-controls-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(marcus-camera-controls-test PRIVATE SDL3::SDL3-static)
  if(NOT WIN32)
    target_link_libraries(marcus-camera-controls-test PRIVATE m)
  endif()
  add_test(NAME marcus-camera-controls COMMAND marcus-camera-controls-test)
  # Display-anchor projection and off-screen movement; no application UI.
  add_executable(marcus-gizmo-anchor-test EXCLUDE_FROM_ALL ../../tests/marcus_gizmo_anchor_test.c camera_guide.c)
  set_target_properties(marcus-gizmo-anchor-test PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  target_include_directories(marcus-gizmo-anchor-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(marcus-gizmo-anchor-test PRIVATE SDL3::SDL3-static)
  if(NOT WIN32)
    target_link_libraries(marcus-gizmo-anchor-test PRIVATE m)
  endif()
  add_test(NAME marcus-gizmo-anchor COMMAND marcus-gizmo-anchor-test)

  add_executable(marcus-waveform-test EXCLUDE_FROM_ALL ../../tests/marcus_waveform_test.c waveform_core.c)
  set_target_properties(marcus-waveform-test PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  target_include_directories(marcus-waveform-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/libraries/engine/include")
  target_link_libraries(marcus-waveform-test PRIVATE mm-engine-c89)
  if(UNIX)
    target_link_libraries(marcus-waveform-test PRIVATE m)
  endif()
  add_test(NAME marcus-waveform COMMAND marcus-waveform-test)
  set(marcus_font_fixture "${KAUAI_FONT_TEST_TTF}")
  if(WIN32 AND NOT marcus_font_fixture AND EXISTS "$ENV{WINDIR}/Fonts/arial.ttf")
    set(marcus_font_fixture "$ENV{WINDIR}/Fonts/arial.ttf")
  endif()
  # Headless preview protocol/process checks; no application UI or input simulation.
  add_library(marcus-preview-test-support STATIC EXCLUDE_FROM_ALL preview_protocol.cpp preview_worker.cpp)
  target_compile_features(marcus-preview-test-support PRIVATE cxx_std_17)
  target_link_libraries(marcus-preview-test-support PUBLIC marcus-player SDL3::SDL3-static)
  add_executable(marcus-preview-worker-test EXCLUDE_FROM_ALL ../../tests/marcus_preview_worker_test.cpp)
  target_compile_features(marcus-preview-worker-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-preview-worker-test PRIVATE marcus-preview-test-support)
  add_dependencies(marcus-preview-worker-test marcus-preview)
  add_test(NAME marcus-preview-worker COMMAND marcus-preview-worker-test)
  set_tests_properties(marcus-preview-worker PROPERTIES TIMEOUT 15)
  # Persistent preview cache checks; no application window or UI simulation.
  add_executable(marcus-preview-cache-test EXCLUDE_FROM_ALL ../../tests/marcus_preview_cache_test.cpp)
  target_compile_features(marcus-preview-cache-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-preview-cache-test PRIVATE marcus-preview-test-support)
  add_test(NAME marcus-preview-cache COMMAND marcus-preview-cache-test "${CMAKE_CURRENT_BINARY_DIR}/test-data/preview-cache")
  # Native GPU rasterization checks; no application window or UI simulation.
  add_executable(marcus-renderer-test EXCLUDE_FROM_ALL ../../tests/marcus_renderer_test.cpp settings.c)
  target_compile_features(marcus-renderer-test PRIVATE cxx_std_17)
  target_include_directories(marcus-renderer-test PRIVATE "${PROJECT_SOURCE_DIR}/bren/inc")
  target_link_libraries(marcus-renderer-test PRIVATE marcus-player MM::Preview SDL3::SDL3-static)
  add_test(NAME marcus-renderer COMMAND marcus-renderer-test)
  set_tests_properties(marcus-renderer PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
  add_executable(marcus-raster-parity-test EXCLUDE_FROM_ALL ../../tests/marcus_raster_parity_test.cpp)
  target_compile_features(marcus-raster-parity-test PRIVATE cxx_std_17)
  target_include_directories(marcus-raster-parity-test PRIVATE "${PROJECT_SOURCE_DIR}/bren/lib/zb"
    "${PROJECT_SOURCE_DIR}/bren/lib/fw")
  target_link_libraries(marcus-raster-parity-test PRIVATE marcus-player engine-core mm-legacy-diagnostics)
  add_test(NAME marcus-raster-parity COMMAND marcus-raster-parity-test)
  set_tests_properties(marcus-raster-parity PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
  if(WIN32)
    add_test(NAME marcus-raster-parity-vulkan COMMAND marcus-raster-parity-test)
    set_tests_properties(marcus-raster-parity-vulkan PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60
      ENVIRONMENT "SDL_GPU_DRIVER=vulkan")
  endif()
  add_executable(marcus-asm-test EXCLUDE_FROM_ALL ../../tests/marcus_asm_test.cpp)
  target_link_libraries(marcus-asm-test PRIVATE marcus-player SDL3::SDL3-static)
  target_compile_features(marcus-asm-test PRIVATE cxx_std_17)
  set(marcus_resources "${PROJECT_SOURCE_DIR}/build/studio-portable-x64/3dmovie/utest.chk"
    CACHE FILEPATH "3dmovie.chk or built utest.chk for Marcus integration tests")
  add_test(NAME marcus-asm COMMAND marcus-asm-test "${PROJECT_SOURCE_DIR}/movies/stranger1.zip"
    "${marcus_resources}" "${PROJECT_SOURCE_DIR}/content-files")
  set_tests_properties(marcus-asm PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
  add_executable(marcus-caption-quad-test EXCLUDE_FROM_ALL ../../tests/marcus_caption_quad_test.cpp caption_quad.cpp)
  target_link_libraries(marcus-caption-quad-test PRIVATE marcus-player)
  add_test(NAME marcus-caption-quad COMMAND marcus-caption-quad-test)
  add_executable(marcus-zip-test EXCLUDE_FROM_ALL ../../tests/marcus_zip_test.cpp)
  target_link_libraries(marcus-zip-test PRIVATE marcus-player mm-v3dmm miniz kauai-freetype SDL3::SDL3-static)
  add_test(NAME marcus-zip COMMAND marcus-zip-test "${PROJECT_SOURCE_DIR}/tmp/marcus-zip" "${marcus_font_fixture}")
  set_tests_properties(marcus-zip PROPERTIES TIMEOUT 30)
  add_executable(marcus-playback-test EXCLUDE_FROM_ALL ../../tests/marcus_playback_test.cpp sound_timeline.cpp)
  target_compile_features(marcus-playback-test PRIVATE cxx_std_17)
  add_dependencies(marcus-playback-test marcus-preview)
  target_link_libraries(marcus-playback-test PRIVATE marcus-player MM::Preview engine-core SDL3::SDL3-static miniz mm-movie-content)
  kauai_copy_midi_assets(marcus-playback-test)
  # Native content adapter regression; no UI input or application window.
  add_executable(marcus-content-test EXCLUDE_FROM_ALL ../../tests/marcus_content_test.cpp)
  target_link_libraries(marcus-content-test PRIVATE marcus-player studio-pack-store studio-v3dmm-store studio-settings-reader engine-core miniz SDL3::SDL3-static)
  add_test(NAME marcus-content COMMAND marcus-content-test "${PROJECT_SOURCE_DIR}/tmp/marcus-content")
  set_tests_properties(marcus-content PROPERTIES TIMEOUT 30)
  add_executable(marcus-media-prepare-test EXCLUDE_FROM_ALL ../../tests/marcus_media_prepare_test.c media_prepare.c media_pack.c media_pack_files.c media_installer.c)
  set_target_properties(marcus-media-prepare-test PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  target_include_directories(marcus-media-prepare-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(marcus-media-prepare-test PRIVATE mm-engine-c89 mm-vfs mm-expansion-native mm-zip mm-file-identity mm-native-iso mm-native-movie-publish)
  set(marcus_media_test_dir "${CMAKE_CURRENT_BINARY_DIR}/test-data/media-prepare")
  file(MAKE_DIRECTORY "${marcus_media_test_dir}")
  add_test(NAME marcus-media-prepare COMMAND marcus-media-prepare-test WORKING_DIRECTORY "${marcus_media_test_dir}")
  find_program(MARCUS_C89_COMPILER NAMES clang gcc)
  if(REQUIRE_C89_CHECKS AND NOT MARCUS_C89_COMPILER)
    message(FATAL_ERROR "Strict Marcus C89 checks require clang or gcc. Set MARCUS_C89_COMPILER to the compiler path.")
  endif()
  if(MARCUS_C89_COMPILER)
    add_test(NAME marcus-c89 COMMAND ${CMAKE_COMMAND}
      "-DCOMPILER=${MARCUS_C89_COMPILER}"
      "-DSDL_INCLUDES=$<TARGET_PROPERTY:SDL3::SDL3-static,INTERFACE_INCLUDE_DIRECTORIES>"
      "-DCIMGUI_INCLUDES=${marcus_cimgui_SOURCE_DIR}"
      -DSOURCE=${PROJECT_SOURCE_DIR} "-DGENERATED=${CMAKE_CURRENT_BINARY_DIR}" -P ${PROJECT_SOURCE_DIR}/tests/check_marcus_c89.cmake)
  endif()
  # Headless release latency/cache checks; no application window or UI input.
  add_executable(marcus-prop-move-test EXCLUDE_FROM_ALL ../../tests/marcus_prop_move_test.cpp)
  target_compile_features(marcus-prop-move-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-prop-move-test PRIVATE marcus-player SDL3::SDL3-static)
  add_executable(marcus-shape-test EXCLUDE_FROM_ALL ../../tests/marcus_shape_test.cpp)
  add_executable(marcus-insert-test EXCLUDE_FROM_ALL ../../tests/marcus_insert_test.cpp)
  add_executable(marcus-costume-test EXCLUDE_FROM_ALL ../../tests/marcus_costume_test.cpp)
  add_executable(marcus-sound-edit-test EXCLUDE_FROM_ALL ../../tests/marcus_sound_edit_test.cpp)
  target_compile_features(marcus-sound-edit-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-sound-edit-test PRIVATE marcus-player MM::Preview engine-core SDL3::SDL3-static)
  add_dependencies(marcus-sound-edit-test marcus-preview)
  kauai_copy_midi_assets(marcus-sound-edit-test)
  target_compile_features(marcus-costume-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-costume-test PRIVATE marcus-player SDL3::SDL3-static)
  kauai_copy_midi_assets(marcus-costume-test)
  target_compile_features(marcus-insert-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-insert-test PRIVATE marcus-preview-test-support)
  add_dependencies(marcus-insert-test marcus-preview)
  kauai_copy_midi_assets(marcus-insert-test)
  add_executable(marcus-storyboard-test EXCLUDE_FROM_ALL ../../tests/marcus_storyboard_test.cpp)
  target_compile_features(marcus-storyboard-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-storyboard-test PRIVATE marcus-player MM::Archive mm-v3dmm SDL3::SDL3-static)
  add_dependencies(marcus-storyboard-test marcus-preview)
  kauai_copy_midi_assets(marcus-storyboard-test)
  target_compile_features(marcus-shape-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-shape-test PRIVATE marcus-player SDL3::SDL3-static)
  add_executable(marcus-player-test EXCLUDE_FROM_ALL ../../tests/marcus_player_test.c)
  set_target_properties(marcus-player-test PROPERTIES C_STANDARD 90 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
  target_link_libraries(marcus-player-test PRIVATE marcus-player SDL3::SDL3-static)
  # Headless frame helper lifecycle/pixel checks; no application UI input.
  add_executable(marcus-frame-previews-test EXCLUDE_FROM_ALL ../../tests/marcus_frame_previews_test.cpp)
  target_compile_features(marcus-frame-previews-test PRIVATE cxx_std_17)
  target_link_libraries(marcus-frame-previews-test PRIVATE marcus-preview-test-support mm-v3dmm)
  add_dependencies(marcus-frame-previews-test marcus-preview)
  add_dependencies(marcus-player-test marcus-frame-previews-test marcus-prop-move-test marcus-shape-test marcus-storyboard-test marcus-insert-test marcus-costume-test)
  if(EXISTS "${PROJECT_SOURCE_DIR}/content-files/bkgds.3cn")
    if(EXISTS "${marcus_resources}")
      add_test(NAME marcus-sound-edit COMMAND marcus-sound-edit-test "${marcus_resources}"
        "${PROJECT_SOURCE_DIR}/content-files" "${CMAKE_CURRENT_BINARY_DIR}/test-data/sound")
      set_tests_properties(marcus-sound-edit PROPERTIES TIMEOUT 60 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
      add_test(NAME marcus-costume COMMAND marcus-costume-test "${marcus_resources}"
        "${PROJECT_SOURCE_DIR}/content-files" "${CMAKE_CURRENT_BINARY_DIR}/test-data/costume/movie.3mm")
      set_tests_properties(marcus-costume PROPERTIES TIMEOUT 60 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
      add_test(NAME marcus-insert COMMAND marcus-insert-test "${marcus_resources}" "${PROJECT_SOURCE_DIR}/content-files"
        "${CMAKE_CURRENT_BINARY_DIR}/test-data/inserted.3mm")
      set_tests_properties(marcus-insert PROPERTIES TIMEOUT 60 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
      add_test(NAME marcus-storyboard COMMAND marcus-storyboard-test "${marcus_resources}" "${PROJECT_SOURCE_DIR}/content-files"
        "${CMAKE_CURRENT_BINARY_DIR}/test-data/storyboard.vmm")
      set_tests_properties(marcus-storyboard PROPERTIES TIMEOUT 90 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
      file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/test-data")
      add_test(NAME marcus-playback COMMAND marcus-playback-test
        "${CMAKE_CURRENT_BINARY_DIR}/test-data/presentation.3mm" "${marcus_resources}" "${PROJECT_SOURCE_DIR}/content-files"
        "${marcus_font_fixture}")
      set_tests_properties(marcus-playback PROPERTIES TIMEOUT 60 ENVIRONMENT "SDL_AUDIODRIVER=dummy")
      add_test(NAME marcus-player COMMAND ${CMAKE_COMMAND}
        -DAPI_EXE=$<TARGET_FILE:marcus-player-test>
        -DPROP_MOVE_EXE=$<TARGET_FILE:marcus-prop-move-test>
        -DSHAPE_EXE=$<TARGET_FILE:marcus-shape-test>
        -DFRAME_PREVIEW_EXE=$<TARGET_FILE:marcus-frame-previews-test>
        -DFIXTURE_EXE=$<TARGET_FILE:preview-scene-fixture>
        -DRESOURCES=${marcus_resources} -DCONTENT=${PROJECT_SOURCE_DIR}/content-files
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/test-data -P ${PROJECT_SOURCE_DIR}/tests/check_marcus.cmake)
    endif()
  endif()
endif()
