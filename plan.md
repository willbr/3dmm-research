# Build Studio and Marcus with a C compiler

**Priority as of 12 December 2026** — Remove C++ from the entire local build of
both applications. A clean checkout must configure, generate content, compile,
link, install and run Studio and Marcus on a machine with a C compiler and no
C++ toolchain. This includes Studio's controls and easels, both hosts, the
shared engine, Kauai, BRender wrappers and required helper programs.

Start with [the build and dependency work](#immediate-next-work-and-completion).
Use the [migration history](docs/code-map/c89-migration-history.md) for earlier
decisions and the [modernization backlog](docs/modernization-backlog.md) for
other projects. This plan supersedes the previous permission to leave Studio
in C++ and the older project ordering.

## Hard constraints

- Preserve retail 3D Movie Maker's behavior for loading, playback, timing,
  editing, resource references and errors. Never silently repair a file,
  substitute assets, ignore errors or add a fallback that changes the result.
  Record failures shared with retail. Use v3dmm as an additional baseline.
- Original 1995 3DMM must load and play saved `.3MM` files without losing
  movie semantics. Validate save and reopen in retail. Keep additions optional,
  at unused child IDs or chunk types. Preserve wire layouts, version checks and
  `kcvnBack` compatibility with version 2. Never grow stored structs in place,
  require new chunks or introduce new `SceneEventType` values.
- Preserve VXP/VMM behavior and keep mod-dependent saves on the separate
  `.vmm` path. See [native V3DMM support](docs/tools/v3dmm.md).
- Keep BRender, Kidspace bytecode and the existing chunky source language.
  Port the implementations and build steps while preserving their behavior.
  Incompatible format changes belong in 3DMMPlus.

## What the C build permits

| Area | Rule |
| --- | --- |
| Project code | Use C89/C90 with extensions off for application and engine code. Build project tools and generated sources with C. Remove project C++ from the dependency chain, including static libraries, DLLs and subprocesses. |
| Third-party code | A dependency can build locally as C or be supplied as a versioned prebuilt library with a C interface. Only the latter may contain C++. Keep third-party runtime dependencies inside the distributed package or document and supply them with it. |
| Toolchain | Use the C compiler for preprocessing and the C driver or platform linker for linking. Normal build tools, platform SDKs, resource tools and scripts remain available. Keep the optional x86 ASM renderer separate from the standard C build. |
| Developer tooling | Isolate legacy C++ tests, comparison builds and unrelated tools in an explicit opt-in configuration. Neither configuring nor building the applications may require them. Keep their coverage available during conversion. |

A C header around project C++, a prebuilt project library or a C++ tool
required to generate assets still fails the goal. Do not disable application
features to obtain a passing build.

## Where C++ is used today

Baseline at `5e5c2d2d` from the Windows x64 Debug Ninja build with
`BUILD_STUDIO`, `STUDIO_SDL3`, `STUDIO_PORTABLE_RUNTIME` and `BUILD_MARCUS` on.
The counts below measure build commands, including generated files and
precompiled headers. They describe this configuration only.

| Target | Project C++ compiles | Third-party C++ compiles | C++ content preprocessing |
| --- | ---: | ---: | ---: |
| `studio` | 160 | 11 | 8 |
| `marcus` including `marcus-preview` | 10 | 15 | 0 |
| Both, shared commands counted once | 170 | 15 | 8 |
| Required final result | 0 | 0 | 0 |

Reproduce with `ninja -C <build> -t commands studio marcus` and repeat for
each target. In this MSVC build, separate the eight `/P /TP` content commands
from the `/TP` compiles. SDL3 and the ImGui family account for the third-party
commands. Also inspect configure probes, custom commands, link inputs and
installed helpers. They can require C++ without compiling a `.cpp` file.

## Immediate next work and completion

### 1. Remove build-system requirements for C++

- [ ] Start with [Studio content preprocessing](cmake/TargetChompSources.cmake).
  Use `CMAKE_C_COMPILER` with `/TC` or `-x c` in place of C++ mode. Update
  the pipeline test and generate `build_stamp.c`. Compare all eight `.chk`
  outputs byte for byte, including a clean build and dependency rebuild.
  The `chomp` tool itself already builds from C.
- [ ] Make the [root project](CMakeLists.txt) start with `LANGUAGES C`.
  Enable C++ only for explicitly selected legacy targets during migration.
  Guard C++ target creation, compiler probes, flags, tests and subprojects.
  `EXCLUDE_FROM_ALL` alone still lets CMake configure them. Replace the
  non-Windows C++ standard library probe in [the engine](libraries/engine/CMakeLists.txt)
  while preserving existing filesystem cache keys.
- [ ] Add a clean C-only build preset and CI job. Exercise converted targets
  immediately, then add each complete application as it becomes available.
  Reject C++ language probes and compiler modes even when one executable
  handles both languages. Check for MSVC `/TP`, `-x c++` and implicit C++
  source extensions. Keep mixed builds for comparison until both pass.

### 2. Supply third-party libraries through C interfaces

- [ ] Import a matching SDL3 package for Windows. The vendored Windows build
  enables C++ during configuration and compiles GameInput sources. Check the
  same requirement on each supported platform.
- [ ] Supply compatible Dear ImGui, cimgui, SDL3 backends, FreeType integration
  and ImGuizmo binaries with C entry points. Preserve a single ImGui context,
  matching layouts, font options and gizmo behavior. Replace
  [the local C++ binding](src/marcus/imgui_bindings.cpp) with calls from C
  to the packaged APIs. Keep application decisions and state in C89.
- [ ] Pin versions, hashes, headers, architecture, ABI and runtime requirements.
  Provide reproducible package preparation separately from the consumer build.
  Test linking from C, deploy required libraries and licenses, and report
  missing or incompatible packages without falling back to a C++ source build.

### 3. Finish Marcus as the first complete C application

- [ ] Convert the storyboard draft-to-document path first. Follow
  [the editor](src/marcus/storyboard_editor_backend.cpp) through
  [the player](src/marcus/player.cpp) to the existing
  [C scene transaction](src/marcus/live_document.c). Remove C++ ownership of
  the draft, grid, lighting tools, palette and colour matching. Verify failed
  edits leave the live document usable.
- [ ] Move the remaining player lifetime, callbacks, playback, file leases,
  text preview and preview diagnostics to C. Remove the C++ requirements
  from [the Marcus targets](src/marcus/CMakeLists.txt). Check the executable
  and its preview helper together.
- [ ] Keep all Marcus widgets and text input in Dear ImGui through cimgui.
  Use standard widgets, ImGui drawing for specialized artwork and SDL for
  platform and rendering services. Preserve the [Marcus UI conventions](docs/tools/marcus.md#c89-boundary-and-checks).
- [ ] Prove a clean C-only Marcus build and install with the existing
  headless player, edit, preview, renderer and playback checks.

### 4. Remove Studio's C++ dependencies

Start with the largest dependency while Marcus is being converted. Track
each library that drops out of the actual Studio link.

- [ ] **Kauai** accounts for 99 compiles in `kauai-core` and `kauai` alone.
  Replace remaining object lifetime, collections, files and script integration
  with C services. Port command dispatch, windows, drawing, controls, text,
  clipboard, dialogs and SDL host, font, audio and video adapters. Route
  ImGui dialogs through the packaged C interface.
- [ ] **Engine and rendering** — finish movie, scene, actor, sound, caption,
  recording and tag adapters in `src/engine`. Convert the BRender resource
  and world wrappers. Exercise live edits, undo, playback and save through
  the same backend used by Marcus.
- [ ] **Content and host services** — remove C++ from Studio startup, settings,
  content lookup, pack stores, expansion and V3DMM support, portfolio data
  and MCP I/O. Reuse the native C services already used by Marcus.
- [ ] **Studio UI** — port the application entry point, resources, browsers,
  easels, scene sorter, timeline, editor commands, dialogs and platform code.
  Preserve retail interaction and scripts. Check the SDL and native Windows
  paths separately, including startup, content generation and packaging.
- [ ] Prove a clean C-only Studio build and install, then build both apps
  together. Remove transitional C++ targets and flags from the normal build.

## Shared C89 engine migration

The shared session already supports movie directories, resource lookup,
scene and actor evaluation, seeking and frame submission. Large parts of
editing, undo and serialization use C-owned data. See the
[engine dependency map](docs/code-map/library-split.md#c89-engine-backend).
Keep these rules throughout the application conversions.

- Implement each engine operation once for both hosts. Move ownership and
  decisions together, switch the callers, validate and delete the superseded
  path. Keep presentation and device I/O in host callbacks.
- Use explicit contexts, opaque handles, plain C records, documented lifetimes
  and explicit error results. Preserve byte order, checked integer widths,
  signed arithmetic and chunk references without assuming LP64 or LLP64.
  Keep public engine headers usable from C89 without requiring `stdint.h`
  or `long long`.
- Verify complete operations with C consumers, from open and resource
  resolution through seek, render, edit, undo, redo, save and reopen.
  Include missing content, failure cleanup and unsaved live changes.

## Regression gate for each slice

1. Record the target and C++ dependency being removed. Capture the affected
   behavior before conversion and repeat with identical movie and content
   hashes, configuration and capture environment. Record build identities.
2. Run relevant engine, format and headless tests. Keep strict C89 checks
   for project sources and public headers with `-std=c89 -pedantic-errors`
   and declaration-after-statement diagnostics. With `BUILD_TESTING=ON`,
   `REQUIRE_C89_CHECKS=ON` and Marcus enabled, run
   `ctest --test-dir <build> -R '(c89-syntax|^marcus-c89)$' --output-on-failure`.
   Add the missing checks for `action_catalog.c`, `animation_timeline.c` and
   the x86-only `asm_worker.c`. Keep C++ header interoperability checks in
   the separate developer configuration. Do not add Marcus UI tests unless requested.
3. Run SDL Studio and Marcus explicitly in the
   [playback corpus](docs/tools/playback-regression.md). Compare to retail
   captures and use [Playback Review](docs/tools/playback-review.md) for
   seeks, continuous playback, replay, frames, poses, cameras, captions,
   transitions, audio and timing as applicable. Record marker limitations,
   uncovered cases, known differences and inconclusive results separately.
4. For edits, check undo, redo, save, reopen, stored layouts and chunk links.
   Reopen saved `.3MM` files in retail and compare behavior. Verify applicable
   VMM cases against v3dmm. Block retirement of old code on new failures or
   unexplained differences. Never relax comparisons to manufacture a pass.

## Definition of done

- [ ] A clean environment without a C++ compiler, C++ development headers or
  C++ linker driver configures the normal build. No cached objects or locally
  built project binaries are needed. Verify with a fresh build directory
  and empty dependency cache using only the documented inputs.
- [ ] Build and install `studio` and `marcus` individually and together,
  including content and required helpers. Inspect configure logs, compiler
  commands, link maps and installed dependencies. All three baseline counts
  are zero. Only documented third-party packages may supply C++ binaries.
- [ ] Run the installed applications outside the build tree. Open, seek,
  play, edit, save and reopen representative movies. Record retail results,
  supported configurations and remaining coverage gaps.
- [ ] Publish the exact package inputs and clean build commands. Keep the
  C-only build in CI to catch new dependencies. Update this checklist as
  targets pass and keep detailed evidence in the regression and code-map docs.
