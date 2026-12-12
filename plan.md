# 3DMMForever modernization plan

## Hard constraints

- **Backwards compatibility is non-negotiable. Retail 3D Movie Maker is the behavioral reference.** Existing movies must retain their loading, playback, editing, resource-reference and timing semantics. Do not silently repair files, substitute assets, ignore errors or introduce fallback behavior that changes retail's result. A failure reproduced in both engines is a shared failure, not a port regression to suppress. Compatibility-breaking changes belong in 3DMMPlus, not 3DMMForever.
- **`.3MM` files written by 3DMMForever must remain loadable and playable by original 1995 3DMM without losing movie semantics.** Validate legacy loading and retail save/reopen behavior before claiming compatibility.
  - Additive chunks at unused chids/ctgs only. No in-place struct growth (the loader rejects on size mismatch).
  - No new `SceneEventType` values. The 1995 reader doesn't understand them; using them in a movie breaks it.
  - **Adding new *optional* chunks is fine; making any new chunk required is forbidden** — required chunks force a `kcvnBack` bump beyond 2, and the 1995 reader's `DataVersion::FReadable` check rejects.
  - Compat-breaking work belongs in the future `3DMMPlus` fork.

## Non-goals

This plan does NOT cover:

- Modernizing the kidspace scripting language or `chomp` chunked-source pipeline (the bytecode VM ships in 1995 3DMM and matches its behavior; replacing it adds regression risk on the user-facing kidspace flow without helping the `.3MM` compat mission).
- Replacing or removing BRender (kept as-is; only ported, not rewritten).
- Replacing the 3D pipeline with Vulkan / OpenGL / Metal — see *Future / 3DMMPlus* note below.
- The SoftImage-DKIT-dependent SITOBREN tool or new file format design (those go to 3DMMPlus).
- macOS/Linux Mac toolbox compatibility — kauai's `*mac.cpp` files are not the SDL backend.

## Future / 3DMMPlus

Items deferred to the future 3DMMPlus fork rather than 3DMMForever, in rough order of attractiveness:

- **Lua-based kidspace runtime.** Replace the in-house stack VM (`scrcom.cpp` / `screxe.cpp` and their graphical variants) with Lua 5.3+. Match: stack-based, integer-friendly, coroutines map to kidspace's "fire-and-wait" patterns, ~150 KB interpreter vs. ~3-4 kLOC of in-house VM, real debugger and profiler available, MIT-licensed. Rough scope: write a `.cht`-source-to-Lua transpiler, port the ~30-50 kidspace intrinsics (`ChangeStateThis`, `FRunScript`, etc.) as Lua C functions, build a GOK ↔ Lua table binding for cross-GOK variable access, validate against the existing 500+ scripts. Not Python — Python's footprint (5-15 MB embedded), startup cost, and GC pauses make it the wrong fit for embedded UI scripting, even though it's the right choice for engine bindings (Project 2). Both languages can coexist in the same binary because they target different layers. Worth doing in 3DMMPlus because it enables modding and gives content authors real tooling; not worth doing in 3DMMForever because compat with 1995 behavior is the priority and the existing VM works.
- **Modern 3D renderer** (Vulkan / OpenGL / Metal, full color, lighting, full match-move camera animation) — the headline 3DMMPlus charter item. Requires a new file format that breaks 1995 compat and a renderer rewrite, not a port. Custom camera *poses* are achievable in 3DMMForever via UI-9's BKGD-embedding trick; what 3DMMPlus adds is *animated cameras within a shot* (continuous match-move, key-framed pans/zooms) — that requires new `SceneEventType` values which 3DMMForever's compat constraint forbids.
- **New file format** with extension capacity beyond 1995's `MovieFilePrefix` size budget. Imports `.3MM` files for backwards play.
- **Kidspace UI redesign** for modern resolutions (1920×1080+) and full color, beyond the 640×480 8-bit-palette constraint of 1995 3DMM.

These items are forward-pointers, not commitments. Listing them here makes it easier to reject scope creep into 3DMMForever — when someone proposes "wouldn't it be cool to add X," the answer is either "yes, in 3DMMForever" or "yes, in 3DMMPlus, see Future section."

## Scope decisions

### Accepted: convert the engine to a shared C89 backend

**Direction confirmed 11 November 2026:** convert the engine implementation
from C++ to C89 and use the same backend from Studio and Marcus. This replaces
the previous rejection of a C rewrite and the assumption that a C API over a
permanent C++ engine is sufficient. The existing playback regression tests
support the conversion and gate each migrated slice.

The engine owns movie data, resource resolution, evaluation, playback policy,
editing and serialization. Studio and Marcus remain host applications over
that backend. Studio's controls, easels and other UI code can remain C++;
Marcus keeps its C application code and host adapters, and uses Dear ImGui
through cimgui for its entire application GUI as part of the C89 work described
below. Convert the Kauai and BRender wrapper functionality needed by the engine,
or replace those
dependencies with C89 services. A C++ dependency hidden behind a C header is
an intermediate migration state, not completion of the backend conversion.

The detailed sequence and acceptance criteria follow below. This work takes
priority over the older Project 0-4 ordering wherever they conflict.

## Shared C89 engine migration

### Current status (18 November 2026)

- The shared content VFS core, `libraries/content/src/content_vfs.c`, is C89;
  `content_vfs.cpp` remains a C++ adapter. Reuse the existing core.
- Marcus has C89 application sources and a C API in `src/marcus/player.h`,
  but its player, playback and Archive/Preview implementations remain C++.
  Its browser and preview-process components also contain C++ host code.
- Marcus's application widgets and text input use cimgui. Its dialog,
  storyboard and transform controllers use C89. The
  [Marcus UI milestone](#marcus-ui-convert-the-entire-gui-to-imgui-through-cimgui)
  records the application boundary.
- `engine-core` already groups stored data and actor evaluation. Studio and
  Marcus use the playback command, frame pacing and scrolling policies in
  `mm-engine-c89` in `libraries/engine/`.
  The remaining core is C++ and links `kauai-core` and `brender-core`.
  The `engine` target still owns further editing and playback functionality.
- `MM::Archive` and `MM::Preview` provide useful separation, but their
  C++ interfaces are migration inputs, not the final engine interface.
- The first movie-data slice adds bounded decoded-chunk streams and C89 MVIE,
  roll-call and Archive GST-layout readers. Studio, Archive and Marcus call
  these decoders. Later slices below migrate storage, codecs and persistence;
  tag ownership and complete save/edit integration remain dependencies.
- Archive uses the shared C89 chunk index for metadata and child references.
  C89 owns its decoded payload and string table cache, preview budgets and
  header dispatch for movies, scenes, actors and captions. The Archive
  adapter supplies native file access, name conversion and public results.
- The C89 archive reader also builds the movie directory and owns the retained
  movie session used by Marcus Preview. It validates authored scene and source
  links, applies the source-table budget and supplies the retail source for a
  movie without a source table. The adapter publishes the public directory.
  For movie open it also lists rootless fixture scenes, decodes the roll-call
  rows in their stored byte order, and computes available scene, actor chunk
  and actor IDs. It publishes the limits and retains the movie only after
  those checks succeed.
- Preview checks archive budgets against C89 index entries and stored packed
  headers. Its common palette, shade table, and saved scene thumbnails load
  through the C89 archive reader. The common resource archive can stay a
  physical stream across Preview replacements, and external content builds its
  resource cache after admission checks. Studio and Preview
  share the texture-map stream decoder.
- Preview resolves sound sources in the C89 session and reads movie sound
  links and decoded audio from the archive reader. Editable archives provide
  their current graph so sound lookup sees live changes.
- Preview also reads scene admission, captions, timing, and actor tracks
  from that archive graph. Caption TEXT borrows the stored bytes while the
  other caption chunks use decoded streams.
- Preview reads background lights, palettes, camera placement and colour and
  depth bitmaps through the same graph. C stages placement before reusing the
  decoded cache for images and commits it after both images load.
- The archive reader opens immutable physical streams through the C89 chunk
  index, codec and payload cache. `3mm dump` and Marcus catalogue reads use this
  path. Marcus also uses it to read source names for an object being copied.
  On movie open Marcus reads the movie directory and metadata through the same
  C89 reader. Read-only Preview caches retain the validated wire index and the
  same native C file used to parse it. Preview opens by path also use that
  reader. Live opens retain the registered working archive or the existing
  legacy file through a typed C89 cache and read the current chunk graph.
  The archive API links the Kauai file and text adapters and the C89 engine
  directly.
- The C89 native archive input owns the reader and its live cache or
  immutable file and index. Preview uses it to open movies, resources and
  content packs. Marcus prepares its movie directory on that reader before
  handing it to the renderer. Preview looks up action names by chunk ID.
  Archive inspection still exposes the full catalogue through its public API.
- Preview's renderer caches now have C89 owners for both immutable indexes
  and live archive graphs. C retains their source until the last dependent
  object is released. Typed model, texture, template and material readers
  use that cache directly. Studio also uses the C89 owner for template
  costume-table caches. Name lookup and font copies read from the same source
  as the resource payload.
- Material, costume, action, template and 3D-text readers also consume the
  cache's root block. Graph links and child payloads use the same archive source
  as the root. The legacy template costume-table builder keeps its own cache
  budget and inherits that source. Stored names, font glyphs, sound metadata,
  and event-track replacements also read from that source. Font copies
  traverse the stored index with the shared C89 chunk copier and write the
  selected subgraph to the editable preview file. The copier and the native
  block add and replace entry points use the same C payload transfer, including
  for packed chunks and copies within one editable archive.
- Marcus creates text drafts directly from the shared TMPL and TDT codecs.
  C89 binds the preview descriptor's stored block, copies the font subgraph
  through the shared chunk copier, and patches the local tag in the original
  byte order. Authored lighting, textures and placement use the shared material
  writer. Renderer objects are generated when the template loads.
- Marcus uses C89 for 3D-text name validation, clipboard name conversion and
  caption text encoding. Caption edits normalize line breaks and use ANSI
  when the native code page round-trips the text with equal byte and UTF-16
  unit counts. The caption adapter supplies native code-page services.
- Caption preview and save use the same C89 edit sequence. C89 detects no-op
  saves, selects default and property updates, and decides when to retain the
  existing rich-text body or link a replacement to the edited box.
- Marcus caption edits now load and mutate C89 rich-text property arrays and
  argument groups. Draft preview reads those same collections. The native
  adapter handles archive blocks, file locations and font conversion.
- C89 owns decoded and replacement caption text during editing. Draft preview
  borrows the normalized UTF-16 words, and save encodes them into TEXT using
  the shared rich-text writer. Formatting-only saves retain the authored
  stream and encoding.
- The shared archive editor reads and writes native caption box headers and
  resolves their rich-text links. Marcus and Studio read and write rich-text
  bodies through the same C89 archive operations. Studio supplies its live
  property and argument objects through the shared collection streams. C89
  writes the live piece table into an owned TEXT block and retains that extent
  for post-save redirection. It also adopts the body into TBOX and unwinds the
  link if metadata publication fails.
- Studio scene saves and Marcus scene creation use the shared C89 archive
  editor for SCEN headers, names and event-group links. Both new groups
  are linked before either previous group is removed. Studio's event
  tracks and Marcus's stored camera and caption edits use the same dense
  group writer, which preserves the requested byte order.
- Studio's live scene serializer builds its temporary wire tracks directly
  from the C-owned live tracks. The C89 transaction also allocates and
  links actor, caption, sound and thumbnail chunks through the shared
  archive editor. Studio supplies typed object serialization, sound-tag
  conversion and thumbnail rendering.
- Studio also loads decoded scene events directly into the C-owned tracks.
  Studio loading and Marcus preview and presentation resolve scene children
  through the same reader. Live background events store C tags from loading
  through editing, playback and serialization.
- Studio creates, releases and unwinds scene events through those same C89
  tracks. C89 locks the frame track while resolving sound tags and checks
  each packet's tag span before touching its references. Native services
  release actor and caption objects and resolve resource tags.
- Studio dispatches frame and start events from the C89 tracks. Rewind uses
  the same event search as Marcus preview. Actor and caption insertion
  and removal use the C89 start track directly, as does actor replacement.
- Studio edits camera cuts, pauses, backgrounds and queued sounds directly
  in the C89 tracks. Scene trimming and background replacement use the same
  sound-tag cleanup as scene disposal. Sound editing and saving copy track
  packets through one C89 operation that reacquires the payload after
  allocation.
- Studio seek, replay, range extension and prerender scheduling use the
  C89 frame track and actor and caption lists directly. Studio, Marcus
  preview and scene archive writes share the opening-camera traversal.
- Studio's C89 scene owner holds the frame and start tracks and the
  scene's resources directly. Failed loads unwind the rows present in
  each track. Native accessors read the owner for the movie, background,
  thumbnail and cached sound. The owner also records the active background
  tag used to resolve camera resources.
- Studio's C89 scene owner keeps the primary actor and caption selections
  with the borrowed scene rosters. Content edits, undo and thumbnail drawing
  call the C89 selection policy directly. Studio supplies visual effects and
  notifications.
- Studio's live scene metadata and playback cursor share the C89 owner with
  the event tracks and rosters. Loading fills that state directly, and the
  C89 title reader runs after both event tracks load. Saving, seek, replay,
  trimming and playback startup use the same scene state.
- Studio's live scene sound packets and stored sound edits use the same
  C89 child and tag records. Packet copies, undo, playback, and cleanup use
  those records directly. The native host supplies resource operations and
  the C89 codec writes the legacy 20-byte tag records.
- Marcus sound imports, built-in sound copies and cue edits use private C89
  archives over SDL streams. The C archive owns the live index, payload
  blocks, packed decoding and save. The host supplies historical text
  conversion and audio normalization.
- Marcus materializes scene, camera, actor, animation and costume edits
  through the same private archive. Object clipboard transfers and
  storyboard resource generation, embedding and export also use it.
- Marcus reads and saves 2-D captions through the private archive. C owns
  the caption edit transaction and retains the stored TEXT extent through
  geometry and formatting edits.
- Shared Preview writes animation and costume track drafts, 3-D text
  materials and preview font bindings through the private C89 archive.
  The native C file provider opens the drafts, and material textures use
  the same destination file services as their headers and transforms.
- The strict C89 syntax checks cover the migrated engine and native services
  and the Marcus C frontend. The standalone C-only probe exercises actual
  file open, seek and model reads. The live shared session still needs
  end-to-end verification with C-only resource and renderer integration.
- The chunky-file slice now reads CHN2 headers and GG indexes in C89 and shares
  live chunk/child lookup, enumeration and graph validation through `kauai-core`.
  It also accepts GG indexes with unpadded rows, as used by some v3dmm
  content archives.
  The subsequent slices below migrate writable groups, free maps, writes,
  embedded-forest decoding and stored-name policy.
  Studio and Marcus use the same C binding for writable row, child and name
  edits, table loading and CHN2 directory writes. The C owner binds the
  live index to both file heaps, handles deferred free maps, runtime IDs
  and cached payload locations, and runs Save and Save a Copy. The host
  supplies file operations, target names and diagnostics.
- Dense/allocated string-table mutation, searches, packed-string reconstruction,
  legacy byte maps and portable encoding conversion now use C89. Kauai supplies
  object/header adapters; Windows supplies native code-page and locale services.
- The collection storage foundation now owns `GroupBase`'s two buffers in C89,
  including allocation lifetime, growth/fallback policy, locks, duplication and
  ordered I/O. Arrays, groups, string tables and chunk indexes no longer use HQ
  handles through `GroupBase`. Host fixed-memory diagnostics and DataBlock
  callbacks remain C++.
- Dense/allocated array and group mutations and GL/AL/GG wire-header policy now
  use C89, including slot reuse, padded byte transfers and merges. The native
  classes retain object/pointer/diagnostic adapters.
- GST headers, memory-stream storage/edits, live file-piece lookup/fetch,
  DataBlock range/unpack policy and packed-envelope decode dispatch now use C89.
  Host callbacks still provide HQ ownership, file access and allocation diagnostics.
  KCDC/KCD2 algorithms and packed encoding now also use C89, preserving exact
  native encoder bytes and decoded results. Primitive host allocation/lock
  services remain C++ callbacks.
- File-piece storage/lifetime, split/merge, memory/file/cross-stream replacements,
  rollback and compaction now use an owning C89 piece table. File references and
  positional I/O are host callbacks; a native GeneralGroup object is no longer
  required by FileByteStream.
- DataBlock byte/HQ I/O routing, block/file copying, handle detach/normalization,
  codec HQ transactions and block packing now use C89 policy. Host callbacks
  retain physical allocation, locks and file I/O.
- DataBlock now owns a C89 state record, including file/HQ lifetime, adoption,
  replacement, temporary-storage selection and file materialization. Pack/unpack
  commits and prior-file releases also live in C. Native diagnostics and primitive
  services remain callbacks.
- FileByteStream destination-window orchestration and FileLocation text/BOM/
  encoding-selection policy now use C89, with bounded fallback buffers and
  explicit guards for legacy write-window overshoot. Host code-page conversion
  remains a callback.
- CHN2 index persistence now computes index/free-map positions, serializes the
  fixed prefix and commits index, optional free map and header in C89. Existing
  collection serialization remains shared.
- Whole-file save sequencing, packed chunk relocation, empty-offset handling,
  file/map reference transitions and recovery after commit/naming failure now
  use C89. Filename resolution and physical file services remain native.
- Save-a-copy now uses C89 for pinned record traversal, payload-copy/insertion
  order, destination locations and final commit. First-fit free-space allocation,
  adjacent-hole coalescing and logical-tail trimming also use C89. File selection
  and physical I/O remain native services; free-map loading now uses C89 below.
- Unique chunk numbers, low-level insertion, replace/create rollback, payload
  commit, runtime-ID invalidation selection, reference decrement and deletion
  sequencing now use C89.
- Graph enumeration and its owning stack, descendant searches, child adoption,
  count-overflow rollback, unlink/deletion and child-ID reordering now use C89.
  Native facades retain graph/index lookup and byte-transfer primitives.
- Payload/child swaps, chunk identity moves and parent-link repair, graph
  copy/clone sequencing, the owning copy-number map, runtime-based graph matching
  and runtime-ID allocation now use C89.
- Compact-index runtime-ID storage, chunk-name storage policy, serialized String
  read/write policy and codec registration now use C89. Reopen transfers runtime
  cache ownership explicitly; native code-page conversion, expanded-index fixed
  records and physical storage remain host services.
- Embedded forest export/import now uses C89 descriptor encoding/decoding,
  preorder serialization, parent-stack ownership and child reconstruction.
  Native facades retain destination file/container creation, payload transfer
  and index insertion primitives.
- Free-map ownership, storage, lazy read/discard policy and serialization now
  use C89. Index materialization owns reusable C scratch storage, assembles child
  records and sequences legacy-name conversion through the host text callback.
  Native DynamicArray free maps and index-loader C++ vectors are removed.
  Native allocation diagnostics and physical services remain adapters.
- Main/extra storage selection, zero-size allocation rules, cache copy/rollback
  and read-through fetch fallback now use C89. Cached location publication
  preserves runtime IDs and other metadata. Native callbacks provide C heap
  access, file creation/copy and fixed-record updates.
- Container option mapping/latching, mark/zero-reference cleanup, packed/forest/
  loner mutation and reopen ownership sequencing now use C89. Failed reopen
  restores the prior index, files, free maps and compact runtime cache; replaced
  or rejected owners are disposed after publication.
- Open/create sequencing, existing-owner lookup and associated-resource disposal
  now use C89, including partial construction cleanup and shared file references.
  Native class allocation, name resolution and physical file primitives remain
  adapters.
- Resource-cache tables, cacheable-object reference/detach/priority policy,
  eviction and resource-manager lookup/ownership now use C89. Two-word signed
  arithmetic preserves wide resident accounting without C99 types. Native
  callbacks retain class allocation, readers, file/reference primitives and
  virtual dispatch; these adapters still require replacement.
- Registry links now belong to explicit C contexts; forest destination construction
  and failure cleanup also use C89. The native facade still supplies the default
  process context and physical file/object primitives.
- The persistent container owner record is now C89: files/index references,
  free maps, runtime cache, flags and deferred-map offsets no longer have native
  duplicate fields. Save publication, storage-policy views and file error
  aggregation/reset also use C.
- The writable chunk index now owns C table storage and compact/expanded C
  records. Group-object allocation, mutation, locking, size/flag access and wire
  output no longer require GeneralGroup or native record methods.
- Deletion, adoption cycle checks, live copy, and graph matching now walk the
  same C89 view of the writable chunk index. C89 owns the walker and resolves
  chunk identities again as row positions change. The native archive exposes
  a borrowed editor for record and allocation primitives. Adding and replacing
  payloads attaches transfer buffers for the duration of each operation.
- Tag open/save/duplicate/close, child construction, fetch dispatch and cache
  clearing now use C89. Tag lookup uses the shared cache and resource manager
  for both editable and read-only archives. Local tag open and save call the
  shared C89 graph copier directly with borrowed file or cache bindings. The
  C tag list owns group storage and preserves legacy sort, duplicate and
  borrowed-reference behavior.
- The source catalogue now owns C records, path handles and manager references.
  Local/media decisions, cached misses, retry/install sequencing, ordered manager
  construction and file routing use C89. Source names now use owning C storage,
  including SID/name lookup, merging, splitting, provider dispatch and GST writes.
  Studio's external content tags use C89 resource managers and caches. Read-only
  sources use the validated C index and native C file provider shared with Preview.
  Media sources and open live archives keep their shared archive graph, including
  across file-cache reopen. Camera backgrounds and sound playback use those
  caches directly.
  Studio loads movie source names through the shared archive reader and autosave
  owns the source GST block through serialization and child adoption in C89.
  Local/media directory search order also uses C89. Physical filename/drive calls,
  native locale services, UI prompts, engine objects and final callers remain.
- Studio embeds the C89 movie state for its working archive cache, actor table,
  movie number, actor-ID limit, title and scene count. Studio opens and creates the
  working cache directly. Autosave, document-local tags, scene and actor
  loading, and scene composition and undo borrow or retain that same C89 cache.
  Empty initialization, transactional load/replace, save ordering and roll-call
  tag cleanup and marshalling use C89. The owner creates roots and replaces
  roll-call links through the shared archive writer. It loads roll calls from
  the owning resource cache. Studio opens sessions for movie
  loads and scene switches from the live graph in C89. Studio's version check
  and Preview's session opening share the C89 graph root reader. The C owner
  resolves and releases its live cache directly, and movie loading and scene
  composition use the same graph binding. The C++ movie data translation unit
  is out of the build. Native bindings supply filesystem access, text
  conversion, allocation and diagnostics.
  Runtime and wire roll-call names/extras, editing buffers, GST
  loading/translation and serialization use owning C storage. The runtime
  actor table lives directly in the C movie state.
- Scene metadata, counted names, transitions and live track headers use the C89
  records directly. The shared C89 codec validates and writes frame and start
  event groups for Studio saves and archive-backed fixtures. It also handles
  header I/O, creation and child replacement with rollback. The C++ scene data
  translation unit has been removed from the build. Studio still binds native
  chunk-title I/O and runtime scene objects through its caller facade.
- Actor persistence now uses C89 from live Studio save and load through header
  normalization, checked ID adjustment, PATH and GGAE storage, embedded tag
  opening, template selection, and legacy lifetime recovery. The 40/44-byte
  headers, mixed-width Add angles, resource order and partial-save behavior are
  retained. Studio and Preview share the typed decoders. `movie-chomp`
  reads ACTR and PATH blocks through the C89 codecs. Native fixtures use
  the same block readers and writers as the engine. The C++ actor data and
  track translation units have been removed from the build. Native services
  supply resource access, archive storage and cross-archive copy diagnostics.
- Actor track state, table/tag ownership, transactional creation/cloning, tag lookup
  and ordered cleanup now use C89. Studio and preview borrow typed views of the
  tables they own in C. Preview also uses C for draft cloning and event-track
  replacement and rollback. C89 binds the selected cache's event chunk and
  decodes it directly. Costume and animation drafts reuse Studio's C actor
  track writer. Native services supply cache resolution, scratch-file creation
  and saving, tag references and body/costume operations.
- The portable movie session loads and owns the same typed PATH and GGAE tables
  used by Studio and preview. Its route view checks node reads during evaluation,
  and malformed tracks preserve caller outputs and report bad-file errors.
- Actor value-state initialization, rewind/origin updates and pure events now
  use C89, together with route advancement/interpolation and guarded 16.16
  arithmetic. Studio, Marcus and the session store the same C actor state.
  Studio's normal seek, frame, event and pose calls update that state directly.
  Native resource effects and editing adapters still remain.
- Actor one-frame command sequencing now uses C89-owned sequencer state. Entrance
  pre-scan/order, acknowledgement protocol, sound suppression, cel latches, failure
  continuation/abort and result flags execute in C. Native table access and
  effect callbacks remain temporary facades.
- Actor step metadata policy, lifetime/cache calculation, stalling, backward steps,
  quick backup and outer seek command sequencing now use C89. Per-step rollback,
  partial progress, callback observations and the enabled retail fixes are retained.
  Studio seek reads its first and last frames, recording state and dirty lifetime
  flag directly from the C89 actor owner. Studio and Marcus animation edits bind
  their lifetime fields to the same C89 updater. Studio and Preview resolve
  action step distances through the current template slot and the C89 BRender
  action reader. Their resolver follows template replacement and undo. The C++
  actor timeline translation unit has been removed from the engine build.
- Actor pose evaluation, weighted route orientation and fixed matrix/angle math
  use C89. The C89 renderer binding publishes the resulting matrices to
  BRender. Studio and Preview use the C actor state and track services directly.
  The C++ route, pose and evaluated-state translation units have been removed
  from the engine build. The original numeric and frame traces exercise the C89
  entry points, including matrix and route output aliasing.
- Actor event dispatch, partial action/cache state, entrance costume rollback and
  material fetch/apply/release ordering use one typed C89 binding in Studio and
  Marcus. The C binding owns the entrance costume snapshot, applies material
  effects through the body owner and reads template action metadata. Marcus
  timeline evaluation uses the same state policy on its private track with
  body and sound effects disabled. Preview track replacement owns its costume
  rollback snapshot in C89. Hosts supply resource lookup, visibility and
  audio or cue publication hooks.
- Actor runtime sound dispatch and motion-match selection now use C89, with
  C-owned motion-list storage shared by Studio and Marcus. Replacement, cloning,
  imported-tag updates, priority choice and fetch/queue/release failure ordering
  execute in C; native resource/device implementations remain.
- Studio and Marcus dispatch sound events directly from the C89 actor event
  table. Ordinary playback resolves local tags and writes them back to the
  table before fetching audio. Preview selects ordinary and motion cues and
  attaches the actor and frame in C89. Motion-match bindings borrow their tags
  from the track. Studio sound edits use the existing C89 event editor to update rows,
  and actor and scene sounds use the same typed movie tag resolver.
- Sound setting/default insertion, volume edits, queries, deletions, frame sound
  detection and bulk tag-resolution policy now execute in C89. General event
  deletion also uses C for cursor updates and sound-indicator ordering. Native
  services retain resource/device operations and undo integration.
- General actor event insertion, merge scans and insert/merge/apply sequencing
  now execute in C89, including cursor updates, sound-queue identity, Move
  accumulation and lifetime-range notifications. Sound editing calls this C
  editor directly; its temporary native `insert_apply` callback is removed.
  Resource/body services and final facade removal remain.
- Actor action changes, step reservation/insertion, action fill and transform fill
  now execute in C89. Action edits call the existing C sound editor and event
  evaluator directly. Metadata failure, partial edits, lifetime invalidation,
  freeze/step ordering and borrowed transform-comparison views are retained.
  Stage entrance/removal, recording, undo and queue/runtime integration remain.
- Costume setting and costume fill now execute in C89, including custom body-set
  resolution, reservation, current-to-incoming comparison, tag-aware deletion and
  resource release ordering. Native services retain material/template/body lookup;
  these resource/body implementations still need conversion.
- Route-point insertion, event relocation after node insertion/deletion, event
  searches, reachable-subroute lookup, single-frame Add deletion, truncation and
  forward deletion now execute in C89. Hide/reset/rewind sequencing is also C,
  using native table/body/default-costume primitives. Epsilon clamping, wrapped
  offsets, held-frame handling, dirty/range ordering and terminating event/tweak
  ordering retain the preceding implementation's behavior.
- Backward deletion and initialization-event propagation between subroutes now
  execute in C89. Orientation weighting, angle averaging, body-position policy
  and lifetime/recording-cache decisions are shared C as well. These edits
  call the C89 seek evaluator directly. Native services supply body/template
  metadata, primitive BRender distance math and scene effects.
  Copied tagged payloads now retain their own references before merge/application,
  fixing the borrowed-copy ownership bug without changing logical event data.
- Actor placement now executes in C89, including authored-point detection,
  camera fallback and clipping midpoint, floor projection and text height.
  The native adapter only queries the background/camera and template kind.
- Stage entrance/removal and whole-subroute deletion now execute in C89,
  including reservation order, early cache extension, neighboring-event
  inheritance, position/step/freeze sequencing, hide/default/rewind and seek.
  Removing an entrance can reveal an earlier subroute that then receives Remove.
  Scene admission, roll-call placement, explicit stage entry with undo and
  the cut command's surviving-actor path call these C89 stage operations.
  Studio binds the live actor and its scene, template and renderer effects.
  Roll-call placement captures and resets its undo snapshot through the C89
  actor owner before passing ownership to the view.
- Recording validity, record-step sizing, begin/move/end sequencing, mouse
  smoothing, route sampling, ground clipping and rejoining now execute in C89.
  Timestamp differences wrap at 32 bits; displaced event/tag handling, end-of-
  route freeze/step and BUG1961/BUG1973 behavior retain native ordering. Studio
  recording rolls back through the C89 actor owner, which restores the snapshot
  and seeks to the saved frame. Marcus advances draft recordings through the
  C89 Preview evaluator. Native services supply BRender distance and Studio's
  scene-wide seek.
- Local/world rotation, normalization, scale/stretch, route tweaks and composed
  movement now execute in C89, including orientation weighting/angular throttling,
  ground clipping, event fill and partial-failure ordering. Sooner/later subroute
  shifting is C89 too. Studio evaluates placement from the live C89 actor and
  template owners and locates the body through the C89 BRender binding. The
  same owner path positions seek targets and updates cached orientation on
  intermediate frames. Preview applies its draft and live placement policy
  through the shared pose evaluator. Native callbacks retain scene operations,
  cached origin publication and scrollbar notification. Undo,
  remaining actor/movie/scene integration and final facade removal remain.
- Actor construction/disposal, duplication, reset and undo restoration
  operate on a live C89 owner with evaluated state, recording state, lifetime,
  origin, resource handles, template tag references, and the owned track and
  motion-sound tables. C creates, clones, swaps and disposes those tables
  directly. Studio and preview use the motion-sound store without a native
  wrapper. The native actor supplies resource operations, renderer effects
  and view invalidation.
  Actor undo creation, toggle, redo and snapshot ownership
  now execute in C89 too, including name swaps, replacement/removal, failure
  ordering and sound-queue selection. Scene/body/resource implementations
  and remaining edit integration still need conversion. Composite
  move/rename undo now uses C89 for factory/disposal, child reference ownership,
  ordered context propagation/dispatch, name swaps and partial failure policy.
- Studio and Marcus preview replace live text actor templates through C89
  using the same BRender body adjustment and cel selection operations.
  Studio releases and adopts template owners directly, repositions the live
  body with the old template and prunes costume events using the new body set
  count. Preview adjusts and poses a duplicate body before committing its
  template and body handles. Studio's actor
  prerender decision and pull-tool world coordinates also execute in C89.
- Actor edit transactions for action changes, stage add/remove, normalization,
  costumes, sound binding and deletion now execute in C89. The transactions
  call the C89 owner and edit functions directly and sequence snapshots,
  rollback, undo registration and optional snapshot transfer. Studio's
  non-undo stage, costume and normalization entry points share those owner
  operations.
  Studio's movie controls call the C89 transform owner and the costume and
  sound undo transactions directly. Sooner and Later record the destination
  frame in their undo state after a successful seek.
  Sound binding marks undo for sound playback. Deletion reads its cursor,
  entrance frame and surviving events from the C89 actor owner and refreshes its
  lifetime through the C89 updater. Deletion and stage edits call the C89
  route editor and actor seek directly, including seeks after switching
  subroutes. C89 clones, registers, resets and releases the snapshots. All
  edits require a snapshot before they run, and a failed removal releases its
  snapshot after rollback. The remaining movie, scene, body and resource
  implementations still require conversion.
- Full-actor and route-only copy use the C89 actor owner directly. C allocates
  the copy through the shared actor factory, slices typed routes and events,
  sequences tag retention and merges, rewrites current cels and event
  locations, and rewinds or disposes the destination. Studio supplies resource
  callbacks, movie sound-tag resolution and BRender distance.
- Route paste uses the C89 owner for path splitting and splicing, tagged-event
  removal, later-subroute index shifts, floating and terminal steps, and body
  positioning. Studio route editing and Marcus preview animation drafts share
  the C bindings for path and event table mutation and reservation.
  The movie controller calls the C89 route editor, actor owner and undo factory
  directly. Paste failure keeps the edit prefix. Undo failure restores the
  snapshot onto the current selection. Movie 3D text edits share snapshot
  capture and release, with Studio handling template rollback.
- Full actor paste uses the C89 owner and typed tables for retiming, sound
  adoption and row removal, with shared scene binding and tag ownership.
  Text template transfer uses the shared C89 tag saver. Movie sound
  resolution and saving use the same tag services, and cross-file sound
  copies use the shared chunk copier before movie adoption.
  Actor paste checks, saves and adopts its sounds through those C89 services.
  Actor sound editing uses the same movie binding for local sound adoption
  and bulk scene-tag resolution.
  The scene controller calls the C89 paste operation before admitting the actor.
  Scene actor undo and redo use the C89 actor owner to clone and reset the
  snapshots for actor addition, deletion and replacement.
  Studio actor edits and Marcus preview costume and animation drafts share the
  C event table binding for row mutation and tag ownership.
- The actor clipboard owns its counted name in C and calls the shared C actor
  copy and reset-duplication paths. Studio supplies the localized label and
  movie/view hooks. The movie edit controller also routes Studio's movie-view
  clipboard commands and pointer clicks, including actor cuts, route-only
  paste and text-box format priority.
- Playback, movie-data, container-reading, string-storage and collection slices are implemented; whole-engine conversion
  remains incomplete. The new library builds independently with a C-only
  toolchain and has strict C89 and standalone C API checks. See the
  [dependency boundary and build commands](docs/code-map/library-split.md#c89-engine-backend).

### Backend contract

- Build the shared backend as C89/C90 with extensions disabled. Check its own
  sources and public headers with `-std=c89 -pedantic-errors` and mixed
  declaration/statement diagnostics. Include the headers from both C and C++.
- Use opaque handles, plain C records, explicit ownership and lifetime rules,
  integer results and explicit error reporting. No C++ types or exceptions
  cross the interface. Use explicit context creation/destruction rather than
  relying on application globals and hidden initialization order.
- Define portable integer types using C89 facilities and checked widths; do
  not require `stdint.h`, `long long` or LP64/LLP64 assumptions. Preserve wire
  widths, byte order, signed arithmetic semantics and chunk references.
- Supply host services through C callbacks/interfaces for streams, content,
  rendering, audio output, clocks, fonts and diagnostics. Keep SDL, native
  windows, dialogs, registry access and application UI outside engine policy.
  External libraries may use newer toolchains behind documented C interfaces;
  that does not permit project-owned engine logic to stay in C++.
- Both hosts call one implementation for each migrated operation. Temporary
  C++ facades translate existing calls and records without retaining a second
  evaluator or playback policy. No permanent Studio/Marcus engine forks.

### Conversion sequence

1. **Map dependencies and establish the C89 target.** Inventory `engine-core`,
   `engine`, Archive/Preview, Marcus playback and the Kauai/BRender services
   they use. Assign each responsibility to backend or host. Add a backend
   target, public C header and strict checks, with ownership and error contracts
   sufficient for the first migrated operation. Record remaining C++ backend
   dependencies explicitly; a bridge does not mark them converted.
2. **Convert the first shared behavior slice.** Move startup, render, clock,
   and caption scrolling state and decisions into C89 and
   route both Studio and Marcus through it. Keep presentation and device
   output in hosts. Retire the replaced C++ logic after regression validation.
3. **Convert engine foundations and data access.** Move required memory,
   collections, strings, errors, streams, codecs and chunky-file operations
   to C89 services. Reuse the content VFS. Convert movie/scene/actor/text/sound
   records, version checks and resource/tag lookup while preserving stored
   formats and missing-content behavior. Migrate Archive callers through the
   shared C interface instead of adding a separate Marcus reader.
4. **Convert evaluation and playback.** Migrate actor routes/tracks, state,
   poses, actions/cels, seeks, scene changes, sound queues, captions and
   transitions in dependency order. Adapt Preview and Studio rendering to
   consume the same evaluated state. Keep BRender behavior and host renderer
   adapters compatible while converting the required project-owned wrappers.
5. **Convert editing and persistence.** Move movie/scene/actor mutations,
   undo/redo data and save/load operations into the backend. Keep Studio UI
   commands as callers. Preserve retail file versions and references, including
   embedded assets; retain existing VMM/VXP support through the shared services.
6. **Cut over complete engine operations and remove legacy paths.** Start with
   the shared open and seek milestone below while work in groups 3–5 continues.
   With each cutover, switch both callers, retire the old backend path and
   verify the migrated operation with a C-only consumer. Finish with the full
   engine linking without project-owned C++ engine dependencies. Record
   external runtime and toolchain requirements.

Steps 3-5 are dependency groups, not single large rewrites. Land small,
reviewable slices with both callers updated and validation recorded for each.

### Marcus UI: convert the entire GUI to ImGui through cimgui

The ribbon, transport, settings, timeline, picker dialogs, text entry and
storyboard widgets now use cimgui in one Dear ImGui context. The C89 views use
standard widgets for controls and text input and ImGui drawing APIs for
specialized movie and timeline artwork. SDL provides platform and rendering
services. See the [current Marcus boundary](docs/tools/marcus.md#c89-boundary-and-checks).

- Scene and frame organiser selection, frame scope, zoom and thumbnail cache
  now live in C89. The organiser submits scene/frame requests through the
  existing isolated preview worker API. Camera angle and storyboard commands,
  background and actor/prop selection and filtering, and their thumbnail
  scheduling now also live in C89. The background preview adapter handles
  asynchronous jobs and disk caching. The movie browser now uses C89 for
  navigation, selection, filters, sorting, recents, favourites, preferences
  and thumbnail scheduling. Its worker exposes filesystem, ZIP and movie
  preparation services through a C interface.
- The preview helper uses C89 to sequence frame, camera, model and live
  text requests. C89 crops the fitted camera canvas and streams thumbnail
  rows through the MPR1 codec shared with the browser cache and pipe
  readers. The native adapter reads formatted input and binds Preview.
- Prop transform gestures, numeric fields, edit previews, commits and restores
  now use C89. Cimgui owns the shared context and frame. Prop and storyboard
  light controls share C89 clipping and snapping through a narrow C binding
  to ImGuizmo. The C89 storyboard controller owns shot, paint, camera and light
  commands, gesture state and commit decisions. A C interface exposes draft
  storage, palette matching, preview geometry and native movie edits.
- Include each converted source and its public C interface in `marcus-c89`.
  Run the relevant existing headless checks and record validation for each
  slice. Add Marcus UI tests only when the user requests them.

Cimgui owns the application widgets and C89 owns their application state and
decisions. Dear ImGui, cimgui's generated implementation, ImGuizmo and their
backend bindings still require C++. The shared engine has its own C-only
completion gate.

### Regression gate for each slice

Use the existing [playback regression corpus](docs/tools/playback-regression.md)
and [Playback Review](docs/tools/playback-review.md) as the primary playback
safety net. Run both SDL Studio and Marcus explicitly; the runner's default
player set does not include Marcus. Keep movie/content hashes, player builds,
configuration and capture environment recorded with the evidence.

- Establish pre-conversion results for affected cases, then compare both hosts
  after conversion with the same inputs. Record the cases and behaviors checked
  against retail and the gaps that remain. Use retail as the `.3MM` behavioral
  reference and v3dmm as the additional baseline and reference for applicable
  VMM cases. Shared bugs are not evidence of retail parity.
- Exercise absolute seeks and normal playback, including replay where state
  reuse matters. Check images, actor/camera state, captions/scrolling,
  transitions, audio and timing as applicable to the migrated behavior.
- Treat new failures or unexplained differences as blockers for retiring the
  old implementation. Keep known pre-existing differences documented; do not
  silently update baselines or relax comparisons to hide conversion defects.
- Respect the corpus's marker-semantics and coverage limits. An inconclusive
  timing result or an untested feature is not a pass. Add focused headless
  coverage for affected gaps; do not add Marcus UI tests.
- Run relevant existing engine and format tests. In a validation configuration
  with `BUILD_TESTING=ON` and `REQUIRE_C89_CHECKS=ON`, run CTest with
  `-R '(c89-syntax|^marcus-c89)$'`. Use a Marcus-enabled configuration to check
  both the engine and Marcus. Record the checks that ran.
- For edit/save changes, validate edit, undo, redo, save and reopen semantics,
  wire layouts and chunk-reference integrity. Reopen the produced `.3MM` in
  retail and check the affected behavior. Compare saved movie semantics and
  allow legitimate container layout differences.

### Immediate next work and completion

**First shared cutover.** Open a retail-format `.3MM`, resolve its resources
and seek to an authored frame through one C89 movie session API used by SDL
Studio and Marcus. Reuse the native file services, chunky reader and codecs,
content VFS, resource resolution and actor/scene evaluation already in C.
Keep host presentation and device output outside the session.

1. The standalone C movie session now owns the loaded chunky index and reads
   the MVIE root and SCEN headers by authored slot. `engine-native-chunky-test`
   runs this path on real files with `--movie`. Six archived `.3MM` movies
   matched the legacy dump for root and scene metadata, and the scene frame
   ranges in three hash-matched fixtures agreed with retained retail seek
   captures. SDL Studio and Marcus now use the shared C89 movie directory
   over their loaded chunk graphs to open and select scenes. SDL Studio
   resolves live slots and Marcus reads the ordered scene headers at open.
2. Extend the session to resolve movie and retail content resources and seek
   to an authored frame. Cover actor and camera state, repeat seeks and the
   applicable missing-content behavior with real files. Document which
   retail captures exercise the path and which behaviors they cover. The C89
   session now evaluates camera cuts and resolves the selected `CAM` through
   the movie's embedded background or a caller-supplied content archive. It
   also evaluates actor route, action, cel and root pose from embedded or
   supplied templates, including procedural text actions. The C resolver now
   maps authored source IDs to mounted content and selects archives by chunk
   identity. The standalone `--seek` probe exercises actors and cameras from
   one retail content directory. The same session can now resolve each
   on-stage actor's body hierarchy, material set indices, authored model
   bindings and local part matrices, including generated 3D text glyphs.
   The body query replays default costumes, custom costumes, generic
   materials and action cels so that retained model bindings use the prior
   effective model. The standalone `--mesh` probe loads those models from the
   owning template or font archive and composes world transforms from the
   body tree. SDL Studio and Marcus now read the same authored source-table
   rows as the standalone session. Mounted archive enumeration uses one C89
   VFS extension filter. The standalone resolver, SDL Studio's resource
   manager and Marcus preview now use the same ordered C89 resource search.
   Host-specific mount setup, renderer material and texture loading, and
   rendered output remain open.
3. Switch both hosts to the same session for the covered operations and retire
   the superseded backend paths. Root, scene and source directory queries and
   ordered resource search now share the standalone policy. Marcus seek and
   Studio rewind now share the standalone event selector over their live
   timelines. Studio, Marcus and the standalone session now share the C89
   scene frame transaction, actor seek, frame event and frame effect drivers.
   One C89 actor playback driver now composes the seek, per-frame step and
   display effects. It evaluates cached entrances, carries Studio's dirty pose
   across intermediate frames and preserves each host's quick-backup behavior.
   Studio also delegates current-frame actor sound replay to C89.
   The actor event driver calls typed action, body, material, and sound
   services. Studio and Marcus share the native body and template bindings,
   and the standalone session supplies its C89 archive and body operations.
   The standalone seek returns one camera and actor snapshot after reading the
   scene start group once. Studio and Marcus now retain the validated C89
   session over their opened chunk graphs. Studio resolves live scene slots
   through it, and Marcus uses it to read the scene and source directory.
   The three paths now share embedded actor template binding and exact
   camera-slot lookup. Both renderers apply the camera binding evaluated
   by the session from the selected slot and the active background graph.
   The renderers use the supplied colour and depth keys and read placement
   points from the same decoded CAM. Live timelines still select the slot
   so authored cuts and camera edits use the same resource path.
   The standalone evaluator and live renderer bodies share cel wrapping and
   apply the same evaluated model and local matrix bindings. Live playback
   evaluates from cached action tables. Regular templates use the same exact
   model lookup as the session, and generated 3D text continues to resolve
   glyphs from its font. Part-set mapping is shared for generic and custom
   materials. The session and live costume cache resolve the same exact
   `CMTL` child and per-slot material and optional model keys before
   application. Default costumes share first-row selection from the
   authored table and costume discovery in child order for older templates.
   Studio and Marcus apply the same C89 body pose used by the standalone
   evaluator. Root matrix composition is shared with the session's mesh
   path, including route translation and any orientation offset.
   The live body record owns the composed root and local matrices, part
   parents, retained models, and material bindings. The record supplies
   the native draw tree and preserves the evaluated state through duplicate,
   restore, and shape edits.
   Studio and Marcus submit through a common C frame record for
   the world, camera and colour/depth targets. It owns the temporary render
   and picking targets in Marcus and borrows Studio's live world and buffers.
   The session can now return an owned frame with the selected camera and
   effective body bindings for all actors in a single seek. It reads from
   either standalone streams or the chunk graphs already opened by the
   hosts. The graph path can also read templates, fonts and other content
   directly from loaded archives. The live ChunkyFile graph, actor ID edits
   and scene header and transition edits now share C89 payload ownership and
   decoding. They consume a bounded stream while C holds the source file or
   decoded memory. The Archive preview directory and inspector now use a C89
   payload cache. It retains the packed and decoded size limits and supplies
   bounded streams to the directory, payload pages, actor headers, and string
   tables. C89 validates and owns the decoded string table, including page
   ranges and per-entry extra bytes. Archive presents the page as UTF-8.
   Both hosts submit live actor bodies from the C89 bindings. Marcus renders
   and picks with temporary trees built from those bindings and holds the
   body and standalone model references through the operation. Studio
   applies the bindings to its attached tree before drawing.
   Both live renderers now receive one C89 frame record with the selected
   projection camera and ordered, retained body bindings. Studio uses the
   attached world order and Marcus preserves visibility order for drawing
   and picking. The live frame is assembled from the current host state,
   including unsaved edits. Studio rendering and prerendering and Marcus
   rendering and picking now borrow reusable body-list storage from their
   retained movie sessions. Each draw holds its own camera and body references.
   Both hosts now use the C89 BRender binding to submit the published camera,
   stage lighting, actor tree and colour and depth targets to the renderer.
   The binding also performs both hosts' BRender pick queries. Studio consumes
   actor and depth hits, and Marcus Preview refines hits against prepared faces,
   transformed textures and the authored background depth.
   Body bounds and highlight transforms now use the C89 renderer binding. The
   shared fixed-point face test rejects unrepresentable ray depths, allowing
   the complete Preview picking fixture to run on x86 as well as x64 and SDL.
   Both live scene loaders now read the SCEN header and its validated start
   and frame event rows through the retained session. The same C reader also
   supports individual scene chunks and Studio undo snapshots. Live timelines
   apply those rows through native resource and editing adapters. Marcus now
   uses the C live record as the authority for selection, readiness, frame
   range, current frame and camera. Rendering and picking read that state.
   The public preview information is published from the same record. The
   retained session now coordinates live seeks and commits the cursor before
   notifying observers in both hosts. Studio prerendering can submit a
   prepared pose during the seek. Render packets carry the live publication
   alongside the selected camera and body bindings. The standalone evaluator,
   Studio and Marcus now load ACTR headers and their slot-zero PATH and GGAE
   tracks through the same graph reader. Both live hosts decode directly into
   C-owned actor path and event tables. Playback, edits, undo and native
   saves share that storage. Track creation, cloning, tag opening and
   cleanup run directly in C. Marcus reads animation metadata from a
   private C track copy so replay can update frame caches safely.
   The standalone archive editor and live saves share the PATH layout
   and the GGAE event table and writer.
   The standalone evaluator
   and the native template cache share the template header decoder and the
   C-owned ACTN, GGCL cel and GLXF matrix representation. Snapshot seeks load
   the matrix table on first body evaluation and cache it per action. Live
   actions resolve ACTN, GGCL, GLXF and GLMS through the C89 resource cache and
   decode them through C89 blocks. Decoded GLMS tags live in the C collection.
   The same C89 template reader loads GLPI, GLBS and authored GGCM tables into C-owned
   collections in both paths. Live templates resolve the root and child links
   through the C89 cache and decode their payloads through C89 blocks. The
   snapshot retains the template state, reuses
   its authored costume table across resets and computes the set count during
   hierarchy decoding. The live cache builds older templates' CMTL choices
   in child order. Generated 3D text uses the same part-index and costume
   collections. Body construction and reshaping validate borrowed index views
   in C89, and each part binding stores its own parent and set indices.
   The C89 BRender binding
   lays out, initializes, copies and relinks the live actor tree and owns the
   shared selection material. Live 3D text generates
   its cels and matrices directly into the shared C action tables, which the
   action adopts. C resolves and reads its descriptor through the live cache
   or archive graph and writes the descriptor child through C-owned block I/O.
   The standalone evaluator uses the same matrix generator
   for its requested cel. Live BRender model construction, geometry binding
   and prelighting use a C89 library. The live model loader and standalone
   mesh reader share the wire layout. The same C89 renderer library binds
   materials, colour and shade maps, and texture views. The C89 resource
   manager now dispatches directly to each C89 cache. A cache hit skips block
   construction. On a miss, the cache owns a C file or memory block through
   the full load or fetch. The typed readers borrow that block during
   preload's size estimate and final read. Cacheable
   objects now link to the C cache directly. C handles object and cache
   references, detach, eviction and priority changes through that link.
   Native object construction, final destructors and physical file adapters
   remain integration work.
   The standalone `engine-native-chunky-test`
   already links through the C toolchain with `mm-native-files`,
   `mm-movie-content`, `mm-engine-c89` and `mm-vfs`. It runs the real-file
   open and seek checks in the standalone `MMEngine` configuration. Verify
   the host paths with the regression gate above.

#### Completed slices and remaining dependencies

Playback policy, movie-data decoding, collections/strings, block/stream ownership,
container persistence, graph operations, forest transfer and resource caches now
have shared C89 implementations behind temporary native facades. Common BASE
reference storage, retain/drop and final-release decisions, plus marked-file
release policy, now also use C89. Resource caches borrow those C counters directly;
fixed allocation/resize/free transactions, counters/failure injection and
liberation retry/reentrancy control now also use C89. BASE/HQ/fixed counter fields
live directly in shared C state. Plain/debug error-stack records and duplicate/
overflow/flush/pop/reporting/locking control now also use C89. Raw heap size/
overflow/resize policy and BASE object allocation/deletion transactions now use
C89, with native alignment profiles and host services. BASE diagnostic kind,
raw/constructed graph records, constructor attachment, validation and mark/report
scans now also use C89. Fixed-memory diagnostic records/list ownership, header/
footer validation, relocation publication and mark/report scans now also use C89.
HQ size/lock/magic records and allocation/resize/copy/free/validation/mark policy
now also use C89 through the fixed-memory providers. BaseLinkedList now embeds
C-owned intrusive links and shares attach/detach/validation policy; FileObject's
registry uses a C node head with typed owner accessors. FileObject's persistent
handle/open/flags/error state, permission recovery, close/temp deletion and
seek/read/write/resize/size/flush policy now also use C89, with native file,
recursive mutex and diagnostic providers. File factory reuse/create/temp policy,
registry lookup/cleanup/membership, rename/swap recovery and replacement policy
now also use C89. Native object allocation/constructors/destructors, the default
registry binding, virtual destruction and final facade removal remain work.
Filename's persistent type and counted path now live in C-owned one/two-byte
records. Initialization, copy/export and path/name validation now use C89,
retaining native diagnostics and prefix-only copies. Clear/extension/type-cleaning/
type-change/leaf-change/set/get rules also use C89 over that storage.
Path construction/search, existence/status/error precedence, delete/rename,
equality/same-directory, volume forwarding and directory navigation/create/move
policy now also use C89 through native filesystem and diagnostic providers.
Unique/temp candidate formatting, the shared 16-bit sequence, retry/failure
publication and temp-directory cache control now also use C89. Explicit legacy
case resolution now shares C89 exact-first/unique ASCII component matching,
iterator cleanup and failure publication, with native case-sensitivity and
filesystem providers. Enumeration now owns C filter state/storage, cursor flags
and the recursion stack, sharing traversal/filter/skip/pre-post/root/link/error
policy through native iterator and filename-view providers. Default cache
owner/configuration bindings, native BASE integration and object
lifetime, and final facade integration remain.
Current and suspended enumeration frames now use plain C one/two-byte filename,
metadata, cursor and entry records. No C++ Filename/vtable remains in recursion
snapshots. C copies preserve the legacy reference-count and diagnostic-kind
payload before publishing type/path, without retaining an object.
Windows physical file/path services now also use a C89 component: OS handles,
sharing/create modes, exact I/O, attributes, lookup/search/path buffers,
directory creation/iteration and media-error/volume calls. The C++ interface is
a forwarding adapter. ANSI and UTF-16 C-only consumers use the same backend.
POSIX physical file/path services now use the same C interface and forwarding
adapter, with a C89 implementation for lexical byte paths, retrying I/O,
cooperative locks, no-clobber hard-link renames, symlink metadata and directory
ownership. Native object/default bindings and final facade removal remain.
Native account lookup and user-data roots now also use the C89 `mm-native-users`
library. Caller-owned result records preserve Windows WNet provider errors,
POSIX effective-uid lookup/retry limits and Linux/macOS path selection. Existing
callers use a value-only C++ adapter; username UI, native object integration and
final facade removal remain work.
Settings read/write/default transactions, POSIX configuration-root selection,
Windows registry access/read-only enumeration and POSIX KPS1 file persistence
now also use C89. Native contexts own the temporary-file counter and mutex;
the C++ adapter translates values, default bindings and callback exceptions.
The existing INI frontend and final native facade integration remain work.
Recursive locking, coalescing auto-reset events, thread-token ownership and
clock-source/steady-tick services now use C89 `mm-native-runtime`. Explicit
contexts own native keys, counter and clock hook; the legacy adapter retains
process-lifetime defaults, C++ exception translation and diagnostic object-size
profiles. Raw allocation continues through the shared C heap policy. Final
default-context and native object/facade integration remain work.
Counted String copy/set/delete/append/insert, exact equality,
32-bit number parsing and control expansion now also use shared C89 over borrowed
one/two-byte buffers, retaining native copy diagnostics. Format parsing, numeric/
tag conversion, padding, output-limit and diagnostic/publication control now also
use C89 through typed C argument providers. Counted validation, zero-terminated
length, exact/length-first ordering, chunked user equality, collation fallback,
character flags, translation and ANSI convenience conversion now also use C89.
Cached byte maps live in plain C state, with C initialization/application and
native comparison-result policy. Native varargs, synchronized publication,
code-page/locale providers and final String facade removal remain integration
work. Actor event
insertion/merging, evaluation, stage/recording/transform edits, ownership, undo,
copy, route-paste, full actor-paste, clipboard, actor creation/binding and movie
sound integration control and body construction/shape disposal, duplication,
restoration, reshaping, body material/visibility updates, costume ownership,
bounds/render preparation and hit-selection policy have also moved into C89.
Body actor/material storage, per-part parent/set indices, part/set counts,
hidden count, geometry and the borrowed renderer binding live in persistent C
state owned by a reference-counted C89 body. Restoration exchanges this state
while preserving the owner reference counts and assigning both actor trees to
their current owners. Studio and Marcus Preview
use one C89 BRender adapter to submit body matrices and draw handles. C89 stores
retained model and generic material owners alongside their draw handles, holds
costumes by set, and shares these operations across live edits and shape disposal.
Render admission, bounds, and part-set lookup read that state directly. C89
drives the nearest-hit and target-body queries over the host's ordered hit scan.
Actor snapshots and render scenes retain the C89 body directly. The native
adapter supplies BRender and Kauai services. Template resource factories,
header I/O, normal initialization, body creation and default-costume prefetching,
template action/model/custom resource routing, cel application/action queries
and accessory graph operations also use C89. Both hosts resolve ordinary
template actions, cel models and custom costumes directly from the template's
C89 cache binding. The cache exposes its current graph for mutable files and
its retained index for immutable archives. A single C89 template owner holds
the archive binding, counted name, parent, set and costume tables, rest angles
and counts. The 3D text form also holds its descriptor, font resolver and
generated material and action. C89 allocates the table records and their
backing storage through the supplied collection allocator.
The shared chunk editor writes template headers and names. Regular and draft
3D text saves use it to create and link the descriptor and handle rollback.
Native string and archive providers remain part of host integration.
ActionDefinition construction, header/list loading, byte-order conversion and
primitive queries use a persistent C-owned action state. C89 allocates cel,
matrix and sound table records and buffers through the collection allocator.
Live ACTN reads and generated 3D text use the same table factory.
ThreeDFont metrics, resource loading, authoring, glyph lookup and lifetime
use persistent C-owned font state. Live font loads and the standalone movie
session share metric allocation, reads and cleanup. Glyph models load through
the C89 resource cache. Authoring creates the font chunk and glyph links using
the shared chunk editor and writes the header and metrics through a C-owned block.
ThreeDText list/material construction, cel/matrix/action generation, shape/action
math, cache replacement and generated-resource lifetime now use C89 as well.
ThreeDText string/tag construction, duplication/provider inheritance, change
rollback, info queries, resource save/load/tag enumeration and localized
action-name policy now also use a persistent C-owned descriptor and controller.
MovieSoundMSND metadata loading/factories, MIDI/WAVE envelope and child writing,
MIDI import control, invalidation, tool priorities/classes and playback dispatch
now use C89 and C-owned metadata/status slots as well. Sound authoring and
invalidation edit the live archive through the shared chunk editor. MIDI event
parsing and SMF import/track merging, sampled/MIDI payload factory control,
RIFF parsing, PCM/ADPCM encoding and WAVE import control now also use C89. Cached MIDI and
SDL WAVE payloads read through C-owned blocks. Classic AudioMan resolves its
stream location through the same resource cache and supplies its COM stream
adapter. Both WAVE importers feed the prepared or original stream into the C89 sound
writer. The classic importer can pass bytes from the open source stream to
AudioMan when its pathname open fails. SDL resampling, third-party GSM/MP3
decoding, classic AudioMan/ACM codec calls and physical file/device services
remain host adapters. Sound-manager dispatch,
queue selection and pause/stop/resume policy, sampled-audio mixing, streamed
MIDI construction/seeking, priority arbitration and frame-clock scheduling now
also use C89. Mutexes, device threads, synth/decoder calls and native object
references remain host adapters; removing temporary native collection/object
facades is still part of final host integration.
Model construction/loading, prepared/unprepared wire I/O, DAT import control,
glyph geometry adjustments and prelighting lifetime/control now also use C89.
Live model loading uses C89 block decoding and bounded reads. Cache estimates
use stored lengths and update after decoding. The C89 BRender binding supplies
renderer operations. The native Model facade supplies the factory, codec and
archive bindings. C89 writes serialized model bytes through the shared chunk
editor, which also handles raw payload replacement for native callers.
Material/custom-material construction, factories, wire I/O, shade-table
replacement, texture/model reference ownership and PIX/BMP import orchestration
now also use C89. The C readers load material, transform and costume payloads
through the shared cache and fetch linked textures, materials and models with
their existing reader keys. The C author writes material and transform chunks
and links material textures and transforms through the shared chunk editor.
Native adapters supply the codec binding, object factories and BRender and
file primitives.
TextureMap now uses C89 persistent pixel/descriptor/import-owner state, header
I/O, cache factories, bitmap palette matching and standalone-file control.
Cached and direct texture reads, chunk writes, and standalone packing use the
C89 block owner and physical file services. Texture and font writers acquire
their writable blocks directly from the shared editor. Cache estimates use stored lengths.
The native pixelmap is a renderer view. Imported PIX resources are released
through their original BRender owner; bitmap import failures release decoded
pixels. Shared indexed-BMP header validation, padded pixel I/O, RLE8 decoding,
palette admission, writing and failure cleanup now also use C89. The native
bitmap facade supplies file/allocation and palette-object services.
Studio's working and background depth buffers and Marcus Preview's depth
images use the same C89 ZBMP owner. Studio's cache uses typed reference,
priority, detach and destruction operations and preserves its historical
charges. Live reads decode through C89 blocks and share the Preview stream
reader. Studio and the Marcus storyboard use the same positional depth writer.
Depth drawing clips and scans C89 regions directly.
Studio and Marcus Preview share a C89 masked bitmap owner for colour
backgrounds and scene thumbnails. Studio's masked sprites and tool bitmaps use
the same owner through typed cache and file adapters. The C owner manages
references and contiguous RLE storage, preserves stored-size probes and decoded
cache charges, and consumes memory-backed blocks after a successful byte
transfer. Native drawing borrows the C RLE view. Studio and Marcus use the
same positional bitmap writer.
World buffer/depth/region/background-cache ownership, construction order, mode
transactions, background loading and depth resampling now also use C89. The C
records are the live source for rendering, picking and export. Native adapters
bind persistent SDK pixelmaps from those records before SDK use. Graphics
operations and SDK scene setup remain host primitives. Camera matrix/clip/FOV
state, nearest-pick selection, pick-coordinate conversion, actor-root owner
traversal and rendered bounds conversion now also use C89. The render-changed
latch, begin/render/bounds sequencing, model-style traversal, temporary material
overrides, clipped dirty RGB/depth cleanup, prerendering and screen/draw control
now also use C89.
The C world buffer record directly owns the retained and working indexed and
depth buffers, the background resource-cache reference, and both damage
regions. It supplies the viewport origin for picking and the pixels for
rendering, prerendering, and export. Mode changes stage the buffers and
preserve the previous pixels if allocation or reload fails. World loads
typed bitmap objects through the C cache, applies their eviction priority,
and detaches retained depth during prerendering. Kauai supplies allocator
and decoder bindings.
Kauai presents the working surface with the existing indexed copy and window
invalidation services. BRender borrows the working pixels through its
pixelmap binding.
Current/scaled bitmap export sizing, background fill, resource/material/
callback cleanup and palette ownership now also use C89. Both live and export
depth copying use the shared C nearest-neighbor resampler. SDK/native object
representations still remain for final integration.
The C scene owner stores the live frame and start event tracks, actor and
caption rosters, and extra selection. It manages the background, thumbnail
and background-sound references. Scene creation and saving write encoded
frame and start tracks through the C collection writer.
Construction, completed-prefix read cleanup, hide/show/close sequencing and
owned scene-sound tag disposal now use C89. Scene frame
movement/replay, actor/text force loops, frame-range extension and two-pass
prerender decisions now use C89 with persistent cursor/effect-mask state.
Single-event play/unplay and start-event dispatch also use C89, including MIDI
cache ownership, pause suppression, actor/text append rollback and camera rewind.
SceneSoundEvent packet allocation/construction, duplication/group copying,
append ownership, wire conversion and per-tag playback now use C89 too. Native
tag representations and resource/queue primitives remain adapters. Scene sound
editing/query, preview/background playback, indicators and sound-undo payload
state/swap control now also use C89. Scene load orchestration, wire/runtime event
construction and actor/frame sound-resolution traversal now also use C89. The
scene loader uses the common tag service to open and unwind embedded sound tags,
and retains the document cache for background tags. Scene sound insertion,
preview input and bulk scene relinking use the shared C89 movie sound binding
for local tags.
Scene tag-collection traversal and save transactions
now also use C89, including sound adoption, wire-group construction and ordered
thumbnail/metadata publication. Pause/camera/background editing, their public undo
transactions and persistent undo payload/swap control now also use C89. Movie
commands call the C89 background, camera, pause, transition and background sound
editors directly. C89 decides whether a background replaces the current one or
starts a new scene. Scene insertion redo and persistent pause, camera and
background undo use the same scene editor after selecting the target scene.
The scene sound editor passes typed tags through native resource lookup, and
the movie command keeps document tag resolution local to the edit. Common
movie/undo services, other editing policy, thumbnail generation and
background resource implementations remain native dependencies. Scene actor/
caption add/remove, actor paste and roll-call traversal, lookups, movie binding
and persistent actor/caption undo ownership/control now also use C89. Actor/
caption internals and native undo adapters remain dependencies. Scene selection
state and actor/caption selection, toggling, bulk/tag selection, group-tag edits
and undo registration, and visible selection centroid policy now also use C89.
Typed view/object effects remain adapters. Scene forward/backward chopping, its
public undo transaction and persistent snapshot resource ownership/save/swap
control now also use C89. Background placement, movie scene undo, and chop
undo share the C89 movie scene container for insertion, removal, and switching.
The chop transaction uses the container's selected scene when it seeks the
saved frame. The container resolves scene slots from the live movie session and
selects exact archive links for slot moves, adoption, and removal. Movie
composition uses the same typed archive operations, including lookups in
cloned movie roots.
Scene name/transition editing, persistent property undo payloads/swaps,
transition-file read/modify/write and playback startup/shutdown now also use C89.
Scene thumbnail generation, cache access and dirty propagation also use C89.
Studio and Marcus read saved thumbnails through C-owned streams. C89 decodes
masked bitmaps and reads the thumbnail palette to produce RGBA for Marcus.
The Marcus movie browser also reads its saved posters and frame-count estimates
through the C89 archive reader and thumbnail decoder over read-only SDL streams.
Both hosts use C89 masked-bitmap drawing for unscaled pixels and one-bit masks,
as well as scaled indexed, true-colour and packed palette transfers. C89 retains
the pixel-centre, near-size and BLACKONWHITE sampling rules. Region-clipped
drawing consumes C89 clip regions directly.
Packed surface copies, raw 32-bit copies and indexed-to-indexed copies use
the same C89 raster code for clipping, sampling, palette conversion and
snapshotting overlapping buffers. Kauai supplies the host's byte-range overlap
check. The near-size true-colour-to-8-bit path still uses
the host's legacy palette approximation.
C89 handles DIB header validation, BGR24/BGRX32 frame decoding and scaled
video drawing. It preserves the bottom-up edge sampling of 24-bit video
and the pixel-centre sampling of 32-bit video. Indexed expansion and exact
palette snapshots for transitions use the same C89 raster core.
Native Windows and SDL share C89 planning and drawing for raw indexed double
stretches. C89 also applies the display palette's identity colours, animation
limits and reserved-slot handling.
C89 also handles pixel scrolling across all six packed depths, including
source and destination region clipping and the original full-byte-first
rule for leftward monochrome moves.
C89 owns clip-region bands and bounds, including Boolean operations, band
compression, translation and rational scaling. Scanners retain their bands
while a region changes. Raster operations scan those regions directly, and SDL
and GDI share the C89 rectangle visitor. Kauai supplies its collection
allocator and the Windows graphics adapter manages the native region cache.
C89 validates packed row sizes for offscreen buffers and DIB frames and owns
the offscreen allocations. It also owns SDL damage masks, including scan-band
rectangle extraction and scrolling. Kauai retains its atomic allocation counters.
C89 resolves Boolean and monochrome brushes, fills and frames rectangles and
ovals, fills polygons using nonzero winding, and applies glyph coverage.
Ellipse subdivision keeps the fixed-point and large-bounds paths and shares
exact edge rounding with polygon filling.
C89 owns graphics view coordinate mapping, visibility and clipping. It also
calculates pen and font scaling, the strips exposed by scrolling, and the
six-point line footprint. Kauai publishes native clip and drawing state.
C89 controls the timing, draw order and palette updates for wipe, slide, iris,
fade and dissolve. It also owns dissolve's seeded pixel and cell permutation.
Kauai supplies the clock, random seed selection, drawing, clip and palette
services.
C89 owns the frame scheduler for Studio's native and SDL video streams and
the SDL device-clock policy for audio-backed AVI playback. Native adapters
supply decoder positions, clocks, PCM device I/O and redraw requests.
The Win32 AVI child window also uses C89 for device lifetime, sound
suspension, playback state, placement and palette refresh. The Win32 adapter
supplies MCI commands, the parent coordinate origin and window operations.
Studio's portable AVI reader and Video 1 decoder also run in C89. The backend
owns the file bytes, frame and palette index, PCM and seekable reference frame.
C89 also owns Kauai's scalable application time and the registered 60 Hz alarm
clocks used by Studio movie and sound playback. It preserves tied alarm order,
late delivery with optional clock slip, input resets and callback reentrancy.
Native code supplies timestamps, allocation and command delivery.
C89 also owns Kauai's pending command queue, ordered filters and filter cursor.
The dispatcher admits queued, tracked and replayed commands, screens modal
targets and releases command groups after routing. Native callbacks supply the
typed active command, platform input and modal feedback. C89 owns Kauai's command
macro rows, repeat and replay state, GLCM serialization, and archive transaction
order. Native callbacks supply chunky blocks, GG objects and handler lookup.
C89 also selects inherited command bindings and allocates consecutive dynamic
handler IDs. Native adapters retain the typed member-function calls.
SDL Studio submits intermediate dissolve snapshots through its window
presenter. Marcus uses the shared C89 dissolve permutation and phase lengths
to compose RGBA movie-camera frames. Both use the C89 RGB555 bin-centre mapping
for palette colours in the outgoing snapshot. The original fixture now shows
retail's temporary colour changes even though its endpoint images are identical.
For transitions between different background palettes, Marcus also uses the
shared C89 palette interpolation. It keeps the renderer's incoming indices
and the remapped outgoing indices until the reveal is complete.
The C89 playback controller now handles Marcus's frame pacing, pause and
resume, transitions, caption scrolling and authored waits. Studio and Marcus
share the decision to advance, switch scenes or finish. Marcus also uses that
decision to honor its loop setting. The Marcus host supplies audio playback,
caption layout and transition images.
Scene background-tag and click-to-actor queries and full/header-only event-group
acceptance now also use C89. The remaining Scene bridge branches were audited as
typed operations/output marshaling or debug validation, not C-only integration.
Background camera wire decoding is now shared C89 in Studio and Marcus.
C89 owns placement-point storage, publication and cycling for both hosts.
Studio's camera-switch sequencing and mouse-matrix composition control also
use C89. Marcus reads camera projections through C-owned payload blocks.
Background header/default-sound/palette/light loading, contiguous camera counting,
resource factory/partial cleanup, tag-list/cache order, palette ownership and
light attachment/lifetime now use C89 too. Marcus Preview uses the same resource
loader with its existing stricter visual admission profile. Both hosts read
background headers, sounds, palettes and lights through C-owned payload blocks.
The reference-counted C89 background owns the palette, lights and camera
placement. Studio's cache entries also retain the counted name and archive
binding. Preview borrows the placement state from the same owner type.
Studio creates a native list when a caller requests a palette. Preview
background graph binding, palette, projection cache, image and metadata
buffers, image selection, mesh reconstruction,
infinite-backdrop fill, SDK preparation and the two-entry mesh cache also
use C89. The cache allocates each mesh through the C storage allocator and
releases its registered maps, materials and models through the C89 BRender
binding. The C89 render, pick and camera-match paths read the camera, image,
palette and light views directly from the owner. Render and pick borrow the
cached mesh and attach it through the owner's renderer. Isolated render
views keep the background palette while hiding its scenery. The session
normalizes its base palette in C89 using the same display policy as the
background palette.
Preview frame allocation/lifetime, camera framing and stable-orbit state, body
instance ordering/tree copying, lighting/material overrides, frustum depth fitting,
raster dispatch and indexed/depth output composition now also use C89. Typed
BRender and host rasterizer/image services remain adapters. Preview validates
and prepares custom light rigs in C89 and renders them with a private orbit.
Marcus plans output dimensions, movie and work camera flags, depth and palette
planes, grid presentation and ASM worker eligibility in C89. The shared C
preview renderer reduces supersampled colour and depth in place before the
movie transition and work-view overlays are presented.
Marcus storyboards pass their C89 light values directly. Render and pick bind
typed bodies and models and use the live frame publication in C89. Camera
matching shares the live scene and body lookup. The C89 live scene owns the
entrance clock, and actor drafts restore both the clock and the actor's draw
order. It owns the selected background, template, body and standalone model
across admission, replacement and clear. It counts visible body parts and
prepared model faces directly, and the facade publishes those counts.
Preview classifies selected chunks in C89. Its live action catalogue owns the
cel counts and linked action IDs used to admit poses. The facade publishes
the display names, and the typed BRender C binding applies the template's
initial rest pose. C89 owns each actor's chunk identity, publishes actor and
3D text metadata, and shares evaluated translation with body posing and
animation edits. The actor catalogue reads action ranges and costume selection
in C89. Live and saved costume edits validate their choices through the same
catalogue before applying body changes or recording events.
Preview reads the live actor's route cursor and recovers world rotation from
its posed root in C89. The C owner validates rotation and scale before posing
the body and measures the bounds needed to preserve the followed orbit when
shape or placement changes. Rendering reads the same world-space corners
directly from the live actor. Isolated rendering binds the selected object and
its supplied framing corners in C89. Action previews sample the duplicate
body's bounds directly. Costume previews capture and restore the live costume
and root pose in C89, measure the requested set's variants through the typed
catalogue and body bindings, and publish the crop through the renderer.
Preview also owns the private costume and animation edit transaction in C89.
The draft binds the shared event editor, authored sound metadata and route
recording services, then writes the event table and any edited route through
the archive writer. It restores the live actor, motion state, cue list and
draw order after every attempted edit or write.
Marcus's costume track journal owns file references and orders the edits by
scene and actor in C89. Preview source mounting, native export, undo snapshots
and thumbnail invalidation all read that journal. Native animation commits
open, install and save the edited tracks in C89, including both archive
lifetimes and the existing actor and scene range updates.
Actor offsets and shapes now share a C89 journal keyed by scene and actor.
Undo, preview, worker rendering and thumbnail invalidation read that journal.
The C89 placement controller holds the original transforms for live gestures,
restores them on cancellation, stages commits, and combines temporary offsets
with saved placements for the ASM worker. Preview refreshes the edited actor's
snapshot directly after each position change.
The x86 worker placement batch is assembled in C89 from the published actor
positions, the pose journal and the current Preview shapes. It sends changed
placements in object order and retains its storage between renders.
The x86 worker reads ASM6 packets, applies live definitions, selects the
scene and frame, replays placements and writes replies in C89. The x64 host
and x86 worker share fixed-layout request and reply records. C++ binds the
movie session and native Preview renderer.
C89 replays costume, text, material and pose journals against the live actor
list when a scene opens or an edit snapshot is restored. Native preview and
the ASM worker share the default pose rule. The worker validates every
placement index before changing any actor.
Marcus's generated 3D text edits retain the validated UTF-8 and retail names
with the draft archive in a C89 journal. C89 decides whether a font can be
replaced and whether an edit needs to write or retain an appearance override.
Preview, undo, animation commits and native save read those records. C89
combines pose, text and costume edits for export and visits each affected
actor once in scene and actor number order.
C89 also writes the initial text template in a private archive, selects the
current, default or preset material, saves its appearance, and embeds the
font before Marcus publishes the draft. The isolated Preview reads and
applies the saved material through the same C89 code.
Preview picking uses C89 for validation, coordinates, camera ownership, stable
body copying, nearest-hit and texture policy, and authored-background
occlusion. Native adapters supply typed SDK primitives.
Camera matching, panning, orbit reset, camera selection and publication, and
guide metadata cache ownership also use C89. Persistent live definitions,
actor handle ownership and camera
cue snapshots, prop reconciliation/rollback, range/camera edits and frame-seek
failure/publication control now also use C89. Preview dependency budgets, asset/
scene admission, template action discovery/rest pose, pose validation and geometry
counts now use C89. PreviewActor header/evaluated-state/shape and body/template
handle ownership, loading/creation, live frame/seek replay, pose and placement
control now use C89 too. Preview runtime-lease/source-registry ownership, session
replacement/setup, palette admission, source registration/resolution and ordered
teardown now use C89 as well. Private actor timeline replay/span splitting, scene
presentation event/cue traversal, actor-cue mapping and stable cue ordering now
use C89 too. Caption text/property traversal, temporary buffer/input ownership,
stable property ordering, audio envelope/payload/MIDI loading and public sound
remapping now also use C89. Stored rich-text/text-box wire codecs, read transactions,
resource ownership and write rollback now also use C89. Live rich-text chunk saving,
text redirection and text-box adoption/rollback now also use C89. Plain/rich text
file-save transactions, base initialization/loading, rich initialization/factories
and stream/file/archive/property/argument release control now also use C89.
Plain initialization loads into and appends the sentinel through the C89 piece
table. Plain saves write and redirect via C89 blocks and piece tables.
Byte-stream documents share that ownership and save path and preserve all bytes
without translation or a sentinel.
Stored-to-live rich-text loading, property/argument byte normalization and default
font argument opening now also use C89, preserving virtual extension hooks.
Studio reopens rich text through the C piece table and normalizes the published
property and argument rows through C collection views. Font argument opening
locks and decodes the stored name in C89 and updates the resolved font ID in
the collection. The platform still supplies font lookup and code-page conversion.
Rich-text property lookup, masked range application, edit-boundary adjustment,
argument interning and reference-count control now also use C89. Studio's live
argument row lookup, reference writes, slot allocation and deletion run through
the C allocated group. The native document still owns and publishes the group.
Studio and Marcus share C property-array lookup and mutation. Studio reserves
property capacity through the same binding, and Marcus preserves the original
byte order of stored caption properties.
Character/paragraph delta packing, font descriptor creation, cached formatting
fetches, paragraph-bound selection and formatting-application transactions now
also use C89, preserving virtual undo/effect hooks.
Text cache filling/invalidation, paragraph/word navigation, counted search and
plain/rich raw/file/stream replacement transactions now also use C89, including
formatted replacement and translated-file ownership. Base edits write directly
to the C89 piece table through the existing stream owner.
The live text cache keeps its range and character width in C state and fills
directly from the piece table. Virtual cache and character hooks still dispatch.
The byte-stream editor also reads from the C piece table and owns its byte
cache, CR/LF scanning and visible line index in C89.
Byte-stream typing, clear, copy and paste splice the C piece tables directly.
C89 also adjusts the selection and orders caret and redraw effects.
Rich-document/property copying and embedded-object fetch, dispatch, insertion and
property edits now also use C89, retaining native partial-failure behavior.
C89 reads and locks live argument payloads during copy, object fetch, help group
queries and help drawing. Object fetch reacquires the argument after allocation.
Line text, rich text and byte-stream views share C89 clipboard selection,
format choice, reference handling, and edit sequencing.
Text clipboard export reads the current C89 piece table after buffer allocation.
Text undo counters, pending transactions and rich snapshot record construction,
combination and undo/redo replay now also use C89 with plain C control/record data.
Generic document undo admission, replay, redo clearing, limit trimming and release
now use C89 and C-owned collection storage shared by Movie and text documents.
Document registration/parent links, subtree traversal, internal/clipboard guards,
close/save decisions and document/view release sequencing now also use C89 and
plain C registry/node/iterator data.
Borrowed document view lists, first-view selection/activation, title traversal and
clipboard/file/untitled name selection now also use C89 and C-owned view storage;
untitled counters now live in C registry/node data.
The common document view uses C89 for Edit menu availability and clipboard
command sequencing, including self-paste rejection and publish-before-cut order.
Kauai's clipboard owner also uses C89 for document identity and references,
lazy and delayed imports, staged export, and text normalization. C89 also
materializes and exports clipboard text documents. Kauai and movie source
names share counted UTF-8 conversion. SDL and Win32 supply clipboard I/O
and native document operations.
Help topic metadata, wire codecs/read/save, string expansion, object/group argument
normalization and picture/button/group edit transactions now also use C89 and
plain C topic data. Help argument byte swaps write directly to C collection rows.
Help embedded-object bounds and drawing sequence now also use
C89, with plain C button-visibility state. Help topic mouse/key/hit/cursor and
script-dispatch policy now also use C89 and plain C tracking/base-handler state.
Balloon creation/replacement/layout and button construction/hit dispatch now also
use C89, with plain C topic-view and button state. Help group scanning, handler
reservation, embedded-control decoding/geometry/creation and topic factory cleanup
now also use C89. Shared Studio/Marcus character-run formatting and line layout
now also use C89 and plain C run/paragraph/line state, including wrapping, tabs,
objects, indentation, baseline and spacing policy. Physical bitmap/font/graphics
providers and final integration remain work.
Studio embeds the C89 text-box state for bounds, lifetime and type. The C loader
decodes the stored box and resolves its rich-text child before allocating the
Studio document. Studio, Marcus and archive fixtures use the C89 codecs, and
the C++ text-box data translation unit is out of the build. Attachment,
frame/view sequencing, lifetime queries, show/hide core, bounds/type changes and
scrolling/selection dispatch use C89. Studio and Marcus share lifetime visibility
and first-frame scrolling predicates. Text-box
factories, duplication, edit/undo registration and replay, property selection and
clipboard ownership/paste now also use C89 and plain C undo/clipboard state.
Studio's text-box clipboard controller uses C89 for command enablement, inline
text versus whole-box edits, actor paste forwarding, and clipboard ownership
when cutting or copying a box.
MovieUndo's shared movie/scene/frame context, actor undo snapshot references,
flags and counted names now live in persistent C state. Actor undo creation
populates that record directly in C89, and its controller captures and swaps
counted roll-call names. Composite actor undo owns its child and counted-name
tables in C89. Studio drag undo captures its snapshots through the shared
selection and actor owner and keeps its pending handles and frozen pivot in C.
Group translation, tweak, orbit rotation, resize and squash use the same C89
actor-owner operations as the single-actor tools. Studio's drag controller
constructs the transform requests and sequences undo, cursor, sound and redraw
effects in C89.
Studio's pointer selection also uses C89 for hit precedence, group recall,
Shift-click tolerance, target lifetime, and refreshing undo when a drag changes
the selected actor.
Studio projects and depth-scales drag input in C89. The placement controller
retains the active actor. It restores a new actor's roll-call reference on
forced end and registers membership undo on acceptance. A Roll Call entrance
for an existing actor holds a track revision until placement is accepted.
Studio's record gesture keeps its rollback snapshot, frame and cel cadence, and
temporary rerecord mode in C89. It calls the C89 actor owner directly for
recording start, route trimming, cel cycling, frame and point samples, and
recording finish. The action browser and recording startup use the same C89
action transaction to edit the actor and register undo. The gesture takes its
rollback reference after the transaction resets the registered snapshot.
Studio supplies native effects, clock and UI notifications.
Sooner/Later now uses shared actor snapshot capture, C89 frame stepping and
direct updates to the C89 undo record. The actor owner publishes shifted state
and controls the time-edit highlight flag.
Physical views and final integration remain work.
Typed resource/track/archive/path providers, display formatting/output containers,
native string/display/UI representations and
remaining host lifecycle/facade removal remain work.
These are completed slices
within dependency groups 3-5; those groups are not complete as a whole.

The sound conversion is complete for shared resource, payload, import and
runtime policy (`a17d107d`, `66dc67c1`, and the preceding resource/dispatch
slice). A fresh sound closeout audit is recorded in
`docs/tools/playback-regression.md`; device/codec/thread adapters and final
C-only host integration retain the limits described above.
Scene-specific sound packets, sound editing/undo and Scene load/resolution control
now also use C89, as do Scene tag collection/save and pause/camera/background
editing/undo. Final native facade integration remains conversion work.

The sound resource/payload/import/runtime, body geometry/render-control and
model/material/custom-material/texture-resource, indexed-BMP, depth-buffer and
masked-bitmap ownership/codec, and World buffer/background/camera/picking/render/
export and Scene ownership/lifecycle, frame/replay/prerender, event-dispatch,
sound-packet, sound-editing/undo, loading/resolution, tag-collection/save,
pause/camera/background-editing/undo, actor/caption Scene-editing/undo,
selection, chop/snapshot-undo, property/playback-lifecycle and thumbnail/dirty
slices and Scene query/group-loading policy are complete. Movie scene switching,
close/new/insert/remove transactions, undoable removal and scene undo/redo dispatch
now also use C89, including current-scene reference/index control and failure
retry/rollback order. Scene insertion and removal share a C89 undo record.
An insertion retains its background cache and a removal owns a private scene
archive. Removal and chop share the C89 snapshot writer, copy, and release
path. C89 copies the saved scene graph and rebinds its embedded references
before either undo installs it. Studio loads the installed scene for playback.
Scene insertion, removal, and composition use the C89 editor to move, adopt,
and unlink live scene links.
Composition also uses it to release temporary imported roots while keeping
the scenes linked to the destination movie. Movie autosave/save transactions,
temporary-resource setup, saved-file ownership/flags, VMM save-format/publication
policy, scene-tag collection and asset/sound garbage-collection control now
also use C89. Autosave publishes
and rolls back links through the C89 editor on the live index. It creates the
movie root and writes the actor roll call and source-name table through the
shared archive writer. Garbage collection uses the same editor to remove
obsolete assets and sound trees. Actor and scene
serialization and Scene Sorter imports use it to attach embedded backgrounds,
materials, templates, and sounds and discard failed copies. Scene removal,
composition, and autosave use it to preserve embedded backgrounds and materials
after a complete preview of the references they are about to release. Studio and Marcus
share the C89 VMM v1 reader and writer for dependency names, embedded archive
ranges and the inner movie. The same C89 package reader validates VXP directory
rows, extraction budgets, PhysicsFS duplicate selection and Portable CFG data.
Both hosts resolve VMM dependencies through one C89 controller. It handles
external library checks, catalog reuse, embedded name validation and ordered
package selection. The writable catalog and private materialization policies
preserve each host's existing handling of repeated declarations.
The C89 VFS selects the effective portable files and validates their aggregate
disk budget before publishing a replacement source in either host.
The C89 save planner owns the canonical external library names, the ordering
and first-name selection for an active Studio catalog, and the replacement of
stale generated storyboard packages while retaining authored declarations.
The C89 publisher sequences exclusive staging, candidate writing, atomic
replacement and cleanup for Studio VMM saves and Marcus Save Copy. Marcus
also uses the C89 format rule for explicit and inferred 3MM and VMM suffixes.
The working-copy and export paths now use one C89 editor to update storyboard
background references in scene-start events. C89 validates and serializes
editable storyboard metadata, reads legacy versions, and handles archive links
for embedded storyboards and the portable source table. C89 validates the
portable source ID and preserves the table's byte order and string encoding
when adding its declaration. Scene-start and source-table replacements link
the new child before removing the old one, so a failed link keeps the old child
available.
Marcus generates storyboard backgrounds in C89. The writer reads the retail
black scene palette and insertion anchors, maps paint inks to indexed pixels,
and writes the linked palette, lights, depth, cameras, paintings, and muted
default sound. Storyboard export and Preview share C89 light admission,
angle quantization and attenuation. The background codec writes the prepared
GLLT table in the archive's byte order. The typed BRender C binding preserves
the zero-roll step in exported light matrices and supplies the camera pose,
inverse and insertion-point transforms. The host supplies archive I/O.
The storyboard draft owns editable paint planes and its staged and accepted
snapshots in C89. Preview borrows the live planes. Apply reads the validated
snapshot, and a failed stage preserves the previously staged edit.
The live storyboard store now owns immutable paint, camera and light data
and retains the generated background archives through undo. The editor works
from borrowed C views. Movie open finds the embedded storyboard and background
links through the C archive reader and stages regenerated resources for each
scene. Native working-copy embedding and portable export consume the same
scene-ordered store.
Storyboard export now allocates portable chunk numbers and rewrites the
whole index in C89. The pass checks existing source-6 indexes, reorders
renumbered rows and child links, and preserves payload bytes and the free map.
Managed expansion import and Portable VXP installation now validate chunky
archives through the C89 index, child-graph and payload readers. The installer
accepts valid empty VXP thumbnail indexes, as produced by Marcus storyboard
export. The movie session shares the same stored-payload decoder.
Portable VXP ZIP reading and writing now use a C binding to miniz. C89
selects and names extracted members and defines the generated storyboard CFG
and member order. Marcus also uses that reader for movie ZIPs. C89 owns the
movie and font catalog, member limits, legacy name disambiguation, and the
size and CRC checks for both decoders. Physical file and path I/O, the installed
catalog and publication of installed packages on disk remain host services.
The Marcus sound timeline now owns its cue spans, active voices and frame
holds in C89. The sound sheet, movie clock, waveform mapping and playback
resume use that schedule. The preview helper and player adapt decoded cue
metadata and the matching-build timing snapshot to the C schedule.
The C89 timing worker copies the expected scene ranges, launches the
isolated helper and imports its bounded snapshot. It owns cancellation,
child cleanup and schedule transfer. The browser preview shares the same
background process binding. Marcus supplies the movie lease and native
filesystem paths.
C89 also owns the pipe transfers for browser previews, frame, camera and
model thumbnails, and live 3D text. It enforces reply limits and deadlines,
checks cancellation, and publishes a validated packet on successful reads.
The preview adapters retain their request formats, movie leases and queues.
Marcus now reads authored caption links, scene pauses, and scene and actor
cues directly through the C89 movie graph readers used by Studio. The graph
reader also loads stored caption bounds, text and formatting through the
same wire decoders Studio uses. It preserves the raw TEXT read and shares
caption conversion with the edit preview. Font conversion and publication
into the preview API use host services.
The C89 snapshot codec validates scene IDs and frame ranges, bounds timing
records and exchanges explicit scene, hold and cue fields. The C89 schedule
owns snapshot staging and publishes the imported schedule after the full
snapshot and EOF are accepted. The helper and player supply file streams.
The shared C89 schedule owns the source cues, clip lengths, scroll holds
and pauses used for live analysis and timing imports. Frame-range edits
rebuild it from those records, including cues previously outside the scene.
C89 extends the schedule through the requested scene and keeps completed
scenes on failure. The published schedule also supplies the scene timing
ranges used by Marcus. Range edits stage a replacement in C89.
C89 collects authored transition durations, pause rows and the longest
caption scroll at each start frame. It stages the measured sound cues before
appending a scene. Marcus supplies the playback font layout and audio lengths.
The schedule also builds the sound sheet's tracks and cue extents, computes
chapter and movie progress, and resolves time seeks to scene and frame.
The C89 sound sheet retains each authored cue with its extent and source
scene. It builds labels, supplies checked row access to the editor and
waveforms, and finds the added cue. Marcus resolves archive and actor names
and performs the resulting seek.
The C89 engine also owns the decoded Marcus playback cache, voice lifetimes,
track mute and solo, loop and queue progression, and MIDI preroll and
rendering decisions.
Marcus and Studio share PCM accumulation and clipping. The Marcus schedule
and live mixer use the same rule for stopping loops at scene cuts. Marcus
opens, feeds and releases its SDL playback stream in C89. C89 serializes
the mixer against the device callback, loads the SoundFont bytes and manages
one-shot audition and playback suspension. Archive decoding and SoundFont
synthesis use host services.
Marcus resolves user-sound links and reads the selected audio payload through
the C89 movie graph. Studio playback, Marcus preview, and the built-in sound
catalog share the MSND header decoder. The catalog reads eligible sounds
directly from the immutable C89 archive index. C89 decodes their names and
owns the sorted rows and content-directory cache. Studio's cached sounds
resolve the live key and child through the C89 cache, including read-only wire
indices.
Invalidation uses the same graph and requires a mutable cache binding. The
hosts supply content sources, names and native output objects.
Marcus validates sound edits against the cue's authored scene and stages
native sound changes in C89. The C writer opens the private copy, embeds or
imports the sound, updates the scene or actor records, and saves the archive
before the host publishes the edit. File audition uses the same import path.
Studio and Marcus import standard MIDI into C-owned bytes and pass sampled
and MIDI payloads to the same C89 sound writer. The writer owns the MSND
envelope, slot-zero child and rollback. The native child payload uses a
borrowed C block writer. Marcus continues to use the shared audio decoder for
WAV and MP3.
Studio resolves sound links, finds referenced sounds and scans for unused
sounds directly through the C89 graph. Studio and Marcus share the free-slot
calculation for scene and movie sound adoption. Studio still takes candidate
slots from its working file when it adopts into a different archive.
Studio save and close use the same C89 unused-sound scan. C89 walks the movie's
sound links in reverse order, keeps sounds referenced by more than one parent,
and resolves the movie row again after a deletion shifts the live index.
The Studio host supplies the purge prompt and applies link deletions.
The save controller also reads the saved movie root, old scene and table
links, scene slots for tag collection, and local material and template entries
through the C89 chunk index. Scene slots for tag collection stop at the first
gap, with exact type lookup at each slot.
Inside each scene, the C89 graph now resolves the start and frame event groups,
actor links used for tag collection, and sound links used during save. Native
scene saves use the same chunk types as the shared session and archive editor
when they identify event groups for replacement.
Studio tag collection also loads its event groups through the shared movie
session reader. That path checks the wire layout and row bounds before visiting
events and retains the collector's handling of unknown event kinds.
Actor dependencies for the scan come directly from the C89 movie graph and
actor event decoder. The collector resolves imported template links and local
3D text font tags, then stages costume and sound dependencies before inserting
any of the actor's tags.
The scene collector inserts background, camera, and sound dependencies into
the C89 tag list. It uses the same wire sound parser as playback admission
and cue extraction, with the collector's existing trailing-byte tolerance.
Studio opens, selects a save format, and checks local assets against the same
C89 movie dependency list. The movie save code owns the list through its
collection and disposal. Native Studio supplies archive and cache I/O.
Studio autosave and headless movie saves serialize their roll-call rows from
the C89 table. C rebuilds the wire names in actor order, clears cache pointer
fields, and discards the new chunk if writing or adoption fails.
Studio and headless loads decode the roll call into the C89 table. The shared
tag service opens local rows against the document cache and closes them on
failure or movie teardown. The host supplies archive I/O, platform text
conversion and cache reference operations.
Studio's roll-call lookup, rename, add, remove, and tag refresh use the C89
table directly. The same code handles roll-call changes during actor placement
and 3D text replacement. Newly authored material and 3D text template tags
retain the active document cache through the same C89 service.
Studio autosave prunes the C89 table and releases the removed rows' tags through
the common service. It marks cached materials and templates for eviction using
their typed readers when deleting from the working archive. Scene import reads
source rows into a temporary C table, appends counted names and adjusted IDs,
and closes the imported tags if the merge fails.
The movie state initializes and owns the live C89 table. Studio, headless
load and save, and the shared transactions use that same embedded table.
Movie and scene titles use the C89 string codec for chunk names. The native
archive adapter provides encoded bytes, code-page conversion, and diagnostics.
Studio actor saves and scene undo snapshots use C89 to write the ACTR header
and tracks and attach their embedded templates, costume materials, and scene
sounds. C89 owns the PATH and GGAE output blocks and renumbers embedded
templates before linking them. The actor owner refreshes dirty frame ranges
for live queries, saves and older actor headers. It preserves partial event
caches when the template cannot supply a step. Actor saves write missing
embedded 3D text directly through the C89 template owner. Costume events
store the destination material number and retain the material subtree before
the old actor is removed.
Scene and actor cues share a C89 writer for embedded sounds. It copies the
payload to the destination archive and writes the mapped chunk number at the
authored scene sound slot. The private undo archive can carry the same cue
data as the live working archive.
The scene chop undo record owns its private C89 archive directly. C89 replaces
the saved scene chunk and releases the archive. Studio binds a resource cache
when restoring the live scene objects.
The live archive adapter allocates scene payloads and publishes raw header
replacements through the shared chunk editor. Direct transition edits use
the same SCEN write path. The shared editable archive binding owns its input
and output blocks in C89. It also stages actor event replacements and
handles raw and packed payload patches for the hosts.
C89 also preserves background and material subtrees that would lose their
final parent when Studio removes, replaces, or rearranges scenes. Older
background and costume tags can then resolve the same chunk numbers through
edits and undo. Named saves still prune unused standalone materials.
Scene-sorter imports use C89 to bind cloned costume events to destination
material numbers before publishing any imported scene. The archive adapter
serves Studio and Marcus.
The scene-sorter import also uses C89 to link embedded actor and frame sounds
from the cloned movie's sound bank at their authored scene slots.
C89 loads document-owned backgrounds against the scene's resource cache.
Sorter imports and scene saves adopt the background tree and write its
destination chunk number into the start event. Imports also handle older
movies that store the background as a standalone chunk.
Marcus also builds and caches waveform peaks and clip lengths in C89.
Timeline, asset and recorder previews use the same peak reduction. Timeline
columns sample the C89 presentation clock with one cache lookup per request.
Archive lookup and SDL decoding supply the media.
The C89 engine now selects Marcus's frame cues and authored waits, including
prior scene music, restart sample positions and motion-cue precedence. C89
also owns Studio's pending movie sound queue, including the signed low-word
lane key, replacement order, requests held for playback, and timeout policy.
Studio's C89 movie runtime owns the queue, its output binding and its clock
reference. Actor, scene and Studio preview callers use the queue directly.
C89 prepares and drains synchronized batches, releases references, and orders
short preview alarms and sound-class stops. Studio delivers preview alarms to
the queue separately from movie transport alarms. The host supplies allocation,
clock delivery and device operations. Sound playback and pending replacement
both compute Studio's queue key in C89.
Marcus caption compositing also uses C89. The renderer shares text-box
visibility rules with Studio and keeps visible captions in presentation
order across seeks. C owns mask sampling, workspace clipping, blending
and depth-tested camera-plane projection. The host supplies font faces,
glyph masks and palette colours.
Marcus caption layout now decodes authored character and paragraph properties
in C89. It uses the same C rich-text line and run formatter as Studio and
retains positioned glyph runs, the total height used by scrolling, and draft
caret stops. C89 owns the run masks through their host release callback,
accounts for the per-scene budget, and paints the retained runs. Marcus
supplies font metrics, native and high-resolution masks, and palette colours.
C89 owns the enlarged raster cache. It reuses runs by font, size, and text,
averages supersampled coverage, and expands the native mask when the font
provider has no larger strike.
The C89 caption face cache keeps faces scoped to the active font catalog. It
checks bundled families first and falls back to installed fonts and System
when the family is unavailable. The font host opens and rasterizes the
selected face. The C89 editor sample validates the returned mask, converts
its coverage to RGBA and retains the pixels for the caption font menu.
The C89 caption scene owns the authored row table, source text and formatting,
and the edit draft. Timing analysis borrows decoded text and uses the same
layout without copying the scene's caption data. The scene owner lays out
visible rows, measures scrolling credits on their opening frame, supplies
draft caret stops and selects high-resolution rasters during compositing.
The host supplies the target image, palette and font services.
The preview reader streams authored sound cues and pauses into the C89
playback scene. Frame entry gathers the current actor cues in C89 and calls
the shared scheduler. The C audio owner builds each cache key from the
authored cue and its origin scene.
Preview actors own their current frame cue tables in C89. The C live session
visits cues in actor and emission order. Animation and costume drafts have
private cue tables and restore the live cues when the draft ends.
The C89 actor also owns motion sound bindings. Playback and editors use
that same list. A failed track replay restores the original bindings with
their original event table so their borrowed tag references remain valid.
Marcus builds action, path tweak and path recording requests in C89. The
draft editor borrows the caller's points through a typed reader and
validates them before recording or editing the track.
The C89 archive writer applies pending 3D text and material changes while
installing an animation draft. It uses the same text replacement path
when materializing a movie and supplies identity shape for untouched actors.
Movie materialization also merges and applies its actor pose, text and
costume journals in C89. The native writer opens each retained draft
through the host file binding and applies its appearance to the placed copy
before writing shape events and relinking the actor.
The C89 archive writer also owns the materialization sequence for new
scenes, storyboards, frame ranges, inserted objects, actor edits, cameras
and the final roll call and save.
Marcus stages private movie and storyboard files through the same C89
reservation loop. It chooses the archive name, retries directory collisions
and requests a writable copy for an existing movie. The host file lease
retains the source dependencies and removes the working copy.
The shared C89 transition engine dispatches Studio's indexed cut, black,
fade and dissolve effects. It also prepares Marcus's outgoing dissolve
snapshot and owns its palette indices. Both players apply authored palette
ranges through the same C89 overlay routine.
Marcus's last authored frame and active transition pixels now also belong
to the C renderer. The scene switch transfers the cached RGBA frame and
its palette before changing scenes. C prepares the effect, starts its clock
and captures the composed movie frame for the next switch.
Marcus movie polling now coordinates audio restore, frame entry,
loop rewinds, outgoing capture, scene selection and failure cleanup in
C89. The poller uses Studio's C89 frame and scene advancement rule.
The C89 movie scene module also coordinates Marcus's first scene, scene
switches and explicit seeks. It applies edited frame bounds, camera and prop
placements before publishing a switched scene, and resets playback after a
successful seek.
Marcus frame-edge editing now stages undo, bounds and sound timing before
evaluating the new frame. C89 publishes those changes together and restores
the prior range and frame after failed evaluation. Preview and native save
share range validation, while the saved opening camera uses Studio's C89
relocation rule.
Marcus camera edits now stage the journal and undo entry until C89
accepts the replacement track. Live preview and native save share
opening-frame resolution and camera-event replacement. Failed live
evaluation restores the previous track and replays the old frame when
the preview can recover. C89 also reads and updates the archive's
frame-event groups and scene header for saved camera and range edits.
The archive writer preserves the group byte order and unrelated
payloads, replaces the frame-group link, and removes thumbnails for
opening edits.
Marcus now retains added-scene definitions and camera cuts in C89-owned
records. Scene definitions preserve insertion order. The camera journal
replaces repeated keys, preserves the opening-frame sentinel, and supplies
the same ordered cuts to preview, thumbnail checks, native save, and the
32-bit renderer worker. Undo retains the previous records.
Inserted retail actors, props, and generated text now use a C89 journal.
C owns the insertion order, names and generated-template references across
undo. Preview and the 32-bit worker consume the same typed definitions as
native export. Scene frame ranges use a separate C89 journal keyed by scene.
Undo, live scene publication and native export read those same range records.
The authored and effective scene rows use C89 storage. C rebuilds the
effective list in authored and insertion order, applies the range journal,
and supplies scene identities, bounds and display names from those rows.
C89 mounts storyboard, prop, text and costume archives in order before
installing live definitions and restoring actor names.
Ordinary scene insertion and storyboard scene edits publish through the C89
snapshot transaction. It records undo only after the live scene is ready and
restores the prior definitions, timing and position on failure. If recovery
also fails, it clears the live selection.
C89 tracks declared and generated live resource source IDs and retains the
archive references for generated storyboards, text, costumes, and sound
previews. Generated IDs skip occupied sources and the retail alias. Internal
reopens carry the allocation cursor into the replacement session.
Marcus sound archive edits now use C89 for scene packet changes,
actor binding selection, and imported sound links. Scene changes share
the camera and range editor's frame-group reader and writer. Actor
changes preserve route and resource links and replace only the
selected scene's actor instance. Native audio preparation and archive
file access remain host services.
Marcus undo now uses a C89-owned bounded snapshot stack. C89 chooses
whether to reopen the base movie or restore the scene in place, rebuilds
derived state in order, and releases the undo entry after a successful
seek. It can replay the prior snapshot after a failed undo. Native
archive and edit payloads remain typed host resources.
Structural edits now use that C89 snapshot path to install the replacement
archive and restore the prior scene and playhead. Paste verifies the new
actor before publishing its selection and recording undo. Sound edits and
work-view transforms use the same installation and recovery sequence.
Marcus object copy and paste use C89 to retime the saved track, assign
the actor ID, remap embedded templates, fonts, costumes and sounds, and
reuse a scene sound link for repeated cues. C89 also assigns the scene
child slot, appends the start event, updates the chunk links and writes
the movie roll call during insertion and paste. 3D text renames use
the same roll-call writer and keep existing reference counts. Clipboard
copy and paste select actors by authored ID, decode and rewrite event
tracks with the shared C89 actor codecs, and register external source
IDs on first use through a C89 map. The clipboard owns the movie
source names and actor name in C89. Copy and paste open, edit and save
their private archives in C89. Each paste stages its own source map for
the destination. Marcus supplies the file leases and publishes the
installed movie through its existing undo path. Movie
content-source registration also uses C89 for VFS alias matching,
fallback and new IDs, and the source table's native encoding and link.
C89 also creates movie roots for scene-only archives, links the existing
scenes in order, and writes the header and event groups for a new scene.
The Studio and Marcus paths share the encoders and use the live C89 chunk
editor to link movie roots, new scenes, roll calls and storyboard metadata.
Scene saves stage both event groups before releasing either previous link.
They also use the live index to link sounds, actors, captions and thumbnails
and to discard a failed candidate scene. New scenes and inserted actors
move to their requested chunk numbers through the same index, which supplies
runtime ID access for chunk moves and copies.
Actor placement, animation, sound changes and reframing use the same index
for graph edits. Caption edits, rich-text body saves and storyboard resource
creation also use it directly. The movie archive host supplies payload I/O
and one live index for lookups and mutations. C89 takes a fresh read view
after edits that change row positions, including when preserving assets
before dropping a scene.
Studio's scene ordering and composition, autosave, and close-time asset
and sound collection read that same index. Sound attachment, copying,
and importing use the shared editor to publish links and remove failed
copies. During import, the destination captured before the temporary-file
step receives the sound, while its slot comes from the current working file.
Studio's live document startup and teardown now run in C89 over the movie,
save, and scene owners. The runtime owns the frame-sound queue and the client,
world and thumbnail palette references. C loads the working archive, binds the
saved file, and orders source merge, dependency caching, and title
publication. An unsuccessful open destroys the partial document before
ending the wait cursor. The native host supplies container paths, typed
files and objects, and display and audio effects.
The C89 scene owner holds its live background reference directly. Scene
replacement and close use the background owner's light teardown, and undo
captures the camera from that owner. Background edits assign the scene title
from the resource's counted name. Studio supplies resource lookup and the
world camera and display effects.
The background C++ facade is out of the engine build. Studio reads the
shared camera and placement state directly and applies cameras through the
C89 renderer. Studio and Preview overlay the background palette through the
same C89 operation. The native source manager and World supply tag lookup
and display effects, and the debug placement export stays with the view.
Studio dispatches the C89 startup and render commands directly. C89 also
owns its alarm scheduling, deferred render after a user pause, and stop
cleanup, including the distinct behavior after an alarm retry fails. The
frame pacer and scene advance policy are shared with Marcus's polling host.
Portable source tables and background event groups publish a replacement
before releasing the old link. Native source registration retains its
existing unlink-before-adopt order.
Actor-free Marcus movie materialization writes the empty roll call
required by the retail and SDL Studio loaders.
C89 now writes newly inserted actor, prop and 3D text instances,
including their native chunk numbers, template and font references,
stationary tracks and roll-call entries. Live preview and saved
insertion share the stationary track constructor. Saved 3D text
replacement also uses C89 to keep actor identity, install the copied
template and material, and update animation events and the roll call.
Host services open archives and copy the selected asset graphs.
Saved Marcus object placement uses C89 to copy the actor header,
retain shared child chunks, install a scene-local actor link and
invalidate the thumbnail. C89 also rewrites the rotation, stretch and
3D text material event tracks using the actor codecs and fixed-point
math shared with Studio.
Marcus action and path edits now run their draft sequence in C89 using
Studio's actor action, transform and recording primitives. C89 validates
targets, samples the path by stride, and computes the edited lifetime.
It also installs the saved route and events on the selected scene's
actor, reapplies appearance and shape, and extends the scene as needed.
The C89 scene archive editor now lists Marcus text boxes in start-event
order and publishes their insertion, replacement and removal. It reuses
vacant text slots, keeps unrelated event records and retains the start
group's byte order. The native rich-text host prepares each box payload.
C89 also translates caption bounds and frame ranges, normalizes paragraph
breaks, and applies character and paragraph property edits to the changed
UTF-16 span. Preview and save share these decisions and retain the first
character's formatting and argument references when text is inserted there.
The C89 caption renderer also maps UTF-16 layout offsets to the editor's
UTF-8 byte positions, publishes caret stops for wrapped lines and tabs,
and clamps draft scrolling to keep the active caret visible.
The same presentation stack now drives caption hit-testing, draft
substitution, and back-to-front drawing in C89. C89 also selects the
credits that can scroll on each frame and tracks their scroll offsets.
The editor uses a C89 target scoped to the document and selected scene.
Rendering and hit-testing resolve the same hidden authored box. A new draft
can render without hiding an authored box, and a stale catalogue cannot
select or edit one.
The C caption presentation owns the authored row table, visibility stack,
draft scroll position and reusable work-view RGBA layer. It installs rows
in authored order, chooses the final caret stop at a wrap, and draws directly
in the movie view or projects the cleared layer into the work view. Marcus
supplies mask bytes, palette colours and host camera values.
Stored captions and prepared edits now decode into an owned C89 record.
Playback takes the text, font and property buffers from each decoded row and
publishes the authored stack after the scene has finished loading. Preview
callers that request C++ records receive the same decoded data through the
existing interface.
The live editor also takes the decoded row directly for draft layout and
caret placement. The shared C89 engine reads the authored box, applies its
draft edits, selects stored or replacement text and publishes a complete
decoded row. Stored captions and drafts now use the C89 string-wire decoder
and text codec for default and inline fonts. The host supplies native code
pages and diagnostics, including the existing platform behavior when a font
contains malformed UTF-16.
Timing analysis measures captions and reads pauses from
the C playback records. It orders the raw cue rows through the shared
sorter before adding them to the sound schedule.
The C89 caption editor catalogue reads native text boxes in authored order,
converts their text to UTF-8, and exposes their geometry, frame range and
starting format. It also filters and orders the font menu, keeping the last
spelling of each case-insensitive family name. Marcus supplies the native
character codec, palette lookup and available font families.
The catalogue validates draft and save inputs. Its C89 save transaction
detects unchanged edits before requesting a working copy, applies the edit,
and closes the archive after saving. Marcus retains the working file lease
and publishes the completed movie through the existing undo path.
Work-view reframing now uses C89 for camera projection, route splitting,
event rebasing, and replacement of the selected scene's actor tracks.
The native adapter supplies evaluated poses and calls BRender's Euler
conversions.
Marcus provides archive access and the host's character conversion.
Movie roll-call queries/naming,
actor-ID/tag/reference control, actor selection/placement/edit dispatch, sound
defaults, camera/pause/transition dispatch, background-driven scene creation and
common undo registration/notification now also use C89. Movie material insertion,
3-D text creation/template replacement and caption insertion/removal/hiding/
visible-index selection transactions now also use C89. Movie composition,
descriptor storage, reorder, removal, and rollback now also use C89. The
sorter accesses the same rows that composition reads. C89 links imported scene
sounds, loads and transfers roll-call rows through the working cache, and
traverses the live archive to rewrite shared and nested actor IDs. It also
reads and writes stored scene transitions and rebinds embedded backgrounds
and materials through the C archive editor. It resolves thumbnail payloads,
adopts imported scene sounds and checks final scene-child order in C89.
Composition binds both archives to the C chunk copier for movie clones and
embedded references, including stored payloads and translated names.
Kauai live-file copies and Archive copies from immutable resource indexes
now also bind their payloads and names in C89. The copy facade supplies the
physical file, text conversion and native failure reporting.
Native bitmap allocation and final resource and object integration remain.
Background resource loading, exact child lookup, cache and light policy use
C89. Studio selects cameras through the same cache and reads colour and depth
through typed block readers. Preview background image, mesh and frame rendering
control, picking, camera interaction and guide metadata caching use C89 too.
Live definition/actor ownership, reconciliation and timeline editing/seeking
control are now C89 as well. Dependency budgets, asset/scene selection, template
action/rest-pose control, pose validation and geometry counts now use C89 too.
PreviewActor state/resource ownership and load/create/frame/seek/placement control
now use C89 as well. The C89 BRender actor binding reads ACTR, PATH and GGAE
through the shared movie graph, builds stationary props, and connects the
same template, costume, material and body operations to seeks and metadata
replay. Preview supplies the resource lookup and font binding for its
session and formats the public presentation records.
Preview source registration/resolution, session replacement/
setup and runtime-lease/source/cache ownership now also use C89. Typed resource/
track/archive/path providers remain. Actor timeline replay/span/event control,
scene cue traversal, actor-cue mapping and stable ordering now also use C89.
Caption text/property traversal, stable ordering, audio envelope/payload/MIDI
loading and public sound remapping now also use C89. Stored rich-text/text-box
persistence now also uses C89. Live rich-text chunk save/redirection and text-box
adoption/rollback now also use C89. Text document file saves, initialization/loading,
factory cleanup and resource release now also use C89. Stored-to-live rich-text
loading, property/argument normalization and default font argument opening now
also use C89. Rich-text property lookup, masked range application, edit-boundary
adjustment and argument interning/reference counts now also use C89. Character/
paragraph value conversion, cached fetches, paragraph bounds and formatting apply
transactions now also use C89. Cache/search/navigation and plain/rich raw/file/
stream replacement transactions, including formatting and translated-file ownership,
now also use C89. Rich-document/property copying and embedded-object queries,
dispatch, insertion and property edits now also use C89. Text undo counters,
pending transactions and rich snapshot records/combination/replay now use C89 and
plain C control/record data. Generic document undo-list control/storage now also
use C89, shared by Movie and text documents. Document registry/links, tree traversal,
internal/clipboard guards, close/save decisions and document/view release sequencing
now also use C89 and plain C registry/node/iterator data. Borrowed view storage,
first-view selection/activation, title traversal and name selection/counters now
also use C89 and plain C data. Help topic metadata, wire codecs/read/save, string
expansion, object/group argument normalization and picture/button/group edits now
also use C89 and plain C topic data. Help embedded-object bounds, resource selection
and drawing sequence now also use C89 and plain C button-visibility state.
Help topic mouse/key/hit/cursor and script-dispatch policy now also use C89 and
plain C tracking/base-handler state. Physical bitmap/font/graphics providers,
display/output
representations, native string/display/UI representations and final host integration
still need conversion. Balloon creation/replacement/layout and button construction/
hit dispatch now also use C89 and plain C topic-view/button state. Help topic
group scanning, handler reservation, embedded-control decoding/geometry/creation
and factory cleanup now also use C89. Native Help bridge methods retain typed
provider binding, marshalling and validation; this is not final C-only integration.
Shared Studio/Marcus rich-text character runs and line layout now also use C89
and plain C state. Typed property/font adapters remain in C++; final removal of
native representations and facades remains required.
Text-box metadata and scene/selection storage now also use plain C state, with
C89 frame/view, lifetime, show/hide core, bounds/type and dispatch policy. Marcus
uses the same visibility and first-frame scrolling predicates. Text-box factory,
duplication, edit transactions, all five undo variants, property selection and
clipboard ownership/paste now also use C89 and plain C saved-value/reference state.
MovieUndo base context and actor/composite undo storage now also use persistent C
state, including counted actor names and snapshot/table references. Typed child,
name-table and movie/scene services remain. Physical views and final host
integration remain work.
The SDL release `pixel-canvas` scrolling reference failure is resolved by using
signed 64-bit reference-loop coordinates and checking guard samples explicitly;
the renderer is unchanged. Evidence is in `docs/tools/playback-regression.md`.
Model, texture, material, custom material, template, action, font and sound
readers now take the cache-owned C block directly. Scripts, string registries,
colour tables, Kidspace descriptors and cursors also use typed C block
readers. C89 owns the descriptor records and performs the SDL cursor image
selection. Script literals resolve in the same C archive graph as the root.
Compiled scripts use C89 owners for instruction words, literal tables, cache
binding and references. The compiler and interpreter share that representation,
and C89 writes the legacy instruction and GSTX sections. The host supplies
codec, archive placement, and runtime string registry services. Both compiler
modes use the C89 bytecode writer for instruction groups, literals, and label
fixups. C89 parses infix and postfix source from the shared lexer tokens.
Infix precedence, expression storage, constant folding, and control flow
all feed the C89 emitter. Both compiler modes and the disassembler share
C89 opcode descriptions for the base and Kidspace dialects. The VM and
disassembler share version validation. C89 also owns Kauai's buffered
base lexer, including comments, line directives, token text, and raw
quoted archive paths. Native adapters supply positional input, source
diagnostics, and the listing text sink. The Chunky lexer resolves
keywords and SET variable definitions with C89 string storage. C89
applies string, numeric, byte-order and OSK modes, reads parenthesized
headers, and emits payloads with numeric OR, string serialization and
alignment. C89 also parses dense and allocated collection bodies, owns
their array, group and string-table records, and writes the legacy wire
format. C89 dispatches archive declarations and chunk bodies, validates
links, handles packed-file signatures, scopes subfiles and deferred
loners, and walks forest roots in archive order. The native compiler
provides file access, resource imports, codec selection, archive writes,
and source diagnostics.
Chunky raw payloads and collection byte rows share a C89 listing formatter.
C89 classifies collection tags, decodes their array, group and string-table
records, and emits their pack, byte-order, OSK and row directives. C89 walks
the live archive index, reads names and stored or decoded payloads through
the shared archive owner, and emits chunk and adoption directives. The
native emitter supplies code-page conversion, text output, script and
movie-specific body adapters, and diagnostics.
The interpreter's operand stack, list operations, and local and
graphics-object variable tables now use C89 storage and algorithms.
The C89 interpreter retains the script and owns instruction decoding,
arithmetic, variable dispatch, jumps, pause/resume, and the return value.
It also packs variable names with the compiler, binds parameters and literals,
and runs the string opcodes against the C89 registry shared with Help. Kidspace
resolves the current, global, and remote objects and finds registry resources.
The VM shares C89 random and shuffle state across interpreters. Studio's
transitions and asset selection use the same algorithms with their own state.
C89 also executes Kidspace's 2D geometry and hierarchy operations, command
enqueueing, nested call parameter handling, and animation cell suspension.
C89 dispatches Kidspace clock and alarm operations and typed sound requests,
reusing the clock and sound-manager policies. It also handles object creation
and destruction, representation selection, state bounds, layer and video
queries, command filters, tooltips and streaming commands. The native host
supplies live object and clock bindings, sound devices, seed ticks and clock
scaling. C89 handles all 117 defined Kidspace opcodes, including script
messages, palette changes, transition timing, edit string exchange, modal
Help and application commands. Studio supplies typed presentation and
platform bindings. The native opcode dispatcher has been removed.
The script string and colour tables use C-owned storage and cache references.
C89 normalizes registry IDs, translates counted text through the host codec,
and merges rows in reverse order. The transition adapter supplies native
palette data from the cached colour rows.
Streamed MIDI builds device events directly from the cached track in C89.
Background and MSND headers use the already-bound cache block. C89 prepares
the retained file, memory or temporary-file backing for classic AudioMan.
C89 also owns its stream cursor, queue scheduling, synchronization groups,
shared mixer lifecycle, format fallback and system volume handling. Windows
supplies COM and wave-device services.
The typed callback is the cache key throughout preload, lookup, tag resolution,
manager dispatch and nested fetches. Individual cache entries can carry C89
object ownership services alongside native entries. The tag and source manager
preserve those services through archive-local and content-pack lookups. Studio
and Preview share the C89 BRender reader for TDF chunks, glyph lookup, and
model references used in font authoring. Kauai supplies memory, decoding, and
diagnostics. C89 also owns models from BMDL chunks, authored geometry and DAT
imports. Actor
bodies, costume overrides, font glyphs and Preview poses retain those model
owners directly. The C89 BRender body adapter supplies body allocation,
body-part materials and models, pose and geometry services for Studio and
Preview. Marcus, its Preview helper and its regression runner link the C89
body adapter directly. Kauai supplies allocation and diagnostic callbacks.
The model owner now supplies its renderer when saving BMDL chunks, measuring
glyphs and adjusting glyph geometry. Studio reads model identity from the body
part's retained owner. The C renderer prepares body draw entries and scans for
body hits directly. World supplies the target scene and display effects. The
C++ model, body and body-to-world modules have been removed from the engine
build. Studio reads the body owner's geometry and draw bindings directly.
The C89 BRender binding cycles costumes in authored order, identifies the
current costume from the applied owner when needed, and compares accessory
models before applying the selection. Kauai supplies the debug checks and
memory marking.
Actor-track editing in both hosts uses the shared C89 local tag operations.
Loaded 3D text carries its host's font provider. Studio binds its catalogue
through the C89 tag-based template fetch. The template owner keeps an
installed provider on Studio cache hits. Preview binds the document resolver
through the same owner and fetches its font from the selected archive in C89.
Materials and shade
tables retain C89 texture owners. The
BRender adapter supplies a writable pixelmap view in the same allocation,
and imported pixelmaps retain their original renderer allocation. Studio and
Preview share the C89 BRender cache readers for BMDL, TMAP, MTRL and CMTL,
including nested dependency references, material appearance edits and the
shade table. The C texture binding supplies the common cache reader and
dispatches material bitmap imports, pixelmap wrapping and texture chunk
writes. Studio loads its shade table through the same binding as Preview.
The C89 material owner supplies its renderer for archive writes and appearance
views. Studio's movie transaction writes the material through the document cache,
and authoring tools encode solid materials through the shared MTRL writer.
The C++ material and costume module is out of the engine build.
Both hosts use these owners for body costume snapshots, actor effects, 3D text
material edits and archive writes. Kauai provides native memory, codec, file
and diagnostic callbacks. The x64 Marcus, Preview helper and regression runner
link this shared adapter directly. Studio and Preview also share the C89
template and action cache readers, body creation, costume application, cel
evaluation, and 3D text initialization and generation. Archive-backed and
generated actions use the same C89 owner and playback readers for cels,
matrices, distance, flags and motion sound tags. Studio and Preview read
template flags, action counts, poses and costumes directly through these
bindings. The template owner writes the counted name and TMPL header for
actors and 3D text. The C++ template module is out of the engine build.
The C89 text generator owns the cached action reference and replaces it
after text edits. Kauai supplies
chunk names, allocation, decoding and diagnostics. Studio loads the retail
3D text action catalogue through the C89 cache binding. C owns the counted
labels, normalizes their text encoding and resolves action IDs in stored
order. The C89 template owner creates, duplicates and edits Studio's 3D text
through the shared BRender binding. It copies counted text and the font tag
directly, binds the font provider on success, and restores the previous text
and descriptor if generation fails. The preview stages the edited template and
posed body together and keeps the displayed body's identity and visibility
when publishing the edit. Font authoring writes typed glyph children through
the same archive and model bindings. The C++ text and font modules are out
of the engine build. Marcus, its Preview helper and regression
runner build and link without engine-core. Studio still uses native engine
and archive interfaces around the shared engine.
Studio's movie insertion and replacement transactions author and write the
typed 3D text owner directly from the C89 working-cache binding. Studio's
live writer and the Marcus draft writer share the C89 counted-name encoder
and the TMPL and TDT codecs.
The C89 MSND owner holds the counted sound name, payload metadata and
cache binding. Studio's cache reader, invalidation and frame-sound dispatch
use the bound C89 operations. Preview reads the same sound state from its
archive graph. Studio and Marcus use the same C89 WAVE import through the
archive write, with SDL supplying decode and sample conversion. The native
sound manager and clock provide output and timing services. Actor template
and 3D text objects use the same C89 owner in Studio and Preview. Background
resources use a C89 owner for metadata, lights, palettes and placement
points. Studio's C89 BRender binding owns the cache reader, light attachment
and teardown, and camera selection and mouse orientation. The World adapter
publishes images, camera transforms and redraw requests. C89 copies indexed
World buffers for background loading, prerendering and bitmap export. These
paths and dirty-region rendering share the same bounded pixel view. World
background placement and prerender depth capture draw from the shared C89
masked and depth bitmap records. C89 owns the live indexed and depth buffers,
retains the cache for background restoration, and allocates the temporary RGB
and depth buffers for background scaling and scaled BMP export. Preview uses
the same background decoders with its archive-graph renderer. Studio scene
save, transition editing and undo snapshots bind their
live or private archive in C89, including embedded asset copy and editor cleanup.
Movie, scene and actor loads borrow the live graph through the C89 cache. Studio's
in-place saves, same-name replacement and Save As use the same C89 archive
owner as Marcus working-file saves. Native services provide title conversion,
object rendering and filesystem operations.
Movie title I/O binds the live resource cache in C89. Direct archive titles
use the same chunk-owner callbacks as private archives. Tag cache clearing
walks the C source catalogue and reopens live resource caches directly.
The immutable archive source now owns its native file and validated index
in C89. Studio's source catalogue and the Archive/Preview reader use this
binding. Resource caches retain the index and file independently.
The C89 archive reader also enumerates chunk catalogs for live and immutable
sources. It reads encoded names, resolves child targets and orders links with
the same comparator used by the archive writer. Archive and Preview marshal
the completed rows into their public C++ types.
Marcus reads props, actors, fonts, materials, backgrounds and sounds directly
from the C89 archive reader. The catalog owners keep the previous rows on
failure and share the encoded-name reader. Prop and actor filtering uses the
same template header decoder as the live and standalone engine.
On movie open, Marcus builds its staged scene rows and source names directly
from the C89 movie reader. C89 registers the declared sources, chooses the
retail alias, and reads scene names and roll-call names. The host mounts
content from the ordered source rows and transfers the staged scene data to
the live player.
The C89 actor name table owns the authored roll call and the effective names
used by object labels and the sound sheet. Live definition rebuilds stage the
authored names, inserted names and text overlays, then publish the result
with the scene rows. Undo uses the same rebuild path.
Preview exposes evaluated actor states through the C89 live scene. Marcus
captures them in reusable C89 storage when publishing scene and frame changes,
and frame-range edits stage their own snapshot until the edit succeeds.
Placement updates replace the affected row in the same owner.
Working archive lookup, cache retention and reload now use the C89
registry and archive owner. Studio and Preview supply filename and
physical access operations for the shared selection.
Live and immutable resource caches now bind their copy endpoints in C89.
Studio's local tag saves and embedded asset copies and Preview's font
drafts share that binding and use the cache's name codec and backing state.
Local tag opening also accepts a typed source archive and binds the destination
cache in C89. Copies into private working archives preserve names, packed
payloads and child references. Opening a tag within the same archive retains
the cache without looking up or copying the chunk.
The C89 Kidspace descriptor owns its wire records, cache binding and
references. Studio reads its location and cursor map directly in C and uses
the descriptor's cache for child scripts, artwork and sound. The host
supplies packed-block decoding, allocation and memory diagnostics. Studio
movie thumbnails also load from a C-owned working cache.
The C resource services no longer carry a back-pointer to a C++ cache wrapper.
Studio loads embedded help archives through the C89 resource cache and
read-only archive owner. The owner decodes and retains the forest's file
extent independently of the outer cache. Help text and artwork read from
the C cache, with the host supplying file access, decoding and drawing.
Help topic saves use the C89 archive writer to allocate the root, write its
header, link the rich-text child and clean up failed writes. The native
document supplies its live rich-text view to the existing shared writer.
Studio's startup, room and browser archives now use C-owned resource
caches. The resource manager returns the selected C cache directly. Sound
playback, help assets, palettes and thumbnail readers use that cache, and
preloading uses the same object lifetime operations as fetching.
File caches and ordered managers expose the same borrowed C89 resource
view for fetch, preload, cache discovery and priority changes. Kidspace,
masked bitmaps and sound use that view. Sound resolves the resource and
transfers its reference to the queue before device playback. The Help
editor reads the exact archive being edited through a C-owned live cache.
Studio and Marcus share the C89 rich-text binding for stored TEXT extents,
file references and bounded reads. Preview uses the same decoder for the
authored TEXT encoding marker. Studio's live property and argument tables
use the same C89 collection owners and wire codec as Marcus's captions.
Studio supplies its document/view hooks, font mapping and allocator.
Property edits in both hosts bind those C89 owners directly. Argument
allocation, lookup, insertion and reference updates use shared collection
operations that preserve the payload byte order.
Studio's document loader now transfers and normalizes these collections in
C89. Font argument lookup uses the live collection before and after the
native font mapping call, so buffer relocation keeps the mapped ID current.
The stored rich-text path also owns its property and argument tables
directly in C89. The archive binding uses the same collection codec for
Studio, Preview and Marcus, including authored byte order.
Both Studio file pickers use C89 to select the first scene thumbnail or
bitmap fallback and to edit the save extension. The native host supplies
the selected path, bitmap palette and scoped error stack. The scrolling
regression calls the same C89 playback clock used by Studio and Marcus.
The C++ portfolio data and scroll modules are out of the engine build.
Source-manager construction retains, orders, and releases archive caches in
C89. The source catalogue creates and destroys typed resource managers on
lookup, invalidation, and shutdown. The host supplies archive enumeration
and opening services. Studio's source tags and the archive input used by
Preview and Marcus share C89 live-cache selection. C89 falls back to a stored
index when live selection leaves that choice open. The Studio tag host
provides native path, drive, prompt, and diagnostic services. The old
`engine-core` target now groups the C89 engine and native bindings as an
interface, and callers needing the Studio tag host link it separately.
The C89 movie lifecycle owns the optional container document, chooses the
working archive for bundled movies, and releases the container after the
archive and runtime references. Studio supplies VMM package and filesystem
operations through a C service table. The C++ movie-container module is
out of the engine build.
Named working resource caches now open through the C89 archive factory. Movie
autosave and Save As access the live writer and graph, apply temporary and
staged-write options, and inspect file errors through the C89 chunk owner.
Kauai supplies the native file operations and diagnostics.
Scene switching, insertion, removal, composition, and chop undo use the
C89 working-save services directly. Scene editing and snapshot insertion
obtain the archive writer and graph from the live resource cache.
Studio sound copy and import, material insertion, and 3D text authoring use
the same C89 working-save services. Sound links and tags read the live C89
movie and scene state. The host supplies audio decoding and file operations.
Actor clipboard paste calls the C89 scene and movie edit controllers directly.
It uses the working save for local 3D text and the live C89 sound bindings
for source resolution and destination adoption. The clipboard controller also
handles roll-call naming and removes the pasted actor on rename failure.
Studio caption edits and undo resolve captions from the live C89 scene roster.
Movie caption insertion, removal, and selection bind the C89 scene controller,
and clipboard paste uses the shared C89 caption duplication routine.
Studio and Marcus route file sound import through one C89 dispatcher. It
selects the MIDI or sampled path, writes the little-endian sound envelope,
and supplies the 11.025 kHz resampling target to the platform decoder.
Studio's audio dispatch stores its device registry and queue descriptors in
C89 dense collections. The native sound host supplies device calls and retains
the MIDI suppression record per manager, so replacing the manager starts
with an empty record.
Queued sound instances and the playback cursor also live in C89 storage.
SDL WAVE, AudioMan, and both MIDI adapters use those entries under their
existing queue locks for playback, pause, completion, and cleanup.
Studio and Marcus adopt SDL's decoded stereo PCM through a C89 sample owner.
The portable mixer retains each published voice's sample and releases it on
replacement or queue removal. Marcus playback and waveform readers use the
same decoded buffer interface.
Studio PCM playback and recording preview share a C89 SDL output service
with Marcus movie audio. The PCM mixer owns its native recursive lock and
reads active Studio sound queue entries directly when publishing voices.
Studio's host supplies the decoded sample lookup.
Studio SDL MIDI uses the shared output service for stream open, clear, close,
and reopen. C89 owns the SoundFont synthesizer and the locked MIDI sequencer.
Marcus creates its movie MIDI voices through the same C89 bank loader and
synthesizer. The Studio binding returns borrowed buffers on its completion
worker after releasing the sequencer lock.
C89 owns the workers that return SDL MIDI buffers and expire queued voices.
The shared native runtime starts and joins those workers and provides the
return latch for interrupted buffers. The mixer stores its priority list in
C89 and rotates past rejected buffers before applying completion to the
active voice.
Cached Studio MIDI streams and seek prefixes also use C89 storage. The
shared loader reads the track through the block owner. The mixer pins each
submitted buffer until its device returns it and clears partial prefixes
when a seek fails.
The WinMM short-message fallback uses a C89 scheduler for event deadlines,
repeats, and FIFO buffer returns. Its native adapter supplies the clock,
device messages, and wake event.
The SDL MIDI device now builds as a C89 library with the bank loader,
output stream, sequencer, and completion worker. Studio's host forwards
device calls and publishes the current device's diagnostic counters.
Studio and Marcus use one C89 SDL WAVE decoder for PCM playback, duration,
and import. It owns GSM and MP3 decode buffers, trims authored fact frames,
and adopts the converted stereo sample into the shared audio owner.
Marcus playback loads archive sound bytes into a C89 owner. Its cache
adopts MIDI event rows directly and keeps decoded WAVE samples alive through
their last voice. The playback audio layer creates SoundFont voices in C.
Waveform durations and peaks read the same owned archive payload.
Studio and Marcus share a C89 SDL recorder for bounded microphone capture,
AudioMan-compatible PCM bias and trim, WAVE publication, and preview.
C89 owns Studio's SDL WAVE device lifetime, output queues, playback cursor
updates, group starts, and diagnostics. The Studio adapter supplies the
sample lookup through its existing resource cache. Studio and Marcus link
the C audio libraries directly for decoding, import, recording, and output.
The resource, object and HQ facades remain part of final host integration.
Validation and coverage limits are recorded in `docs/tools/playback-regression.md`.
C89 also owns legacy archive path conversion and the counted text used by
the inspector and preview. Marcus and the archive API share the chunk-name
decoder. Kauai supplies the native code page and file lookup for its legacy
paths. The archive API publishes UTF-8 strings and native chunk-name code
units from the C reader.
Marcus also uses the shared native archive file and index owners for browser
reads, editing, clipboard transfers, and saves. Its UTF-8 paths enter through
the native wide file API on Windows. Studio's archive readers, private drafts,
and scene undo snapshots use the same C file services. Scratch storage is
released when the last archive or extent reference closes.
Studio's named working files use a C89 owner for their native handle, lock,
permission changes, and read streams. The C file registry walks these
records for lookup, name replacement, and shutdown. Studio's working archive
binding uses the registry directly to open files, stage saves in the target
directory, and publish them by rename or swap. Kauai supplies the Filename
values, tracked object allocation, and diagnostics.
Studio's live resource-cache lookup resolves the backing file once and checks
both archive registries in C. Those registries also read the C archive state
directly for mark clearing and zero-reference cleanup.
The Windows code-page, case mapping, and collation providers now build as C89.
Archive readers and private editors get the shared C archive text profile,
including the writer for legacy counted names.
The shared C resource cache uses the live archive reader for chunk lookup,
names, and payload extents. It builds a writer from the current index using
the archive's write options. Typed siblings carry the same source, and names
decode into the counted values used by template, background, and sound readers.
Studio and private archives use the reader's C89 index binding to load,
validate, and reload live tables. A failed reload restores the running archive
for both paths and follows each path's deferred free-map policy.
Studio archive opens and creation use the C registries, reader index binding,
and registered file permissions directly. Studio and private archives share the
C reader for embedded forest imports. The reader also sizes and writes forest
exports and owns temporary backing for packed imports.
Legacy allocation and diagnostics remain host services.
Marcus Preview mounts external content in the C89 session. It owns each path,
archive reader and resource cache, checks the decoded size budget before
mounting, and resolves both cache entries and movie graphs in registration
order. The host supplies legacy path conversion and live archive access.
The same session owns the movie and common resource inputs, decoded palette
and root cache. A candidate consumes the prepared reader and checks both
archives before publication. Failure leaves the active session available
with its existing movie and resources.
The C89 session also owns the live scene and its background. It resolves
background references through the mounted archives and holds the replacement
background until its selected camera has loaded. Scene teardown releases
actors and live assets before releasing their archives.
The C BRender binding allocates, loads, seeks and releases Preview's live
actors. The C session resolves their templates, costumes and fonts and records
failed lookups. The C++ actor view borrows the live actor while translating
public query and edit arguments.
The C frame binding connects the session to BRender for drawing, picking,
camera matching and orbit panning. It owns temporary camera data, light
overrides and triangle sink registration. Marcus uses the C-owned colour,
depth and palette-index planes for its main render path and camera thumbnails.
Picking, captions, transitions and the x86 worker use the same C projection
and image records. The Preview facade supplies diagnostics and optional GPU
callbacks. `MM::PreviewFrame` binds BRender geometry, background selection and
runtime lifetime in a C-only target. A C session opens the retail palette and
shade table, mounts a background, renders it and renders and picks an owned
actor. It also loads and seeks saved actors backed by ordinary TMPL records.
The C file provider constructs their bodies and reads actions, models,
costumes, materials and textures. It loads embedded 3D text by decoding the
saved template name and resolving the font and glyphs through the C cache.
The Preview facade and the C session share generated text actions, replay,
cel selection and default costumes. The C session opens a saved scene from
its start events, loads its background and actors, and seeks all actors and
the authored camera before publishing the frame. Forward and backward
seeks are checked against retail captures for Actor Audio and Dissolve.
Stored preview caches and native private archives use the shared C heap
handles and KCDC/KCD2 decoder. Resource readers use the decoder paired with
the handle owner. The shared C registry selects KCDC/KCD2 for both stored
previews and Studio's default pack and unpack paths. Studio's legacy host
still supplies tracked handles and optional registered codecs.
The C session advances through saved scenes at the original frame rate using
the shared playback cursor and the committed frame. It handles scene loops,
click and timed waits, and transition delays. Its authored frame sequence
matches retail for Actor Audio and Dissolve. The C session loads saved
captions and uses the same layout, raster cache and scrolling holds as
Marcus. The installed-font provider is available through a C interface.
Retail caption pixels still differ on the tested fixtures. Measured scroll
holds depend on the host polling interval. The C session composites authored
transitions with the shared movie clock, palette and committed canvases.
The changed-camera dissolve matches the retail authored frame sequence and
settled canvas. Intermediate pixels differ between the sampled runs.
The C session now dispatches saved scene and actor sound cues on committed
frames. It shares the scheduler, archive resolver and SDL PCM/MIDI output
with Marcus. It observes authored sound waits and shares Marcus's
active-voice seek schedule, including sampled tails, queued cues and
cross-scene music. Retail and SDL played from the seek point forward in
the tested cases. The C document session now authors camera cues and scene
bounds through the shared live journal. Both edits share undo, redo and the
scene writer used by Marcus. The opening camera follows the first frame,
and scene range edits rebuild the seek audio schedule when needed. Retail
reopened the edited movies with matching camera and frame positions. Actor
placement now uses that transaction for translation, rotation and scale.
Undo restores the exact fixed-point position, and Save As uses Marcus's
actor writer to update only the edited scene's actor link. Actor action and
cel edits, route recording and frame-local position tweaks now use the same
history. The transaction stores the edited actor track and any scene extension
together, and rebuilding seek audio uses the edited events. Recorded routes can
rejoin the existing motion or replace it from the current frame. Clothing and
accessory edits now use the same actor track transaction. The native writer
keeps the original route for costume-only edits and retains any earlier route
edit when the costume changes. Adding a retail actor or prop and removing an
actor from a scene now use the same history. The native writer updates scene
start events and roll-call references, preserving actors still used in other
scenes. Retail reopened the edited fixture with the same actor membership,
poses and sound requests as C89 Preview. Generated 3D text insertion and
replacement now use that transaction too. Save As embeds the template and
material, preserves the font reference, and saves the actor's placement and
track alongside its text. Scene insertion, removal and ordering now share
the document history. Live playback and Save As follow the edited order,
including camera and actor edits on newly inserted scenes. Marcus Add Scene
uses the shared order journal and Save Copy uses the native scene writer.
Studio's scene sorter uses the same archive order writer for retained and
imported scenes. Studio's direct Add Scene and Delete Scene commands and
their undo paths now stage native scene links through that writer. A failed
adoption or opening restores the previous order, count and selection. The
live Studio workflow verified undo and redo and saved the same native bytes
as the previous build. Retail reopened the result with the same scene order
and canvases. Studio retains the staged insertion through background setup
and undo registration. Either failure restores the order and playhead before
publishing the edit. Redo applies the same staging and rollback. Studio actor
insertion and removal now use the C89 journal's membership states and replay
rules. Placement of a new actor and Studio actor creation both prepare their
membership undo through the same C function. Removing an actor from one
scene leaves its membership in another scene intact. Marcus now uses the C89 membership
journal for live actor, prop and generated 3D text insertion, undo and native
Save Copy. The shared writer updates the scene references and roll call.
Ten native saves matched the previous build byte for byte, and retail
reopened both captured exports. Studio's direct actor transforms now use
the C89 authoring transaction for movement, orientation, size and
appearance. The transaction registers one undo entry and restores the
track and evaluated pose after a rejected edit. Studio and the private
archive editor share the route payload writer. Studio's undo, redo and
save/reopen preserved the native route and event records byte for byte.
Studio's Action Browser and Preview use the same C89 track revision for
history. Studio undoes and redoes the action on the live actor, preserving
its route and sound and costume event locations. The saved movie matched
the previous Studio build byte for byte. Route recording now commits one
route-and-event revision at the end of a successful gesture. A rejected
splice restores the original track and playhead before registering undo.
Undo restores the original scene end and redo restores the recorded
extension. Studio route paste and subroute deletion now share that
track history. Undo restores the prior scene end after paste, and a
cut that empties the track uses scene-membership undo. The native paste,
trim and removal saves matched the previous build byte for byte.
Direct stage edits use track revisions. Roll Call placement commits the
entrance and its movement together. The live Studio workflow verified
that an earlier entrance and later action and costume cues survive a new
entrance and cut, undo and redo, and native save/reopen. Both native saves
matched the previous Studio build byte for byte.
Direct costume changes and the Costume Changer now use shared event-track
revisions, including one entry for an easel edit that also renames the
actor. The 3D Text easel uses the same history for material edits. Undo,
redo and native save/reopen preserved later cues and material references.
The three native saves matched the previous Studio build byte for byte.
Studio's sound tools now use event-track revisions. The live workflow
verified audition after undo and redo, a motion-attached cue at frame 2,
and two queued requests at frame 3. Native save and reopen preserved all
three requests. The export matched the previous Studio build byte for byte.
The Listener now submits volume changes and deletions as a C89 batch.
Actor edits stage the events and motion bindings. Scene edits check all
requested cues before applying the batch. The live workflow changed a
motion cue and scene speech level, removed queued actor cues and a scene
effect, and saved the same native bytes as the previous Studio build.
Studio's direct transform and normalization commands now use event-track
revisions, including transforms that also change costume. Undo and redo
restore the authored pose and costume on the live actor. A failed edit
restores the original events, pose and scene end. An accepted edit that
extends the scene keeps that extension through undo, as before. The two
native saves matched the previous Studio build byte for byte.
Studio's single and grouped actor drags now use C89 event revisions with
actor origins. One undo entry is registered on the first accepted edit.
Grouped replay prepares all actors' revisions before applying any and
restores the original group if evaluation fails. Whole-scene placement
of an existing actor includes its origin in the entrance revision.
Studio's Sooner/Later history uses one C89 event revision for repeated
shifts. Undo evaluates at the starting scene frame and redo evaluates
at the final shifted frame, including when an actor was offstage before
replay. The native workflow covered scene extension to an earlier frame
and save/reopen in both directions.
Studio 3D Text replacement stages the renderer body, template and
events. The same C89 transaction stages easel materials before it
publishes the new body and Roll Call ID. Failure restores the original
actor state and discards the staged resources. Both the text and shape
edit and the combined material edit matched the previous native saves.
Successful 3D Text replacements now record the prior template, event
table and Roll Call ID in C89 history. Undo and redo rebuild the body and
reevaluate route and costume events at the authoring frame. Each replay
keeps the same route and exchanges the two Roll Call references.
Studio actor placement and removal now retain C89 membership revisions.
Replay builds the actor from its route, events, template, origin and
lifetime, then runs the same scene insertion path as placement. Undo
and redo preserve startup order and the Roll Call references of actors
shared across scenes.
Studio's actor clipboard now owns its route or a C89 actor revision.
Full paste creates a scene actor from the stored revision and retimes
its events. The clipboard keeps its original costume and sound references
when the destination takes ownership of its own tags.
Studio's caption clipboard now owns C89 text, rich formatting and
caption metadata. Copy and cut capture that data before the source can
be removed. Paste rebuilds a caption at the destination playhead and
uses Studio's existing placement and undo behavior.
Studio caption add/remove undo now rebuilds captions from C89 revisions.
It restores exact rich-text data, defaults, bounds, frame lifetime and
the caption's original scene position. Chained undo and redo passed
with text and color edits to a caption restored after deletion.
Inline rich-text undo now owns C89 spans and formatting tables. Adjacent
typing and deletions combine under the existing rules, and replay restores
text, formatting and selection through the live editor.
Studio's inline rich-text clipboard now owns C89 spans. Formatted paste
reuses the rich-copy rules and exports native text through the system
clipboard. Live copy and cut workflows passed across captions and movies.
Studio's plain-text selections and system clipboard imports now own C89
text buffers. Plain selections use the destination's insertion style.
System text keeps the existing rich-copy behavior without source formatting.
Studio keeps the host's native text conversion and line-ending rules.
Studio actor restore and paste now share the C89 renderer binding used by
Preview for template reads, body construction and default costumes. The
binding handles ordinary and generated text templates. Studio and Preview
still supply their archive lookup, allocation and font providers.
Studio and Preview now use C89 tag lookup for actor templates,
generated-text fonts and event materials. Studio keeps its ordered source
manager searches and media access rules. Preview keeps its ordered mounts
and uses the movie archive for unopened local tags. Embedded tags retain
their own cache.
Preview registers mounted archive caches in the C89 source catalogue
used by Studio. One ordered manager per source selects the archive for
both cache and graph reads. Stored native caches retain a graph reader
with its read limits and name codec. Live caches borrow their owner
graph. Preview releases the opening input after registering a mount
and uses the catalogue's cache for graph reads.
Preview caption and presentation reads now use the retained graph for
both stored and decoded payloads. Caption TEXT keeps its original bytes,
including when its packed flag is set. Caption headers, properties and
arguments continue to use decoded chunks.
Both Preview entry points now convert counted caption font names through
the C89 string codec. Malformed UTF-16 in a counted font name reports a
caption read failure through the existing diagnostic hook. Native
code-page conversion stays at the host boundary.
The C89 Marcus caption catalogue now prepares drafts. New captions use
the native text format without opening a file. Existing captions borrow
an archive opened for reading, and the C89 draft codec uses that archive's
text format. The C++ draft bridge has been removed.
Stored Preview captions use one C89 text-format binding for presentation
metadata, frame rendering and seek timing. The binding reads counted
Unicode font records in either byte order through the retail ANSI code
page. The mixed-order fixtures exercise default and per-run fonts.
The C89 Preview session now dispatches scene presentation, timing and
sound sheet reads. It handles virtual scenes and publishes rows from the
retained archive without changing the selected scene or playhead.
Saved scene thumbnail reads now use the C89 Preview session's virtual-scene
admission and retained archive and palette. Marcus checks edit journals in
C89 before reusing a saved thumbnail. The host supplies the image buffer.
The C89 Preview session now reads sound names from the selected cache.
Scene-local links can select a different name for the same cue across
scenes. Mounted sounds use their source archive's counted names, and the
host converts the counted result for display.
Marcus waveform requests now use the native cue directly. C89 owns the
read audio and SDL-decoded samples, and waveform lengths and seek timing
share the C89 reader for the last MIDI event timestamp.
Frame-based waveforms now read their cue span and frame-to-time mapping
directly from the C89 sound schedule. Carried cues keep the archive identity
of their origin scene and use the displayed scene's waits for their columns.
Clip-relative waveform reads, whole-library-clip previews and duration
analysis now pass native cue records through the same C89 waveform binding.
C89 also writes the resolved audio identity and duration into the timing cue.
Marcus sound sheet names and audition now use native cue records. Marcus
and SDL Preview submit carried and queued sounds through the same C89
resume callback, with the original scene identity and rounded PCM offset.
SDL Preview seek analysis and Marcus's timing cache now use the same C89
sound classification and duration reader. Each host keeps its missing
media reporting and cache lifetime.
The shared C89 schedule builder owns temporary scene sound and caption data,
computes authored holds, and assigns cue order and origin scenes. Marcus
supplies one font binding per analysis pass. Both hosts provide scene data
and sound duration through callbacks.
SDL Preview and Marcus now load native timing presentations through the
same C89 session reader. Timing reads apply actor track and membership edits
in both stored and virtual scenes. SDL can request audio timing alone when
its caption font service is unavailable.
The native media reader and Marcus's length cache now supply the same
fixed-width resolved audio record to the C89 schedule builder. The builder
combines it with the authored cue and keeps the existing snapshot encoding.
Waveform display messages stay with the peak cache.
The C89 Preview session now creates, reuses and invalidates SDL's seek
schedule and dispatches its resumed and ordinary frame cues. The archive
adapter reports successful edits to the session and supplies renderer hooks.
The C89 Preview session now polls SDL playback, handles authored waits,
and coordinates frame advances, scene changes, and transitions. It loads the
playback directory and admits original and virtual Studio scenes, including
journal edits, captions, and sound cues. The archive adapter supplies BRender
actor and background services. Marcus Preview and Studio use the same session
binding to the retained movie and scene graph.
Studio and Marcus now collect archive scene order through the same native reader.
Marcus uses the original or edited order for scene selection and playback scene
counts. It projects display names and edited ranges from that order. Rootless
movies still use index order and register the retail source.
Studio and Marcus now use the same C89 Preview playback state and driver for
frame polling, caption scrolling, cursor advancement, and transition capture.
Studio can render an outgoing frame on demand. Marcus uses the frame already
presented and supplies its transition seed.
Studio and Marcus now keep their active captions, scene cues, authored waits,
and transition metadata in the native Preview session. They use the same C89
caption and event decoders, submit scene and actor cues through the session,
and restore scheduled voices through the playback driver after a seek.
The native Preview session now owns the seek schedule used by Studio playback
and by Marcus playback, time seeks, waveforms, and the sound sheet. Range edits
reuse cached cues and holds, and scene order changes keep the common prefix.
Marcus stages range edits and timing helper results before publishing them.
Marcus now publishes actor membership and mounted event drafts to the native
edit journal. Both hosts read scene order, range overrides, authored tracks,
and membership through the C89 timing reader. Marcus rebuilds live timing
when the actor journal changes, including undo.
Marcus's timing helper now reads the immutable scene order, effective ranges,
actor journal, and mounted archive paths in the background. It uses the same
C89 timing reader as the live session, including for virtual scenes. Source,
rate, and actor timing changes supersede pending results. Range-only edits reconcile
the result against the current journal.
Studio and Marcus now use the same C89 Preview scene loader for stored and
unsaved scenes, including movies with no saved scene archive. The loader
applies range, background, and camera edits before evaluating the opening
frame. It also loads captions, waits, cues, and transitions for both hosts.
The shared C89 actor loader now installs costume events, 3D text templates
and materials, and poses before the first seek. Marcus reuses the mounted
actor events already decoded for seek timing, including for added actors.
Studio and Marcus now share the C89 live actor transaction. It evaluates
costume and text replacements at the selected frame before publishing them,
and rolls back failed pose changes. Marcus applies undo to the same actor
when the edited scene is still open and restores the recorded frame.
The C89 Preview session now reconciles actor membership for Studio and Marcus.
It keeps actors that remain in the scene, stages incoming actors at the current
frame, and remaps selection by actor identity. Marcus uses the native journal
for unsaved scene definitions and removes live additions with the same transaction
on undo.
Marcus clipboard paste now stages the copied actor and its dependencies in a
private archive and adds it through the live C89 membership journal. The
shared actor loader reads its native track. Live rendering and the background
timing helper use the mounted draft. Save embeds the draft into the destination
scene and writes the roll call, and undo removes the actor with its cues.
Marcus clipboard copy now writes just the selected actor to the clipboard.
The C89 writer reads a stored actor, inserted template, or mounted paste draft
and applies the selected actor's pending costume, 3D text, and pose edits.
The private clipboard keeps the native route, events, and referenced media.
Marcus action and path edits now use the shared live actor track journal.
The journal stages the route, events, actor lifetime, and scene extension
before applying the edit at the selected frame. Costume edits retain the
edited route, and timing, save, clipboard copy, and undo use the same draft.
Marcus Copy to Camera now reframes live actor track drafts with the shared C89
camera transform. It stages the whole scene at the playhead, keeps each
actor's identity, and publishes one undo record. The transform includes future
entrants, preserves earlier frames and inactive actor tracks, and saves through
the same native track writer as the other actor edits.
Marcus actor sound edits and removal now use the live track journal. A cue
carried across a cut edits the actor's authored scene, and identical bindings
remain individually editable. The journal keeps pending routes and animation
bindings and feeds the same draft to playback timing, save, copy, and undo.
Marcus edits, removes, and imports scene sounds through the live C89 journal.
The scene draft retains native sound packets and their queue order. Playback
and background timing read the same frame events. Save embeds imported clips
and writes native scene and movie links. Undo restores the authored cue from
the current playhead, including when its sound carries across a cut.
Marcus now reads, previews, and commits 2D text through the live C89 journal.
Native text boxes retain their formatting, authored frame ranges, and layer
order. Playback and background timing read the same caption draft, including
credits in unsaved scenes. Save merges the captions into the native scene's
start events, and undo restores the prior caption at the recorded playhead.
Marcus frame and camera preview jobs now render from a snapshot of the C89
journal and its mounted archives. The isolated worker evaluates the same
authored frames, camera angles, and unsaved edits as the live player. A job
retains its sources through cancellation, undo, or reopening the movie.
The 32-bit assembly renderer now uses the same live scene snapshot. Its
persistent worker receives changes to scene order, ranges, backgrounds,
cameras and actor drafts. Individual frame requests retain the absolute
placement and shape updates used by interactive drags. The host composites
captions and transitions, and explicit camera refits reach the worker.
Marcus Save Copy now writes the C89 journal into an adjacent staged archive.
The native publisher replaces the destination after the writer closes the
candidate. VMM saves use the same transaction and storyboard exports reuse
its staged inner movie. The live session, its source and its undo history
stay available after a successful or failed export.
Marcus movie opening and resource reload now stage their dependencies and
scene admission in the C89 session before publishing. Failed candidates
leave the live document, preview and undo history in place. The stored
archive reader accepts UTF-8 paths in Marcus and its rendering workers.
Marcus and the standalone C renderer now open stored movies, common
resources and content libraries through the same C89 archive provider.
They share native cache creation and source ordering. Studio keeps its
live archive access through an explicit provider.
Marcus, its rendering workers and the standalone renderer now admit movie
scenes through the C89 frame renderer. Scene admission uses the live journal
and the supplied background override. The same native actor resource
provider handles scene loads, actor replacements and the live actor's
template, costume, font and material requests.
Marcus and the standalone C frame renderer now share authored frame
evaluation, live camera selection and camera edit application. A rejected
camera edit restores the previous track and re-evaluates the prior frame.
Successful edits refresh caption observation and invalidate the cached
movie frame. Frame evaluation leaves the playback cursor and audio intact
while the host advances through the movie.
Marcus now uses the C session's movie clock, selected scene, playback
cursor and transition buffers. The C poll drives frame evaluation, audio
restoration, cuts, waits and loop restart. Marcus supplies its effective
scene order, editor callbacks, font metrics and SDL audio output.
Marcus and the standalone renderer now share caption compositing and the
session's glyph raster cache. Marcus supplies its font provider and the
caption draft or hidden-caption selection. The SDL runtime reads stored
sounds through the C session for both playback and one-shot audition.
SDL Preview, the live Marcus player and its background timing worker now
build seek schedules through the C session's stored sound reader and duration
cache. Marcus uses that source for waveform peaks and library clip lengths.
The isolated Marcus timing helper now opens the stored movie, mounts sources,
applies the received edit journals and writes its timing snapshot in C89.
Bundled fonts use the same host loader as the live player.
Marcus frame, camera and x86 assembly preview workers now use the native
Preview file session to admit their snapshots and apply the geometry or
presentation journals they receive.
Gallery models, prop thumbnails and 3D Words previews now admit stored assets
through the C89 Preview file session. Live 3D Words previews replace their
archive on the existing renderer and keep the current view if opening fails.
Archive Preview's stored mode uses the same native path for TMPL and BMDL
selection, action poses and 3D text preview materials. The facade publishes the
action names and cel counts from the admitted table and reports the failed chunk.
Archive Preview's stored mode also inspects SCEN chunks through the native
scene loader. Direct inspection works by chunk number in archives without a
movie directory and preserves camera, actor and background diagnostics.
All direct selection in Archive Preview's stored mode now uses C89.
Standalone ACTR inspection evaluates the actor's lifetime and poses, and
standalone BKGD inspection uses the same native camera and depth reader as
scene inspection. The Archive Inspector uses stored archive indexing and the
C89 Preview file session for all five 3D selection types. The catalogue and
`3mm dump` open stored files through the native UTF-8 file service and publish
the existing name conversion and archive diagnostics. Archive and Preview's
live-aware opens now use the native fallback after checking for a registered
working archive. Archive Preview uses one C89 renderer for stored files and
registered working archives. The working graph supplies staged templates and
their dependencies in content source order. Reselecting reads unsaved edits.
Studio and Preview now use the same C89 template and body operations through
the renderer binding carried by each template owner. Template reads, costumes,
poses, generated text and action queries use the owner's binding. Studio keeps
its editable objects, tag resolver, allocation diagnostics and localized 3D text
action names.
Studio and Preview now resolve camera slots and image links through the same
C89 background reader. Preview's camera guides use the same binding as scene
selection. Studio keeps its cache reads and updates images and placement
before publishing the camera to the world. Background renderer operations
build in the shared C89 library, with Studio supplying its allocator and
diagnostics.
Studio's world buffers and Preview now use the same C89 code to draw the
selected camera's indexed colour and depth into a viewport. Studio retains
its cached depth at native resolution and uses its existing scaling rules.
Preview supplies its indexed colour and depth fills and builds meshes from
the prepared images.
Studio now embeds a C89 BRender world record for its buffers, camera, actor
tree and render state. The C89 binding installs camera images and lights,
publishes the camera pose and marks the world for redraw after placement.
Studio supplies tracked bitmap allocation, cache readers and diagnostics.
The C89 world now attaches Studio bodies, retains the draw snapshot in actor
order and collects the silhouette bounds used for redraws. The BRender bounds
callback is scoped to each world render. Picking uses the same actor tree.
Studio and Preview now share the C89 BRender runtime owner. It starts the
indexed renderer once, preserves host diagnostics and releases the shared
highlight and shade before shutting down the SDK. Preview transfers the
runtime to a replacement only after admission.
Preview now stages each replacement shade table through the C89 renderer
binding. Stored and live-aware opens use the same transaction. It holds the
old shade through admission and candidate disposal, restores it on failure,
and releases it after a successful replacement.
Preview's prepared archive transfer and candidate ownership now live in C89.
C takes the prepared reader after the facade can present the candidate, then
publishes the new session only after admission succeeds. The facade keeps live
archive precedence, borrowed callbacks and diagnostic mapping.
Preview's path-based movie opening and preparation now use the shared C89
transaction. C lends the open movie reader to the metadata callback before
renderer setup, then transfers that reader into the candidate or closes it
when opening or preparation fails. The native renderer uses the same entry
point without a metadata callback.
Live-aware Archive opens now share counted path validation, legacy path
conversion, stored fallback and live index verification in C89. A selected
working archive is authoritative, including a failed open or child check.
Kauai supplies the live lookup and the facade maps typed failures to its
existing diagnostics.
The Archive catalogue now prepares native and UTF-8 names, entries and sorted
child links in the C89 reader. The facade copies the prepared rows into its
public records, including links to missing targets. The reader checks host
acceptance before the facade publishes the catalogue.
Archive and Marcus now share scene, source and actor display-name preparation
through the C89 directory reader. Archive uses its captured catalogue names.
Marcus keeps bounded scene labels and defaults to the scene's ordinal when a
title is absent. The reader still supplies the original source and actor
records alongside the display text.
C89 now seeds and reconciles movie-open edit cursors, including exhausted
ranges and the descending source cursor retained on reload and restore.
Marcus admission selects the first scene on open and restore and keeps the
live selection on reload. A failed replacement leaves the published cursors
and selection intact.
C89 now publishes Marcus's native document owners and resets the playback,
frame and placement state after successful admission. Restore keeps framing
and the audio mix. A fresh open clears undo history and marks the document
clean. The host supplies worker retirement and swaps its files and services.
The C89 preparation sequence now copies the base scene and actor rows,
resolves declared sources, and selects which journals to stage. Reload shares
the live edit, pose and frame-range journals. Open and restore reserve new
source IDs and regenerate the archived storyboards before scene admission.
The file and rendering hosts supply source resolution and background generation.

C89 now normalizes counted source titles and records each stock V3dmm
library at its first encounter. A plain movie loads default packages on
its first portable source. Studio and Marcus share the ordered enabled-package
selection. A VMM keeps its authored selection. Marcus commits the default
dependencies and mounts together after a successful load.

C89 now chooses how to mount stock expansions. An installed managed
generation has priority in both hosts, including when it is invalid.
Marcus searches short names before titles within each loose root and uses
only the adjacent title for media. Studio searches titles before short
names for external installations. The host supplies directory inspection
and VFS publication.

C89 now selects Studio's direct retail directory or the first named child
that mounts files. Marcus uses the same entry point for its explicit
directory. The C89 movie content resolver mounts archive members for
authored, generated, and on-demand sources in VFS order. Marcus publishes
retail readiness after all archives mount and invalidates timing and
waveform caches at that point. A failed mount can be retried.

C89 now binds generated source IDs to the edit journals' retained files.
It rejects collisions before mounting, keeps accepted bindings available
for retry, and mounts the generated archive before its dependent sources.
Pasted actor source names use the same C89 alias rules as playback and
reuse the ID for the first spelling.

C89 now captures the ordered Preview mount table for timing, frame,
camera, and assembly workers. It copies the UTF-8 paths and owns
independent generated-file leases. A failed capture preserves the
previous snapshot. The host lease adapter supports worker-side release
after the live movie has reopened.

C89 now prepares timing and render requests from the same scene journals
and captured mount table. The timing worker owns the copied scene order
and validates results against the effective ranges. Frame and camera
requests keep the visual and presentation edits. Assembly requests keep
the geometry inputs and receive absolute poses per frame, while the live
host presents sound and captions. The worker file formats are unchanged.

C89 now owns the frame, camera and model thumbnail worker. It replaces the
pending list, skips duplicates among active and unread results, and bounds
the completed queue. It cancels and joins before releasing the files. The
model cache and file leases are host services. Successful thumbnails retain
the decoded packet through the next delivery.

C89 now owns the live 3D Words preview worker. Template changes invalidate
queued and in-flight results. Camera changes coalesce on the current draft
and resources. An idle helper loads new drafts without restarting when the
resource path is unchanged. C owns the reply buffer and holds file leases
through process shutdown. The host prepares the draft archive and palette.

C89 now owns background thumbnail scheduling, helper cancellation, and
reply publication. An unchanged cache identity keeps the active request
and borrowed image. A changed identity joins the worker before releasing
its cache or resource paths. The host prepares both background and model
gallery caches through the same file-backed service.

C89 now owns the movie browser's copied listing and media requests, their
cancellation, and result delivery. A new listing invalidates both kinds
of work. Media replacement cancels only media, and pending listings have
priority. The host still enumerates folders and archives, prepares movie
inputs, and supplies decoded preview results.

C89 now owns browser listing rows and their labels, supported-file
filtering, and the 20,000-entry folder limit. It promotes a single movie
inside a ZIP to a direct-open row and preserves normal navigation for
multi-movie ZIPs. Native filesystem metadata and ZIP enumeration remain
host services.

C89 now resolves the selected ZIP member against the current catalogue
and dispatches Preview, Duration, and Open. Open hands off the retained
movie input. Preview can use the inner movie from a VMM, and Duration
sends the original input and its private fonts to the playback helper.
C89 owns the decoded media and its display strings.

C89 now stages VMM posters through the shared VMM reader. It validates
the directory, enforces the inner-movie size limit, and copies the movie
with cancellation checks before publishing the lease. The host reserves
the temporary file through the common working-file service.

Studio and Marcus now share a C89 VMM range transfer for movie copies,
bundle output, and browser poster staging. It validates 64-bit ranges
before reading, checks each block, and supports cancellation. Standalone
copies publish atomically through the native file service.

Studio, Marcus and browser poster staging now use the C89 VMM signature
check and directory reader on a single open input. Ordinary 3MM files
continue through the native movie loader. SDL Studio also opens a valid
VMM with a `.3mm` suffix and restores the bundle's per-movie packages.

Studio, Marcus and browser poster staging now use shared C89 file ranges
for VMM and VXP input. The bundle's movie and embedded archives retain the
file that provided their validated offsets, including offsets above 4 GiB.
Atomic publication can replace the name while existing readers finish
reading the old file.

VMM bundle writes, working copies and browser posters now use C89 native
file output. VXP materialization creates each file exclusively and removes
the files from a failed extraction. The existing native transactions
publish closed bundles and the package store publishes completed directories.

Marcus ZIP listing and Miniz extraction now share the same open C89 native
input. Movie and font writes use native output with size and CRC checks,
and cancellation removes partial files. Legacy compression uses 7-Zip's
single-member stream with the same output checks.

ZIP movie and font staging now uses the shared C89 private directory
reservation policy. The C stage chooses the movie and font filenames,
rolls back unsuccessful extractions, and owns the files until the last
preview or playback lease is released.

Playback and the isolated preview helpers now share C89 bundled-font
discovery and byte loading. The loader visits native regular files,
opens the selected files without following links, and gives bounded
bytes to FreeType in VFS order.

Studio, Marcus and the preview helpers now share C89 font family matching,
style selection, bitmap-size ranking and family enumeration. The catalogue
keeps the first face when scores tie. The FreeType adapter passes the
selected collection index and the caller's face options to FreeType.

Installed-font discovery now uses the C89 native directory walker. It
keeps the host's root precedence, visits sorted files before sorted
subdirectories, skips links inside each root, and retains the configured
depth limit.

The C89 font catalogue now owns registered paths, face metadata and
bundled font bytes. File registration keeps the first face for each
exact path and collection index. Registration publishes a collection
only after inspection succeeds. An opened face owns its own bytes.

The C89 installed-font host now owns System alias selection, the picker
family list and transactional reconfiguration. It honors an explicit
bitmap path and probes named fallbacks in order when no path is supplied.
FreeType still opens and measures the selected faces.

Platform font location discovery now runs in C89. It keeps the order of
configured, per-user and system directories, along with the Windows
System bitmap and the ordered macOS and Linux fallback families.

The C89 text services now convert font names between legacy ANSI,
native UTF-16 and UTF-8. They validate names and require an exact ANSI
round trip. General counted text conversion still preserves embedded
zeros and empty strings.

FreeType text-run decoding now uses the C89 text services. Unicode
charmaps combine pairs and replace unpaired surrogates. WinFNT byte
charmaps keep original ANSI bytes and use the same code-page conversion
for UTF-16 input.

C89 now prepares FreeType glyph bitmaps, including mono and grayscale
coverage, bitmap enlargement, row skew and legacy bold overstrike.
FreeType supplies the glyph bitmap and the adapter keeps its position
and advance.

C89 now composes FreeType glyph masks. It calculates run bounds, takes
the greater coverage at overlaps, and writes the opaque cell area and
underline into host-provided planes.

C89 now positions FreeType glyphs and measures run advances. It checks
scaled bearings and preserves signed 26.6 rounding, bitmap scaling and
the legacy bold advance.

C89 now normalizes FreeType cell metrics and applies host overrides,
legacy OS/2 and horizontal-header scaling, VDMX device extents, and
WinFNT bitmap metrics. FreeType supplies the available source fields.

C89 now selects fixed bitmap strikes by nearest pixel height, with the
first strike winning a tie. Font inspection uses the C89 legacy family
selector, which prefers the first usable US English Windows name ID 1
before falling back to the family supplied by FreeType.

The C89 FreeType adapter opens and inspects faces, owns the paired face
and library handles, and loads positioned glyph masks. It preserves
Unicode and symbol charmap choices, WinFNT byte charmaps and synthesized
styles. The existing Kauai face wrapper still supplies bytes and buffers.

FreeType text-run measurement and rasterization now run through a shared
C89 service. It consumes the shared decoder's character stream, owns
temporary glyph masks and composes the host-allocated output planes.

C89 now opens FreeType sources at the selected collection index and
owns their independent font bytes until the face closes. Callers with
existing buffers can transfer their owners without copying the bytes.

Caption font services now use C89 FreeType faces directly for layout,
opaque text masks and transparent picker samples. The C cache owns the
faces and retains bundled-family precedence and installed System fallback.

C89 now loads Marcus's bundled fonts and owns their VFS mount and font
buffers. Playback and timing borrow the movie's catalogue. Isolated preview
and timing helpers use the same loader for their own catalogues.

The Marcus caption picker now builds its family list from the installed
host and bundled catalogue in C89. It validates names against the native
caption format and keeps bundled spelling when families are duplicates.

C89 now probes the installed System face and initializes the shared default
catalogue on first use. Studio, Marcus, and the helpers borrow the same
catalogue within each process. C89 also releases it at process exit.

Studio and the caption provider now use the same C89 installed-face
request. It converts the counted family name, selects the source, and
opens it with legacy metrics. Studio still records the result through its
font-provider counters.

C89 now builds the Studio portable font list from the installed catalogue.
It converts names to the native string format, uses Studio's collation to
keep unique rows in order, and preserves each fixed-pitch flag. Studio
publishes the completed string table and System index together.

C89 now places Studio text and returns both the reported layout rectangle
and the glyph cell rectangle. It preserves their distinct origins for
odd-width centered text and validates every edge before publication.

C89 now composites Studio's default 32-bit text masks. It clips the patch
to the source surface, blends the glyph and background planes, and handles
cell fills and inversion. Studio supplies rasterized masks and output
storage through the existing face interface.

C89 now prepares Studio's packed text surface snapshot and publishes the
painted patch through the clip and region. It preserves row padding and
the RGB555 reserved bit on untouched and inverted pixels. The existing
font providers still supply the painted patch.

C89 now draws Studio text to 1-, 4-, and 8-bit surfaces. It resolves
palette samples, draws paper before ink at the legacy mask threshold,
and clips both passes. The graphics port supplies native rectangle
brushing, palette synchronization, and monochrome background state.

C89 now owns Studio's per-port text face cache. It compares the portable
family, size and style or the selected native font handle. It retains the
active face when a replacement fails and releases it through its provider
after a successful replacement or when the port closes.

C89 now sequences Studio text measurement, placement and optional
rasterization. It requests a mask only after successful placement, and
passes the opaque-background request to the provider. Studio uses the
native placement for text bounds and indexed drawing and retains the
platform fallback for failed requests.

C89 now dispatches Studio text drawing. It selects indexed or packed
painting, resolves the paper mode, and schedules boxed outlines after
successful painting. The graphics port supplies native colour, face and
surface services. GDI RGB555 still uses its native smoothing path.

C89 now sequences the Windows GDI text fallback and shares its logical
alignment offsets with portable text. The GDI adapter supplies font
selection and metrics, uploads pixels after background inversion, and
flushes after native text output. Failed native measurement returns an
empty rectangle.

C89 now sizes and crops GDI glyph masks. It leaves room for overhang,
retains the transparent ink pass for opaque runs, and crops to the final
RGB coverage. Windows supplies the bitmap and draws the GDI passes.

C89 now clips the GDI colour text patch, snapshots the destination and
inverts the logical text rectangle when requested. GDI still smooths
text against that snapshot. C89 publishes the patch after GDI flushes.

C89 now reconstructs a standalone SFNT from the GDI-selected face. It
retains directory order, replaces collection offsets, zeroes padding and
updates table and font checksums. Windows supplies the selected directory
and the named table reads.

C89 now selects and opens the GDI System bitmap fallback through the
native file services. The source stays UTF-16 in both Windows build
profiles. C89 keeps the measured height cutoff, requested pixel size,
style and cell metrics when it opens the selected SFNT or fallback.

The C89 Windows adapter now reads the GDI font description, measures the
selected font and reconstructs its SFNT. It owns the temporary device
context and hands the font bytes to FreeType. The resulting face
continues to work after Studio releases the source font.

The Windows GDI raster face now owns its font clones, device context
and scratch bitmaps in C89. It measures and draws counted ANSI and
UTF-16 runs through the normal and monochrome fonts. The C++ face
adapts the caller's text and output storage.

The Windows graphics port now shares counted GDI measurement and text
output with the raster face. C89 maps the alignment and applies native
text colours to the selected font. The port resolves palette colours
and keeps its existing pixel synchronization on the borrowed context.

C89 now constructs logical GDI fonts from the enumerated attributes
or the portable catalog's pitch. It owns the graphics port's selected
font cache and restores the incoming font when a borrowed context is
released.

The C89 Windows font catalog now inserts the stock System face and
enumerates native TrueType families. It preserves the legacy collation,
duplicate rows, family numbers and logical font attributes. Studio
publishes the completed catalog and System index together.

Studio's GDI and FreeType faces now return C89-owned glyph masks and
colour patches. Marcus captions share the FreeType mask allocator.
The existing callers borrow the tightly packed pixels through painting
and release the buffers through C89.

Studio's GDI and FreeType faces now share a C89 interface for counted
measurement, glyph rasterization, colour painting and release. The
graphics port calls C89 for run layout and uses the existing face
cache keys and fallback paths.

The C89 Studio font host now chooses the provider, opens installed
faces, and records font enumeration, native bootstrap and fallback
diagnostics. Marcus uses the same installed font service for captions.
The GDI override is available in native Windows builds.

Packed text now owns the XRGB snapshot, RGB555 conversion buffer and
colour patch in C89. Studio's allocation counters receive the scratch
buffer changes. Publication still follows successful painting and
conversion and uses the same clip and region.

SDL graphics ports now store their offscreen pixel buffers in C89.
The C storage service validates the port rectangle, allocates aligned
rows and reports allocation and release. SDL unbinds window pixels
before release, and Windows retains its palette bootstrap and lazy GDI
mirror paths.

The SDL and Classic graphics ports now share C89 pixel lock state.
C89 drains queued GDI work before CPU access, uploads and reads back
the entire mirror, and tracks queued reads of borrowed surfaces.
The adapter still reports unbalanced locks and calls the native flush.

Windows offscreen DIB setup and lazy mirror creation now share a C89
builder. It fills the indexed colour or palette index table, sets the
packed RGB masks and stages the native bitmap for selection. The eager
path also stages the compatible device context and releases both
handles if port creation fails.

Windows graphics port clip selection now runs in C89. The clip cache
keeps the selected region when narrowing an open clip and restores it
when a restriction changes. C89 applies metafile bounds and falls back
to the bounding rectangle if a complex region cannot be realized.
Mirror preparation, clip selection, palette updates and pixel upload
keep their existing order.

Windows native region construction and cached `HRGN` lifetime now run in
C89. Region creation preserves band order. Translations reuse the handle
when GDI accepts the offset. A failed offset rebuilds from the translated
geometry and a failed rebuild leaves the port free to clip to the bounds.

The Windows graphics port now creates and selects solid, pattern and
stock brushes in C89. The cache publishes a brush after selection
succeeds. Borrowed DCs recover their original brush if the port still
controls the selection. Owned DCs close before their brushes are released.

Windows GDI and the indexed and packed rasterizers now share the C89
rules for collapsing solid patterns and orienting clear and invert inks.
The Windows fill adapter selects brushes and applies the GDI drawing
passes. The graphics port sets the clip, resolves palette references and
draws the shape for each pass.

Native shape drawing now runs in C89. It preserves the extra right and
bottom endpoints for filled rectangles and ovals, the original bounds
for inversion and the XOR of the outer and inner regions for frames.
Polygon and line draws use the same native fill passes.

Native Windows bitmap copies, DIB draws and masked bitmap transfers now
run in C89. The copy path sets `COLORONCOLOR` after source palette
preparation. Masked draws inherit the DC's stretch mode and apply the
mask OR pass before the colour AND pass. The port supplies offscreen
storage and synchronizes CPU pixels with GDI at the existing boundaries.

Native scrolling and enhanced metafile recording and replay now run in
C89. Scrolling intersects the original scroll rectangle with the
selected DC clip. Replay restores the saved DC state after the GDI
attempt. Metafile recordings retain the legacy bounds marker. Finishing
returns an owned picture. Discarding closes the recording and releases
its picture.

Native EMF and WMF import, frame bounds conversion and payload access now
run in C89. WMF import validates the declared size against the stream
before allocating or converting the file. Stored pictures retain their
original envelope and payload when saved again.

The C89 engine now owns the shared Windows and Mac picture envelope.
It validates the bounds and record length, stores the original wire bytes
and publishes a replacement only after a successful read or encode.
Kauai supplies the block streams and handle allocation. The legacy Mac
adapter uses the common big-endian header functions.

Windows palette creation, selection, DIB table updates and RGB fallback
now run in C89. True-colour and indexed displays share the palette update
rules. Indexed displays supply their system colours, and the offscreen
identity palette retains explicit device indices.

Windows drawing context setup and release now run in C89. The context
tracks borrowed, window, memory and recording DCs, owns offscreen DIB
cleanup, and restores the original pen when a borrowed DC still has
the adapter's null pen selected.

Windows native text now measures the selected font and computes aligned
bounds in C89. The draw pass resolves opaque paper before ink, preserves
the background colour for transparent text and requests black ink for the
unsupported foreground fallback. The port supplies palette lookups and
publishes the drawn pixels.

Windows logical colour conversion and monochrome background handling now
run in C89. The GDI palette resolver preserves tagged references and RGB
fallback. The context restores staged paper when a monochrome DC is
created and reads the live colour after native drawing. The shared pixel
painter retains the background captured by a reused solid brush.

CPU rectangle, oval and polygon requests now share C89 brush admission
and depth dispatch. Highlight operations retain the bit masks used by
each storage format. The port still synchronizes native drawing and
supplies live monochrome colours when a CPU brush needs them.

Packed copy and scroll requests now use C89. The copy dispatcher selects
indexed doubling, batches clips for the exact SDL blit and falls back to
the overlap-safe sampler. Scroll damage and graphics views share the
exposed-strip calculation.

Masked-bitmap requests now share clipping and scale detection in C89.
Same-size indexed draws keep their original indices. The CPU dispatcher
selects palette translation and stretch policy, and returns unsupported
requests to the native port with the same source and destination bounds.

Video DIB drawing now uses a shared C89 destination view. The Windows
AVI path samples borrowed bottom-up frames directly and copies the source
only when pixel buffers overlap. SDL decoded frames use the same sampler.
Formats outside the CPU AVI path still use native DrawDib.

Decoded video frames now have a C89 owner shared by the DIB and AVI
decoders. Failed reads and decodes retain the prior frame. AVI playback
reuses matching storage, and the SDL host retains the decoded frame
between draws.

Studio now loads AVI files directly into C89-owned storage through the
bounded read stream. The loader validates the RIFF header and 256 MiB
limit before allocating and discards incomplete reads. SDL checks the first
frame before admitting a clip, and playback can continue after the host
closes the source file.

SDL AVI PCM preparation now uses the C89 seek window to queue borrowed
samples and bounded silence blocks. The device flushes after the complete
queue and starts its clock with the same input byte count.

The C89 AVI player now owns device startup, gain, and cleanup. It opens
the paused device, queues and flushes samples, reads output latency,
samples the clock, and applies gain before resuming playback. Manual
stop, natural completion and device failures release the same handle
through SDL.

SDL AVI admission and the decoded frame cache now run in C89. Opening
validates the first frame, while drawing fills a single-frame cache on
demand. Failed decodes preserve the cached frame. Reopening releases it,
and the Studio adapter retains redraw and presentation accounting.

The native Studio AVI stream now opens and releases its file, stream,
decoder and DrawDib handles through a C89 owner. It validates the relative
frame range and translates the stream timeline before calling VfW. The
Windows adapter supplies the SDK calls and draws the borrowed DIB.

Studio now selects its video representation in C89. Native windows use
MCI, while SDL maps window requests to audio-enabled streams. The shared
stream opener reads metadata after opening succeeds and publishes the
initial frame, bounds, and redraw state together.

Kidspace now decodes video records and coordinates lookup, open and
dimension queries in C89. It uses the shared counted-string reader,
preserves the window flag, and publishes the player and dimensions
together.

Kidspace's FILL and TILE resources now use C89 readers. They decode
either byte order, retain the colour and pattern fields, and resolve the
slot-zero masked-bitmap link after validating each tile axis.

Kidspace's tiled representation now computes its flex increments,
content bounds, registration points and hit-test coordinates in C89.
C89 also places and clips the repeated tiles in the legacy draw order.
Kidspace now owns graphical representation placement, registration and
the deferred update state in C89. Help keeps its balloon layout override.
The C89 selector walks graphical representation children in archive order,
reuses a matching active representation unless reset is requested, and
tries the next candidate when a factory declines.
Kidspace now selects and attaches animation scripts in C89 before trying
static resources. It remembers a completed animation's slot and honors
object removal during the first frame.
C89 now resumes animation frames and schedules normal and no-slip alarms.
It preserves deferred placement, catches up using live script timing, and
checks whether the object survived each step.
Kidspace now uses C89 for mouse phases, automatic transitions, state replay,
capture decisions, and queued click order.
C89 now routes cursor fallback and click actions through the Kidspace
hierarchy. It resolves each route's modifiers, script completion and
default command, and checks whether the click origin survived.
C89 now selects tooltip sources and topics, handles suppression, and
builds the Help balloon request for the hovered object.
C89 now owns Kidspace command-filter rules and dispatch. It matches exact
pairs, handler-wide rules, then command-wide rules and passes the target,
command and four payload words to each script. It reads the live command
after each script and stops if the filtering object has been removed.
C89 now routes Kidspace alarms by clock. The normal and no-slip animation
clocks advance an active animation. Other clocks run the explicit script
or the current state's alarm slot, passing the three original arguments.
C89 now sequences Kidspace representation changes. It tries animation
first, then graphical fallback, publishes the installed resource key,
applies any remaining relative placement, cancels the old animation when
requested, and dispatches the mouse sound last.
C89 now owns Kidspace's attached and mouse sound state. Mouse sound
lookup tries Wave before MIDI and retains the last valid request across
nested deferral. The existing policy for attached and mouse sounds stops
previous instances and suppresses new playback.
C89 now owns Kidspace FILL registration, preferred dimensions, hit
testing, and selection of the clipped rectangle for visible fills.
C89 now owns Kidspace MBMP and MASK cache references, streaming priority,
registered and content bounds, and hit testing. MBMP draws at its local
natural size. Missing resources keep the legacy hit and bounds fallbacks.
Kidspace TILE now shares C89 bitmap cache ownership and streaming policy
with MBMP. C89 holds one decoded bitmap through the clipped cell walk and
preserves the missing-bitmap bounds and hit-test fallbacks.
C89 now owns Kidspace video representation sizing, hit testing, player
release, and suspend and resume decisions. It preserves the signed
suspension balance, restarts active playback at the outermost resume, and
hides windowed players during suspension.
C89 now sequences Kidspace modal Help, suspending and resuming videos,
pausing sound, and routing commands through the temporary world. Setup
and loop failures unwind acquired modal resources before restoring videos.
C89 now owns application modal contexts and loop completion. A modal
context saves the command manager, app clock scale and long-operation
depth. Failed setup unwinds acquired resources and preserves the previous
route. Nested loops restore their depth and preserve the signed result.
C89 now owns long-operation nesting and selects the active normal or wait
cursor. The first begin and the final end request a refresh. Modal push
and pop save and restore the depth without requesting a refresh. Kauai
still loads cursor resources and applies them through the platform APIs.
C89 now admits Kidspace world objects. It selects the world when the
parent is omitted, validates explicit parents and handler IDs before
resource lookup, and releases the temporary descriptor reference after
creation or failure. Help balloons share its parent selection.
C89 now sequences Kidspace graphic-object allocation, initialization and
entry into the initial script state. It binds the descriptor and cache,
selects parent-specific placement and reads the initial flags. An object
removed by its startup script is never published. On a host error, the
factory releases the construction reference if the object is still live.
C89 now selects the Kidspace z-plane insertion point and decides when
to relink. It skips plain graphics siblings when comparing planes,
inserts ahead of an equal plane on a move, and requests redraw after
relinking and before publishing the new plane.
C89 now walks graphics and document trees with one state machine.
Graphics traversal preserves both directions, root and leaf flags, and
subtree skipping. The walker reads the live links between visits.
C89 now owns graphics forest and node links. It inserts and unlinks roots,
children and siblings, and reorders siblings within their list. Moving a
root uses the forest head. A self-move leaves the sibling order unchanged.
Kauai still supplies invalidation and the existing diagnostics.
C89 now sequences graphics-object release, child teardown, unlinking and
resource cleanup. Final release invalidates the object before draining
its children. Shutdown clears the root window association and retains the
root port until its children have released their borrowed links.
C89 now owns graphics-object position inputs, resolved bounds and visible
rectangles. It resolves relative edges, clips against the parent's
visible area, and propagates changes in preorder. Kauai supplies window
client bounds, invalidation and rectangle-change callbacks.
C89 now resolves graphics-object coordinate offsets and maps points and
rectangles between local, parent, port, window and desktop coordinates.
Kauai supplies native window translation and SDL canvas conversion.
Bounds queries retain native translation. Explicit SDL desktop maps
retain scaled rounding and apply rectangle changes only when both corners map.
C89 now searches the graphics tree for pointer hits in front-to-back child
order. A bounds check decides whether to visit children, and the object's
own hit shape is checked if no child claims the point. Kauai supplies the
virtual bounds, shape and child hit methods and obtains the native window
and pointer coordinates.
C89 now walks the graphics draw tree back to front and computes per-object
source, destination, visibility and clip rectangles. It skips branches on
other ports, respects holes in region clips, and stops visiting a subtree
when the SDL draw hook draws it as one image. Kauai installs the native clip
and calls the object draw methods.
C89 now resolves graphics invalidation modes, clips damage to the visible
object, and routes framework and system damage. It checks for covering
objects before scrolling, translates pending damage, and publishes the
exposed strips in the platform's repaint order. Kauai supplies the native
scroll, visibility and repaint calls.
C89 now finds graphics objects by handler ID, grid ID, class and native
window in the existing search scopes and live sibling order. It assigns
the runtime grid ID when linking a node and keeps it through reordering.
Kauai supplies handler IDs, virtual class checks and native window handles.
Classic Mac resolves its graphics object from the window's native reference.
C89 now owns graphics window and port bindings. It sequences screen and
MDI startup, attachment, failure cleanup, and back-to-front activation
notifications. Children resolve shared ports through their parents, so
they follow port replacement. Kauai supplies native window and port
operations and activation callbacks.
C89 now constrains rectangle drags to one axis and sequences solid and
patterned outlines. It redraws only the changed strips when the pattern
stays the same and erases the outline on release. Kauai supplies pointer
samples and drawing. SDL pumps input and presents complete outline updates
during the synchronous drag.
C89 now lays out document panes, computes splitter geometry and minimum
sizes, and turns drag positions into relative dividers or collapsed panes.
It restarts layout at the survivor after removing a pane below its minimum.
Kauai supplies pane size queries, placement, and object lifetime callbacks.
C89 now owns the split tree and pane registration. It reserves both slots
before linking a split, preserves live pane IDs across table growth, and
promotes the sibling subtree on removal. Kauai owns the view references.
C89 now routes document scroll commands and updates horizontal scroll
positions and scrollbar values. It ignores intermediate thumb tracking,
applies the final position on release, and shares horizontal line and page
movement between rich-text and byte-stream views. Kauai supplies view limits
and the native scrollbar adapter.
C89 now stores native scrollbar values, clamps ranges, and maps between
logical values and thumb positions. It interprets Windows tracking
notifications and suppresses the extra release command after a final
position has been queued. Kauai updates the widget and delivers commands.
C89 now computes the standard scrollbar, size box and client rectangles.
It preserves the one-pixel border overlaps and reserves the splitter space
at the start of a document scrollbar. Kauai supplies the control dimensions.
C89 now owns native control attachment and teardown. It publishes the handle
after successful registration, destroys handles whose registration fails,
and clears and unregisters the binding before destroying an attached control.
C89 now sequences native control resize and redraw. Windows invalidates after
placing the control. Classic Mac skips unchanged bounds, hides the control
while resizing, and restores the port before copying offscreen draws.
C89 now refreshes native controls on activation. It disables an inactive
classic Mac scrollbar or restores its range and thumb when active. Hidden
scrollbars and size boxes clear previous damage before requesting a redraw.
C89 now tracks the classic Mac scrollbar pointer. It repeats line and page
commands while the pointer stays over the original part, clears highlighting
on release, and queues the final logical position for recording. Kauai
supplies the native hit tests, mouse samples and thumb tracking.
C89 now selects the first visible line for rich-text vertical scrolls and
reports the pixel displacement. Page movement accounts for partially
visible lines and advances at least one line when possible. Kauai resolves
lookups through the live line cache.
C89 now scrolls the byte-stream view by line, page or scrollbar thumb
position. It resolves byte offsets, computes the pixel movement and rebuilds
the visible line index. Kauai refreshes the bars and moves the view pixels.
C89 now computes the scroll targets that reveal a rich-text selection.
It uses the active end when the full selection exceeds the viewport and
packs earlier lines into the available space. Kauai supplies the line
cache and caret measurements and applies the scroll.
C89 now uses the byte-stream line index and whole-line count to reveal the
selection, with priority for the active end. Rich-text and byte-stream views
share the horizontal scroll adjustment. Kauai measures the caret positions.
C89 now owns the rich-text and byte-stream selection endpoints, visibility
and caret blink timing. It redraws only the moving endpoint for an anchored
range and sequences both inversions for selection or caret replacement.
Kauai supplies the graphics environment, drawing and clock readings.
C89 now clips caret and selection rectangles for both views. It emits the
first line, middle block and last line in their original paint order and
respects each view's right boundary. Kauai measures endpoints and paints
or invalidates the returned rectangles.
C89 now resolves rich-text points to characters and caret boundaries using
the shared run formatter. It preserves the left-edge miss for exact hits,
the previous caret on midpoint ties and the document end below the last line.
Kauai supplies cached lines and native style and font services.
C89 now resolves byte-stream pointer and keyboard hits, measures line
prefixes with the original tab stops and ignores trailing CR/LF for caret
placement. It preserves the later byte on equal pixel distances. Kauai
supplies native font measurement.
C89 now paints the indexed byte-stream rows using the same tab and run
rules as hit testing. It sequences background gaps, text runs, trailing
background and the selection overlay. Kauai supplies font and draw services.
C89 now walks cached rich-text rows in paint order, skips clipped rows, and
dispatches styled runs, embedded objects and line decorations. Studio and
Marcus captions share the formatted-run traversal. Kauai supplies cached
lines and native drawing services.
C89 now measures the rich-text prefix for a caret, including paragraph
indentation, tabs, embedded objects and the line-start inset. Selection,
scrolling and keyboard movement share the same measurement, and the native
view uses the C formatter directly.
C89 now resolves rich-text navigation keys, including line and document
endpoints, word steps and the preferred column across vertical movement.
Keyboard and scrollbar page moves share the cached-line targeting rules.
Rich-text and byte-stream views share selection extension and collapse.
C89 now resolves byte-stream navigation through the live line index and
piece table. It skips LF bytes during horizontal steps, trims line endings
for End, and uses wholly visible rows for page movement. Keyboard moves
and selection reveal share caret measurement. Vertical moves retain the
preferred column until they fall back to the start or end of the stream.
C89 now batches typed input and dispatches keyboard edits for both views.
It keeps Windows CRLF pairs intact at the batch edge and applies insertion
before the terminating navigation or deletion. Backspace and Delete use
character steps in rich text and byte steps in the stream view.
C89 now owns the rich-text line cache. It finds rows by character, height or
index, repairs offsets on reused rows, and formats missing rows lazily. A
lookup still returns the requested row when it cannot store that row.
C89 now reflows the rich-text cache after edits. It rechecks the previous row,
reuses an unaffected suffix, and keeps the viewport anchored to the same text.
It computes redraw bounds and when to scroll existing pixels. Kauai applies
the scroll and invalidation through the native view.
C89 now handles mouse selection in the rich-text and byte-stream views. It
scrolls before hit testing, extends selections from the original anchor, and
preserves whole-word drags in rich text and endpoint reveal in the byte stream.
Kauai applies pointer capture, scrolling and selection through the native view.
C89 now refreshes byte-stream views after edits. It rebases selections,
rebuilds the affected rows, and includes the preceding row in redraws. It
chooses when to scroll existing pixels and when to reset the caret column.
Both text views use the same native code to apply the resulting damage.
C89 now marks edited text documents dirty and notifies their linked views
in live list order. Character edits honor the document flags for reformatting
or full invalidation. Byte-stream edits refresh only matching views.
Kauai supplies view lookup, type checks and native drawing callbacks.
C89 now rebases the rich-text selection after an edit, reflows the view, and
refreshes the ruler from the resulting selection. Ordinary selection changes
share the tab-stop refresh. Rich-text and byte-stream views use the same
offset rules for insertion and deletion.
C89 now handles replacement in plain and rich-text views. It chooses the
document character that supplies the editing style, uses the typing cache
for edits to the selection, and restores that cache after revealing the new
caret. Kauai supplies the native style values and virtual document operations.
C89 now handles character and paragraph formatting in rich-text views. It
merges character changes into the typing style at a caret, applies selected
formatting through the document, and restores the directed selection and
reveals it after success. A refused range edit restores the highlight.
C89 now dispatches rich-text formatting commands, computes menu check
state, and applies ruler tab changes. It preserves the recorded values from
size and baseline prompts and keeps the active end of the selection after a
ruler edit. Kauai supplies the native dialog, font, and view operations.
C89 now routes Studio text-box editing tools. It switches back to Move
after a length-changing edit, chooses hover cursors and hit eligibility,
and sequences text selection, clipboard actions, formatting, fill, type
changes, and deletion. Studio supplies the view, cursor, and sound effects.
C89 now lays out and hit-tests Studio text-box borders. It chooses the
drag cursor, clamps moves and resizes to the workspace, and owns placement,
capture, border clipboard routing, and undo registration on release.
C89 now handles text-box viewport width changes and reflow, scroll
measurement and one-pixel steps, and clipping against the border.
Studio and Marcus share the caption insets and display exact RGB black
foreground as yellow, matching retail.
C89 now creates and activates Studio text-box views. It supplies the
child geometry, links the child after initialization, and sequences
ordinary failure cleanup and scene selection.
C89 now handles Kauai's shared rich-text view initialization and
activation. It sets up the line cache, manages the temporary formatting
port reference, and reflows the document at its initial width. Common
views share registration, MDI raising, and active-view handoff. Rich-text
views hide their selection when deactivated.
C89 now sequences initialization and activation for Kauai's base and
text document-view factories and releases a view when initialization
fails. Teardown unlinks the view from the document, hands activation to
the first remaining view in a live MDI window, and releases the document
reference.
C89 now sequences document main-window and scroll-pane creation,
including child controls, display creation and pane registration. Failed
initialization releases the owner and its children. If layout rejects a
new pane, the factory retains ownership through cleanup. Final window
release disposes of the pane tree before releasing the children.
C89 now sequences Kauai's document MDI window creation, from title
lookup and native attachment through the size box and main window.
It releases a partially created window on refusal, filters the active
MDI window, and applies display activation and close decisions. An
activation notification received before the display exists is harmless.
C89 now initializes Studio's movie view after document registration and
before activation. It owns the render dimensions, tool and recording
defaults, ground constraint, and transient actor edit records. Common
document-view creation cleans up refused initialization. C89 orders
release of render ports, the tool tag, and pending edit state.
C89 now switches Studio's movie-view tools. It owns actor and text mode,
the cached actor template, Sooner/Later exit effects, and when text
formatting is applied immediately. Studio supplies selection, formatting
and sound operations. The active tool ID is published after those effects.
C89 now handles movie-view pointer hover and roll-off. It chooses the
cursor and when to hit-test actors, releases the Paste cursor's clipboard
probe, and tracks Listener audition over actors and the scene.
C89 now dispatches Studio's tracked mouse commands. It acquires capture
on a press, handles the first held sample during actor placement, and
runs the final drag sample before mouse-up and capture cleanup. It also
orders capture handoff before Listener and Action open their panels.
C89 now routes movie-view mouse-down. It gates edits on playback and the
open scene, picks actors where the tool uses them, sequences the active
tool's effects, and publishes frame sound and redraws in order.
C89 now routes movie-view drag samples. It checks playback, minimized
state and deferred selection before sampling, and owns the pointer
anchor, depth timing, camera scaling, and tool dispatch.
C89 now routes movie-view mouse-up. It releases deferred selection,
resumes click-paused playback, completes placement, commits or rolls
back recording, and enters Sooner/Later before capture cleanup.
C89 now begins and cancels actor placement. It orders cursor and tool
effects, owns the retained actor or entrance revision, and coordinates
roll-call membership and pointer capture.
C89 now routes movie-view keyboard selection. It handles Escape, Select
All, assigning and stripping actor group tags, and recalling numbered
groups. In text mode it leaves the actor-selection Command shortcuts to
the existing key handler.
C89 now routes movie-view save and close. It handles empty-movie saves,
saves a clean named movie when it contains unused sounds, and orders
the close query, busy cursor, and optional view teardown.
C89 now routes movie-view Undo and Redo. It picks the sound cue before
replay, reads the live history afterward, and updates the button before
redrawing the view and scrollbars. Studio also uses the C89 button
decision when enabling the scene tools.
C89 now owns the movie view's cursor-tool tag. It retains a replacement
before releasing the old cache reference, clears the tag on request or
view teardown, and supplies it to cursor and sound routing.
C89 now orders movie-view drawing. It chooses the viewport fills,
renders and copies the scene, and requests the text-box frame and
actor-pose label. It converts the live fixed-point pose to whole
world units for the label.
C89 now owns the movie view's supersize frame cache. It manages port
replacement, suppresses recursive redraws, and derives RGB from the
completed indexed frame when needed.
C89 now manages Studio's movie-only presentation. It enters and leaves
the cropped viewport, places the pause overlay, chooses indexed or RGB
frames, and filters pointer input against the active viewport.
C89 now tracks damage in scaled Studio presentation. It compares the
native canvas with its snapshot, expands changed counter cells, and
decides when to refresh or repaint the movie and control bands.
C89 now routes Studio's transition copy. It suspends scaled publication
during the copy, sends control bands through the ordinary copy path,
and applies the palette transition to the intersecting movie viewport.
C89 now dispatches movie-view invalidation and rendered damage. It
refreshes scrollbars before invalidation when requested, marks the
active view, and sends inactive views through system invalidation.
Playback renders before publishing damage to the registered views.
C89 now manages viewport keyboard repeat during pointer gestures. It
honors the normal repeat preference, resets the SDL filter on release,
and saves and restores the classic Windows repeat settings.
C89 now answers Studio's actor and text-box existence and location
queries. It packs the returned coordinates and searches for a pickable
point when an actor's visual center misses.
C89 now handles the Windows and Studio script movie-position requests.
It validates the scene index, seeks the absolute frame, and refreshes
the views after a successful seek.
C89 now prepares Studio's opening scene for playback. It sets the
sound duration, enables pauses, clears selection, and replays the
current frame before caption preparation and prerendering.
C89 now handles play-button rewind and startup failures. It seeks the
authored first frame and distinguishes an initial alarm failure from
a preparation failure that must stop through the running clock.
C89 now drives the play-button commands, including the opening
refresh, sound dispatch, and stopping a movie while its clock is frozen.
C89 now prepares playback captions for display and publishes the
rendered frame in order. It updates the scrollbars, dispatches frame
sound, and presents before recording batch progress.
C89 also scans Studio's live captions in scene order and steps every
caption that still needs to scroll. Studio and Marcus use the same
first-frame eligibility rule and per-step pixel distance.
C89 now drives Studio's render commands. It reads the playhead with
caption evaluation disabled, advances the live scene or opens and
replays the next scene, and renders ahead after a successful advance.
The incoming scene starts background sound after replay succeeds.
C89 now restores scene caption and pause flags before the stop refresh,
then cleans the open scene and shortens frame sounds before notifying the
client. The same code handles ordinary stops and failed alarm retries.
C89 now applies authored waits after notifying the client of the pause
type. It handles click-to-resume alarm failure and decides which key
actions are available during movie-only playback.
C89 now drives the Studio Play and Pause commands, including tooltip
delay, browser and workspace state, movie-only entry and exit, and the
sound-pause indicator.
C89 now updates the recording indicator and drives Studio's Sooner and
Later controls, including scrollbar suspension, accelerators, and the
return to Compose after a refused timing step.
Studio's C89 controller now routes tool commands and updates the tool
covers, radio buttons, and Undo indicator. It runs the scene and content
enablement scripts through Studio's native bindings.
C89 now chooses Studio's rollover cursor and handles tool notifications
after deleting or restoring a scene or removing an actor. Studio binds
the native cursor resources and publishes roll-call changes.
C89 now selects Studio's tool sound cues and routes frame and scene
scrollbar commands. It distinguishes counter previews from committed
seeks and preserves command-modified frame extension at either end.
C89 now positions both scrollbar thumbs and publishes the frame and scene
counters. The frame counter keeps its starting origin during frame
extension and actor retiming.
C89 now sets Studio's movement plane and ground-respect flag, routes the
plane shortcut, and restores the default movement controls when an actor
is placed. It preserves placement, recording, action, and text tools when
the movement settings change.
C89 now routes Studio's five text-format popups and their selections. It
chooses the initial menu selection, filters the font list, applies the
style mask, and selects the matching text tool and cursor.
C89 now routes Studio background selections, scene creation, and Story
and Credits creation. It balances the busy cursor, refreshes the toolbar
after the first scene, and shares the default caption origin with paste.
C89 now handles Studio's actor and prop template selections and maps
roll-call thumbnails to actor IDs. It starts placement after successful
insertion and keeps roll-call updates guarded while a selection is applied.
C89 now routes Studio camera choices and cancellation, action preview
cel controls, and action application. A successful action edit selects
the recording tool and resets the action browser button.
C89 now handles Studio sound previews, the play-once fallback, and
sound import selections from audio files and other movies. It keeps the
destination browser selection synchronized after a successful copy.
C89 now reconciles Studio's local sound lists and handles protected
stock sounds, confirmation, deletion, and tool selection after a delete.
C89 now owns Studio's shared browser page and selection state, including
wraparound, visible rows, page labels, and roll-call scrolling.
C89 now owns Studio's thumbnail rows, lookup, ordering, and label
remapping when a duplicate is removed.
C89 now discovers Studio thumbnail archives in product, legacy sibling, and
managed source order. It populates stock browser rows, names, and roll-call
graphics. Studio's content diagnostics use the same discovery path.
C89 now initializes Studio browser pages, restores cached stock lists, and
handles common OK and Cancel commands. It keeps user-added sounds out of the
cached stock lists and preserves the selected page when a browser closes.
C89 now routes Studio browser launches and chooses their starting selections
from scene, actor, and sound tool state. It carries list context across opens
and publishes initialized roll calls. Scene sorter launch keeps its own
error handling.
C89 now initializes Studio's scene sorter, lays out its page and drag
thumbnail, and handles selection, scrolling, reordering, deletion,
transition changes, movie import, and dismissal.
C89 now drives the Splot Machine's shuffle decks, partial rerolls, scene
rebuilds, preview sound, and movie handoff.
C89 now coordinates Theater opening, movie replacement, Play, Stop, and
Rewind. It balances the loading cursor and releases the movie view on close.
C89 now dispatches Portfolio Open commands and coordinates the movie Open
and Save dialogs. It selects the movie, MIDI, WAVE, or texture request,
publishes accepted selections, and orders modal cleanup and script results.
C89 now sequences Studio entry, Building return, and application exit and
switches resource cache budgets when a place starts. The document adapter
preserves the Save, Discard, and Cancel responses through shutdown.
C89 now coordinates Studio movie opening, replacement, project loading,
and Splot movie adoption. It orders the save query, legacy file-cache purge,
view installation, and rollback. A canceled close leaves the movie installed
and skips cast playback and project save setup.
C89 now runs Studio startup setup and selects the initial movie. A handoff
takes precedence over a filename. Permissive startup can open a blank
fallback, while a strict Building open reports failure for the room script
to recover.
C89 now separates Studio's save query from shutdown. A failed Building
start keeps the current movie view and restores the saved room properties.
Successful shutdown detaches the scrollbar and closes the views before
releasing the movie.
C89 now selects Studio Listener rows, falls back to motion-matched actor
sounds, and owns preview requests and draft sound-level edits. Accept
passes all volume changes and removals to the shared movie edit batch.
C89 now runs Studio's sound recording and preview controls, advances the
duration meter, and imports the named take into the movie. It closes the
WAVE reader and removes the temporary file after an import attempt.
C89 now selects 3D text preview styles, sequences random style choices,
and decides how Accept applies the draft to the movie. A blank new draft
cancels, material-only edits use the costume batch, and text changes use
the shared movie text edit path.
C89 now owns the actor costume easel's setup order, rename decision,
preview costume and accessory changes, and shared rotation cycle. The
shared actor edit transaction still commits the accepted name and
costume changes together.
C89 now owns shared actor preview setup and teardown, fixed-point camera
framing, and cel timing. Action previews keep polling during manual
stepping and resume cycling when a new action is selected.
C89 now owns common Studio easel construction, modal setup, and
dismissal. A failed setup releases the easel and restores the controls
it changed. Accept can keep the draft open, and Cancel releases it.
The full `engine-c89-syntax` gate passes again. The scene-event fixture
checks that a timed pause updates the playback state after notification,
and that suppression leaves the prior wait intact.
C89 now routes Studio's easel launch commands and selects the first
catalog font for a new 3D text draft. The launch releases the catalog
before caching the font and clears the busy cursor after a failed lookup.
A queued actor easel command with no selection is handled without opening
an easel.
C89 now constructs Studio scrollbars, attaches the frame and scene
labels, and releases partially built controls on failure. It computes
thumb travel, updates the frame sound marker, and samples the optional
FPS counter.
C89 now creates Studio's movie title display on its first update, checks
the configured font size, and publishes later title changes to the same
control. A missing or malformed size keeps the default font size.
C89 now lays out Studio's shared text controls, keeping the configured
alignment for labels that fit and shortening wider labels on a scratch
copy. The shortened text keeps the original vertical anchor.
C89 now constructs Studio's shared text controls, including scrollbar
labels, and chooses their default or named font. A missing name resource
keeps the default, and an unavailable face follows the platform mapping
after the first missing-font notice.
C89 now creates Studio's text browser rows for every frame, including
initially empty slots. It computes the row insets, keeps labels aligned
left and top, and selects the configured ID for a project override.
C89 now positions graphical thumbnails and centers the Roll Call's stock
graphics within their frames. It resolves the Roll Call entries, creates
centered labels for 3D text, and publishes or clears actor and prop
rollover labels.
C89 now reads and clears Studio browser labels, follows named thumbnail
label indices, and applies the font menu's face and alignment after
setting the label text. Font selection reads the same catalog entry.
C89 now sizes Studio popups around the original top or bottom anchor
and builds the selection payloads. The text style picker uses the
catalog's mask and value, and the font picker uses the catalog's font.
C89 now sequences popup construction, font catalog retention, priority
registration, first draw, command binding, and layout. A failed step
after allocation releases the popup and its native registrations.
C89 now captures and reinstates caption revision layout width and the
default font's name and encoding. An unsuccessful capture discards the
partial snapshot, and the scene receives a rebuilt caption only after
its metadata has been restored.
C89 now restores detached rich text for caption history and clipboard
documents. It publishes the exact text and style maps before invalidating
the text stream cache and clearing the character and paragraph format ranges.
C89 now owns clipboard payload capture and import policy, supported format
queries, and construction of detached plain or rich documents. It releases
a staged document if text insertion, rich restore, or dirty marking fails.
C89 now sequences Show Clipboard's late import, existing-window activation,
and editable-document opening. It adopts the new document only after its
window opens and releases the temporary reference on each outcome.
C89 now directs clipboard imports to an owned payload or an existing text
document. In-place replacement suspends undo, preserves the document's
terminal return, and resumes undo after a normal replacement result.
C89 now converts SDL clipboard text between UTF-8 and native text. Import
normalizes paragraph breaks and export stops at the first decoded zero.
C89 now owns pending clipboard export buffers. It publishes SDL text while
the buffer is locked, transfers Windows handles only after successful
publication, and releases untransferred buffers when an export fails.
The Classic Studio clipboard uses the C89 Win32 transport adapter for
sessions, format enumeration, handles, and publication. The application
supplies its window and document operations.
The same C89 adapter now manages the Win32 clipboard viewer chain. It
forwards change notifications before checking the live application window
and deciding whether to invalidate the cached clipboard document.
The C89 SDL clipboard adapter now reads, writes, and releases SDL text and
tracks ownership across successful publication and SDL update events.
Studio now imports directly from SDL's UTF-8 buffer and publishes the C89
encoder's buffer directly to SDL. Owned clipboard text keeps Studio's current
rich document, and malformed UTF-8 leaves the current document intact.
C89 now coalesces clipboard changes consumed by Studio's SDL dialog and
replays one external clipboard notification as the dialog closes.
C89 now chooses the Marcus frame raster path, resolves the caption editor
target, sequences compositing and supersample reduction, and publishes the
finished movie or work-view frame. The host supplies the GPU, x86 worker,
and font adapters.
C89 now checks the picked image against the current Marcus document, scene,
and frame. During a transition the movie view reports a miss and the work
view can still pick. The caption compositor uses the actor hit depth to
decide whether text occludes it.
Marcus now prepares its movie, orbit, and fly camera views in C89. Orbit
rendering, panning, and fly rendering use the same matched lens. Restoring
the edited base keeps the lens. Opening a new movie or resetting framing
clears the match.
Marcus Copy to Camera now validates the current perspective work view,
computes the transform, and stages the actor track and pose journals in C89.
The controller publishes the staged edit with one undo entry and rearms
playback after the commit. The host supplies private archive writes.
Marcus now selects the source actor and live copy journals in C89. Paste
chooses the destination actor identity, reserves source IDs, rebinds copied
content, and stages the pasted actor in the membership journal. The live
scene publishes the edit with one undo entry before advancing actor IDs.
Marcus now selects catalogued actors, props, and 3D fonts in C89. The
insertion controller validates the placement point and stages membership
and optional text appearance together. A failed insertion restores the
placement cursor. Insert and Paste share the C89 publication path that
advances the actor identity after the live edit succeeds.
Marcus now reads costume rows through the shared C89 Preview catalogue and
passes typed choices to the isolated preview. Applying costumes validates
one available choice per body part, skips unchanged choices, and stages a
new track with any pending route before publishing one undo record.
Marcus now validates the target for live action, cel, and path edits in
C89. It stages the edited track and any scene extension together, publishes
them with one undo record, and resets playback after the commit. Costume
and actor sound edits share the C89 track publication path.
Marcus now validates live 3D text replacements in C89, resolves the font
and material, and stages the replacement in the text journal before the
live snapshot transaction publishes the edit. Wording and shape changes
can retain the current embedded font and pending material.
Marcus now prepares isolated 3D text previews in C89. It validates the
wording and shape, binds the selected font, and uses the current appearance
or the requested material before the worker receives the private template.
Marcus now builds the public 3D text settings and material preset records
in C89. It preserves complete UTF-8 characters, reports the native font
identity or the retail sentinel, and copies the material values and texture
transform. Live replacement uses the same read services.
Marcus now chooses retail backgrounds and stages appended scenes in the
effective movie order in C89. Storyboard creation and replacement use the
same scene edit controller, which stages the generated background and
camera cut before the shared snapshot transaction publishes the edit.
Marcus now checks the active scene and selects, prepares, and retires 2D
text drafts in C89. Caption commits stage a private scene archive and
publish through the same C89 journal transaction as scene sound edits.
Unchanged captions leave the document and undo history intact.
Marcus now routes sound additions, edits, and removals through C89. It
resolves the cue's authored scene and actor binding, stages the actor
track or scene archive, and refreshes playback after the edit publishes.
Unchanged settings leave the undo history intact.
Marcus now prepares audition cues in C89 for timeline rows, retail sounds,
and files. It validates volume, resolves the retail source after mounting,
and gives a prepared file an unused source ID before handing the cue to
playback. Retail waveform previews share the catalogue cue reader.
Marcus now validates clip and timeline waveform requests in C89. The
controller refreshes the sound sheet when the schedule has not reached the
selected scene and resolves the carried cue through its authored scene.
Timeline requests accept negative authored frames and report the same clip
identity, duration, and peaks.
Marcus now prepares the sound sheet and extends its schedule through the
requested scene in C89. The controller reuses staged and live schedules,
and defers an empty new scene while base timing is pending unless an edit
can affect the sheet.
Marcus now accepts background timing results in C89. It checks the
completed schedule against the live scene order and frame ranges, keeps
only its valid prefix, and installs it when it covers more scenes than the
live schedule. A completed schedule refreshes the selected sound sheet.
Marcus now answers movie duration, position and scene chapter queries in
C89. Time-based seeks extend the live schedule, select the target scene and
seek silently to its authored frame. The controller updates the finished
flag after a successful seek.
Marcus now changes playback rate and compatibility settings in C89. Changed
settings retire background timing and update the live clock and seek schedule
before refreshing the selected sound sheet. Reapplying the same settings
preserves the pending frame time. New and reopened previews use the saved
settings.
Marcus now polls the shared Preview playback driver and publishes transport
state in C89. The controller selects the scene with the appropriate framing
and audio flags, prepares the sound schedule before suspending audio for
voice restoration, and publishes the state only after host diagnostics.
Marcus now prepares timing analysis in C89 for both live schedule extension
and the isolated worker. Both paths use the same caption font provider and
wave duration service. The worker loads its bundled font catalogue from the
leased files, and the live path reuses the movie's mounted catalogue.
Marcus now validates sound-sheet layer requests and applies mute and solo
changes in C89. The layer identity uses the scene or actor scope and sound
style, so the mix follows a cue across scenes and survives a timing refresh.
A new movie still resets the layer mix.
Marcus now starts auditions and classifies their completion in C89. The
same controller consumes pending audio diagnostics after a playback poll.
The native adapter reports resource identities and other errors through the
existing Preview diagnostics.
Marcus now stops transport and requests audio restoration in C89. The
audio controller publishes native mixer counters, and the C SDL output
applies master mute. The editor uses the C Preview session operations for
ordinary stop, seek, and scene selection.
Marcus now resolves live caption hits, caret positions, and font samples
through C89. Hit testing checks the current scene and document revision and
honours the caption hidden during editing. The font sample reader acquires
and releases the FreeType mask around RGBA generation.
Marcus now installs live caption drafts and composites captions through the
C89 playback controller. Frame rendering, camera thumbnails, and caption
coverage in object picking use the same compositor and font host. The
native bridge translates playback diagnostics to the public error type.
The C89 playback service owner binds the SDL audio device and clock and
manages the active caption font host and its sample buffer. Preview preserves
the audio binding when it opens a replacement session. Service teardown
detaches the binding from the current session before releasing the SDL mixer.
The live caption catalogue validates the scene selection and frame range in
C89. It opens the mounted caption archive or the authored archive and reads
the rows against the live Preview palette. A newly added scene uses editor
defaults until it has a caption archive.
The catalogue, draft preview, and caption save now share one C89 archive
selection. C opens the saved movie, mounted edit, or staged working file as
appropriate, and keeps the working-file result private until the edit saves.
The host supplies UTF-8 paths, leases and native diagnostics.
Scene sound edits now share the C89 scene archive selector and working-file
open with captions. C reads the authored frame group or updates a copy of
the mounted edits and publishes the new archive after saving it. The host
still supplies working-file leases, the built-in sound library path, and
native filename conversion for imported audio.
Scene imports and sound-file audition now share C89 filename, native title
and extension handling. The filename code uses the native path service and
preserves the legacy counted title. C also prepares the temporary audition
archive before mounting it for playback.
The built-in sound catalogue now resolves and opens the retail library in
C89. It owns the cache key and publishes the resolved path with the rows.
Listing, audition and waveform inspection use the same loader, and scene
edits embed sounds from the library that supplied the selected rows. The
remaining sound edit C++ adapter has been removed.
The prop, actor, background, 3D font and material catalogues now resolve
and open their retail archives in C89. Insertion and 3D text edits load
the catalogue on demand through the same reader. The native adapter
translates the returned archive diagnostics.
Insertion, replacement and preview now use one C89 writer to create and
save their staged 3D text templates. C validates insertion names and shapes
and selects the material before the draft is published. The native adapter
supplies temporary file leases and Preview diagnostics.
Preview now resolves text material and font resources directly from its
C89 session. Draft writes use the shared native filename resolver for
text, actor tracks and actor sound. Imported sound titles use the same
resolver for their filename leaf. The Preview adapter reports status
through the native error type.
Scene admission and live actor replacement already apply edited 3D text
templates and materials through the retained C actor. Marcus now also
publishes the edited display names in C89 when selecting a scene or
restoring an edit. The journal matches by scene and actor chunk, and the
roll call uses the live actor ID. Marcus now installs actor membership and
mounted tracks through the C frame loader used for scene admission. C
stages the new actors, remaps the live selection and publishes the track
journal only after the scene accepts the membership. The native adapter
translates status and reports timeline diagnostics. Live actor replacement
and pose edits now use that frame loader. When an edit changes the scene
range and evaluation fails, C restores the original actors before seeking
the previous frame and camera. Live Preview scene and prop definitions now
use the same C renderer binding as scene admission, including virtual scene
removal. The C++ actor service table for these operations has been retired.
Marcus's live animation timeline query now uses the C frame binding to
select the actor, clone its track and replay the current scene range. The
host formats marker details and publishes the typed markers and spans. The C
frame binding now also stages animation, costume and camera-reframe tracks
through one native archive writer. It returns the animation range after a
successful save. Marcus supplies the temporary file lease and publishes the
staged edit. Isolated action and costume previews now use the C frame
binding to pose, frame and render the actor, then restore the live body.
The host supplies image buffers and translates renderer errors. Live actor
translation, offsets, shape edits and track pose queries also use the C
frame binding. The editor and the ASM worker replay offsets and shapes
through the same actor operations. The C frame binding also reads action
names and cel counts, supplies the same names to timeline markers and spans,
and reads live costume and text descriptors. Marcus owns the indexed action
catalogue in C89. The remaining direct mounted track and text edits use the
same C renderer binding, and the C++ actor view has been retired. The C
frame library now owns the formatted animation markers and half-open action
spans. Marcus caches those snapshots in C89 and clears them at the existing
scene and edit publication points. The C++ Preview API marshals rows from
the same snapshots. Actor bounds and selection colours now read through
the C frame binding, with the normal palette index shared with Studio.
Marcus also calls the C frame picker for geometry and changes orbit targets
through its C view controller. The C frame binding now supplies standalone
asset metadata and action rows, and reads selected template names through
the C archive reader. Marcus reads its frame and camera state directly
from the native session for timing, rendering and movie information.
The C frame binding now reads camera guides and advances or reuses the
background placement point. Marcus also renders and paints thumbnail
captions within a C temporary-camera transaction. It reselects the prior
camera while retaining the placement cursor and authored frame.
The native session now fills separate C-owned buffers for saved scene
thumbnails and storyboard light previews. C matches storyboard inks and
composites the painting over the depth-tested preview. The editor borrows
the same depth plane to hide the grid behind scene geometry.
The C frame output now owns Marcus's isolated actor action and costume
images. C retains the action framing bounds across cels and refreshes
them when the document, scene, frame, object or action changes. Focused
costume previews publish their crop from the same C render.
Marcus now calls the C session directly for live seeks, camera edits and
scene-range changes. C playback evaluates each frame and publishes the
object rows. Range extension stages the opening camera and sound schedule
before publishing the edited scene, with recovery through the same frame
binding.
The C frame session now admits Marcus's live scenes with its mounted
actor tracks and the selected storyboard background. C publishes edited
text actor names and installs the membership, sound and caption changes
in order. Scene selection and edit recovery use the same session state.
Marcus now replays actor edits and reads transforms directly through the C
frame session. C applies position and shape previews, commits and restores,
publishes the changed object rows, and invalidates the dependent caches
after actor replay. The editor stages the pose journal and undo record.
The ASM renderer collects placement changes from the same object rows.
Marcus renders live and local snapshot frames directly through the C frame
library. C selects the software renderer, alternate rasterizer or ASM worker
and owns deferred presentation, caption paint and the output image. The
host supplies raster callbacks and translates diagnostics.
Marcus reads 3D text names, font keys and material appearance directly
from the C frame session. The C archive binding writes materials for
insertions and replacements and binds the font in isolated previews.
The host supplies content mounting, file leases and edit publication.
The C sound editor now matches actor cues against the session's seek
schedule and writes the native track draft with the shared preview archive
API. Timing output checks the published scene count and writes the schedule
through the same C path for the live player and snapshot worker.
Marcus writes animation, costume, and camera-reframe drafts directly
through the C frame binding. The host supplies the private archive lease.
C retains a prior costume route and applies the animation range rules
before publishing a track. Camera reframe reads the native fixed camera
and stages all the actor tracks and poses before the single commit.
Marcus reads the selected scene and live sound cue titles directly from the
C session. Carried cues resolve local sound links in the originating scene.
The C sound sheet uses the live actor names and preserves the archive's
display bytes for named sounds.
Marcus now owns its Preview session directly through the C frame library.
Resource-only opens, content mounts, movie replacement, reload, and base
restore use the C session's transactions. The staged document borrows the
candidate during admission. The host retains archive leases for timing and
rendering snapshots.
Marcus links the C frame library and the shared diagnostics and rasterizer
bindings directly. The app, helpers and x86 worker link independently of the
C++ Preview facade and the legacy BRender wrapper library. Live timing writes
its C schedule through a host stream callback. Native saves use the shared
movie creator and background identifiers.
C89 formats FourCC labels and numbered chunk identities for both the Archive
API and Preview diagnostics. The host callbacks have a separate library.
The Marcus app, helpers, and x86 worker now link independently of the C++
Archive reader.
Marcus selects its working archive profile in C89 for open, edit, save,
and clipboard operations. Caption drafts, font discovery, and browser
poster names use the native text provider. The legacy String adapter for
working archives has been retired.
Studio and Marcus share the C89 settings path, INI validation, and typed
string lookup for expansion preferences. Studio's editable backend supplies
locking, registry import, and writes. Marcus reads an independent file
snapshot and no longer links the editable C++ settings backend.
Marcus sends native frame projections directly to its GPU callbacks and
links independently of the C++ Preview host. Preview status mapping and
chunk diagnostics are shared C89. A host adapter publishes messages,
exceptions and legacy assertions for existing C++ callers.
Native Preview and Marcus use C callbacks for assertion capture, actor
timeline faults, and caption read errors. The native runtime owns the
first assertion and numeric error stack for each thread, with automatic
platform cleanup. Studio uses the same actor fault messages with its
existing debugger and error stack. The legacy Kauai assertion symbol
forwards to the C provider in hosts that still link Kauai.
Nickelodeon reconstruction uses the shared C archive profile and title
codec for canonical narrow labels. Studio and Marcus share this archive
code, including the Mac and Windows Unicode markers. The standalone
converter and the Marcus app, preview helper, playback tools, and x86
worker link independently of Kauai core and its legacy assertion adapter.
Nickelodeon palette decoding, colour selection, and texture and masked bitmap
conversion now use C89 in the expansion library. The converter and Studio's
pack staging share the image rules, including fixed material colours,
background scene colours, texture padding, and constant-fill masks.
Nickelodeon solid material, label, and template-link rewrites now use C89.
Browser pruning and object renumbering plan against the shared native chunk
index and graph walker. The plan keeps shared descendants and prepares all
key and link changes against the original archive identities before writing.
Nickelodeon reconstruction now drives the native archive reader and writer in
C89. C owns disc archive order, validation, colour conversion, sorted output,
link adoption, flags, and conversion counts. The converter and Studio pack
staging call the same C path through filesystem adapters.
Nickelodeon image export, residual application, canonical non-image export, and
archive comparison use the same C89 archive reader and writer. The C++ chunk
map is retired. Studio and the command-line tool supply filesystem callbacks
for paths, image files, and the canonical output stream.
Studio scene saves and undo snapshots now use C89 to serialize actor and
text-box children. Studio binds the live owners, actor timeline, and rich-text
pieces at the native boundary. C89 writes and adopts the rich-text archive
children and retains the existing rollback and diagnostic handling.
Studio scene open now dispatches actor and text-box loading in C89. The native
loader binds the archive reader, validates text-box records before allocating
documents, and releases partial children before the scene unwinds. Studio
supplies allocation, template lookup, and rich-text materialization services.
Studio's movie scene switch now binds the live C89 scene owner and runtime.
C89 runs the start events, seeks the authored opening frame, and uses the same
runtime for rewind, explicit positioning, and playhead restoration after a
failed insertion. Studio supplies the scene's runtime services.
Studio movie composition now uses the same runtime binding for actor-only
startup when importing scenes or loading closed scenes for removal. The C89
scene and composition controllers share roll-call traversal, with each
operation retaining its actor reference and failure-handling rules.
Studio's C89 movie scene controller now closes scenes through the native
owner services, including switch failures, temporary scenes, and chop undo.
It also refreshes the frame-sound indicator through the native sound binding
after a switch or restoration of the previous playhead.
Studio's C89 scene controller creates scenes through the native owner, and
insertion and autosave share the native scene archive writer. Studio supplies
live object services and keeps their exception state alive until the write
finishes.
Studio's native scene reader now serves scene switches and movie composition.
The retained movie session supplies scene headers and events when available.
C89 also reads names, thumbnails, and child records from the resource cache.
Studio supplies live object construction, bitmap decoding, and exception
handling.
Scene undo snapshots and scene-chop archive rewrites now share the scoped C89
scene store. The native chop controller also sets the saved scene's cursor
before rewriting and seeks the restored scene to the recorded frame.
The C89 scene-chop controller now trims forward and backward actor routes
through the native actor owner and removes actors and captions through the
shared scene membership operations. Studio supplies actor edit services and
the live scene objects.
Scene chop now uses a scoped C89 text-box runtime binding for surviving
captions. Backward chop advances their first visible frame. Forward chop
uses the shared seek and show operations to keep captions visible through
the cut, then restores their playhead. Studio supplies document and view
services.
Scene events and membership now share the scoped C89 caption runtime.
Caption attachment publishes the live scene before event insertion, and
membership undo restores the saved end frame before replaying the start event.
Caption removal, frame seeks, and range queries use the same runtime in
Studio.
Scene closure now uses the same scoped C89 caption runtime as frame seeks.
It releases caption views by seeking before their first visible frame while
preserving the authored lifetime and scene release order.
Playback startup now uses the scoped C89 caption runtime to reset visible
story captions and credits that start at the current frame. Playback stop
restores the editor's caption inset through the C89 view runtime while
preserving the relative position.
The movie clock now uses the live C89 caption runtime for scroll queries
and steps. Queries stop at the first eligible caption. Stepping visits all
eligible captions in scene order and publishes each completed step.
Scene caption selection, deselection on actor selection, and selected
caption removal now use the same scoped C89 caption runtime. The scene
keeps its selection and notification order, and the runtime activates and
invalidates the live caption view when selection changes.
Movie caption placement and visible-caption lookup now use the live C89
caption runtime. A cut goes through C89 edit services and either removes
the caption at its first frame or registers undo before shortening its
lifetime. Clipboard placement and hide undo replay share the runtime
operations.
Caption undo now seeks and shows the live caption through C89, and restores
selection through the current scene's C89 selection services. Clipboard paste
uses those selection services too. Hide replay keeps the original ordering
of view updates, reselection, and the saved lifetime swap.
Caption undo reads and updates the live C89 type and bounds. Size undo
commits the caption rectangle before positioning and selecting the native
view. Clipboard paste uses both setters. Caption duplication and revision
restore also use the type setter.
Caption border drags now position the native view and update the authored
rectangle through the shared C89 bounds setter. Move and resize keep their
existing workspace limits, minimization, and undo behavior.
Caption border presses now use C89 scene selection, caption roster lookup,
and deletion with membership undo. The click notification and deletion
sound retain their order. Drag undo also takes its caption slot from the
shared scene roster lookup.
Caption border Cut and Copy and the inline text tools now dispatch through
the shared C89 clipboard services. Studio lends the live view and native
clipboard services. The border retains the pressed caption slot through Cut
and preserves the separate Paste notification order.

Inline caption tools now resolve the live roster slot for each press and
release through the same C89 scene binding as the border. Delete queues the
click and plays its cue before calling the shared removal with undo. Inline
clicks preserve the existing selection sequence.

The Story, Credit, and background fill tools now use the shared C89 caption
edit transaction. The transaction registers undo before applying edits,
keeps an unchanged caption type as a no-op, and carries the encoded
background color through the native document binding. The tool reads the
live cue after the edit.

Inline paint, font, style, and size now use the shared rich-text edit
services with the view that received the pointer. The C89 tool checks that
view's selection before reading the paint or font setting, plays the live
cue, and applies the same character property differences through the
document binding. Inline paint retains its forced foreground update.

Whole-caption Cut now captures the source before asking the shared C89
movie edit to hide the selected caption. The caption edit uses the C89
scene's removal with undo at the first frame and records the lifetime edit
at later frames. Cut publishes the clipboard only after the edit succeeds.

Whole-caption Paste now uses the same C89 transaction from the movie view
and from a caption view. The native binding lends the clipboard payload
and destination scene. C89 adds the restored caption with scene membership
undo, then selects it and starts placement. Both callers release the
clipboard document when the edit returns an error.

Whole-caption Cut and Copy now invoke the C89 clipboard capture with the
source caption's edit services. The native allocator returns a document
and its empty payload. C89 fills the payload before returning the document
to the clipboard command and releases it if capture fails.

Caption clipboard and scene undo snapshots now capture from the live C89
piece table, property rows and argument table. Studio lends those stores
and the native text unit width. The shared capture owns the copied text
and styles, including the final paragraph mark.

Caption Paste now applies its snapshot through the C89 rich-text copy
services with the document update flags. Scene undo restores the detached
caption's piece table and exact style indices through the C89 storage
restore, before applying its saved layout metadata and attaching it.

Caption revisions now read and apply width, default font name, and font
encoding through typed metadata services. The C89 revision owns the counted
name. Scene membership undo calls the shared capture and rebuild through
the caption edit binding and keeps failed revisions out of the scene.

New captions, duplication, Paste, and revision rebuild now use one C89
document factory. New captions read their live bounds after initialization.
Detached copies supply their saved bounds and are initialized before the
caller publishes, restores, or attaches them.

Caption creation, duplication, clipboard, formatting, and undo now bind
default font, size, initial width, and background through typed document
services. One C89 background operation handles unchanged colors, stores
the new color before dirtying, and requests full view invalidation for the
update and invalidate flags.

Live text document width changes now run through the shared C89 document
services. A changed width is stored before the document is marked dirty,
the active selection is hidden, and the current text span is invalidated
for reflow. The view supplies the validated width and native effects.

The shared C89 document services now dispatch Hide, Set, and Show to the
active text view. If the document has no active view or the active view
is a different type, it skips the effect.

Rich-text selection changes now use one C89 operation to invalidate the
typing-style cache, apply the selection, and refresh the ruler tab from
the live range. Requests that clamp to the current range skip those
effects.

Rich-text scrolling now uses one C89 view operation. It applies the
horizontal position and ruler origin, resolves the vertical viewport,
then refreshes the scrollbars before requesting a redraw for moved pixels.

Raw byte-text scrolling now publishes the first byte and pixel delta
from a partial reformat before reporting the failure. Raw and rich-text
views share the C89 scrollbar refresh and redraw sequence.

Rich-text and raw byte-text selection reveal now applies absolute scroll
targets from C89. Already visible ranges skip the scroll, and a selection
that exceeds the viewport gives priority to its focus endpoint.

Rich-text and raw byte-text keyboard navigation now applies the resolved
range and reveals it through a shared C89 operation. The view still
clamps its endpoints, and lookup failures skip both effects.

The byte-text view now uses C89 to register, initialize its line index,
and format the initial viewport. Resizing publishes the visible and
wholly visible row counts before formatting and updating the parent.
Partial formatting keeps a usable line index and reports the failure.

Text views now share C89 activation and selection idle dispatch.
Deactivation updates the parent before hiding the selection. An idle
command from the same view leaves its selection and blink timer alone.

The byte-text view stores its font in a C89 record. It uses the measured
space height for rows and four space widths for a tab. The horizontal
scroll range remains 100 tabs. Native graphics still measures the space
and draws the text.

Byte-text selection painting now reads and measures indexed row prefixes
in C89. It uses the byte-text tab rules for both endpoints, bounds reads
to the character buffer, and skips measurement outside the visible rows.
Studio supplies native font measurements, the clip, and paint effects.

Byte-text edit invalidation now rebases the selection, refreshes the line
index, and applies redraw through C89. A partial reformat keeps its usable
rows and reports the warning before reading the live viewport. Both text
views share the C89 order for scrolling, invalidating, and clearing the
cached caret column after successful redraw effects.

Rich-text initialization and editing now publish the current background
mode and clear the cached caret column in C89 before reflow. For an edit,
C89 reads the live viewport and draw modes after reflow, plans the damage,
and applies it before refreshing the ruler.

Rich-text natural dimensions and scroll limits now use C89. The
horizontal limit uses the same padded width as natural sizing and clamps
to zero for a wide viewport. Natural height measures through the final
formatted row, even when the line cache can retain only a prefix.

The plain line-text view now stores its font and tab settings in C89.
It shares native space measurement with the byte-text view and uses an
unstyled space even when the requested display font has styling. Ruler
widths use whole characters and the legacy exclusive upper bound. A
changed count is published before the whole document reflows.

Plain line-text character and paragraph properties now come from C89.
Both property ranges cover the document through its terminal character.
The shared records supply the display font, black-on-white colors, left
alignment, single spacing, and the current tab width.

Rich-text caret bounds, horizontal position and baseline now come from
C89. View coordinates use the live scroll position after the line lookup.
Vertical-only requests skip horizontal measurement. When measurement
fails, the caller still receives the line's vertical bounds.

Selection painting and damage dispatch for rich-text and byte-stream views
now use C89. It applies the clipped rectangles in layout order, inverts a
caret or highlights a range on immediate draws, and preserves the byte
view's distinct deferred damage modes. Kauai supplies the graphics calls.

Marcus's C89 live-document controller now publishes the edited scene rows
and actor names, then updates the seek schedule. Actor, sound or caption
changes reset timing analysis. It reloads the selected scene's sound sheet
when that scene still matches the live asset and a presentation edit or a
truncated schedule has made its cached entry unavailable.

Marcus now stages a frame-range change in C89. It copies the range journal
and public scene rows, updates the selected scene, and builds a replacement
seek schedule for the same bounds. The range transaction uses that draft to
prepare the sound sheet before changing the live frame.

Marcus now commits a prepared frame-range edit in C89. It installs the scene
rows, seek schedule, sound sheet and object rows, then clears animation and
frame caches, advances the document revision and records undo. The host still
supplies the shared range-journal handle used by undo snapshots.

Marcus now prepares the edited frame in C89. Object capture must succeed
before resetting playback. If the range transaction cannot restore the
previous frame, C89 clears the objects, animation and sound-sheet caches,
dismisses the live asset and stops playback.

Marcus now dismisses snapshots and failed range rollbacks through one C89
scene teardown. Range rollback clears animations with the view. Snapshot
dismissal preserves the animation cache until timing is reconciled. The
C89 timing step updates the seek schedule before clearing that cache.

Marcus now restores the snapshot view through C89. It chooses actor or
whole-scene replay, respects the actor edit's scene scope, and leaves
membership edits to the restored definitions. Scene snapshots apply the
range before restoring camera edits. Snapshot verification uses the same
actor replay policy.

Marcus now verifies inserted and pasted objects through C89. Actor replay
must succeed before it captures live object rows. Verification searches
for the last matching actor identity and returns the row only through the
successful live edit. The host presents capture and lookup diagnostics.

Marcus now captures the snapshot position, matches the installed scene and
publishes the restored state in C89. A match requires the selected row and
its installed scene chunk to agree. Publication advances the document
revision, invalidates the cached frame and restores the saved modified flag.
Abandoned recovery publishes a modified document.

Marcus now dispatches the shared undo effects in C89. This includes the
choice of scene admission framing, range rebuilding, timing, sound
refresh, frame seeking, actor verification and clearing an abandoned view.
The host supplies primitive operations, retains archive and journal
owners and reports native errors.

Marcus now allocates, captures and releases undo records in C89. Live and
scene edits enter the shared transaction through C89, which prepares the
replacement position and borrows its native file and journal references.
Retained records keep their references through failed undo and recovery.
The C89 history releases them after successful undo, eviction or clearing.

Marcus snapshots now carry an archive and journal view in C89. The shared
undo transaction uses the same C89 description for retained records and
the current live document. C89 publishes the restored state and verifies
the current scene. The host supplies native path equality and live
references for these operations.

Marcus's range and pose journal owners now allocate, clone, retain and
dispose their journals in C89. Edit drafts are writable while held by a
single owner. The live player, undo records and ASM renderer retain their
journal versions through C89, and the timing worker owns its range
reference until it joins.

C89 undo records now retain range and pose handles directly. Temporary
edit and undo records also retain the journals they need across install,
verification and recovery. The live player takes its own references when
it installs a record.

Marcus camera journals are now allocated, staged and retained in C89.
Undo retains the camera handle alongside range and pose handles.
Storyboard drafts use a private camera journal, and both Save Copy and
isolated preview requests read the retained version. The ASM renderer
refreshes its request when the camera journal identity changes.

Marcus now owns added scene definitions and the edited scene order as one
C89 journal. Append and replacement work on a private copy. Undo retains
both parts as one version, and the timing worker retains the same pair
while its request is active. Preview and Save Copy read the paired
definition and order.

Marcus now owns actor membership journals and their source file leases
in C89. Insert and paste stage a journal copy that retains each actor's
file. Undo and the timing worker retain their membership versions
directly. Isolated preview mounts pin the C89 file leases.

Marcus now owns the actor track journal in C89. Animation, costume, actor
audio and camera-reframe edits stage private copies. Undo and the timing
worker retain track versions directly. Save Copy and isolated previews
read the current version, and preview mounts retain its source files.

Marcus now owns the 3D text actor journal and its staged template files
in C89. Paste stages the text and actor membership together. Text edits
stage a private copy of the journal, so undo holds the previous name,
appearance and template. Save Copy and isolated previews read the live
journal, and preview mounts retain each generated template file.

Marcus now owns the scene sound and caption archive journals in C89.
An edit stages only the affected journal. Undo retains both journals at
capture, and the C89 timing worker builds its request from retained
journals.
Isolated previews and Save Copy use the current archive sources.

Marcus now owns the storyboard journal in C89. Its copies share immutable
paint and background leases, and undo retains the captured journal
directly. VMM open stages regenerated backgrounds before publishing the
journal. Isolated previews pin the mounted files they render.

The live movie, undo records and recovery checkpoints now retain the
base movie through the same C89 file lease. Snapshots own their lease
and journals directly. Reopen and reload reuse the retained file, and
the native host still opens it and mounts its resources.

The C89 timing worker now pins the base and content file leases. C89
render snapshots own copied paths, the private request file and mounted
sources. Frame workers retain snapshots until join, and the ASM renderer
retains its installed snapshot until replacement or shutdown.

C89 now owns the private VMM working directory, package directories and
materialized movie and member paths. The extractor reports closed
outputs by their generated filenames, and teardown removes only owned
paths. Directory creation and removal use the native file services.

The C89 engine owns Marcus's retained VMM dependency list. It keeps
counted names, repeated entries and embedded ranges in authored order.
Deferred defaults roll back their additions if mounting fails. Save
Copy borrows those records when it constructs the native writers.

Marcus and Studio now pass retained C89 dependency rows directly to VMM
publication. C89 prepares the selected ranges, filters old storyboard
packages when replacing them, and closes the readers after writing or
failure. The native adapter binds the exact archive streams.

C89 now transfers the validated VMM directory names into the retained
dependency list on open. Package resolution uses those records in both
hosts. Marcus keeps the opened list for Save Copy, and Studio borrows it
while resolving the movie's packages.

Studio's C89 movie container now owns the active package selection,
tentative activation and commit state. The VFS retains the previous
portable mounts until commit and restores them without allocating if
the current activation fails. The native host supplies catalog entries,
working files and resource cache notifications.

Studio's active package rows now retain their IDs and display names in
C89. The same ordered rows drive package comparison, mount precedence
and VMM publication. C89 resolves apply requests in order and unwinds
staged installations or dependencies when an operation fails.

Studio and Marcus now share the C89 owner for materialized VMM working
files. It reserves each working directory, writes the inner movie
from the retained input range and removes its owned files when the
movie closes or open fails. Marcus registers its private extracted
members with the same owner.

The C89 movie save transaction now owns Studio's working directories
for autosave, VMM publication and save retry. Studio binds each reserved
path to its native archive. When a registered file outlives the movie,
the C89 file registry retries directory cleanup after the file closes.

Studio now remembers the save target as a retained C89 registry entry.
Save drops the old reference before replacing the file and acquires the
entry currently registered at that name afterward. Filename reads, flush
and release go through the registered file owner.

The C89 movie transaction now invokes the registered chunky archive
writer directly, including scene and sound publication. Temporary flags
and error recovery use the live archive's registered backing files.
Studio supplies native filename storage and diagnostics.

The C89 named archive services now create Studio's autosave cache and
open existing working movies. The source loader uses the same working
cache configuration when it selects a live archive. Multiple cache
references share the live archive while retaining their own budgets.

Studio's working archives and ChunkyFile now use the C89 registered
file owner for streams, physical length, resize, directory writes and
stored payload copies. Reopen and save use the same registration for
write permissions and temporary flags. Copies use the shared block
transfer with the host's existing scratch allocator.

Live archive payloads, resource caches and Kauai data blocks now use
one C89 registered file binding for positional reads, writes, and
references. C89 retains a replacement file before dropping the old
block, including when both refer to the same temporary file. The
native host supplies filename scratch storage for creating temporary
files and destroys the native object after its final release.

Both the registered and standalone archives now use their payload file
provider to create scratch files and retain and release the main and
extra files. The same provider handles reopen, disposal and the release
of staged save files. A rejected open returns its transferred reference
through that provider.

Archives now copy stored extents and publish directory bytes through
the payload file provider. Save Copy reads through the source provider
and writes through the destination provider. Standalone publication
still flushes the archive prefix after writing it.

Live archive indexes, deferred free maps and embedded forests now
read bounded streams through the payload provider using a snapshot
of the physical file length. A failed reload restores the existing
graph and its staged payload files.

Archives now use the payload file provider to measure physical length
and resize files during creation, growth and save staging. A failed
length lookup leaves the output untouched and prevents allocation
from trying to grow the file.

The payload provider now supplies archive write-state and temporary-file
flags. Reload requires a confirmed read-only backing file. Relocating
saves check the previous file's temporary flag before allocating a
replacement, while direct saves continue to write the directory in place.

Archive error queries and resets now use the file provider for both
backing files. The registered provider also owns named-save matching,
temporary creation, replacement and swap. The archive uses one binding
for the transaction and all its files, including the replacement.

Studio's working cache and the legacy chunky-file constructor now use
the file provider to look up, open and create named archive files.
Lookup borrows the registered token without changing permissions.
Successful opens transfer one reference, and temporary name selection
preserves the order of archive initialization and file creation.

Studio's remembered save target now retains a token and its provider.
The provider acquires existing names without opening them, flushes the
retained target, and reads its current name. Save replacement releases
and reacquires the target through the same provider.

The C89 native path services now choose Studio's save staging directory.
They use the system temporary directory for working copies and the
destination's parent for recovery. Studio supplies and consumes native
paths at the Filename boundary. Marcus publication uses the same
destination parent rules.

Save stages now use the file provider that opens the working archive.
The provider tries cleanup on release and retries after registered files
close. Native stages without a provider can still close directly.

The C89 native file services now allocate and release the registered
file, its handle state and its lock. Studio's working archives and
legacy `FileObject` callers still share the same file registration.
`FileObject` supplies the filename, diagnostics and reference count
for its legacy callers. C-only callers can use the registration as
their file token with a C-owned reference count.

Studio's working-file provider now passes registration tokens directly.
Working archives, their staging files and remembered saves can stay in
the C89 registry without a `FileObject`. If a legacy file caller needs
a wrapper, it attaches one to the same registration and inherits the
current reference count. Shared cache lookup still selects an already
open legacy graph for the matching file.

Registered files now own their counted path and file type in C89.
The working and legacy providers share C89 name matching, rename,
replacement and temporary name selection. They use the same naming
sequence and cached temporary directory. Legacy `Filename` arguments
are borrowed as C views and saved names are copied back at that boundary.

Studio now passes counted C filename views from movie open, save and
autosave through the registered provider. Save stages, archive retry
scratch names, remembered VMM destinations and extracted working movie
paths have C-owned storage. Studio's portable package host converts to
or from its filesystem paths at that boundary. Legacy callers still share
registrations and working archive caches through their filename views.

Studio and the standalone C engine test now initialize registered
working-file services through the same C entry point. C configures the
file operations, constructs registrations and creates temporary files.
Final release runs in C and calls the destructor of an attached adapter
when present. Studio still supplies its diagnostics and shares a registry,
temporary directory cache and naming sequence with legacy callers.

The C working archive provider now owns its archive registry and prepares
the archive, file I/O and typed cache profiles. Studio uses the same
provider for named working archives and caches over resource forests.
Studio supplies host allocators, handles and diagnostics. The standalone
C probe creates a named archive on the registered file provider, shares
its live graph between two caches and reopens the saved data from disk.

Studio's source tags now pass a counted native filename to the C source
opener. C classifies media and removable paths, resolves attached working
and legacy graphs, and opens the immutable stream when no live archive is
selected. Archive and Preview use the same live-graph binding. The
standalone probe checks the stored and working paths on one registered
archive and confirms that a selected live-open failure is authoritative.

The counted UTF-8 archive opener now converts representable paths into
native C filename values and selects live graphs through the C provider.
It opens the original UTF-8 path for the immutable fallback, clears
assertions from a declined lookup and retains diagnostics for a selected
live failure. Archive's host supplies services lazily inside its
exception boundary. The standalone C probe exercises direct registered
lookup, stored fallback and failure before publication.

C now maps the working registration to the legacy file token through
the two views of the shared registry. Lookup borrows an attached token
without creating an adapter. The C owner applies read-only open options
to the selected graph before the cache retains it. Legacy validation and
extra-file diagnostics still run at the same points.

The attached legacy graph now uses its C registry link for all retain
and release decisions. Named and forest construction, direct callers,
resource caches and sibling caches share the link. A marked graph can
stay registered at zero references and be acquired again. Failed cache
allocation drops its reference, and only final unmarked release invokes
the native destructor.

The chunky facade now copies and sets archive filenames through the
registered block-file services. The C registry renames files, swaps an
open destination into the old path and marks the displaced file temporary.
Chunky save, movie save and the facade use the same C temporary-file
operations. The native fixture verifies archive identity at both swapped
paths and deletion of the displaced file on close.

The legacy chunky owner's main and extra files now use the same C file
registrations as working archives. Named opens, payloads, saves and forest
transfers carry registered tokens. Chunk blocks can change providers
while retaining the new extent before dropping the old one. The legacy
file-location API creates a FileObject adapter when needed. Cache lookup
and diagnostics can use the registration directly.

File-backed byte-stream pieces now store registered file tokens. The C piece
table retains and releases registrations, reads and writes extents, and creates
temporary files for copied pieces and compaction. Legacy file locations convert
at the stream boundary. Plain and rich text translate their input with the
existing services, then insert the resulting registration. Live rich-text
saves redirect the piece table to the saved extent through its file provider.

Stored rich text now keeps the archive's registered text extent. Studio's live
reader retains a separate extent for encoding conversion and uses the same file
provider for translated temporary files. It then gives the converted extent to
the C piece table. Marcus continues to read the same stored-text format through
the shared reader. Stored reads and materialization leave the archive file
adapter unallocated.

Plain-text and byte-stream documents now retain a file registration for the
current file. The C file provider opens and measures it, supplies Save As
staging files, swaps names when replacing an open file, and clears temporary
status after a save. Plain-text encoding conversion and piece-table redirection
use that same provider. Virtual file-location replacement calls convert their
legacy input at the piece-table boundary.

DataBlock uses the registered provider for file ownership and for temporary
storage, including memory blocks that later materialize a file. The C owner
keeps the previous payload through allocation or file-creation failure and
releases it through its original provider after a successful change. Legacy
file-location results attach a FileObject adapter when requested. AudioMan
backing files and standalone texture output also use registrations.

Wire-index resource caches opened from a legacy FileObject now retain a C file
registration. Resource reads and sibling caches use the same index and file
provider. Load diagnostics read the current registered name. The shared chunk
copier checks current write permission through that provider before copying
from a registered index. Sources supplied with their own provider and
diagnostic path retain those bindings when a sibling is created.

Studio's plain and rich text replacement now carry registered file extents.
C retains and drops each extent through the file provider and inserts through
the registered piece table. Document loading and replacement share encoding
conversion. The qualified rich-text base edit uses the same extent, while the
formatted edit attaches a FileObject at the virtual compatibility call.

The chunky compiler opens source text and binary and cursor imports through
the registered file provider. Source text uses the C BOM and encoding reader
and passes its extent into the C piece table. Subfile compilation writes
trees through the C forest exporter into either a registered temporary or
the registered destination chunk.

File-backed message sinks now keep the file reference, cursor and write
status in C. Chomp and the help exporter create registered output directly.
The editor handoff takes a registration, and the existing FileObject return
attaches a wrapper when requested.

Chomp and the help exporter now list raw bytes through the same C block
reader. It borrows the stored file extent or memory slice and preserves the
packed flag and encoded bytes. Studio and private archive forest imports use
bounded registered extents, including decoded temporary files for packed
forests. C checks the physical file size and records borrowed payloads at the
correct file offsets.

The help exporter now reads topic headers, property argument groups and
string tables through C. Chomp and the help exporter share the string-table
loader and formatter. The exporter retains the five-row symbol-table fallback
and the legacy byte-order rules for help topics.

Chomp now lists GLOP bytecode through the C script resource reader and
disassembler. The reader follows the registered archive's GSTX literal
link. The sink preserves the script listing, diagnostics and any partial
output before falling back to the generic collection or stored bytes.

The shared C89 writer now stages and publishes compiled scripts, writes and
adopts their literal sections, and discards failed writes. The bytecode and
literals have independent block state and pack separately. Replacements keep
their root key, title and existing parent links.

Chomp and the editor compiler now call the same C89 source compiler. It owns
the emitter, latches end of input and consumes the script terminator without
advancing into the next chunk. Chomp gives it the archive writer so C can
release the compiled script after publication. The native adapters supply
tokens, source positions and message output.

Chomp now uses one C89 cursor for assembly, collections and script compilation.
C owns the `SET` table and passes counted tokens straight from the lexer. Clean
archive reads apply separators, signs and format modes in C. Scripts read raw
tokens from the same cursor, and source positions continue to come from the
base lexer. The editor lexer still supports custom number readers.

Chomp now writes ordinary chunks, collections, native resource imports and
subfiles through the C archive writer. C owns the output extent or temporary
block, tries packing, and publishes the payload and flags after the write.
Subfile export measures and writes each unreferenced tree through that same
writer.

The C assembler now owns Chomp's payload piece table for the compile session.
It appends registered extents for `FILE` and `PACKEDFILE`, releases the open
reference after insertion, and uses the same buffer for prefix inspection,
collection rows, and ordinary archive writes. Native filename resolution
supplies the opened extent.

Chomp's filename and editor entry points now feed the same C89 base lexer
through bounded read streams. C reads long sources from the translated file
extent and releases short sources after taking a snapshot, preserving the
same-file overwrite behavior. The lexer reports a failed refill before the
assembler can publish the archive. Paths and diagnostics still use the active
source cursor and honor `#line` filenames.

Chomp now imports Windows monochrome cursors from a registered extent in C89.
C validates the directory and DIB headers, converts the AND and XOR planes,
and stages the cursor group before publishing it through the archive writer.
The mutable input snapshot preserves the original result when two directory
entries share an image offset. Native code supplies paths and diagnostics.

Chomp now reads registered MIDI files through the C89 parser and writes its
millisecond tracks directly through the archive writer. The source snapshot
stays live while the parser merges or sequences borrowed tracks. The legacy
`MidiStream` entry point uses the same registered-file reader, and Studio's
sound import uses the same bounded-stream decoder. A tempo-only file can
still produce an empty track.

Chomp's indexed `BITMAP`, `MASK` and `PALETTE` imports now read registered
files and publish resource payloads through the C89 archive writer. The BMP
decoder shares header, palette and row reads with the native bitmap API.
C encodes masked rows and writes the palette array in its native wire layout.
Palette-only imports keep their own validation and succeed without decoding
the pixel stream.

Chomp's `META` path now captures the native picture directly into a C89-owned
wire record and publishes it through the archive writer. Windows still opens
EMF and WMF through GDI, with registered file input for WMF. The legacy Windows
Picture writer shares the same capture routine. Chomp no longer needs the
generic C++ resource-write callback.

Chomp's assembler now borrows the live C archive writer for each root or
nested archive. It creates and names chunks, checks reachability, adopts
children and applies deferred root loner flags in C89. Names use the native
counted-string format. Graph traversal retains the reference-count shortcut
and treats an uncertain result as a potential cycle.

The assembler now borrows each C archive owner to publish ordinary payloads
and nested forests and save the root. The host supplies the codec, the
registered filename workspace, and the native save-error report. C89 orders
publication before subfile release and skips final saving after an error.

The assembler now dispatches all six collection body kinds and both Kidspace
script forms directly. Collections write to the active archive, and scripts
consume their body from the shared lexer and publish bytecode and literals
through the C archive writer. The native host supplies the script version
and reports compiler diagnostics at the current source location.

The assembler now handles MIDI and cursor directives over registered file
extents from the source path provider. C89 releases the MIDI extent before
publishing the millisecond track and keeps the cursor extent through group
publication. Each directive retains its own diagnostics and terminator recovery.

The assembler now parses bitmap and mask headers, reads palettes through the
registered bitmap decoder, and publishes all three formats through the C
archive writer. The native path provider supplies the resolved filename for
bitmap and mask diagnostics. Palette reads can succeed when pixel data is
unreadable.

The C89 assembler now parses metafile directives and publishes the captured
picture to the active archive. It preserves the legacy recovery after a
failed native read and validates the input without capturing bytes after an
earlier error. Native hosts supply the picture acquisition, bounds and byte
export. The assembler owns the subfile stack without mirroring its active
archive in the C++ compiler.

Chomp now passes a typed root reader to the C89 assembler. C89 creates each
temporary subfile archive using the parent's wire format and codec and the
registered file provider. It reserves the file header, publishes completed
subfiles into their parent, and closes all temporary archives on error or EOF.
Legacy callers still receive the outer `ChunkyFile`.

File and editor inputs now compile through one C89 entry point. C89
initializes and disposes the lexer and its SET table, binds the shared script
cursor, creates the output through the legacy root factory, and releases
the root before deleting a failed compilation. Successful callers receive
the same owned root reference. The host formats diagnostics and supplies
native file operations.

Chomp now reads quoted import paths on the shared C89 source cursor and
normalizes authored Windows separators for the portable host. The same
reader serves every import directive. C89 opens registered file extents
for stream imports, and host filename resolution retains the platform
include search, case lookup and native picture binding.

The C89 file compile driver now opens and translates registered sources
before destination creation. Short sources are snapshotted and released
before an output can reuse the source name. Larger sources retain their
original or translated extent through compilation. The editor supplies a
prepared stream to the same compiler.

Standalone Chomp now compiles into a C-owned destination archive and closes
it before returning. The permanent output, temporary subfiles and legacy
archive factory use the same registered file and header initialization.
The editor receives an owned `ChunkyFile` for live documents.

Standalone Chomp now opens and validates archives through a C-owned
registered reader. Chomp and the legacy archive factory share the read-open
path. The source emitter borrows the typed reader for listing. Movie Chomp
supplies that reader from its existing archive and retains its movie hooks.

Movie Chomp now follows the authored source-list and roll-call links through
the typed C89 archive reader, decodes the GST payloads, and visits their rows
through the shared dense string-table storage. The roll-call listing shares
field decoding with movie loading and preserves its raw reserved field.
The command now uses the supplied movie path.

Movie Chomp now selects and validates the movie root through the C89 graph.
Its structured listing visits consecutive authored scene slots through the
shared lookup and reads packed or unpacked scene headers through the same
decoder used by the movie session and Scene. It preserves the existing
first-gap rule and decodes the frame and transition fields in authored byte
order. The specialized chunky listing also uses the shared scene reader.

Movie Chomp now resolves and validates scene start and frame event groups
through the shared C89 graph and row reader. Both listing entry points use
the same decoded fields for packed and opposite-endian groups. The structured
listing includes the authored slot-one start group and retains its existing
frame-group order and first-gap rule. Malformed event rows report a listing
failure.

Movie Chomp now follows authored actor slots, resolves each actor's PATH
child, and reads consecutive GGAE groups through the shared C89 movie graph.
The listing uses typed C89 route and event storage for packed and
opposite-endian inputs. Its specialized chunky listing shares the same
decoders for standalone PATH and GGAE chunks.

Movie Chomp now opens listing inputs through the registered C89 archive
reader and reads the movie title through the shared chunk title decoder.
Both listing paths borrow the C reader. Compilation also uses a C-owned
destination, so the command can link without the C++ engine runtime.

Movie Chomp now formats the structured movie summary and the specialized
chunky listing in C89. The CLI writes the same listing bytes to standard
output or a registered destination file and reports output failures.

Standalone Chomp and Movie Chomp now share a C89 command driver. It applies
options in argument order, dispatches compilation, and owns the registered
archive and optional output file during listing. Each launcher supplies its
native filename binding and listing callbacks.

The standalone driver now converts command-line arguments into C89-owned
filenames and passes their registered views through compiler input, output,
and cleanup. C89 rejects arguments that cannot fit in a native filename
before opening either file. The editor and native imports bind their existing
filename objects where their interfaces require them.

The C89 standalone compiler driver now creates and closes the root archive
and closes failed output before removing it. It shares source preparation
and assembly with the editor, whose factory returns the live `ChunkyFile`.

Chomp and the editor compiler now count and format diagnostics in C89. The
driver reads the active lexer location, applies the existing error limit,
and sends native text to the host sink. Nested script diagnostics retain
their column adjustment and share their formatter with the script editor.

Standalone Chomp now imports bitmaps, masks, and palettes through the
registered C89 file provider. C89 owns the temporary pixels and mask
storage, enforces the legacy allocation limit, and writes the payloads.
The editor uses the same decoder and keeps its allocation tracking and
bitmap objects at the host boundary.

Standalone metafile imports now pass the registered filename to the C89
picture host. Classic Windows opens WMF through registered reads and EMF
through GDI using the native-width path. The editor shares that loader
with its tracked allocator, and the portable profiles retain their
existing rejection of native metafile imports.

Standalone Chomp now resolves imported paths directly into C89 native
filename storage. The editor uses the same resolver with its existing
filename binding. Classic Windows retains INCLUDE order and direct-path
fallback. Portable builds retain separator mapping and case lookup.

Chomp and editor file translation now use a C89 converter over the native
text services. The converter supplies the native byte and UTF-16 profile
to the existing detector and preserves legacy code-page conversion.

Standalone source translation and lexer variables now use the C heap.
The file translator retains its bounded fallback, and the editor's
compiler continues to mark its tracked lexer buffers.

Standalone assembly now uses the C heap for the payload piece table,
temporary collections, subfile and loner lists, graph walks, cursor
imports, and file-backed payload copies. Imported extents still use the
registered file provider. Editor assembly keeps its tracked allocators.

Standalone root and nested archives now use the C heap for their index,
free maps, runtime records, transfer buffers, and payload handles. The
standalone listing path uses the same archive profile and name codec.
Registered files keep their existing ownership rules. C applies the legacy
debug index padding, and the editor retains its tracked archive profile.

Standalone compilation now keeps format selection in C89 for the duration
of a compile. It starts with KCD2, accepts KCDC and KCD2 through `PACKFMT`,
and shares the selected format with nested bodies. Standalone compile and
listing call the built-in C codecs with C heap scratch. The command and
editor still report the legacy diagnostics, and the editor retains its
configurable codec manager.

Standalone compilation now uses the C heap for script objects, bytecode,
and literal tables. Chomp formats chunk and script listings in C using the
native wire text profile and the shared Kidspace versions. The editor
still supplies its tracked script objects and retains its diagnostic sink.

Standalone Chomp and Movie Chomp now write listings through the native C
file sink and standard streams. The shared writer preserves the named
file's encoding, line endings, and prefix, and reports stdout and file
write failures. Movie Chomp uses the native archive text profile for
titles and collection rows.

Standalone compile setup now binds registered files, filename resolution,
source diagnostics, script versions, and native text directly to the C89
compiler. The editor's path and stream entry points still create tracked
live archives through `Chunky::Compiler`.

Chomp and Movie Chomp now link as C executables. Each command owns the
native file registry, temporary naming state, archive profile, and
diagnostics. The classic Windows targets use the same C GDI metafile
provider as the editor.

Studio now loads the movie's source GST through its retained C89 session.
Marcus's archive startup and Studio's source catalogue visit the same
validated source rows. The standalone resolver borrows the decoded stream
from the same session graph for named source lookup.

Studio and Marcus now resolve the movie's slot-zero roll-call links through
the retained C89 session and share actor-row decoding. Studio opens the
first table through its configured cache decoder and owns the live actor
tags. Marcus visits all matching tables to collect actor names and ID limits.

The retained session now resolves each roll-call target and runs its
payload reader before advancing the cursor. Studio supplies its configured
cache decoder and opens the actor tags from that stream. Marcus uses the
same operation with its archive budgets and publishes actor names and ID
limits after validation.

Studio's packed archive transforms now use the C89 registry handle driver.
It sizes and converts the data, replaces the handle on success, and reports
codec and handle failures through the host diagnostics. Studio supplies its
active registry and tracked handle services. The standalone archive tools
use the same driver with the built-in codecs.

Studio's movie-open and composition roll-call reads now use the resource
cache's bound handle decoder. The movie owner supplies tag and text services
and reports missing links and extents. A rejected packed decode preserves
the previous movie and its actor references.

Studio's retained movie graph now reads fixed records and decoded streams
through its live resource cache. Movie open reads the roll-call payload from
that graph and distinguishes missing extents from rejected payloads. Stored
archive graphs still use the archive reader's admission checks.

Movie composition and retained movie open now share the roll-call graph
iterator. Composition selects the first slot-zero table on the cloned
source root in the working cache. Local actor tags retain that cache, and
the merge still remaps the actor IDs after reading the table.

Scene sorter thumbnails and stored transitions now read through the live
movie graph, including the header read before a transition edit. The graph
uses the cache's decoder. Transition writes and names still use the archive
writer, and the sorter retains its thumbnail ownership and missing-link
diagnostic.

Studio scene open now resolves thumbnail entries through the live movie
graph. Marcus uses the archive graph for thumbnail and poster payloads
and palettes. The archive reader enforces its original payload limits and
distinguishes missing extents from decode failures. Palette lookup runs
after the bitmap owns its decoded bytes.

Studio now reads archived caption headers, the default font name, and the
property and argument groups through the live movie graph. The rich-text
reader consumes each decoded stream within its graph callback and holds the
original TEXT file extent for the live caption. Scene replacement and save
and reopen use the same caption reader.

Studio composition and scene snapshot restoration now resolve and decode
the scene start and frame groups through their destination movie graph.
Private archive editors use the same graph operations over their own archive,
including storyboard export's background retargeting. The existing writer
stages replacement groups and keeps the rollback behavior of the caller.

Actor edits now read headers and event groups through the bound graph.
Composition and scene snapshot restoration use the same actor decoders
for costume and sound remapping. When an editor rewrites a header as plain
bytes it clears the previous packed flag after the write succeeds.

Archive reframing now reads actor routes with the shared movie session
decoder. Actor registration reads the existing start group and roll call
through the destination graph, and roll-call edits use the same read path.
The edit still stages the replacement records in their existing child slots
and reports payload failures separately from invalid records.

Scene edits now read headers and event groups through the bound graph.
Camera, range, caption, and sound editing share the decoded group reader.
The writer keeps the event byte order and clears the packed flag when
publishing a plain scene header. Payload failures and malformed records
retain distinct edit outcomes.

Source registration and portable export now read the existing source GST
through the bound movie graph. Registration owns the decoded rows before
matching and updating the table. Portable export preserves the existing
counted strings and byte order while validating or adding source ID 6.

Native insertion now reads actor template headers and 3D text descriptors
through the bound movie graph. Font retention and clipboard remapping use
the same descriptor reader. The writer preserves the descriptor's byte
order and local font links, patches unpacked source IDs in place, and clears
the packed flag after publishing a decoded replacement.

Archive-editor reads now consume decoded data inside a callback, including
actor headers, event groups, routes, and Marcus storyboard reference assets.
Standalone editors release the file or decoded block after each callback.
Actor reads retain parsed records, and storyboard export retains its palette,
camera anchors, and muted sound tag before writing the new background.

The C89 archive editor now binds its graph when it opens an owner or live
cache. Studio scene saving, snapshot restoration, caption and help text
materialization, and Marcus private archives receive that graph from the
same binding. Composition supplies its destination graph at initialization.
Standalone file providers can still use their own payload services.

Caption and rich-text materialization now locate the stored TEXT extent
through the shared archive editor. Studio caption and help-text loaders
pass only the editor to materialization. The rich-text reader still retains
the backing file and uses the authored encoding marker, even when the
TEXT chunk carries the packed flag. Marcus private caption archives use
the same binding.

Preview now reads caption properties and arguments inside their graph
callbacks. C retains the decoded record bytes and their byte order for
layout and font lookup. The TEXT stream stays borrowed during conversion,
and an absent argument group retains its existing behavior.

The movie session now loads scene start and frame groups inside scoped
graph callbacks. Retained files and live archives share the group reader
and keep only their event records and decoded header for later use. Playback
still validates event kinds, and tag collection keeps its original row
validation and tolerates unknown kinds.

The movie session now reads template parents, part sets, and costume rows
inside scoped payload callbacks. The template keeps the parsed tables after
the provider releases its extent. Standalone external content uses the same
decoders on bounded indexed streams, including packed tables. A missing
optional costume link still falls back to discovery. A malformed linked
table still propagates its error.

The snapshot evaluator now reads template and action header prefixes inside
scoped archive callbacks. It parses cel and matrix tables into action-owned
storage before the provider releases the decoded extent. Actor-only queries
use the cel table, and body evaluation loads and reuses the matrix table for
the current action.

The snapshot now reads models, custom material headers, and 3D-text names,
descriptors, and font metrics while their archive extents are borrowed. It
retains the parsed mesh and body data and releases staged results when the
provider rejects a delivery. Indexed cameras use the same scoped payload
reader. The movie session no longer needs the helper that copied whole
decoded graph extents into temporary storage.

Studio's C89 source catalogue now owns the local and removable-media
filenames in its native narrow or wide profile. It copies those values into
scratch for each lookup and publishes them at the existing mutation points.
Native filesystem callbacks borrow typed filename views. Archive ordering,
manager lifetime, and the Preview catalogue's explicit mounts share the
existing C89 source policy.

Studio source discovery now owns candidate paths and split names in C89.
The shared filename services walk each candidate and check known media paths.
Native callbacks enumerate drives and bracket each removable-media probe with
the existing error-stack and operating-system suppression.

Studio now probes and enumerates source directories with the C89 filename
enumerator. The catalogue owns the current archive name and opens caches
in directory order or in the explicit provider's order. Native directory
adapters are shared with the existing filename enumerator. The catalogue
continues to pass the source cache budget and media flag for each open.

Studio source file lookup now builds the requested filename and resolves its
leaf and case through the C89 filename services. The lookup keeps the file
type through local and media fallback. Both filename widths retain the
prepared or attempted path when a directory lookup fails and clear it after
two leaf misses.

Studio's installed-pack source resolver now receives the C89 catalogue's
counted names and builds its directory in the caller's filename view. The
archive resolver publishes the same views for installed and V3dmm mounts.
Availability still checks that the provider's path can be built. The
catalogue keeps provider override rules and the order of explicit archive sets.

Studio's thumbnail archive browser now owns its product, sibling, and
selected filenames and both directory cursors in C89. It looks up counted
directory names in the source catalogue and opens working archive caches
from filename views. The scan keeps product, sibling, and managed archive
order. Ordinary browsers skip unreadable archives, and the roll call stops
when a required archive cannot be read.

The tag host now keeps the content-root filename in C89 storage. Source
discovery uses the shared C89 filename cursor for removable-drive roots,
skips floppy volumes, and keeps each path probe inside its existing
native error scope.

C89 now prepares the missing-content prompt from a stable snapshot of the
source aliases. The prompt receives the counted names, filename view,
typed asset, and disabled state. Studio converts these values for its
dialog and batch output. Source lookup continues to honor the prompt's
retry or cancel result.

Studio now uses typed tags for cached tag lists, background and camera
children, and font lookups. Failed child lookups leave the result alone.
Embedded children retain their cache, and the native fetch callback keeps
the asset identity supplied by the requester.

Studio's movie, scene, actor, browser, and Listener services now pass typed
sound tags to the shared resource loader. Embedded sounds keep their owning
cache, mounted sounds resolve by source ID, and the authored sound edit
traces match their previous bytes.

Studio's sound importer now reads C89 filename values and counted titles.
C89 selects MIDI or WAVE, derives the default archive title from the file
leaf, and writes the counted title using the original encoding. The native
WAVE provider opens the same path. The movie import transaction retains its
preparation, adoption, save, and cleanup behavior.

Studio's Listener and sound browsers now receive counted names from C89.
The Listener displays the first valid cue's stored name, including an
empty label. Browsers read archive names for stored entries and use the
selected file's leaf for a new import. Unnamed archive entries keep the
prior skip behavior.

Studio's Listener now owns ordered C89 cue lists. Actor queries resolve
embedded tags in the owned list, and scene queries retain tags before
releasing the temporary sound packet. Duplicates remain in authored order
and the list keeps each embedded cache alive through repeated auditions.

Studio's scene sound packet services now supply the native allocator and
cache reference table to C89. C allocates, copies and disposes packets for
loading, playback, editing, undo, and saving. The wire format and the
transfer of embedded references into live rows stay the same.

Studio's scene event playback, edit audition, and background MIDI now
use a C89 queue binding. C resolves embedded scene cue slots, constructs
queue requests, and releases fetched sounds after the queue retains its
own references. Restore-time playback retains its temporary tag
references separately from the installed frame row.

Scene sound dispatch now follows C89 track indices for frame playback
and rewind. C reacquires the row after allocation, tag resolution and
resource lookup. MIDI snapshots own independent references, while tag
rebinding updates the live row.

Studio scene sounds now use the C89 resource catalogue directly for
frame playback, background MIDI and edit audition. Embedded tags use
their movie cache, and external tags keep the local-only source policy.
Studio supplies the native sound reader and source discovery services.

Studio actor playback and movie sound editing now use the same typed
C89 sound lookup. C builds actor queue requests, assigns motion priority
and reads authored sound defaults. Marcus animation drafts read the
same style, volume and silence fields through their archive graph.

Actor playback and Listener queries now call the C89 movie resolver
directly. Ordinary playback transfers the resolved tag to the authored
event. Motion playback reacquires rows by index and holds a temporary
cache reference through enqueue. Listener queries own their resolved
copies independently of the actor rows.

The Listener and sound browser now fetch sound owners through the C89
catalogue. The browser uses the selected movie cache for import probes.
Both hosts preserve the distinction between a missing cue and a native
lookup failure so C can release temporary references before returning.

The sound browser now calls the C89 file import and cross-movie copy
transactions. Studio supplies the selected file, movie save scope and
UI effects. C uses the destination chunk number for the new browser
row or selection after saving.

The Recorder and Studio authoring use the same C89 file import transaction
as the browser. C closes the Recorder's temporary WAVE after importing
and selects the published cue on success. Studio authoring requests an
autosave and the working cache before importing and uses that cache to
place the cue. The old Movie file import method has been removed.

The stage Sounder, Looper and Matcher, Splot music and Studio authoring
now call one typed C89 sound placement operation. C selects the actor
or scene edit, resolves requested defaults, and normalizes the source
tag before handing the cue to the existing undo transaction. The Movie
sound placement wrappers have been removed.

The C89 close transaction scans the live archive for unused sounds
before deciding whether to save a clean named movie. C89 save-time
cleanup uses the same index scan and retains sounds shared with a scene.
The native scan, adoption and garbage-collection wrappers are gone.

The Listener captures the actor or scene when it opens and uses a single
C89 movie edit scope for cue queries, volume edits and removals. C89
applies changed rows as a batch and clears movie undo after a
successful acceptance. The native query and edit wrappers are gone.

Movie startup and scene replay now resume the cached MIDI packet
through the C89 scene event services. C computes the offset from its
authored start and queues the packet after replaying the scene's
frame events and actors. The native playback wrapper is gone.

The movie render controller now uses one guarded C89 scene runtime
binding for frame preparation, replay and advance. Each operation
borrows the scene that is open when it executes. Frame preparation
and advance publish through the scene's live movie session.

The render controller now calls the C89 movie scene switch transaction
through a guarded service scope. The transaction closes the outgoing
scene, reads and publishes the incoming scene, and seeks its first frame
before the render controller replays its cues. A failed incoming scene
read restores the outgoing scene through the same archive services.

The C89 movie startup controller now prepares the open scene directly.
It borrows the scene's selection, frame runtime and playback services
to clear selection, replay the current frame and start prerendering.
Background MIDI uses the same live scene runtime binding. The native
scene preparation wrapper is gone.

Studio now lends each actor's C89 owner, timeline and playback effects to
scene startup, seek and replay. Actor replacement and paste use the same
attached-actor seek, preserving the body check. Frame replay and hover
audition call the C89 owner sound operation through the same binding.

The C89 actor owner now applies authored rows directly during seek and
sound replay. It uses the live track, pose state and motion sounds with the
shared actor effect driver. Studio supplies material, visibility and sound
services. Native editing also calls the C89 owner operation.

The shared actor effect driver now binds typed sound services for authored
sound rows in Studio and Preview. Studio's C89 playback controller uses the
same binding for motion-matched sounds during frame display, quick backward
seek and replay. The native actor queue wrappers are gone.

Scene range expansion and playback startup now refresh lifetimes through
the C89 actor owner. A placed actor with an incomplete refresh can move
the opening frame and keeps the existing closing frame. Startup accepts
that actor and stops at an unplaced actor as before.

Scene prerender reads each live C89 actor owner's timeline and cached
visibility flag. It hides and restores the actor's body through the
renderer services. Actors with incomplete lifetime caches stay in
the live render. The host supplies the world snapshot operation.

Playback startup and stop now bind the active scene runtime and call C89
prerender directly. Startup resets captions before asking for the snapshot.
Stop restores the world and cached actors before cleaning caption views.
Studio lends the same runtime services used by seek and frame advance.

Scene prerender now captures and restores the world snapshot through the
C89 render and buffer services. Studio lends the world buffers and the
services for the requested phase. The scene runtime selects the current
frame publication for both snapshot capture and Studio's ordinary render.

C89 now resolves the open scene's frame publication and runs the world
renderer during movie playback, rendered view refresh and view drawing.
Studio lends the same world render services used for prerender capture.

C89 movie view refresh now scales and marks the world's rendered region
through the presentation services. Movie view drawing copies the working
surface through the same binding. The graphics host provides the screen
view, pixel copy and destination clip.

The C89 render alarm now runs the frame display controller directly.
Frame display calls C89 view refresh before observing the frame, updating
scrollbars, dispatching sound and presenting and recording the frame.
Studio supplies the shared view services and the native presentation hooks.

Playback opening, stop, pause and resume now call C89 view invalidation
directly. Opening updates the scrollbars and invalidates before presenting.
Stop refreshes before resolving the current scene again for cleanup. A
refresh failure returns through the controller with its earlier effects intact.

Synchronous stops during a user pause or authored wait now run the C89
render controller directly. It defers unrelated alarms while the user
clock is frozen and binds the first live view when it executes a render.
The authored-wait path still dispatches pending sounds after the stop.

Playback opening and rewind checks now read the live C89 scene owner
through the binding used for world rendering. Stop updates the outgoing
scene's caption and pause flags through that binding before refreshing
views. Cleanup binds the scene that is open after refresh.

The native scene-content fixture now calls C89 startup and stop directly.
Studio and the fixture bind the same live actor, caption and scene services.
The legacy Scene startup and stop methods have been removed.

Playback startup, scrolling and stop cleanup now bind the same C89 caption
runtime. Startup resets eligible captions before prerendering. Stop restores
caption view bounds after restoring the world. The C fixtures exercise the
live caption runtime, and the alternate callbacks are gone.

Scene startup now refreshes lifetimes exclusively through the C89 actor
owner. Scene range extension uses the actor owner and caption runtime
directly. Partial actor lifetimes can extend the opening frame and keep the
existing closing frame. The alternate lifetime callbacks are gone.

Studio's Listener now calls C89 scene replay through a guarded binding to
the current scene. The native replay fixtures use the same C89 operation.
The C++ frame replay, actor and caption frame-force, and opening-frame
wrappers have been removed.

Retail plays through zero-tag MIDI rows without issuing a sound request.
The shared reader and live scene track now accept these rows. Replaying an
empty MIDI packet replaces the cached packet without queuing audio. The
native scene-events fixture again matches its historical trace.

Scene replay uses the C89 actor binding when both actor and sound effects
are enabled. The controller fixtures now supply live actor owners and
motion sound rows. The alternate scene replay callback has been removed.

Scene frame seeks now use only the C89 actor and caption bindings. The
controller fixtures use live actor tracks and caption state. They check
that a seek visits actors added during traversal, keeps sound detected by
earlier actors on failure and commits the frame only after captions succeed.
The scene runtime's alternate seek callback has been removed.

Scene admission, caption membership edits, and scene chop now use the C89
actor and caption bindings for object seeks. Caption attachment, lifetime
queries and chop use the live caption runtime. The separate alternate object
seek callback and the caption adapters that depended on it have been removed.

Both scene prerender passes and playback stop now require the C89 actor and
body bindings. The runtime reads the actor's timeline and cached visibility
flag directly, and changes visibility through the shared body runtime. The
alternate actor callbacks have been removed.

Prerender capture and playback stop now use the C89 world binding exclusively.
The controller fixtures copy working RGB and depth into the background and
reload the retained background before restoring actors and captions. The
alternate snapshot hook has been removed.

The thumbnail controller binds the live scene runtime for both the opening
seek and the saved-frame restore. Both seeks keep sound and authored waits
disabled. A failed opening seek keeps the old thumbnail, while a failed
restore keeps the newly published thumbnail and the partial frame state.
The native frame-seek adapter has been removed.

Scene transition undo and redo bind the live scene runtime after switching
scenes and seek to the saved frame in C89. The controller reads the active
scene again before swapping the transition. A failed seek keeps the partial
frame state and flushes sound before clearing undo. Scene name undo still
switches without a frame seek.

Scene pause and camera undo and redo now seek to the saved frame through the
live C89 runtime after switching scenes. They bind edit services after frame
publication. Background replacement still switches without seeking. A failed
seek retains its partial frame state and flushes sound before clearing undo.

Preview now carries authored pause delays in 60 Hz ticks through its scene
records and timing snapshots. Marcus converts the delay for playback, and
the shared timing schedule uses the same tick rate for duration, waveforms
and carried sound. Saved movies and timing snapshots carry the original
integer tick count.

Scene sound undo now seeks through the live C89 scene runtime after switching
scenes. The C controller then binds the active sound editor for lookup, removal
and restoration. It flushes the seek's queued sounds before editing and plays
the resulting queue after a successful swap. A failed seek clears undo and keeps
its partial frame state.

Actor and caption membership undo now use the live C89 scene runtime for
their saved-frame seeks. Caption reconstruction seeks to its opening frame
before inserting and selecting the restored caption, then seeks back to the
saved edit frame. The controller preserves the partial frame state if that
final seek fails. A failed redo insertion still attempts to return to the edit
frame before clearing undo.

Single-actor undo for tracks, names, and 3D text and group track undo share
the C89 scene seek. Both controllers resolve the active scene after frame
publication and the initial sound flush. A failed seek clears undo with its
partial frame state. Batched renames operate directly on the movie's roll call.

Caption property and rich-text undo now seek to the saved frame through the
live C89 scene runtime before resolving the caption by roster index. An
ordinary seek failure retains its partial frame state and flushes sound before
clearing undo. Native exceptions still propagate through the undo host guard.

Actor retiming, recording advancement and edit rollback now use the live
C89 scene seek. Retiming and recording read back the live actor state after
the seek. Recording also reads back the live recording state. Rollback
restores the closing frame and refreshes the sound indicator and views
after the seek, including when it leaves a partial frame.

Studio's frame scrollbar and Theater rewind now seek through the C89 scene
runtime. The scrollbar borrows the scene whose frame range it read, and
Theater reads the opening frame after switching to the first scene. Studio's
authoring, capture and diagnostic callers also use the scene runtime binding.
The native seek method now serves the regression fixtures.

The scene sound indicator now checks the current scene event track first.
When there is no scene cue, it walks the C89 actor roster and checks the live
actor track cursors for the current frame. Studio supplies the actor owner
binding and publishes the result to the frame thumb.

The shared C89 scene runtime now owns the sound indicator query and refresh.
Scene switching refreshes after the opening seek and before invalidating the
views. Actor edit rollback restores the closing frame, flushes queued sound,
refreshes the indicator and invalidates the views and scrollbars. The movie's
scene switch no longer binds a sound editor for indicator refresh.

Single and group actor track undo now mark the movie dirty and refresh the
sound indicator through the C89 scene runtime. Single undo refreshes
immediately after a successful exchange. Group undo refreshes once after all
revisions commit and selection updates. Both refresh before recalculating the
scene range, and failed exchanges skip these effects.

Single and group track undo now bind the live actor owner and call its C89
track operations directly. Single undo evaluates a cloned revision and
restores the original track and actor frame on failure. Group undo prepares
all revisions before modifying any actor and restores the failed actor and
the applied prefix in reverse order. Studio supplies the actor services for
each group evaluation, including rollback.

Actor undo now extends the scene range directly through the C89 scene
runtime after membership, text, single-track and group-track changes.
Track undo reads the live closing frame before the exchange and restores
the saved closing frame after extending the range. It then invalidates the
views and scrollbars before playing or flushing sound. Sooner/Later undo
thaws the live actor in C89 after the sound indicator refresh and before
selection.

Actor membership undo now adds and removes actors through the bound C89
scene content services and resets the outgoing actor through the C89 actor
owner. It takes the outgoing reference before editing the roster, reads
IDs from the actor owner, and preserves the recorded name and ID changes
when insertion fails. The same actor services retain and release the saved
actors and text templates.

Single and group actor undo now resolve actors through the C89 scene roster
and select through the shared scene selection services. Group undo resolves
every actor before exchanging any tracks. Text, membership, sound and
Sooner/Later undo keep their actor-view selection rules. Ordinary track undo
sets the selected actor even without an actor view.

Actor undo now exchanges 3D text revisions directly through C89 movie
content services. Single and group name swaps use the C89 roll call and
copy the current counted name before editing the table. Track undo requires
a successful rename before swapping the track. Membership undo retains
its original failed-rename behavior, and a batch rename stops at the first
failed edit after retaining its completed changes.

Single and group actor undo now switch scenes through the C89 movie scene
controller and read the active scene from the movie's live scene state.
The C controller clears history after a failed seek and clears the frame
sound queue after the authoring-frame seek. Successful sound undo plays
the resulting cues. Other completed undo paths clear them.

Scene actor and caption membership undo now use the same C89 movie scene,
history and sound services. Actor replay seeks to the saved edit frame before
changing the roster. Caption restoration seeks to the caption's opening frame
and returns to the edit frame after selection. Failed replay clears pending
sound before clearing undo history. Successful actor replay also refreshes the
Roll Call.

Scene sound, title, transition, pause, camera and background undo now share
the C89 movie navigation, history and frame-sound services. Title and background
changes switch scenes without seeking. Transition, pause, camera and sound
history seek to the edit frame. Sound history clears pending seek cues before
restoring the packet, plays the resulting queue on success, and preserves
history if an empty record has no matching cue to swap.

Caption type, size, lifetime, background color and rich-text undo now use
the shared C89 movie services. Replay seeks to the saved edit frame, then
looks up the caption in the active scene's roster. A wrapped rich-text edit
uses the restored caption as its document and preserves movie history when
it returns ordinary failure. Rich-text history disposal clears the caption's
local history while the saved scene is open and releases the wrapped record.

Scene insertion, removal and chop undo now use the shared C89 movie binding.
Background creation and insertion redo use the same scene editor. Removal
undo opens the saved snapshot in its original slot. Chop captures and rewrites
its private snapshot through the C writer and restores the saved frame after
replacing the scene. Failed replay clears queued sound and undo history in the
original order.

Actor undo and scene membership replay now use the movie's scoped scene
services. Actor replay retains the binding through navigation and mutation.
The replay resolves actors from the scene published by the seek. Switch and
seek failures retain their original cue and history effects.

Route and full-actor clipboard paste now use the movie's scoped scene services.
The route transaction stays on the originally selected actor. Full paste uses
the scoped working save for local text templates and the same scene binding
for placement and removal if the Roll Call rename fails.

Caption insertion, visible-index selection, removal and hiding now use the
movie's scoped scene services. A cut at the caption's first frame uses the
bound scene's membership undo. A later cut records the previous lifetime.
The caption tools and clipboard bind the scene that owns the edit.

Material import and 3D text insertion and replacement now use the working-save
provider from the movie's scoped scene services. The controller writes through
the captured archive and opens the result against the active resources. 3D text
undo reorders the actor through the same scene binding used for replay.

Actor insertion, Roll Call choice, primary selection, staging and removal now
use the movie's scoped scene services. The same membership operations handle
3D text insertion and removal when its text is cleared. Existing placement and
undo ordering continues through the C89 scene roster and actor owner.

Selected-actor transforms, retiming, costume and sound placement use the
movie's scoped scene binding. Retiming reads the bound scene's frame when
the edit begins. Single-actor drags use the selection already bound for the
gesture. The Listener queries and applies level changes to the scene and
actor captured when it opened.

Movie-level camera, pause, transition and background sound placement now bind
the active scene through the same scope. The scene provides the edit services
and background audio effects. The duplicate movie scene state and edit
callbacks have been removed.

Studio background insertion and replacement use the shared movie edit scope.
Scene Sorter composition also borrows a scene scope for descriptor collection,
application and imported actor remapping. The open scene's C89 owner supplies
its transition. The scope supplies the working archive, scene lifetime and
movie notifications.

Standalone blank scene creation, scene switching and removal, positioning,
closing, and rewind now use the shared movie scene dispatch. Playback startup
borrows the scope from the render host, and scene changes during playback
use the same switch command as Studio navigation.

Movie open and disposal now use the same scene scope and working save.
Failed open enters a fresh scope for cleanup and ends the long operation
after releasing the partial document. Disposal releases the working
archive before stopping playback and closing the scene.

Studio save, autosave, flush, filename lookup and Save Copy now use the
same working-save scope. Sound imports also borrow that provider. Save
Copy retains the original destination for the next normal Save.

Native save staging and container filename handling now use a C provider.
Each stage owns its filename and private directory. A VMM's working path
stays available while autosave stages a retry next to that path.

Studio and Marcus now share native C89 VMM admission and working-copy
preparation. The native opener validates the directory on one file handle,
and the workspace can retain previously extracted packages when staging the
inner movie. Both native services link through a C-only target.

Native C now owns retained VMM input handles. The dependency list and
inner movie each retain the original source, and an opened range carries
its own reference. Inspection, extraction and republishing can keep
reading the original bytes after the source path is replaced.

C89 publication now opens and releases the selected native archive ranges
directly. It also inspects VXP contents for storyboard replacement, keeps
authored dependency order, and opens every selected input before creating
the output. The host supplies canonical path checks and presents errors.

Studio and Marcus now write ordinary VMMs inside the native atomic save
transaction. Path checks compare inputs with the final destination
before any replacement.

Marcus now creates and saves storyboard render archives in C89. The
native workspaces stay alive through the preview and journal file
leases. The native save transaction borrows those archives, rekeys their
chunks against the existing portable archives, and retargets the private
movie before writing the replacement VXP and publishing the bundle.
The host supplies random words for the package and chunk identities.

Marcus uses the same C89 workspace owner to reserve and copy movie and
edit files, stage ZIP movies and posters, and prepare preview, recording,
and timing files. Edited copies keep the original content and font
leases through undo, asynchronous preview and save.

Marcus actor, caption, sound, clipboard, and storyboard drafts now
retain their native workspaces and UTF-8 paths in the C89 file lease.
The journal, live source registry, preview and timing workers, and
movie save use the same retained files. Generated dependency bindings
for pasted actors live in the lease that owns the generated archive.

The native base movie lease now supplies the selected path, content
origin and bundled fonts. A separate retained content lease supplies
the resolved inner archive. C89 binds the paths for live snapshots,
frame preview and timing and writes preview drafts by UTF-8 path.

The C89 movie-open transaction now probes plain and bundled inputs,
owns their retained dependencies and workspaces, and supplies the
resolved archive for preview. An edited inner movie mounts the
original VMM's packages and opens the edited archive. Failed bundle
admission releases its staging, and a worker can keep the extracted
movie and packages alive after document replacement.

The C89 admission step reads declared source archives directly from the
mounted VFS in authored source order. Open and reload use the same
Preview archive installer as retail content and generated drafts. C89
retains generated source leases and invalidates timing and waveform caches
after a successful mount adds content.

The C89 movie input owns the ZIP catalogue, entry selection, prepared
movie and bundled fonts. Browser workers, direct open, Preview and
publication use its native file leases. A catalogue can reuse a live
extraction by entry slot. Listing, cancellation and an expired selection
leave no private files behind. A browser open result retains its verified
selection until the player takes it.

C89 now prepares Marcus's retail and stock mounts before movie admission.
It detects the media layout, reads the Studio preference snapshot, and
chooses managed or loose directories in the existing order. Studio and
Marcus share the C89 directory transaction for `.3cn` and `.3th` files.
The filesystem and managed manifest readers supply directory entries and
installation status to the transaction.

The shared C89 movie package resolver now owns default and authored
selections for Studio and Marcus. It builds default selections in catalogue
order. If an archive cannot be retained or the VFS mount fails, it releases
the new archives and restores the movie's existing dependency list. The
installed catalogue and archive extraction still use host callbacks.

The retained VMM package reader now validates an embedded VXP once for
dependency matching and keeps the same ZIP open for private extraction.
The C89 movie workspace owns the extracted files by authored slot and
rolls back a partial package while keeping previously staged content.
Studio uses the same native reader for dependency matching and persists new
installations through its pack store.

The C89 selection now streams each installation's member rows directly
into the VFS transaction. The VFS owns the staged entries, mount precedence,
casing checks, disk budget and rollback snapshot. Studio and Marcus supply
the host paths and file checks without assembling intermediate mount lists.

The C89 package state now commits the VFS transaction for Studio startup,
movie open and package edits. Marcus's defaults resolver runs the same
transaction after retaining all selected archives. Failed activation keeps
the existing mounts and reports the native VFS error. The host supplies
package paths, sizes and Studio's filename validation.

Studio's native movie document now owns the external library declarations.
C89 collects available stock libraries in canonical order, then appends
the authored external declarations. VMM save planning reads the counted
native rows directly, preserving base-first order and the first spelling
of repeated names. Studio also hands the working movie workspace directly to
the native document.

Studio's native document now runs the active-package VMM save transaction.
It builds the ordered dependency plan, retains only the selected archives,
calls the atomic publisher and releases the plan. It marks the document
bundled only after publication succeeds. The host binds the legacy movie
filenames to UTF-8 and presents diagnostics.

The native file services now check the VMM destination against the movie
and selected archives for Studio and Marcus. They compare filesystem file
identities as well as input pathnames, including a retained file that has
been renamed while its old pathname was reused. The writer rejects an alias
before publication.

Studio and Marcus now share retained VMM admission and working movie setup.
Studio resolves its writable catalogue before staging the working movie.
Marcus prepares the movie before mounting private packages and can reuse an
edited archive with its original VMM's declarations. Admission publishes the
workspace and dependency list together and releases both on failure.

The installed VXP store now publishes an ordered C89 identity snapshot from
the same SQLite read as its UI catalogue. Dependency matching walks the
native display and short names. Default selection reads the same enable
flags and asks the host to open only the selected IDs. Imports and repairs
refresh the rows without changing the snapshot's address during resolution.

The native VXP file catalogue now owns the archive and member records.
It reuses verified fingerprints when file size and the saved timestamp
still match, and checks the timestamp again after hashing. A failed check
leaves the previous fingerprints intact. Studio and Marcus mount from the
verified native records, and privately extracted VMM packages use the same
member representation. Native file reads produce the hashes.

The C89 VXP database now owns schema checks, atomic migration, ordered
catalogue reads, install and repair writes, enable changes, and fingerprint
updates. It opens existing SQLite stores in place and supplies identities
and member records from one read transaction. The host reads legacy JSON,
binds paths and timestamps, and projects rows into the package manager.

The C89 installer now validates the input, copies its retained range to a
private stage in the store, checks the extracted chunk graphs and
fingerprints, and writes the compatible manifest. It publishes the
complete directory before committing the catalogue row. A retry can
verify and adopt an existing directory after an interrupted install.
Failed staging removes the files it created.

Native installed-package inspection now serves interrupted installs,
legacy catalogue import, and repair. It derives member records from the
installed archive and manifest. Legacy import keeps readable package
labels when a manifest fails. Repair verifies the full package before
publishing replacement records and preserves the current enable flag
and catalogue position.

C89 now resolves ordinary installed packages and repairs through the
same verification path. Native file services observe file size and
timestamp, hash the observed handle when required, and check the leaf
again afterward. The store writes new fingerprints only after the
whole package verifies. Windows keeps the existing FILETIME text.
Other POSIX clock encodings trigger verification before the native
timestamp is saved.

C89 now reads the legacy catalogue and content manifests using the
JSON support in the bundled SQLite build. Migration keeps the legacy
catalogue order and participates in the initial store transaction.
Recovery and repair look up decoded manifest keys and verify their
fingerprints. The application binding supplies the canonical store
path, projects rows into the package manager and reports errors.

Studio's C89 document state now contains its movie data, active scene
and save state. C89 tracks edits pending autosave separately from changes
in the working archive that have yet to reach a named save. The native
close path reads both flags before deciding whether to check for unused
sounds or ask the host to close a dirty movie.

Studio's scene and movie edit services now borrow the same native save
state. Scene insertion, removal, composition and scene undo and redo
mark it directly in C89, as do movie-level actor, camera, pause,
transition and 3D Words edits. The host still handles view and roll-call
notifications.

Studio scene owners now carry the document's save state through attachment
and rebinding. Native scene membership, frame extension and chop, sound
and property edits, caption bounds and visibility, and actor track replay
mark it at their existing publication points. Thumbnail refresh reads
both native dirty flags.

Studio actor event, route, recording, transform, sound and costume edits
now publish through the C89 scene owner. Actor copy/paste marks the
receiving scene, and actor cuts mark the movie's native save state.
Sound-level batches and staged 3D Words costumes defer the mark until
the batch is accepted. The native edits keep their original publication
points, including earlier changes retained after some failures.

Studio's C89 actor-group tag commands mark the attached scene owner after
history handling. The movie-view easel acceptance path marks the document
and clears undo within the existing edit scope before notifying the view.
The legacy scene dirty method and the view press callbacks have been removed.

Studio now applies package selections through the attached C89 document save
state. C89 commits the selection, invalidates the content source, marks the
movie for autosave and refreshes the browser in that order. Studio's test
driver authoring commands publish save, render and view updates through C89.
Transform batches defer the final redraw while preserving completed edits.

Studio and the Archive reader used by Marcus now bind retained movie sessions
through the same C89 transaction. A changed root or graph is staged and the
prior session stays live until the candidate passes admission. Studio's actor
roll call and Marcus's scene directory and actor limits are checked before
publication. Both callers clear the retained session before its backing graph.

VMM admission now hands the working archive to Studio's package document
and Marcus's file lease through the same C89 owner. Failed admission keeps
the previous workspace and dependencies. A successful replacement releases
them after publication, with Marcus retaining the workspace while a worker
still holds its archive lease. Both hosts keep their content setup policies.

Studio's native session now takes the document's working-cache reference
after admission. Archive readers retain their opened backing through the
same C89 ownership contract. Live readers hold the working cache, while
stored readers hold the physical file with its validated index. Replacing
a session keeps its prior backing until the candidate is ready.

Studio now retains the admitted working file for save preparation when it
matches the saved name. It uses name lookup for a separately retained
destination. Stored Archive readers and Studio's save state use the same
file backing contract. A live Preview reader now gets its owner from the
selected cache, with the same index and payload checks.

Studio's source-name merge and Marcus's directory use one C89 visit over
the admitted movie's source table. It locates the authored link, checks the
byte budget, and visits the stored rows. Archive retains its source fallback
and diagnostics. Studio's open and save tag scan borrows the admitted graph
and resolves the current movie root. New documents can scan their working
cache before a session is attached.

Studio's C89 document open installs source names from the admitted session
after binding the working file and before caching asset tags. The host
supplies native text conversion and the invalid-ID diagnostic. Studio's
initial scene count uses one live graph view and stops at the first missing
or broken slot. The exact-slot lookup and Archive's authored-order walk
resolve their targets through the same C89 link reader.

Studio scene loading and Marcus Preview now use the same C89 track visitor
for scene preparation. It owns each decoded start or frame group during
the visit, resolves actor and caption links through the scene reader,
and releases the group after a successful or rejected visit. Studio reads
the frame track first when loading its writable scene. Preview reads the
start track first to prepare its background and actors for the entry seek.

Studio and Marcus Preview now share the C89 handoff from prepared scene
tracks to the opening frame. C runs scene preparation, publishes the
seekable state, then seeks once to the first frame supplied by that state.
Virtual Preview scenes can enter their already published first frame.
The result distinguishes a preparation failure from a failed seek. Studio
uses it when restoring the prior scene, and Preview keeps its staged
publication and dependency diagnostics.

The C89 scene event runtime now fetches Studio's authored background through
its resource tag and defaults an unset movie transition to cut after camera
zero succeeds. Preview uses the same tag access policy to choose the live
movie cache or an ordered registered source for the background graph.
Studio supplies its source manager and BRender bindings. Preview supplies
its mounted sources and keeps its graph diagnostics and staged publication.

Studio and rendered Preview now open an actor's PATH and GGAE through one
C89 track loader. It adopts the route before the events and leaves the
completed prefix with the actor on failure. Preview reads the graph directly
through the C89 loader. Its renderer supplies template, body and pose services.
Studio and Preview also share the stored caption header and authored rich-text
link reader. Studio materializes a writable text document and Preview reads its
presentation source from the linked chunk.

The C89 scene dispatcher attaches Studio's live actor for startup and
replacement. It records the owning scene before creating the body, then
binds that body to the world before seeking. A failed startup attachment
removes the new live list entry and preserves the native actor's scene binding. Native
Studio and Preview actor evaluation now read rest angles and the template
orientation mode through one routine. Both caption presentations use the
same keep, show, or hide decision for the frame being evaluated.

The shared C89 seek driver now runs Studio's fallible caption preparation
after actor evaluation and before prerender. Preview observes the committed
frame through the same driver after camera validation and frame publication.
A failed camera or range edit can seek back to its previous actor pose
without advancing the caption stack. The native driver propagates the
original edit failure to the caller.

The native range recovery driver restores the old authored state before
replaying the old frame. Marcus range extension and Preview camera and
range edits use it to decide whether to seek or abandon the view. Preview
restores the camera rows and any staged actor replacement before replay,
and preserves its original rejection status. Studio camera edits now look
up the previous cue through the same event reader as Preview, with the
Studio event cursor selecting the applied prefix and undo values.

Marcus and Preview prepare the camera journal row through the C89 session.
The session validates the index against the live camera count and maps the
first authored frame to the opening cue. Each caller supplies the scene
identity from its own journal. Marcus uses the C89 session to stage a range
journal and its prospective sound schedule together before applying the
new bounds and capturing a frame.

The C89 session now applies Marcus range extensions to the attached
camera track and seeks the new boundary using the file-scene services.
It restores the previous bounds and frame when capture or evaluation
fails. After a successful capture it resets playback and publishes the
staged edit. Marcus supplies its undo, sound sheet, and object capture.

Marcus undo now restores the saved range and camera journal together
through the C89 session's scene view. Preview's archive history uses
the same journal projection. The session replays the attached frame
within the restored bounds and recovers the previous view if evaluation
fails. The undo transaction still installs the sound state and seeks the
saved playhead in their existing order.

Marcus frame and time navigation and the final undo seek now use the
same C89 session operation. It cancels temporary previews, validates the
selected frame, evaluates the live scene, resets playback, and captures
the object rows. A failed capture leaves the committed frame and reset
playback available to the caller.

The C89 session now selects Marcus scenes from the effective document
order during open, navigation, undo, and automatic playback. It
publishes the index after admitting the opening frame, capturing object
rows, and preparing sounds. Automatic transitions retain inspection
framing and cut one-shot audio before clearing the outgoing view.
Preview and Marcus publish the selection and playback cursor through
the same session routine.

Studio and Preview now use the same C89 scene-admission recovery
sequence. It attempts the prior scene once after a rejected admission
and returns the original failure. Studio retains its opening-frame
reopen and failure notification rules. Preview's session now applies
order edits, reopens the previous scene from the installed journal on
failure, and republishes its selection after restoring the saved frame.

Studio and Preview now use the same C89 scene and playhead restoration
sequence after a failed scene-list edit. Studio restores the prior frame
when admission or an archive update fails. Preview reopens from the
installed journal and publishes the saved index after the seek succeeds.
Both use their existing undo failure handling.

Studio's position command, Studio undo navigation, and Marcus cursor
seeks now use one C89 sequence to select, evaluate and publish a frame.
Studio keeps its final command redraw and can select without seeking
during undo. Marcus resets playback and captures the object rows after
evaluation. Scene-list rollback uses the same sequence. Studio's batch
seek now calls the application position command.

Studio's alarm-driven scene change and Marcus's polled playback now use
one C89 admission sequence. It prepares the outgoing scene once, admits
the new scene, and commits successful entry. Studio can reopen the prior
scene after a failed admission and retains the original error. Marcus
publishes the selection after preparing the objects and sounds. Preview's
archive playback also uses the shared sequence.

Studio and Marcus now share the C89 ordering for an incoming frame's
playback effects. Scene events run before actor sounds. Completion runs
only after both succeed. Studio replays its authored pause notifications
with the scene events and starts background sound at completion. Preview
applies the authored wait after queuing the scene and actor sounds.

Studio and Preview select sounds and pauses for the target frame through
one C89 event scan. Studio still applies state changes while traversing
earlier rows, including cameras and retained MIDI, and advances its
cursor only after a row succeeds. Preview uses the same rule for its cue
and wait tracks. Mid-scene playback can start on an authored cue or seek
past it without replaying the skipped sound or arming its wait.

Studio's rewind path and Preview's frame-level resume use one C89 lookup
for a prior authored row. Studio uses its ordered scene sound track and
keeps the cached MIDI packet when the row contains a sampled cue, as
retail does. Preview's frame-level lookup selects the latest MIDI frame.
Studio's packet playback and Preview's cue and schedule resume apply an
offset to the queue head and start queued successors at zero.

Studio's sound packets and Preview's playback and timing readers share
the C89 embedded sound lookup. Preview keys timing by the cue's originating
scene, so a carried clip keeps its source even when the destination scene
uses the same child slot. Preview still checks movie roots when a scene
link is missing. Studio requires the scene link.

Marcus's C89 timing worker now owns its UTF-8 paths, mounted sources,
file leases, journal versions and expected scene ranges through cancellation
or completion. The player calls the worker directly. The helper and
standalone timing command write their snapshots through the same C code.

Marcus uses the native C89 UTF-8 path and staging services for movie copies,
ZIP and VMM input, and preview jobs. Workspaces retain absolute paths for
cleanup. Movie input resolves the path, content origin, and font directory
before publishing a lease. The C++ movie input implementation is removed.

Studio and Marcus share C89 VXP mount enumeration, normalized UTF-8 member
paths, and wide file-size reads. The shared mount policy keeps catalogue
order and checks the portable-content budget before publishing a mount.
Studio still validates that a path fits the legacy engine's filename format.

The C89 VMM workspace owns the private VXP member catalogue and its directory.
It publishes the sorted catalogue after all member files close successfully.
If extraction fails, it releases the partial catalogue and the failed slot's
files while preserving previously staged packages.

The C89 dependency resolver now owns each parsed embedded VXP through
identity matching, selection, and staging. It closes the package before
moving to the next declaration, including when the name differs, staging
fails, or the host rejects the selection. Both applications use the same
native reader, and the private workspace owns the staged files after the
parsed package closes.

The C89 private resolver checks stock libraries, stages embedded packages,
and sends selected member catalogues directly to the shared mount policy.
It keeps authored precedence when installed and embedded packages mix. A
failed dependency or mount restores the workspace to its earlier set of
files and preserves the previous VFS mounts. Marcus supplies its installed
catalogue and user-facing diagnostics through the boundary.

Marcus uses a C89 owner for the installed SQLite catalogue, ordered identity
snapshot, and resolved member views. Bundled and default content use the
same resolver and verify the selected packages. A legacy or repaired entry
keeps its catalogue order and enabled flag. Repair refreshes the snapshot
at the same address. Each resolved view owns its directory and file rows
independently of that snapshot.

Studio uses the same C89 installed catalogue owner as Marcus. Its imports,
enable changes, and verification use the native SQLite connection and
retained identity snapshot. Studio builds its listing from the same read
transaction and publishes it after the C89 refresh succeeds. A failed view
refresh preserves the preceding snapshot, and retry can publish a write
that was already committed. Resolved member rows transfer to Studio's view.

Studio's active movie selection now owns native installed member views.
Each view retains the verified file rows, archive path, and package identity
through catalogue refresh and close. Studio and Marcus read installed
mounts from the same C89 view. Studio still checks its legacy filename
representation before measuring a mount. Studio's VMM planner borrows the
archive paths from the active views and retains only the winning archives
in authored order for publication.

The C89 writable VMM resolver now owns pending packages and the ordered
selection through import and verification. It checks all declared stock
libraries before opening the catalogue. It retains the first matching name
and discards a partial selection and its external declarations on failure.
Completed imports remain installed. Studio supplies stock availability,
catalogue display rows, and diagnostics.

Studio and Marcus use one C89 selector for enabled default packages. Studio
also resolves explicit package changes through the native catalogue. The
engine resolves each requested ID before publishing the mounted selection,
and passes mount validation a separate host context. Studio supplies path
validation, display rows, and movie notifications.

Marcus's private VMM resolver now reads installed identities and verifies
selected member views directly from the native catalogue. C89 owns those
views until the VFS has copied their paths. The host supplies the lazy
catalogue open and formats the diagnostic. A failed installed verification
releases newly staged packages and preserves the previous mounts.

Studio now computes stock-library availability in C89 from the configured
source IDs and published product rows. VMM open checks authored libraries
against that snapshot and save emits the available expansions in library
order. Studio supplies the product rows and translates errors.

Studio now uses C89 to find mounted archives by source ID. Source 6 uses
the portable mount directly. Other IDs use the last published product
with the exact decimal spelling. The C VFS selects one archive in virtual
filename order and lends its path to Studio for legacy filename conversion.

Studio now constructs its published product list in C89. The merge keeps
unrelated legacy rows in order, replaces stock rows with eligible expansion
entries and adds base and portable fallbacks when required. C89 checks
duplicate expansion IDs and reserved source 6 before publishing any rows.
Retained titles and IDs keep their original native character units.

Studio publishes its startup source catalogue from the product rows through
C89. The native path parses the legacy source IDs, supplies the all-invalid
retail fallback and merges the first name for each ID into the live
catalogue. It checks the requested directory first, then probes all valid
product rows in order, including duplicate IDs. Studio supplies the native
product input, filesystem probes and diagnostics.

Studio now uses the shared C89 filename services to probe product
directories, the retail startup marker and the product chunk file. It
keeps the first existing directory and tries the long and short chunk
names there. The host supplies the missing-directory prompt and opens the
selected resource file.

Studio's Microsoft Kids content-root search now runs in C89. It checks
explicit ISO and configured roots first, then looks for a loose tree
from the working directory and executable before trying automatic ISO
discovery. Installed roots retain their existing priority, including
the first incomplete candidate as a fallback for diagnostics. The
Studio host supplies media paths and renders the resulting errors.

Studio's automatic ISO selection now runs in C89. It checks the
executable directory before the working directory, matches the extension
case-insensitively, and rejects multiple regular images in the same
directory. Studio supplies directory entries and native file status.

Studio's ISO cache now decodes ISO 9660 volume descriptors and directory
records in C89. It checks both byte orders, bounds file extents with
two-word offsets, skips sector padding and directory aliases, and
validates names after removing the supported version suffix. Studio
supplies the file stream and translates decoder results to its existing
diagnostics.

The retail ISO cache also plans its output in C89. One planner selects
product assets, sample movies, fonts and support files for Studio and
Marcus, verifies the required files, and merges supplemental files in
case-insensitive path order. It preserves the two product filename modes
and computes the existing v1 cache key and completion manifest. The
host provides the canonical source path and file metadata.

The retail ISO cache now validates and publishes generations in C89.
One path checks the completion manifest and asset sizes, reserves a
private directory, and writes the completion marker after the assets
before publishing the directory.
It retries sharing failures, reuses a complete concurrent publication,
and keeps incomplete destinations when choosing another name. Studio
and Marcus supply the physical reads, writes, and rename services.

C89 now admits ISO directory records and resolves requested expansion
members. It keeps disc order for cache planning and indexes names for
case-insensitive lookup. It rejects duplicate names and oversized
directories before publishing them. Expansion reads use the same index
to validate the requested leaf name and enforce the member size limit.
The host supplies positional reads and returns bytes under the caller's
original filename spelling.

The shared Nickelodeon importer now uses the C89 reconstruction
catalogue to select the eleven expansion inputs and the base-game
archive. C89 checks the exact manifest key set and verifies all twelve
SHA-256 digests before conversion starts. Studio and Marcus supply
the ISO bytes and decoded JSON strings and keep the existing mismatch
diagnostic.

The Nickelodeon importer now admits image fixup manifests in C89. It
checks the header, image identities, digests, residual modes and byte
budgets, and verifies the expected ZIP member set before reconstruction.
The plan retains the admitted image rows for both conversion passes.
The host supplies parsed JSON fields and ZIP member access.

The Nickelodeon importer now applies its fixup plan in C89. It checks
predictor and residual digests before editing, applies XOR or modular
addition over the shared byte range, and uses the residual tail when
the predictor needs zero padding. It verifies the corrected image before
staging it and checks each saved image after reopening the archives.

C89 now sequences the Nickelodeon staged import. It streams canonical
non-image state into SHA-256 before and after applying corrections,
checks each image set, verifies the reopened images, and publishes the
verified archives in catalogue order. The host supplies the private
workspace, path access and archive services.

Nickelodeon image fixup packages now use the shared C89 ZIP reader. C89
indexes member names, rejects duplicates, directories and encrypted
entries, and checks the declared length and CRC before returning each
member to the importer. Studio and Marcus supply the archive bytes and
destination buffers.

The image fixup manifest now decodes in C89 using the JSON validation
shared with VXP. C89 checks the header, verifies the disc inputs and
admits the image rows in that order. It compares counted UTF-8 keys and
values, applies the last value for repeated keys, and distinguishes
integer image sizes from real and Boolean values. The host supplies the
ZIP member and source bytes and reports the typed admission errors.

Managed expansion `pack.json` admission and owned-file checks now run in
C89. The reader admits the exact pack filename set, keeps manifest order,
and decodes unsigned sizes without rounding. Inspection checks size and
optionally the digest. Publication requires the staged digest. Removal
skips missing files, retains changed and non-regular files, and retires
the manifest after processing the owned records. Studio and Marcus bind
the same file services.

Managed expansion staging now runs in C89. It folds source names for
lookup, rejects ambiguity, and checks each source before reserving a
generation. It copies and validates archives in catalogue order and emits
the ownership manifest only after collecting the staged sizes and digests.
Failure cleanup removes the attempted files and the private directory.
Studio and Marcus supply the native file services and use the existing
verification before generation publication.

Managed expansion preferences now read and write compact JSON in C89.
The codec supplies stock keys and defaults, applies the settings size
limit, and retains the legacy source-ID conversions. The store uses the
same C89 generation format for settings, pending paths and installed
paths. The host supplies entropy, settings I/O and error reporting.

Studio's managed pack edit commit and startup removal now run through
the C89 coordinator. Commit publishes pending stages in stock order,
saves preferences, and then retires the stage records. A failed commit
keeps the records for retry or discard. Startup disables a queued
generation before removal, retains incomplete removals, and saves
completed removals after inspecting the packs. Studio supplies storage,
inspection and diagnostics.

The managed pack edit session now owns draft preferences, the saved
snapshot and removal undo state in C89. It records pending and published
stages, resumes a failed commit and discards staged generations on cancel.
Studio supplies native paths and file operations and displays the draft
preferences.

Studio's stock expansion source access and external archive checks now
run in C89. Access checks the short source name before the title and
honours disabled installations, pending removal and managed generation
precedence. External discovery chooses the title directory first and
checks its immediate regular files against the expected archive names
case-insensitively. Studio supplies native directory access and paths.

Studio's first-run legacy stock expansion source IDs now import in C89.
The startup coordinator borrows product rows in catalogue order before
inspecting packs and saving initial preferences. The last recognized row
with a complete positive decimal ID wins for each pack. Studio supplies
the native product catalogue and publishes the resulting preferences.

POSIX `products.tsv` now decodes in C89. The reader enforces the file and
field limits, recognizes blank lines and comments, and visits the byte
fields in file order. Studio stages those rows and publishes the catalogue
after parsing succeeds. Native file access retains its missing-file and I/O
results.

Windows product catalogue enumeration and admission now run in C89. The
reader preserves registry order, checks the value type and native length,
and lends counted names and bounded titles to Studio. The Windows adapter
supplies registry calls and reports native errors. Studio publishes the
catalogue after enumeration succeeds.

Studio now uses C89 to validate configured content roots from the native
environment, the POSIX catalogue reader and ISO bootstrap. The validator
keeps the platform's absolute path rules, the 255-unit limit and the empty
override used by discovery. Native source discovery opens and verifies the
selected tree.

Studio now chooses ISO inputs in C89. The request check and the media
loader use the same selector. A command-line path takes precedence over
the environment, and an empty environment value permits automatic discovery
when source discovery reaches that stage. Studio converts the selected path
to native form and supplies directory and media services.

Studio now runs ISO bootstrap through C89. It chooses the cache override
or platform preference directory, prepares the cache, validates its content
root, and configures bundled soundfont and font paths when the corresponding
environment values are unset or empty. It publishes ISO status after those steps
succeed. Studio supplies path conversion, filesystem access and diagnostics.

C89 now builds the ISO image-to-cache plan from the decoded root record.
It reads the selected directories in disc order, checks required retail
files after traversal, and returns the first directory or plan error.
The completed plan is published after all checks succeed. Studio supplies
bounded file reads, cache metadata and diagnostics.

C89 now walks the requested expansion ISO members. It reads the root and
selected folder, resolves and reads each member in request order, and
reports the first failure and its request index. Studio supplies file
reads and byte buffers keyed by the caller's original spelling.

C89 drives the stock expansion ISO import. Nickelodeon reads the eleven
expansion members before the base archive. It opens the fixup ZIP, admits
the manifest and opens the workspace in that order. C89 invokes
reconstruction and closes the workspace before releasing the plan and ZIP.
Doraemon writes its eight archives in filename order and uses the same
catalogue for managed-pack validation. Studio supplies native filesystem
operations and reports importer diagnostics.

C89 now sequences managed ISO staging. It reserves the import directory,
imports the stock archives, stages them through the existing folder path,
and removes the known temporary files in catalogue order. It preserves the
first failure during cleanup and rolls back a completed folder stage if
retiring the import directory fails. Studio supplies native paths and file
operations.

C89 now owns the stock expansion definitions used by Studio and Marcus.
The catalogue supplies product labels and folder aliases, managed keys and
source IDs, and ordered archive names. Source admission uses the same aliases.
Both ISO importers use the catalogue's output names and retain Nickelodeon's
archive indices in image fixups.

C89 now selects Marcus's media inputs, checks the Nickelodeon options and
computes the existing cache key from the resolved expansion identities. It
prepares the base first, then Nickelodeon, Doraemon and Frankie when present.
Marcus supplies native path probes, file metadata, cache preparation and
publication of the final content paths.

C89 now validates and publishes each Marcus media pack. It counts
nonempty regular archives case-insensitively through the host comparator,
requires exactly one match per archive, and owns private staging and
publication retries. A complete pack from another publisher is reused.
Marcus supplies native enumeration, extraction, rename and cleanup.

C89 now admits and extracts Marcus community installer ZIPs through the
shared ZIP reader. It preserves the 64 MiB archive and member limits, the
case-insensitive full-name lookup, and the diagnostics for an inadmissible
member or a failed extraction. Marcus supplies the native file streams.

C89 now builds the community installer arguments from the stock catalogue
and selects 7-Zip in the existing search order. It tries another executable
only after a launch failure. Marcus supplies native path encoding and SDL
process services. SDL background waits still report exit status zero, and
the pack cache checks that the required archives were produced.

C89 now publishes Marcus's final media outputs after the marker is created.
It writes the optional resource path, the content path and the description
in order. Each output needs space for the complete UTF-8 string and its
terminator. An undersized buffer remains untouched, and earlier writes stay
in place. C89 constructs the retail product paths in UTF-8.

Marcus now uses the shared C89 native file services to read and write
community installer payloads. C89 reads the measured ZIP prefix into
owned memory and closes the source before opening the installer output.
The host retains the native file-size diagnostic. Open or read failure for
the ZIP, extraction failure and failure finalizing the output retain
separate results.

C89 now launches the community installer through SDL and waits for the
background process. A failed launch advances to the next executable. A
started process retains SDL's background wait and exit-status behavior.
The media coordinator opens its marker through the shared native append service
before publishing any output paths. An existing marker retains its bytes,
and its handle stays open until media preparation returns.

Marcus now reserves its private pack staging directories and renames
completed packs through the shared C89 directory services. A stage
gets up to 32 name attempts. The staged output keeps ordinary directory
permissions for publication. C89 retains the platform rename rules and
raw error code, validates a concurrent winner before reusing it, and
releases the private stage after the import attempt. The host still
supplies archive enumeration, diagnostics, import and recursive cleanup.

Marcus now scans expansion archives through the shared C89 native
directory reader. It admits real directories and passes only nonempty
regular entries to the case-insensitive duplicate check. A missing path
or another leaf type is a cache miss. A failed scan carries the native
error and operation back to the host for its diagnostic.

The C89 stage owner now removes the private pack tree after each import
attempt. It checks the recorded parent, admits only real stage roots,
and removes descendant links without traversing them. A locked entry
can leave a private remainder while the import still reports its
original result.

Marcus now resolves the cache parent through the shared C89 file
services when an import needs a stage. Publication checks the target
through the same services after a failed rename and a scan for a
complete pack. Existing objects block another attempt. A missing
target, including a dangling link, allows a retry. The host formats
native lookup errors with the original operation and path.

Marcus now resolves media candidates through the shared C89 native
file services. Explicit paths canonicalize directly. Implicit lookup
admits regular targets, skips missing paths and other file types, and
stops on a native error. The canonical UTF-8 paths feed the expansion
cache keys and media description. The host formats native path diagnostics.

Marcus now measures source size and modification time through the shared
C89 file services. C89 formats the cache key fields using the original
file-clock representations. The installer ZIP length also comes from the
native file services, and the host retains the lookup diagnostics.

Both applications now use the shared C89 file identity library for
the retail ISO source path, size and timestamp. Marcus expansion
preparation shares the lookup and formatting code. The retail ISO
cache retains its directory keys and manifest bytes, including the
original signed 64-bit timestamp encoding for libc++ builds.

The shared C89 native ISO owner opens and measures the image handle for
`StudioISO::Prepare` and `StudioISO::ReadFiles`. The decoder and cache
extractor use bounded positional reads through that handle, including
member offsets above 4 GiB. A failed open still checks for the path
size error before reporting that the image could not be read.

The shared C89 ISO cache writer now copies disc extents and supplemental
files and finishes the completion manifest. It preserves the buffered
binary stream, ordinary stage file permissions and the first reported
create, read, write or close failure. The native adapter still supplies
the destination paths and directory operations.

Studio and Marcus now check existing ISO cache generations through
native C89 files. The checks follow links to completion manifests,
require exact contents and EOF, and verify each recorded asset size.
Symbolic links at the generation or asset leaf prevent reuse. Windows
junctions retain their existing treatment and a native existence
error retains its path diagnostic.

ISO cache stage reservation and publication now use the native C89
directory services. Ordinary directory permissions, collision types,
generation retries and rename diagnostics are preserved. Failed stages
use the guarded tree remover under the recorded canonical parent.
The remover reports the native failure and leaves linked targets alone.

ISO cache root, asset parent and sample directory creation now use the
native C89 path service. It preserves ordinary permissions, follows
existing directory links, and returns native errors for occupied paths.

The native C89 ISO publisher now composes cache and staging paths,
supplies publication services, and returns the owned product path.
It retains the first failed operation and native diagnostic for the
host. Studio and Marcus use this C publisher for finished plans.

Studio and Marcus now call one C89 preparation entry point for source
resolution, disc admission, source identity, plan assembly and cache
publication. The host resolves the cache parent after source resolution
and formats the resulting diagnostics. A C consumer can provide an
absolute, normalized cache parent directly. Individual member reads
also own the disc handle in C89.

Marcus's C89 media coordinator calls the native ISO preparation service,
owns the returned cache root through pack installation, and publishes the
resource and content paths after opening the marker in append mode. The
C++ host supplies the preferences path and formats native ISO diagnostics.

The Marcus coordinator now constructs inferred candidates, resolves and
owns canonical media paths, and reads expansion sizes and timestamps
directly through the shared file identity API. It retains the lookup
order and supplies the same paths to hashing, ISO preparation, pack
installation and the startup description. The C++ host formats the
native lookup and metadata errors.

The C89 community installer entry point measures the UTF-8 ZIP path and
creates the private payload path. It launches through SDL after extraction
and returns distinct results for metadata, size, open, extraction, output,
and launch errors. The C++ host formats these results.

The C89 media coordinator now builds pack destinations and supplies
typed import requests to the native stage. The stage dispatches stock
ISOs to the shared C89 importer and community ZIPs through the C89
installer after reserving a private directory. Both paths share cache
admission, publication and cleanup.

The stock ISO importer shared by Studio and Marcus now checks the empty
output stage through native C89 files. It writes Doraemon archives from
the borrowed source buffers and moves reconstructed Nickelodeon archives
into place through the native rename service. The adapter formats the
reported filesystem errors.

The C89 stock importer now reserves the Nickelodeon reconstruction workspace
after admitting the fixup plan. It gives the converter an absolute UTF-8
path and removes the workspace after each attempt through the guarded stage
owner. A replaced link at the workspace or its parent is left in place.

C89 now builds the Nickelodeon workspace paths, creates each subdirectory
at its original step, and writes the buffered disc inputs and restored
images. The converter receives the same `source` directory and `base.chk`
paths. C89 publishes the ten verified archives in catalogue order and
returns the paths and native error on failure.

C89 now measures and reads the Nickelodeon fixup ZIP, owns each predictor
and mutable residual, and hashes the reopened saved images before publishing
the archives. The host formats diagnostics.

The native ISO reader now fills C89-owned disc member buffers directly for
both stock importers. Doraemon reads the complete archive set before writing.
Nickelodeon reads the expansion and base discs before opening the fixup ZIP.
On error C89 releases partial buffers and reports the disc and member.

Stock imports now call the C89 Nickelodeon reconstructor directly for
baseline conversion. The native archive binding supplies the path roles,
absolute path resolution, legacy narrow encoding and 255-byte limit, and
the narrow-label archive profile. The standalone pack tools use the same
binding and keep their existing diagnostics.

C89 streams canonical non-image state and exports decoded images for both
stock imports and the standalone Nickelodeon tools. The importer compares
state before exporting images. After every export write succeeds, it checks
the staged entry names and verifies the saved image hashes before publication.

Decoded image replacement now inventories the fixup directory in C89.
It checks every entry before touching the input archives, then consumes
matching names in archive order. The stock ISO importer links as C89
from disc reads through archive publication. Studio and the standalone
tools format the native errors.

Studio managed staging and Marcus media staging now invoke the native
stock ISO importer in C89. C lends the source paths, the failing operation
and the owned error details to a shared diagnostic adapter, then releases
the diagnostic paths. Studio retires imported archives in stock catalogue
order and Marcus reuses a complete cache before reserving a private stage.

Studio's managed ISO stage now validates the generation and reserves its
`.imports` directory through C89. Cleanup uses the canonical parent and
removes catalogue entries in order without traversing linked directories.
Unknown files survive. C reports the first error and discards the pending
generation when the import directory cannot be retired. Studio supplies
generation entropy and stages the imported archives through folder admission.

C89 now checks the logical paths for pending, installed and ISO import
generations. It validates the counted generation name, rejects symbolic
links and checks the deepest existing path against the canonical store root.
Missing destinations retain their logical paths. Studio uses the result
when staging, inspecting, publishing, discarding and removing packs.

C89 now admits folder sources before reserving a pending generation. It
removes attempted entries from its own reservation after a staging failure.
Publication verifies the pending manifest and archive digests before touching
the destination and preserves the pending generation if the destination is
occupied. Studio supplies generation entropy, archive and manifest I/O, and
diagnostics.

C89 now admits installed and pending generation paths, loads manifests in
native text mode, and checks archive sizes or digests as requested. It
removes unchanged owned files in manifest order, preserves changed and
unowned entries, and leaves the manifest available when a removal fails.
Publication uses the same manifest reader and digest checker. Studio
supplies the staged-path comparison and formats native errors.

C89 now enumerates UTF-8 source directories, checks for case-folded name
collisions, and admits the stock archives before reserving a generation.
It copies archives to canonical names, validates the compact archive index,
graph and payloads, hashes the staged files, and writes the ownership manifest
through checked native output. Studio supplies generation entropy, path
conversion and diagnostics for folder staging.

The managed ISO workflow now calls folder staging and pending retirement
directly in C89. It reports import and pending-stage errors separately.
If import cleanup fails after staging, C89 retires the pending generation
best-effort and preserves the first cleanup error. Studio supplies entropy,
path conversion and diagnostic formatting for both entry points.

C89 now owns a staged pack's store, definition, generation and pending path.
Publication and discard use this record, reject a different store, and
preserve the record on failure for retry. Publication retains the generation
for settings and cancellation. Studio's move-only binding releases metadata
after a settings commit.

The C managed edit session now owns the stage records and uses them directly
for publication and discard. It releases them after settings are saved.
A failed publish or save preserves the records for retry, and cancellation
attempts every staged discard even when one fails. Studio supplies staging
inputs, settings persistence and diagnostic formatting.

C89 startup now retires queued managed generations and inspects the remaining
packs directly in stock order. Failed removals stay queued and disabled, and
startup still inspects those packs. Studio formats diagnostics, projects the
results and saves settings after startup finishes the inspections.

C89 startup now probes external expansion directories and checks their
archive lists through the shared UTF-8 reader. Studio prefers the title
directory before the short name and displays unavailable candidates with an
incomplete archive set. Studio and Marcus use the same native file reader to
mount directory contents while retaining their respective mount precedence.

Studio now discovers and mounts the retail directory through the native C89
content adapter. The shared stock policy keeps explicit roots direct, checks
for the base archive before searching child directories, and visits retail
aliases in the filesystem's enumeration order.

Studio and Marcus now open mounted VFS files through the same native C89
input provider. Reads preserve wide offsets and return the bytes available
at EOF. An open file keeps its own handle when the mount table is released.

Marcus now probes stock paths in C89 and uses the shared native adapter for
direct retail and expansion directory mounts. Studio uses the same
transactional mount for installed pack directories. The host supplies
store access and formats filesystem diagnostics.

Marcus now decodes the counted expansion settings and inspects managed
generations directly through the shared C89 pack services. A configured
generation keeps precedence even when its manifest or files fail
inspection. The host selects the store root and formats typed settings
and filesystem errors.

Marcus, Studio stock packs, and Studio's VXP catalogue share C89 pack-root
selection. A nonempty override wins, with the default under the settings
directory. Stock callers require an absolute root. The VXP catalogue
keeps its existing path admission and resolution.

The native VXP catalogue service now admits the UTF-8 store root and
SQLite path. Marcus checks for an existing SQLite or legacy catalogue
when first needed. Studio can create the directory. Both check the SQLite
leaf for symlinks before opening it and use the same legacy migration.

Marcus's C89 catalogue owner now admits the directory on demand and
retains the open handle or the confirmed absence. Failed opens can be
retried. The C++ adapter formats diagnostics and supplies legacy
migration services.

Marcus's C89 source preparation now opens the installed catalogue on
demand, retains the default archives, and publishes their VFS mounts
and dependency rows together. It records the loaded state on the native
movie input after success. A failed open or mount leaves the source
eligible for retry.

Marcus's private VMM admission now invokes the C89 mount transaction
directly. The native resolver reaches the lazy installed catalogue only
when it needs an embedded dependency. It preserves authored order and
releases newly staged packages on failure. The host formats errors while
the authored dependency names are still available.

Studio's writable VMM admission now resolves packages and prepares the
working movie in one C89 transaction. It checks stock availability before
imports, publishes the display rows as the catalogue refreshes, and keeps
completed imports available when a later dependency fails.

Studio's writable VMM workspace is now created by the native filesystem
services under the installed catalogue. A blocked workspace leaves the
completed imports and the previous movie admission available for retry.

Studio now activates its installed defaults at startup and prepares loose
movie packages in C89. A loose movie owns the available stock declarations
for later VMM saves. A failed preparation preserves the active mounts and
does not publish a movie container.

Studio's bundled and loose movie opens now transfer package ownership in
the C89 activation transaction. The bundled path keeps the staged archive,
authored dependencies and package selection available on failure. On
success the document owns the working archive, selection and stock library
list, and the temporary authored list is released.

Studio now probes for a bundle and selects the bundled or loose open path
in C89. A recognized bundle that fails validation or activation remains an
open error. Studio supplies the legacy working filename binding, current
stock availability and diagnostics at the host boundary.

Studio now passes UTF-8 save paths to the native VMM writer. C89 resolves
the paths and supplies installed archive lookup, archive retention and
atomic publication for the package document. Studio retains the legacy
filename and extension checks and reports writer diagnostics.

Studio now passes its filename values directly to the native VMM save
adapter. C89 checks the destination type and converts both counted names
to UTF-8 before invoking the writer. The host still reports rejected formats
and filesystem errors.

Studio now passes its original and working filename values to the C89 open
operation. It converts the original name, prepares the staged filename and
publishes that name only after successful bundle activation. A missing
working filename stops a recognized bundle before package imports.

Studio now uses the native filename adapter to validate mounted package
members. Studio and Marcus measure those files through the same C89 service.
Marcus continues to use UTF-8 paths without the legacy filename length limit.
A rejected member leaves the current portable mounts available.

Studio now binds managed tag source directories and indexed archive results
through the native filename adapter. A portable source binds directly from
the active catalogue. Archive probes and failed bindings leave the caller's
filename intact, and indices keep the existing VFS order.

Studio now supplies the same published product reader to the C89 archive
lookup and stock-library scan. Bundle admission and loose-movie defaults use
the availability mask from that scan. A failed product read leaves the mask
intact.

Studio now passes counted native tag names to the C89 directory resolver.
It checks the portable aliases first, applies stock-pack access policy,
and binds the directory through the shared filename adapter. Legacy name
probing remains available for unrecognized sources and external stock packs.

Archive lookup and stock-library availability now read Studio's counted
native product rows directly. Stock checks read only IDs, and archive
lookup normalizes the title of the last matching product. Wide rows retain
the legacy low-byte comparisons.

Studio now builds one C89-owned published product snapshot after pack
inspection and mounting. Startup reads its terminated native names in
publication order. Archive lookup and stock-library checks borrow the same
rows in reverse order. The snapshot owns its fields independently of the
legacy product reader.

Both the registry and TSV adapters now return C89-owned legacy product rows.
Pack inspection borrows that snapshot, and publication builds the final
catalogue directly from it. A partial read or malformed manifest leaves the
caller's previous output intact.

The C89 POSIX adapter now opens the manifest with non-blocking file access,
checks the open handle, and reads through the 1 MiB limit with one extra
byte to detect growth. Missing manifests still permit the existing fallback,
while native errors and malformed content retain their separate outcomes.

The C89 Windows adapter now opens and enumerates the retail product key in
the 32-bit registry view. It uses the caller's ANSI or UTF-16 width, closes
the key after enumeration and forwards native failures to Studio.

The Windows and POSIX native content services now read and validate
`THREEDMM_CONTENT_ROOT`. They preserve the native character units, return
no override for unset or empty values, and distinguish invalid paths from
native read errors.

Source discovery now lends a counted native path buffer to the configured
root and ISO providers. The configured root binds directly from the native
environment reader. The ISO cache root is checked for native encoding,
absolute syntax, and length before the ISO startup callbacks publish it.

Native C89 services now enumerate and check automatic ISO candidates. Studio
passes the executable and working directories to the native adapter.

Studio now checks the syntax of ISO cache overrides with the native C89
path service. The same service joins the cache leaf to SDL's application
preference directory.

Native ISO preparation now resolves and normalizes the cache parent for
Studio and Marcus. Marcus joins its media cache directory and key in C89
after SDL supplies the preference directory.

Studio now publishes the canonical source returned by native ISO
preparation. C89 resolves bundled font and SoundFont paths from the cache
generation and checks that their targets exist. The host binds them to the
process and SDL environments.

Studio carries the selected ISO, cache directory, and prepared product path
as UTF-8. The native command-line conversion uses Windows ANSI or UTF-16
units and preserves POSIX path bytes.

The native C89 coordinator owns the selected image and cache paths
through preparation. SDL supplies the executable, working, and preference
directories. Studio formats the resulting diagnostics.

The C89 ISO coordinator prepares and owns the cache result. It validates
the counted content root and copies it to Studio after bundled asset
bindings and status publication succeed. Studio supplies supplemental
assets and binds paths in both the process and SDL environments.

The C89 coordinator transfers the prepared paths into Studio's published
ISO status after validation and asset binding. Studio's diagnostics and
expansion options read borrowed paths from that state.

Studio and Marcus link the native ISO library. The ISO cache and pack tests
link their C++ adapters from test support.

Studio assembles the bundled ISO asset table in C89. Windows reads the
embedded SoundFont resource and POSIX reads the linked data. CMake generates
byte arrays for the notices and supplies the linked SoundFont length.

The native ISO startup state retains Studio's command-line request in its
original path units and owns the published cache status. The explicit-source
check and preparation share the C89 precedence policy. Preparation converts
the command-line path when selected.

Studio's C89 ISO startup adapter supplies SDL directories and bundled
assets, binds asset paths in both environments, and exposes its native
source-root callbacks directly to Studio.

The native ISO library now formats preparation and asset errors for both
hosts. The C89 cache policy retains the historical Windows FILETIME,
libstdc++, and libc++ timestamp representations. The build selects the
POSIX profile with the configured standard library so existing caches
remain reusable.

Marcus uses a C89 SDL media adapter for directory lookup, installer callbacks,
and the first startup error. The shared native file and expansion libraries
format stock ISO and Nickelodeon reconstruction errors for both hosts. Studio
and the standalone conversion tool carry those messages through their existing
C++ interfaces.

Marcus's stock mount now owns managed root selection, preference lookup,
and error messages in C89. Studio uses the same C preference and directory
diagnostics. The Marcus executable and its preview helpers link the VXP and
VMM adapters independently of Studio's stock pack store.

Marcus now uses the C89 VXP catalogue and VMM admission host for installed
dependencies, private packages, and deferred defaults. Studio shares the
native package diagnostics and keeps its typed writable path errors at the
C++ interface. Marcus and its helpers link independently of Studio's VXP
and VMM store.

Marcus's C89 save service creates the base dependency for an untitled VMM
and captures package diagnostics while the failing ZIP member is available.
The executable and preview helpers link the native V3DMM library directly.
Headless fixtures use the C++ library to construct and inspect test bundles.

Storyboard export uses the shared native entropy service for background
chunk numbers and package identifiers. The C89 save service reports
materialization, packaging, and publication failures. Marcus passes those
messages through its player interface.

Marcus Save Copy now resolves destination paths, chooses the output format,
and protects open files through the native C89 identity check. Storyboard
export reads mounted portable archives directly from the C89 VFS when
assigning chunk numbers.

Marcus's content owner now mounts stock files, admits the selected movie,
and retains its VFS, archive leases, dependencies, and deferred VXP
catalogue in C89. The Marcus runtime links the native content library
directly.

Marcus now owns the actor clipboard and its copy and paste workspaces in
C89. Caption, 3D text, and camera reframe diagnostics come from C89. The
player uses those results to report failures through its existing interface.

Marcus compares leased movie paths in C89 during generated-source mounting
and snapshot restoration. Matching uses the stored components and
recognizes repeated native separators.

The C89 caption and sound controllers own their working archive leases.
C89 clones the scene archive journal for publication, and installed edits
retain their files through playback, save, and undo.

Marcus's C89 actor-track controllers now own the working archives and
private journals for action, route, costume, actor sound, and camera
reframe edits. The player installs the completed journals as one snapshot.

Marcus stages and releases 3D text working archives in C89 for insertion,
live editing, and isolated preview. The C controllers prepare membership
and text journal drafts for snapshot publication. The preview worker keeps
its archive lease across camera-only updates and releases it when the last
request or session releases the template.

Marcus stages and releases imported WAV and MIDI audition archives in C89.
The document source registry retains installed archives. Microphone recording,
its private WAV file, and waveform reads also run in C89 over the shared SDL
recorder and decoder. Both paths use the native working-file lease API.

The Marcus background and model preview workers use a C89 disk cache. C89
derives source keys, validates packets, publishes files atomically, and evicts
the oldest model entries above the limit. Windows retains its v1 key and
packet compatibility. POSIX uses a versioned key with native timestamps.

Marcus movie browser navigation and folder listing use C89 path and metadata
services. Windows copies ordinary entry metadata from the native scan. POSIX
reads it relative to the open directory and retains nanosecond ordering.
The browser owns path strings and ZIP member rows in C89.

The Marcus preview helper dispatches its command modes, reads streamed
requests, and writes poster, duration, frame, camera, model, and text replies
in C89. Live text loads retain the quoted UTF-8 path until handling finishes.
The existing MPR1 codec serves both one-shot replies and framed streams.

The Marcus x86 ASM renderer owns its subprocess, pipes, and snapshot lease
in C89. Both ends use the native ASM7 view and projection codecs. The host
publishes a frame after the full geometry reply arrives and can launch a
fresh worker after an exchange fails.

Both Marcus GPU renderers use C89 for BRender scan setup, texture collection,
compute tile bins, SDL GPU resources, and frame readback. The native frame
library calls the C renderer directly through its raster callbacks.

Next, move the remaining Marcus storyboard editing operations into C89,
starting with the tools that apply draft edits to the live document.

Retire each temporary backend path when both hosts use its C89
replacement and the relevant regression and format checks pass.

The migration is complete when Studio and Marcus use the same C89 engine for
their engine operations, including Studio editing/saving, the backend builds
without project-owned C++ engine dependencies, and the regression and format
gates above pass within explicitly recorded coverage. A C API or C89 frontend
alone does not meet this criterion.

---

## Follow-on: native 7gen / v3dmm compatibility

The November 2026 request adds existing `.vxp` expansion and `.vmm` movie
compatibility to the port's planned scope. See the
[Ghidra findings and implementation sequence](docs/tools/v3dmm-research.md).
Support the existing containers and resource identities natively, using the
current chunk loaders and expansion store. Preserve the hard constraints above:
ordinary `.3MM` output remains retail-compatible, and mod-dependent bundled
documents use a separate `.vmm` save path. Initial native SDL support now covers
Portable VXP installation, source-6 browsers and resources, and VMM open/save.
See [native V3DMM support](docs/tools/v3dmm.md) for usage, tests and remaining
compatibility validation.

## Project 0: rename modernization

**Status:** in flight on branch `c`. ~24 commits already; queue tracked in `plan-renames.md`.

**Why:** Improves readability and grep-ability without changing behavior. Cheap to do incrementally; warms muscle memory for the codebase.

**Done when:** No bare 4-or-5-letter Hungarian-style type names remain in `inc/` and `kauai/src/` *except* the ones explicitly deferred (PT/RC/RAT — defer until Project 3 surfaces platform-header collisions; SITOBREN classes — disabled build).

**Abandonment criteria:** None — this can be paused and resumed indefinitely. Every commit is independently revertible.

### §0a — Test infrastructure (now-doable)

Three test buckets that need no Project 1/2/3 dependency. Set these up early; they pay off immediately by giving every subsequent rename and refactor a regression net.

1. **Chomp output determinism.** Hash every `.chk` produced by `build/3dmovie/`, store the hashes in-tree (e.g. `tests/fixtures/chunk-hashes.txt`), fail CI if they change without an explicit baseline update. Turns the "byte-identical chomped chunks" criterion in `plan-renames.md` into automation. Catches accidental regressions in `chomp.exe`, `kpack`, `mkmbmp`, `chcm`, plus any rename that touches `.cht`/`.chh` files.
2. **Geometry math tests** for `PT`, `RC`, `Region` (`kauai/src/utilint.h` and `kauai/src/region.cpp`). Pure unit tests, no I/O. Tests: `RC::Union`/`Intersect`/`OffsetToOrigin`, `PT::Map`/`Transform`, `Region::Union`/`Intersect`/`Diff` against fixed input rects. **Becomes load-bearing for Project 1's sized-types audit** — these are the types most likely to be silently miscompiled under LP64.
3. **Codec round-trip** (`kauai/src/codec.cpp`, `codkauai.cpp`, `kcdc_386.c`, `kcd2_386.c`). For each codec, compress a known buffer, decompress, byte-diff. Catches silent codec regressions that are otherwise undetectable until a chomped chunk happens to round-trip wrong.

**Test framework:** small home-rolled C++ harness (or pull in Catch2 / doctest header-only) plus a thin Python pytest wrapper that invokes the test binaries. Don't over-engineer — these are pure-function tests; they don't need fixtures or mocking infrastructure.

---

## Project 1: 64-bit build

**Why first:** Today `CMakeLists.txt` `FATAL_ERROR`s on 64-bit pointer width, and `kcdc-386`/`kcd2-386` host codegen tools cannot cross-compile. No Mac/Linux work is real until this is fixed (Apple Silicon doesn't run x86 binaries usefully).

**Tasks:**

1. **Audit `IN_80386` define usage.** Find every conditional and decide: portable C replacement, or `<cstdint>`-typed equivalent.
2. **Replace `kcdc_386.c`/`kcd2_386.c`** with portable codegen, or pre-generate the headers and check them in.
3. **Audit byte-order plumbing** (`kbom*` constants, `SwapBytesBom`) — confirm 32-vs-64 is irrelevant. These are byte-stream FOURCCs; should be word-size-independent but verify.
4. **Replace bare `long` in on-disk structs with sized types.** This is the single most likely place to silently break `.3MM` compat. MSVC x64 keeps `long` at 32 bits (Windows LLP64), so a Windows-only 64-bit build hides the bug — but on Linux/macOS `long` is 64 bits (LP64) and the layout silently changes. Files to audit: `MovieFilePrefix`, `SceneOnFile`, `ActorChunkOnFile`, `MACTR`, `SceneEvent`, `SceneSoundEvent`, `TagChildPair`, `MaterialOnFile`, `BackgroundOnFile`, etc. Replace bare `long` with `int32_t`, `short` with `int16_t`. The `blck.Cb() != size(...)` checks will catch any miss at runtime.
5. **Strip `set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded...")` static-CRT lock-in** if it's only there for x86 reasons.
6. **Remove the `FATAL_ERROR` and fix the resulting cascade.**

**Risk:** medium. Likely to surface places where `long` was used as a pointer-width int. Not architecturally hard; lots of mechanical fixes.

**Abandonment criteria:** If task 4 surfaces a struct that genuinely cannot be made layout-compatible without breaking compat (e.g., uses pointers stored on disk), document it and defer to 3DMMPlus. Don't try to invent compat shims — those are bug farms.

**Done when:** `cmake --preset x64:msvc:debug` builds, `3dmovie.exe` opens a sample `.3MM` from `cd3/SAMPLES/` cleanly, and `git diff` of chomped chunks against the x86 build is byte-identical.

---

## Project 2: library extraction + Python bindings

**Updated direction:** Python bindings are an optional consumer of the shared
C89 engine. The older extraction tasks below describe transitional work only;
they do not replace the engine conversion or require completing Python bindings
before Studio and Marcus adopt the C89 backend.

**Why:** Enables `.3MM` inspection, batch conversion, and headless tooling without spinning up the studio app. Validates that engine is separable from UI — prerequisite for the SDL port.

**The friction is not C++.** It's that `engine` depends on Kauai for non-data reasons: error stack (`PushErc`), memory primitives (`HQ`, `PvAddBv`), `String`/`StringTable_GST`, `DataVersion`, the chunky-file API, and `TagManager` (which scans drives for content). You don't get a clean "engine without UI" by shaving off `studio` — you get "engine + a chunk of Kauai's runtime."

**Tasks:**

1. **Pre-flight survey.** Before designing the shim, grep `src/engine/` for includes of `appb.h`, `gob.h`, `dlg.h`, `cmd.h`, `cursor.h`, `menu.h`. Catalogue every UI-leaning header that engine pulls. The result calibrates the headless-Kauai effort and may surface engine code that needs lifting into `studio` first.
2. **Headless Kauai.** Add CMake option `KAUAI_HEADLESS`. When set, swap `appbwin.cpp`, `gobwin.cpp`, `gfxwin.cpp`, `dlgwin.cpp`, `menuwin.cpp`, `picwin.cpp` for stubs returning `fFalse`/no-op. Keep file/fni/mem/region as-is (they're mostly std-C already).
3. **Lazy/skip TagManager.** `vptagm`'s drive-scan triggers UI prompts when content sources are missing. Add a "no-prompt, fail-fast" mode used by headless callers. Tags that fail to resolve return `pvNil` instead of triggering a CD-search dialog.
4. **Define the shared engine C API** — open/close, scene and actor enumeration, roll-call and tag access, metadata, evaluation, editing and save. Grow the interface with converted slices rather than mirroring every `Movie` method at once. Temporary C++ adapters copy legacy types into plain C records; replace their engine implementation with C89 under the migration above. Python sees `bytes`/`str`/`int`/list-of-dict, never opaque C++ objects.
5. **`libsoc` shared lib target.** Links `engine + brender + kauai (headless) + audioman (stub)`, exports only the shim. `__declspec(dllexport)` on Windows, visibility attrs elsewhere.
6. **Python binding via `cffi`.** `cffi` against a flat C ABI sidesteps the static-CRT/MSVC-ABI mess. `pybind11` would force Python and engine to share the C++ runtime — annoying with `MultiThreaded` static CRT.
7. **Reuse `movie-chomp`.** `src/tools/movie_chomp.cpp` already opens `.3MM`, walks chunks, dumps the prefix and per-scene structures. Treat it as the prototype for the read side of the shim — extract its calls.

### §2a — Test-driver methods and round-trip test suite

Extend the C ABI (task 4) with a small test-driver surface that the existing engine-without-UI code path supports for free:

- `soc_movie_save(handle, path)` — pairs with `soc_movie_open` to enable round-trip tests
- `soc_movie_get_scene_count(handle)` / `soc_scene_get_actor_count(handle, iscen)` / `soc_actor_get_tag(handle, iscen, iactr, *tag_out)` — scene/actor introspection beyond just enumeration (returns full state for assertion)
- `soc_movie_advance_frame(handle)` — drive scene playback in headless mode without a render target
- `soc_set_tag_resolver(callback)` — let test code stub tag resolution rather than hitting the real `TagManager`

**Round-trip test suite as a Project 2 done-criterion:** for every sample `.3MM` in `cd3/SAMPLES/`, open, save to a temp file, reopen and compare movie semantics, stored versions and chunk-reference integrity. Physical layout and chunk numbering can legitimately change; byte-identical containers are not a general save criterion. Keep strict format checks separate from normalized semantic comparisons and verify saved movies in retail before claiming compatibility. The headless C API supports this without UI driving.

Two further test categories that fall out for free once the C ABI exists:

- **DataVersion handshake tests.** Build synthetic `MovieFilePrefix` blobs with `(swCur, swBack)` combinations spanning `<kcvnMin`, `=kcvnMin`, `=kcvnCur`, `>kcvnCur`, and verify the loader accepts/rejects correctly. Directly exercises the `.3MM` compat enforcement code (`Movie::FVerifyVersion` in `src/engine/movie.cpp:1783`, `DataVersion::FReadable`).
- **Tag manager with mocked content sources.** Use the `soc_set_tag_resolver` callback (task 4 above) to stub out `vptagm`. Tests: missing-CD path, multiple sources with shadow names, `ksidUseCrf` tag resolution, version-skewed source GST. The headless tag-manager mode is one of the riskiest pieces of Project 2; tests are the only way to keep it honest.

**Why this matters:** the high-value tests for this codebase aren't pixel-perfect rendering tests (too flaky for hobbyist pace). They're tests that catch silent breakage of the on-disk format invariants — exactly the regressions Project 1's sized-types audit and any future Kauai changes are most likely to introduce.

### §2b — MCP wrapper (optional add-on)

Once §2a lands, a thin MCP server exposing the same C ABI lets Claude drive 3DMMForever for exploratory regression hunting and bug-repro from issue reports ("open BONGO.3MM, jump to scene 3, list actors"). **Effort: 1-2 days.** This is a quality-of-life add-on, not load-bearing — pytest against the C ABI directly is the actual test infrastructure; MCP is just a different frontend on top.

UI-level driving (clicks, drags, easel interactions) is **explicitly out of scope** for §2a/§2b. That's a separate test-harness effort that depends on Project 3 being on Windows-x64 first, and is only worth doing if you commit to running it in CI.

**Phasing inside Project 2:** ship **read-only** first (open + enumerate + dump). Write/save (which §2a depends on) is the second milestone — write paths in `engine` are the most globally-stateful and most likely to need still more Kauai surface. MCP wrapper is the third, optional milestone.

**Risk:** medium. Header reorganisation may surface latent UI-layer leakage from engine. Tag manager headless mode is a subtle bug source. Most insidious: `engine` and Kauai both rely on global init order (`vpappb`, `vptagm`, `vpsndm` etc.) — calling shim functions before/around those globals will crash in non-obvious ways. Plan for an explicit `soc_init()`/`soc_shutdown()` pair in the shim.

**Abandonment criteria:** If task 2 (headless Kauai) reveals that >30% of `kauai/src/*.cpp` files transitively depend on `appbwin.cpp` globals, the shim is more invasive than the SDL backend itself — pivot directly to Project 3 and skip Python bindings until SDL is in.

**Done when (read-only milestone):** from Python, `Movie.open("cd3/SAMPLES/BONGO.3MM")` returns scenes/actors/sounds/tags as native Python objects, no UI launched, no CD-search dialog.

---

## Project 3: SDL3 backend (cross-platform UI)

**Why:** Mac/Linux port. The porting unit is **Kauai**, not engine. Engine is mostly platform-clean already; Kauai is what owns Win32.

**SDL3, not SDL2 or raylib.** Decision drivers:

- **8-bit indexed-palette blitting with palette animation** (kidspace fade transitions, Mczee anims). Both SDL versions have first-class `SDL_Surface` palette support; raylib's GL/texture pipeline makes palette work awkward.
- **Region-based dirty-rect drawing.** SDL has texture-update with dirty rects; raylib assumes per-frame redraw.
- **Win32 `MM_TIME`/MIDI/AVI** is the largest port surface. SDL lives closer to "Win32 minus Microsoft" — natural fit. raylib pulls in opinions about how draw should work that fight Kauai.
- **SDL3 over SDL2:** built-in `SDL_ShowOpenFileDialog`/`SDL_ShowSaveFileDialog` removes the `nativefiledialog-extended` dependency entirely. Redesigned audio subsystem shrinks the AudioMan port. Better high-DPI on Retina (matters for 640×480 kidspace scaling). SDL2 is now in maintenance; picking it today bakes in a future migration. The tradeoff is that SDL3 (stable since Jan 2025) has less battle-tested ecosystem than SDL2, but by the time Project 3 actually ships, that gap will be much smaller.

**Depends on:** Project 1 (64-bit). Strongly benefits from Project 2 (the headless Kauai work directly bridges into a clean platform-backend abstraction).

**Tasks:**

1. **Kauai SDL backend files** mirroring the existing Win32 implementations: `appbsdl.cpp`, `gfxsdl.cpp`, `gobsdl.cpp`, `filesdl.cpp`, `fnisdl.cpp`, `dlgsdl.cpp`, `menusdl.cpp`, `picsdl.cpp`, `memsdl.cpp`. CMake picks backend by `CMAKE_SYSTEM_NAME` / explicit option. File dialogs (`dlgsdl.cpp`) wrap SDL3's built-in `SDL_ShowOpenFileDialog`/`SDL_ShowSaveFileDialog` — no extra dependency needed.
2. **Replace `Vfw32`** (AVI) — *highest-risk component, see §3a*.
3. **Replace `Winmm`** (MIDI) with fluidsynth + a free GM-compatible SoundFont (or libADLMIDI for an OPL3 vibe closer to original era). Splash/ambient music.
4. **Replace `Msacm32`/AudioMan** using SDL3's audio subsystem (`SDL_AudioStream` + `SDL_OpenAudioDevice`). `audioman/audioman.cpp` is already a thin wrapper — easy swap, and SDL3's audio API is closer to AudioMan's queue/mix model than SDL2's was.
5. **Replace `MM_TIME`** with `SDL_GetTicks` / `SDL_AddTimer`. **All clocks must agree** — palette animation, MIDI scheduling, AVI playback, and game tick all need to share one timeline. Pick one early; thread it through everything.
6. **BRender source build** — see §3b. This is its own sub-project with its own risk, not a single bullet here.

**Audio/MIDI codec tests** to add alongside tasks 3-4 above: pure parsers (`MIDI` stream events, WAV via `RiffHeader` in `inc/srec.h`), no platform dependency. Tests: parse fixed `.mid`/`.wav` blobs, verify decoded byte streams match a stored reference. Critical when Project 3 swaps `Winmm`/`Msacm32`/AudioMan — these tests verify the new audio backends produce the same decoded output as the old ones, otherwise audio drift / pitch bugs go undetected until a user hears them.

### §3a — AVI replacement is the highest-risk piece

Kidspace transitions sync to AVI playback. VfW delivers frames synchronously when the next frame is ready; ffmpeg/libav's frame delivery is asynchronous and threaded. Naively swapping in `libavformat`+`libswscale` will cause:

- Palette flashes during transitions (palette swap timing now off by frame queue depth)
- Audio drift on long Mczee animations
- Frame-rate mismatches if the source AVI is variable-rate

Plan: prototype this in isolation (single-AVI test harness with audio + palette) **before** wiring it into kidspace. Worth 2-3 weeks alone.

### §3b — BRender source build is its own sub-project

> "MIT-relicensed via foone's repos" is a realistic *direction*, not a realistic *path*.

The BRender 1.3.2 / 1997 source predates `<stdint.h>`, contains inline x86 assembly fast paths, and was tested against late-90s C compilers. Building for ARM macOS is unbounded. Realistic estimate: **2-6 weeks dedicated work to get a software-rendering-only build on macOS x86_64 + ARM and Linux x86_64**. Do not block Project 3's Windows 64-bit milestone on this.

**Sub-project sequencing:** ship Project 3 first as Windows-x64-only (using existing `bren.lib` after Project 1 sized-types pass); then take on BRender source build as a separate effort; then integrate into the SDL backend for non-Windows targets.

**Regression baseline before touching BRender:** before §3b's source-build effort, build a render-to-buffer hash test suite — load a fixed `TMPL` chunk, set known camera/lighting, render one frame to a software buffer, hash. **Without this, you have no way to know if the BRender source build is correct** — the binary you replace it with will produce different pixels and you won't be able to tell "different but right" from "different and wrong." Build this suite while still running on the original `bren.lib`, store the hashes, then verify against them after every BRender source-build change.

**Risk:** high. Multi-month even excluding BRender sub-project. Many subsystems, lots of platform-specific edge cases, palette-animation and AVI-blit timing especially fiddly.

**Abandonment criteria:** if the BRender source-build sub-project fails to produce a clean macOS/Linux build after **6 weeks**, drop back to a software-3D replacement (e.g., a tiny custom SW rasterizer or porting to a modern free renderer). Document the time spent and the specific blockers.

**Done when:** `3dmovie` opens on macOS / Linux, plays through the kidspace intro, opens a sample movie, plays it back at the right framerate with sound. Vertical-slice milestone first: splash + main menu rendering on macOS, no kidspace, no movie playback.

---

## Project 4: WebAssembly / browser deployment

**Why:** Once SDL3 is in (Project 3) and BRender source compiles cleanly (§3b or its software-3D fallback), the same codebase compiles to WASM with Emscripten and runs in any modern browser. SDL3 has Emscripten as a first-class target — `appbsdl.cpp` / `gfxsdl.cpp` / etc. cross-compile without source changes. This unlocks a "click-to-watch" movie sharing path that no other approach delivers.

**Compat:** unchanged. Same `.3MM` format, same playback semantics, just different runtime. The compat constraint applies to the file format, not to where the binary executes.

**Depends on:**
- Project 1 (64-bit). The sized-types audit must be done first; without it the engine and Kauai are full of `long`-width assumptions that emcc compiles incorrectly.
- Project 3 SDL3 backend, including §3b (BRender source build) **or** its 6-week-abandonment fallback (software-3D replacement). `bren.lib` is x86 Windows only — there is no shortcut.

### Milestone 4a: Read-only web player

**Why:** A simple "click here to watch this movie" sharing path. Massively smaller scope than porting the full studio. The most useful and most realistic first milestone.

**Implementation:**

- Drop `studio` entirely. Ship a build that links `engine + brender + kauai (SDL3) + audioman` plus a minimal "movie viewer" GOK tree — viewport, play/pause, scene-forward/back, scene name, volume slider. No toolbox, no easels, no portfolio, no help machine, no kidspace navigation flow.
- **Asset bundling.** Pre-transcode the AVIs (kidspace intros / Mczee animations) to WebM and use HTML5 `<video>` instead of bringing libav into WASM — saves 5-10 MB of binary size. Stock content `.3cn` files (`bkgds.3cn`, `tmpls.3cn`, `mtrls.3cn`, `snds.3cn`, `tdfs.3cn`) are required runtime assets but lazy-loaded on first reference. Tag manager already does drive-scan; adapt it to async fetch from a CDN.
- **`.3MM` input.** User picks via `<input type="file">` or File System Access API. Movie loads, autoplays. URL-based loading (e.g., `?movie=https://...`) for embeddable links.
- **No save support.** Read-only: opens, plays, stops. Eliminates the IDBFS / download-blob complexity for this milestone.
- **Audio.** SDL3's audio backend over Web Audio API. AudioMan replacement (Project 3 task 4) compiles to WASM the same way it does on macOS/Linux.
- **MIDI.** Either ship fluidsynth-WASM (~3 MB) plus a SoundFont, or pre-render the MIDI cues to PCM and ship those. PCM is smaller per-asset and avoids the runtime synth dependency; pick this for 4a.

**Scope: 6-8 weeks after Project 3 + §3b land** (or after the software-3D fallback is in). Most of the work is the simplified viewer GOK and the asset bundle / lazy-load pipeline. The build configuration (CMake + emscripten toolchain file) is bounded — a few days.

**Risk:** medium. Biggest unknowns are BRender-WASM (already covered by §3b's risk profile) and Web Audio latency vs. palette-animation timing (kidspace transitions are tight; verify on real browsers).

**Done when:** a static-hosted page loads `BONGO.3MM` (or another sample) and plays it through to the end with sound, in current Chrome/Firefox/Safari, with the kidspace intro skipped.

### Milestone 4b: Full web editor

**Why:** All of the studio in the browser — author and save movies entirely in browser. Useful but niche; editing 1995-format movies in a 2026+ browser is a narrow use case.

**Implementation:**

- Same WASM build as 4a but linking `studio` instead of the simplified viewer GOK. Includes the full toolbox, easels, browsers, portfolio.
- **Save/load.** File System Access API where supported (Chrome family); fall back to IDBFS for in-browser persistence and download-blob for export. Engine code calling `FileObject::PfilFromFni` synchronously needs adapting — Emscripten's IDBFS makes it look synchronous after a preload, but new file picks have to round-trip through async UI.
- **Threading.** Optional; single-threaded build first. Adding pthreads requires SharedArrayBuffer which requires COOP/COEP headers, which restricts embedding contexts. Skip unless profiling shows a real bottleneck.

**Scope: another 4-6 weeks** on top of 4a. Mostly UX adaptation (async file dialogs, save UX) and audio polishing.

**Risk:** medium-low given 4a is in. Most of the architectural risk (BRender, asset pipeline, audio) was paid down in 4a.

**Done when:** in a browser, the user can open a sample movie, edit it (add an actor, record a path, change a camera, save a scene), and export the result back to a downloadable `.3MM` file that round-trips correctly through desktop 3DMMForever.

**Honest framing:** 4b is more 3DMMPlus material than 3DMMForever. The compat constraint says "the file format works," but a full editor in the browser is enough scope to justify a fresh evaluation of whether to keep targeting the 1995 format. Defer the 4b decision until 4a has shipped and use is observed.

---

## Studio UI features (incremental backlog)

Discrete UX additions that don't fit Projects 1-3 but are individually shippable. UI-1 through UI-6 are pure UI changes that don't touch the `.3MM` file format. UI-7 produces video output (not `.3MM`), so it's also compat-safe. UI-8 produces standard one-scene `.3MM` files using the existing format. UI-9 *does* persist new content into `.3MM` files (custom CAM chunks embedded under user-customized BKGD copies) — but does so additively, using the same `ksidUseCrf` embedding pattern the studio already uses for custom MTRLs and TMPLs, so 1995 3DMM continues to load and play these movies correctly.

Listed roughly in increasing scope.

### UI-1: Exact-input dialogs for rotate / move / scale (low effort, low risk)

**Why:** Today every transform tool is mouse-drag-driven only. Authors who want "rotate exactly 90°" or "move actor to (X, Y, Z) = (50, 0, 100)" have no way to do it precisely.

**Implementation:** new `cidRotateActorTo` / `cidMoveActorTo` / `cidScaleActorTo` cids. Each has a small dialog with X/Y/Z text fields and an absolute/relative radio. Studio handler reads the dialog and calls `Movie::FRotateActr` / a new `Movie::FMoveActrTo` wrapper / `Movie::FScaleActr`. Add toolbox glyphs in `sectools.cht` or as menu items in `popups.cht`. Engine API is already there (`FRotateActr` accepts BRA radians, body has `SetPosition`); only the studio UI needs work.

**Scope: 2-3 days per tool.** Touches: 1 dialog, 1 cid handler, 1 wrapper method, 1 glyph each.

### UI-2: Numeric pose readout (low effort, low risk)

**Why:** Authors editing a path can't see exact actor coordinates. A status-line readout showing "X=12.3 Y=0.0 Z=-45.7 RotY=90°" updated on every tick eliminates a class of "did I move it where I meant to?" bugs.

**Implementation:** small `gob` rendered in a corner of the viewport, polls `Pscen()->PactrSelected()->Pbody()->GetPosition()` and orientation each frame. No engine changes required.

**Scope: half a day.**

### UI-3: Constrain-to-axis modifier (low effort, low risk)

**Why:** When you want to drag an actor along just one axis, holding Shift should lock the others. Standard 3D-tool behavior; absent today.

**Implementation:** in `MovieView::_FActorMouseDrag`, when `_grfcust & fcustShift`, snap the dominant axis component and zero the others before passing to `FMoveActr`. Same applies to rotation tools.

**Scope: 1-2 days.**

### UI-4: Free-fly preview camera (medium effort, medium risk)

**Why:** Today cameras are pre-authored presets per background; authors pick from N pre-baked angles via the camera browser, recorded as `sevtChngCamera`. There is no way to look at a shot from any other angle while editing. A free-fly preview camera lets authors orbit/pan/dolly during editing to inspect the scene; recorded playback still uses the preset.

**Importantly:** this is editor-only. The recorded `.3MM` still references preset cameras via `sevtChngCamera` — no on-disk format change. **Persisting custom poses is a separate feature (UI-9)** that uses BKGD embedding to stay 1995-compat-safe at a file-size cost; see UI-9 for details.

**Implementation:**

- New `_fFreeCam` flag on `MovieView` (or `Scene`).
- New tools `toolCamOrbit`, `toolCamPan`, `toolCamDolly`, `toolCamZoom`. Mouse-drag deltas modify a held `BMAT34` + FOV in place. Each tick calls `World::SetCamera(pbmat34, ...)` directly (`bren/bwld.cpp:429`), **bypassing `Background::FSetCamera`** so the preset state isn't disturbed.
- "Reset to preset" button — `_pbkgd->FSetCamera(pbwld, _pbkgd->Icam())`.
- Force-reset to preset when entering playback (`Movie::FPlaying()` true) or when starting to record actor motion.
- Actor placement (click-to-place ground-zero projection, `Background::_bmat34Mouse`) **always uses the preset matrix**, never the preview camera. Otherwise users would place actors based on a temporary view and be confused when the recorded shot has them in the "wrong" place.
- Toolbox UI: new "Camera" cover under the Settings primary tools — glyphs in `popups.cht`, scripts firing the new cids, command-map handlers in `studio.cpp`.

**Scope: 2-3 weeks.** Risk: medium. No file format changes, no compat exposure, no LP64 concerns — can ship without waiting on Project 1.

### UI-5: Multi-actor selection — Phase 1 (move-tool MVP) DONE

**Why:** Today `Scene::_pactrSelected` is exactly one pointer (`inc/scene.h:147`). Operating on N actors requires N independent edits. Standard editor multi-select would let users rotate, move, copy, or delete a group at once.

**Phase 1 (move-tool MVP), shipped on branch `c`:**

- Spec: `docs/superpowers/specs/2026-04-29-multi-select-move-mvp-design.md`
- Plan: `docs/superpowers/plans/2026-04-29-multi-select-move-mvp.md`
- Commits: `b27ac34..bf74f13` (Tasks 1-5 with their fix-ups).

What landed:

- `Scene::_pglpactrSelExtra` (lazy `DynamicArray` of additional selected actors, `pvNil` when no extras) plus `FIsActrSelected` / `CactrSelected` / `PactrSelectedAt` / `FToggleActrSelected` / `ClearSelection` accessors. `SelectActr` clears extras as well as primary; `RemActrCore` scrubs extras when an actor is removed (no dangling pointers).
- `ActorMoveGroupUndo` composite undo: owns N child `ActorUndo` snapshots and replays them as a unit. The undo loop stops on the first child failure to avoid post-`ClearUndo` perturbation.
- Shift-click an actor with the move/default/select tool to toggle its membership in the selection set (3 px drag tolerance disarms the toggle and falls through to the existing single-actor drag).
- With N≥2 selected, a `toolCompose` drag iterates the selection and applies the same world-space delta to each via `FMoveRoute` / `FTweakRoute`. Cmd-tweak and Shift-entire-subroute modifiers carry through per-actor. One drag = one undo step (incidentally fixed a latent Tweak-undo leak; see commit `c1022fd`).
- Esc (`kvkEscape`, fixed Mac value at the same time) clears the entire selection.
- Ctrl+A (Cmd+A on Mac) selects every actor in the current scene via new `Scene::FSelectAllActrs`; first actor becomes primary, rest are added as extras. Falls through to the base in text mode so TBOX edit can still interpret it as select-all-text.
- Non-move tools collapse to single-select on mousedown via the existing `SelectActr` path — no extra code needed, since Task 1's `SelectActr` clears extras.
- Compat: pure runtime UI state, never persisted. Original 1995 3DMM playback unaffected.

**Acceptance status (9 criteria from the spec):**

Automated-verified by build + spec-compliance + code-quality reviews:

- (1) Single-actor behavior bit-for-bit identical: build passes; reviewers confirmed single-select code paths unchanged.
- (5) One-undo-per-drag: code review traced per-actor `ActorUndo` refcount/ownership through `ActorMoveGroupUndo`.
- (8) Deleting a selected actor leaves no dangling pointer: `RemActrCore` scrubs extras (Task 1 fix-up `3775fcf`).
- (9) Original 1995 3DMM still loads / plays movies produced: theoretical — nothing was added to disk format.

Deferred to user manual smoke (interactive click sequences, cannot run GUI from a subagent):

- (2) Shift-click on unselected actor adds it; hilite turns on; no drag.
- (3) Shift-click on selected actor removes it; hilite turns off.
- (4) N≥2 + `toolCompose` drag translates all selected by the same delta. Cmd / Shift modifiers apply per-actor.
- (6) Esc clears all selection.
- (7) Non-move-tool click on actor collapses selection.

**Phase 2a (rotate / resize / squash-stretch around group centroid) shipped on branch `c`:**

- Spec: `docs/superpowers/specs/2026-04-30-multi-select-rotate-scale-design.md`
- Plan: `docs/superpowers/plans/2026-04-30-multi-select-rotate-scale.md`

What landed:

- `Scene::FXyzSelectionCentroid` averages currently-visible (`FIsInView`) selected actors' world positions.
- `MovieView::_xrPivot/_yrPivot/_zrPivot` capture the centroid at mousedown when the tool is rotate / resize / squash and N≥2 are selected; same `ActorMoveGroupUndo` infrastructure as Phase 1 captures per-actor snapshots.
- `_MouseDrag` rotate / resize / squash branches on `_paundGroup != pvNil`: per actor per tick, compute world-space `delta_i` to orbit/scale the actor around the frozen pivot, then `FMoveRoute(delta_i)` and `FRotate / FScale / FPull` for the local body change. Cmd modifier (`fFromHereFwd`) carries through. Single-select path unchanged.
- One drag = one undo step (reuses `ActorMoveGroupUndo`).

**Phase 3 (named selection groups via hashtag tags) shipped on branch `c`:**

- Spec: `docs/superpowers/specs/2026-04-30-actor-tag-groups-design.md`
- Plan: `docs/superpowers/plans/2026-04-30-actor-tag-groups.md`

What landed:

- `Scene::FSelectActrsByTag` parses ASCII `#tag` substrings out of actor names (case-insensitive) and replaces the current selection with every matching actor in the scene.
- `ActorRenameGroupUndo` stores counted names and actor IDs in a C89 table and swaps all names in one undo or redo.
- `Ctrl+G` appends the scene's next `#N` to every selected name. `Ctrl+Shift+G` strips a trailing tag. `Ctrl+1`..`Ctrl+9` reselects the matching numeric group.
- Tags live in the movie's roll-call names. Retail 3D Movie Maker displays and saves the suffix as part of the name.

**Phase 2+ remaining work (still in scope for "UI-5"):**

- Marquee / box-select / lasso selection.
- Multi-target costume change, sooner/later, action change.
- `BuildActionMenu` becomes the intersection of available actions across the selection.
- Distinct hilite color for primary vs. secondary selected actors.
- Multi-select for text boxes, and mixed actor + tbox selection.
- Phase B of named groups: alphanumeric tag picker (`Ctrl+/`), dimmed `#tag` rendering in roll-call, movie-wide `#tag` operations.
- Optional `fMultiSelect` feature flag if a regression risk emerges.

**Scope: phase 1 shipped; phase 2+ is 2-3 weeks of additional work, medium risk** — touches every tool path. Compat-safe (selection state isn't persisted to `.3MM`).

### UI-6: Integer UI scaling for modern displays (medium effort, medium risk)

**Why:** Studio runs at fixed 640×480, illegible on modern Retina/4K displays. Authors want 2x/3x/4x scale.

**Implementation: defer to Project 3.** SDL3 provides this almost for free via `SDL_SetRenderLogicalPresentation` with `SDL_LOGICAL_PRESENTATION_INTEGER_SCALE`. Doing it on Win32 first would require introducing a logical-canvas concept into Kauai's `gob.cpp` + `gfxwin.cpp` plus mouse-coord unscaling on the input path — 2-3 weeks of work that becomes nearly free under SDL3.

**Scope: 1-2 days as part of Project 3 SDL3 backend; 2-3 weeks if attempted on Win32 first.** Don't do the Win32 version.

### UI-7: Render-to-video with free-fly camera (medium effort, medium risk)

**Why:** Authors who want to share a movie as video (rather than as a `.3MM` requiring 3DMM to play) have no path today. Combined with UI-4, this also enables machinima — render an existing movie's timeline through a user-chosen camera path, write to MP4/WebM/AVI.

**Depends on:** UI-4 (free-fly camera) and Project 3 §3a (which already pulls libavformat/libavcodec into the build for AVI playback replacement).

**Implementation:**

- Capture each rendered frame from BRender's RGB output buffer (via the existing palette-to-RGB conversion path) and feed to `libavcodec`'s encoder.
- New `cidRenderToFile` command. Dialog asks for output path, codec choice, resolution (1×/2×/4× the logical 640×480), frame range.
- During render, **suppress the scene's `sevtChngCamera` events** when a free-fly path is active — otherwise BRender camera would jump back to the preset every time the recorded event fires.
- Audio: muxed from the existing scene playback (sound events) into the output file. Same audio in render mode as in playback.
- Optional: a small camera-path **sidecar file** (e.g., `.3SH` "shot list") storing `(scene_index, frame, camera_matrix, fov, hither, yon)` keyframes. Render interpolates between keyframes. Sidecar is a separate file from the `.3MM` — original movie unchanged, multiple sidecars give multiple takes.

**Scope: 4-6 weeks** including audio mux, palette-state-per-frame handling, codec parameter UX. The encoder integration is the bulk; the camera-suppression flag and sidecar format are small additions on top.

**Compat:** doesn't touch `.3MM`. Output is video, not movie. Sidecar is a new file type the new reader knows about and the old reader ignores (sidecars never get loaded by 1995 3DMM).

### UI-8: Reusable scene library (medium effort, low risk)

**Why:** Today scenes only exist inside `.3MM` movies. A scene authored once with a particular set of actors, paths, sounds, and camera cuts can't be reused in another movie without manual recreation. A scene library lets authors save individual scenes and import them into other movies.

**Key insight: no new file format needed.** `SCEN` chunks already write to any `PChunkyResourceFile` via `Scene::FWrite` (`src/engine/scene.cpp:4187`) and read from any via `Scene::PscenRead` (line 3764). A scene library is just a directory of one-scene `.3MM` files — each is a tiny standard movie with a single SCEN under MVIE. Original 1995 3DMM can open these as single-scene movies; the new reader can extract the scene and inject it into another movie.

**Implementation:**

- **"Save scene as..."**: pick scene N from the open movie. Create a new chunky file with file-type `'MVIE'`, write a fresh MVIE root chunk (`MovieFilePrefix` with `bo`, `osk`, `dver` set to current values), call `Scene::FWrite(pcrfDest, &cnoScen)`, adopt the SCEN under MVIE at chid 0, write the standard companion children (roll-call GST, source GST). Save with `.3MM` extension.
- **"Insert scene from..."**: file picker for `.3MM` files. Open as `PChunkyResourceFile`, find the first SCEN child, call `Scene::PscenRead`, then use the existing scene-paste path to insert into the current movie at the chosen position. Tag references resolve through the destination's tag manager — the destination must have access to the same content sources (templates, materials, sounds, **backgrounds**) the source referenced.
- **Optional library browser**: kidspace browser (modeled after the camera/actor browsers) listing `.3MM` files in a known directory, showing each scene's thumbnail (the SCEN already has a `kctgThumbMbmp` child), drag-drop into the current movie.

**Camera handling:**
- Preset cameras (`sevtChngCamera icam=K` referencing a built-in BKGD camera) ride along automatically — they're just integers in the SCEN's frame-event GST.
- If the source scene used a custom camera (UI-9), the saved scene must also embed the BKGD copy with the custom CAMs (or the import has nothing to resolve the high icam against). UI-9 import logic handles this.

**Scope: 2-3 weeks.** The hard part isn't the file format — it's tag resolution across movies (importing requires the destination's content stack to provide the same template/material/sound chunks the source referenced). For backgrounds with custom cameras, see UI-9.

### UI-9: Custom camera authoring with BKGD embedding (high effort, medium risk)

**Why:** UI-4 lets authors free-fly to a custom angle but only for preview. UI-9 makes that pose **persist** in the movie file — the recorded `.3MM` plays back from the custom angle in both 3DMMForever and original 1995 3DMM.

**Compat strategy:** the chunk-graph design already supports this without new chunk types or new event types:

- Cameras are `CAM` chunks owned as children of the BKGD chunk (`src/engine/bkgd.cpp:258`).
- `sevtChngCamera icam=N` looks up child #N of the scene's BKGD via generic chid enumeration (no fixed range check).
- The studio already embeds custom MTRL/TMPL chunks in movies via `ksidUseCrf` tags — the same mechanism applies to BKGDs. When the tag resolves, the engine reads the BKGD from the movie file instead of `bkgds.3cn`.
- 1995 3DMM uses the same tag-resolution code path. It will load the embedded BKGD, count the extra CAM children correctly, and resolve `sevtChngCamera icam=N+K` to the new camera's matrix without any code changes. **Compat-safe.**

**Implementation:**

- When the user records a free-fly pose (UI-4 active + "save this angle" command):
  1. Check if the scene's BKGD is already embedded (`tagBkgd.sid == ksidUseCrf`). If not:
     - Copy the standard BKGD chunk from `bkgds.3cn` into the movie file.
     - Adopt all of the standard BKGD's children (existing CAMs, BDS, GLLT, palette, etc.) as children of the embedded copy. Use the chunky-file's multi-parent child support if possible to share data; otherwise deep-copy.
     - Update `tagBkgd` to reference the embedded BKGD (`sid = ksidUseCrf`, new cno).
  2. Write a new `CAM` chunk into the movie with the custom pose's data (`CameraPosition` struct: matrix, FOV, hither/yon, APOS).
  3. Adopt the new CAM as a child of the embedded BKGD at chid `_ccam` (next index past the existing presets).
  4. Write a `sevtChngCamera icam=_ccam` event into the SCEN's frame events GST at the current frame.
  5. Increment `_ccam` for future custom cameras in this movie.

- **Garbage collection at save:** add BKGD GC to `_FDoMtrlTmplGC` (or sibling routine) — if no scene's `sevtChngCamera` references an embedded BKGD's custom CAMs anymore, drop the embedded BKGD copy and revert tags to the standard `bkgds.3cn` reference.

- **UI:** "Save current preview camera as new angle" button on the camera toolbar (next to UI-4's free-fly tools). Once saved, the new angle appears in the camera browser alongside built-in presets.

**File-size caveat:** an embedded BKGD is 200 KB-2 MB depending on the source. Each distinct background that gets a custom camera adds that overhead to the movie file. **Multiple scenes using the same custom-camera background share the embedded BKGD** (multi-parent child support means the embedded BKGD is referenced by all scenes that use it; only embedded once per movie).

**Scope: 4-6 weeks.** The BKGD-embedding logic is the load-bearing piece; needs careful testing to confirm 1995 3DMM correctly resolves the embedded BKGD, plays the custom angles, and doesn't lose data on re-save. Add a regression test (per §0a / §2a) that round-trips a custom-camera movie through 1995 3DMM (or, since we don't have a 1995 binary, through a strict-mode 3DMMForever reader that simulates the 1995 behavior).

**Risk:** medium. Edge case to watch: BKGDs reference content (palette chunks, lights, default sound) that may itself be tagged. Embedding a BKGD requires resolving and either copying or sharing those references. The garbage-collection logic at save time has to be careful not to drop chunks that the embedded BKGD's children still reference.

### UI-10: Flash-style timeline widget (high effort, low risk)

**Why:** Today the studio's only timeline UI is a single frame slider plus a scene scrollbar. Authors can't see at a glance when an actor enters or leaves, when a sound starts, when a camera cut happens. Multi-actor scenes are hard to visualize. A Flash-style timeline — horizontal time axis, vertical layer stack, bars showing object lifetimes, keyframe icons for scene events, scrubbable playhead — is a substantial UX upgrade.

**Why this codebase is well-suited:**

- The data is already there in the right shape. `Scene::_pggsevFrm` is literally a list of `(nfrm, sevt, payload)` tuples — exactly what a timeline visualizes. Actor paths are per-frame continuous keyframed data (`PATH` chunks). The playhead is `Scene::_nfrmCur`.
- No file format changes required — purely a new view onto existing data.
- No engine API changes for read-only visualization. For drag-to-retime editing, the engine already has scene-chop / scene-paste primitives that shift events; the timeline just exposes them via a new UI path.
- Compat-safe by construction (UI-only).

**Phased implementation:**

- **Phase 1 — Read-only visualization (~3-4 weeks).** New `gob` rendered below the 3D viewport (or pop-out). Horizontal axis: frames. Vertical layers: one per actor (lifetime bar from sevtAddActr to scene end), one per text box, one per sound channel, one per camera (cuts shown as keyframe markers), one per scene-level event. Playhead drawn at `_nfrmCur`. Click-to-scrub: clicking on the timeline jumps `_nfrmCur` to that frame. No editing yet, just a viewer that always stays in sync with the live scene state.
- **Phase 2 — Drag-to-scrub + multi-select (~2-3 weeks, depends on UI-5).** Drag the playhead. Multi-select keyframes. The undo-grouping work in UI-5 unblocks bulk timeline operations.
- **Phase 3 — Drag-to-retime events (~3-4 weeks).** Drag a keyframe to a different frame, scene event's `nfrm` updates. Drag an actor's lifetime bar to shift their entire path data — uses existing scene-chop / scene-paste primitives under the hood. Bulk drag of N keyframes coalesces to one undo group (UI-5 prerequisite).
- **Phase 4 — Bonus features (variable scope).** Onion skinning (overlay neighboring frames), tweening visualization, keyframe-type icons (different glyph per `sevt`), zoom in/out on the timeline, horizontal scroll for long scenes. These are individually scoped sub-features that can be added or skipped per priority.

**Layout challenge:**

640×480 is small. The timeline needs vertical space the studio doesn't easily give up. Options:

- Pop-out window (Kauai supports MDI gob trees). Simple but requires multi-window coordination.
- Replace one of the secondary tool panels when timeline mode is active (toggle on/off via toolbar button).
- Wait for UI-6 (integer UI scaling) — at 2x scale the studio has 1280×960 logical pixels and the timeline can sit below the viewport without crowding.

The "wait for UI-6" path is probably the cleanest, which also implies waiting for Project 3 SDL3 backend to land integer scaling cheaply. Or just ship Phase 1 in pop-out form on the existing 640×480 layout and let UI-6 unblock the integrated layout later.

**Scope: 8-12 weeks** for Phases 1-3. Risk: low — no engine changes, no file format, no compat exposure. The risk is purely scope creep; Flash-style timelines are notoriously fractal (per-property keyframes, custom interpolation curves, motion paths overlaid on viewport, layer locking/visibility, frame labels, looping markers). Stay disciplined with the phased rollout.

**Dependencies:** UI-5 (multi-actor selection) is a hard prerequisite for Phase 2-3 because the undo-grouping infrastructure for bulk operations is the same problem solved twice if done independently. UI-6 (integer scaling) is a soft prerequisite for the integrated layout (Phase 1 can ship as pop-out without it).

**Compat:** zero. This is purely a new view + new UI input paths over existing data. The on-disk `.3MM` format doesn't even know the timeline exists.

### UI-11: Custom prop composer (medium effort, low risk)

**Why:** 3DMM ships with a fixed set of props (chairs, vehicles, signs, etc.) authored at Microsoft. Users can't author new ones. A primitive-composer easel (similar in shape to the existing 3D Words easel) lets authors build static props from cubes, cylinders, spheres, etc., resize/position them, and save the result as a custom prop usable like any built-in.

**Why this codebase fits well:**

A "prop" in 3DMM terminology is just a `TMPL` chunk with one flag bit set: `ftmplProp` (`inc/tmpl.h:134`). Props use the same data structures as character actors — same body hierarchy, same action system, same path system. The bit only controls which browser the prop appears in (props vs. actors). A static prop is a *very* simple TMPL: one body part, one ACTN ("rest"), one CEL pointing at a single MODL chunk. Nothing exotic.

`EngineModel::New(cbrv, prgbrv, cbrf, prgbrf)` in `inc/modl.h` is the native authoring binding — takes raw vertex/face arrays and builds a Model. The 3D Words easel already uses this pattern to generate 3D text geometry on-the-fly. Same pattern applies for prop geometry.

The studio already embeds custom TMPL chunks in movies via `ksidUseCrf` tags (the mechanism behind custom-character costumes). `_FDoMtrlTmplGC` (`src/engine/movie.cpp:2774`) garbage-collects unreferenced embedded TMPLs at save time — works for custom props with no changes since the GC doesn't distinguish prop from character TMPLs.

**Compat:** original 1995 3DMM resolves embedded TMPLs via the same tag-resolution code path used for custom characters today. It reads the embedded MODL, hands the geometry to BRender, renders. **Custom user-built props work in 1995 3DMM unchanged**, no new chunk types or event types required.

**Phased implementation:**

- **Phase 1 — Primitive composer (5-7 weeks).**
  - Pure-C++ primitive geometry generator: cube, cylinder, sphere, cone, plane. Returns `(BRV*, count, BRF*, count)` arrays. ~1 week.
  - New easel — kidspace `.cht` + new gob. Shape similar to the 3D Words easel: small preview viewport, primitive picker, per-primitive transform widgets (position X/Y/Z, rotation X/Y/Z, scale), part list, name field, "save as prop" button. ~3 weeks.
  - MODL generator: takes the user's primitive composition, applies transforms, optionally welds duplicate vertices, emits a single MODL chunk via `EngineModel::New` then writes via `EngineModel::Write`. ~1 week.
  - TMPL writer: wraps the MODL in a TMPL chunk with `ftmplProp` set, single body part, single "rest" ACTN with one CEL referencing the MODL by chid. ~1 week.
  - Embed + roll-call wiring: add the new TMPL to the movie via `ksidUseCrf`, register in the props browser (the browser already filters roll-call by `ftmplProp`, no browser changes needed). ~1 week.
- **Phase 2 — Materials + color (2-3 weeks).** Assign existing MTRLs (or solid colors via a CMTL) to faces. Per-primitive material picker. UV generation: simple planar/box projection per primitive type.
- **Phase 3 — Multi-part / articulation (3-4 weeks).** Build a TMPL with N body parts (one per primitive), so user can later author a prop with movable parts. Reuses the body hierarchy infrastructure that character actors already use.
- **Phase 4 — Mesh import (open-ended).** Import `.obj` / `.gltf` / similar, convert to BRender vertices/faces, emit MODL. Substantial scope and intersects with the v3dmm content pipeline. Defer.

**Caveats:**

- **BRender geometry validation.** Stock MODLs were authored via SoftImage and tend to be clean closed manifolds. User-built geometry might have non-manifold edges, flipped face winding, near-coincident vertices. BRender's renderer can glitch on these (z-fighting, missing faces). Add a validator pass that runs on Save with warnings/auto-fix for common cases.
- **Pivot point.** Each MODL has a `bvec3Pivot` controlling rotation behavior. Default to bounding-box center; expose an override in the easel.
- **No texture coords in Phase 1.** Untextured geometry only. Phase 2 adds materials and the UV-generation problem.
- **File size.** Embedded MODLs are small (KB range); embedded TMPLs are slightly bigger but still small. Multiple custom props per movie are cheap. Garbage-collected at save when unused.

**Scope: 5-7 weeks for Phase 1; 10-14 weeks for Phases 1-3.** Phase 4 (mesh import) is open-ended.

**Risk:** low — engine API is fully there, embedding pattern is existing, browser integration is automatic. Main risk is BRender quirks with user-built geometry; mitigated by the validator pass.

**Dependencies:** none. Could ship today on Win32 without Projects 1-4. UI-1 (exact-input dialogs) is a nice-to-have for the per-primitive transform widgets but not required.

### Recommended order

Bundles into roughly five phases:

1. **Quick wins (1-2 weeks total):** UI-1, UI-2, UI-3. Each ships visible value, each proves the "add a tool" pattern works without disturbing anything load-bearing. Any order, parallelizable.
2. **Free-fly camera (2-3 weeks):** UI-4. Higher value, more design surface; requires the camera-cover toolbar and careful interaction with actor-placement projection. Editor-only — doesn't touch the file format.
3. **Custom-content composers (10-16 weeks total):** UI-11 prop composer (5-7 weeks Phase 1; +5-7 weeks Phases 2-3) and UI-9 custom camera authoring (4-6 weeks, depends on UI-4). Both add user-authored content via `ksidUseCrf` embedding — natural to design and ship together since they share the embedded-content patterns.
4. **Scene library (~2-3 weeks):** UI-8. Independent of UI-9/UI-11 but synergizes — once they land, library scenes can carry custom cameras and custom props via their embedded TMPLs/BKGDs.
5. **Project 3-era (UI-5, UI-6, UI-7, UI-10):** UI-5 multi-select needs careful undo/menu design (3-5 weeks); UI-6 integer UI scaling falls out of SDL3's renderer almost for free; UI-7 render-to-video sits naturally on top of Project 3 §3a's libav integration; UI-10 timeline is the most ambitious (8-12 weeks, hard prereq on UI-5). All gated on Project 3 reaching at least Windows-x64.

Each item is independently shippable and independently revertible.

## Sequencing

**11 November 2026 update:** the shared C89 engine migration above is the active
backend roadmap. Its slices integrate with the existing Studio and Marcus
builds and use the playback regression corpus throughout. The Project 0-4
sequence below is historical modernization context, not a requirement to defer
engine conversion until Python bindings, another UI port or WASM is finished.

1. **Project 0 (renames)** — already in flight. Background task; can interleave with anything else.
2. **Project 1 (64-bit build)** — first real project. **Hard prerequisite for 3 and 4.** Don't start Project 2 until at least task 4 (sized-types audit) is done; otherwise the shim ABI bakes in `long`-width assumptions you'll have to redo.
3. **Project 2 (libsoc + Python)** — second. Validates engine/UI separation. Read-only milestone unlocks tooling immediately. Write milestone is a follow-up, not part of the same shippable.
4. **Project 3 (SDL3)** — third. Windows-x64 milestone first, then BRender source sub-project, then macOS/Linux.
5. **Project 4 (WASM / browser)** — fourth, gated on Project 3 reaching macOS/Linux + §3b's BRender-source-build (or its software-3D fallback). Ship 4a (read-only player) before 4b (full editor); defer the 4b decision until 4a has shipped.

Projects 0, 1, and 2 are independently shippable. Projects 3 and 4 have hard dependencies on Project 1, and Project 4 has a hard dependency on Project 3.
