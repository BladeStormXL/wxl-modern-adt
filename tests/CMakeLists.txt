# SPDX-License-Identifier: GPL-3.0-or-later
# ctest: the readers on made-up files, and over a corpus of real ones (WXL_CORPUS_DIR, skipped without); the extension's own
# Direct3D 9 programs compiled as the extension compiles them at start (skipped without d3dcompiler_47.dll), and their cache.

wxl_add_unit_test(wxl-modern-adt-readers SOURCES FormatTest.cpp LINK wxl-modern-adt-format)

add_executable(wxl-modern-adt-corpus CorpusCoverage.cpp)
set_target_properties(wxl-modern-adt-corpus PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_compile_definitions(wxl-modern-adt-corpus PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_link_libraries(wxl-modern-adt-corpus PRIVATE wxl-modern-adt-format)
set(WXL_CORPUS_DIR "$ENV{WXL_CORPUS_DIR}" CACHE STRING "Folders of maps (world/maps of newer clients, ';' between) for the corpus tests")
set(WXL_DB2_FOLDERS "$ENV{WXL_DB2_FOLDERS}" CACHE STRING "Folders holding DBFilesClient\\ (';' between) for the corpus tests' tables")
# A list stays one environment value (';' escaped) and one argument (';' as $<SEMICOLON>), not split by CMake.
string(REPLACE ";" "\\;" WXL_CORPUS_LIST "${WXL_CORPUS_DIR}")
string(REPLACE ";" "\\;" WXL_DB2_LIST "${WXL_DB2_FOLDERS}")
string(REPLACE ";" "$<SEMICOLON>" WXL_CORPUS_ARG "${WXL_CORPUS_DIR}")
add_test(NAME wxl-modern-adt-corpus COMMAND wxl-modern-adt-corpus "${WXL_CORPUS_ARG}")
set_tests_properties(wxl-modern-adt-corpus PROPERTIES SKIP_RETURN_CODE 77 LABELS corpus)

# The split corpus fills the client's liquid and ground effect tables through wxl-db2's replaced loads (its package,
# optional: without it the corpus' liquids are checked only against a newer client's rows, WXL_LIQUID_ROWS).
find_package(wxl-db2-tables CONFIG)

# The native functions beside Wow.exe's own (skipped without $WXL_WOW_EXE).
file(GLOB WXL_MODERN_ADT_NATIVE CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/src/native/*.cpp" "${PROJECT_SOURCE_DIR}/src/bind/*.cpp"
     "${PROJECT_SOURCE_DIR}/src/draw/*.cpp" "${PROJECT_SOURCE_DIR}/src/far/*.cpp"
     "${PROJECT_SOURCE_DIR}/src/lights/*.cpp")
# Without the programs' build at start (src/draw/ProgramBuild.cpp, the Module's alone): the programs test builds it.
list(FILTER WXL_MODERN_ADT_NATIVE EXCLUDE REGEX "/(Install|ProgramBuild)\\.cpp$")
# The client's per-cell hole tests patched in the mapped Wow.exe (src/native/HolePatches.cpp's windows and detours).
set(WXL_MODERN_ADT_HOLE_PATCHES "${CMAKE_CURRENT_SOURCE_DIR}/HolePatchFixture.cpp")
wxl_add_stock_test(wxl-modern-adt-native SOURCES NativeStockTest.cpp ${WXL_MODERN_ADT_HOLE_PATCHES} ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-native PRIVATE "${PROJECT_SOURCE_DIR}/src")
wxl_add_unit_test(wxl-modern-adt-layer-side SOURCES LayerSideTest.cpp ${PROJECT_SOURCE_DIR}/src/bind/LayerSide.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src)

# Every reader of a chunk's holes, the client's patched and its whole-chunk ones on the load's 4x4 summary, and the
# ground query, beside Wow.exe's own (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-hole-cells SOURCES HoleCellsTest.cpp GroundQueryTest.cpp ${WXL_MODERN_ADT_HOLE_PATCHES}
                   ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-hole-cells PRIVATE "${PROJECT_SOURCE_DIR}/src")
wxl_add_stock_test(wxl-modern-adt-hole-chunks SOURCES HoleChunksTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-hole-chunks PRIVATE "${PROJECT_SOURCE_DIR}/src")

# Split tiles through the client's structures: one file vs split vs by FileDataID, and the stock tile through the
# native functions (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-split-tiles SOURCES SplitTileTest.cpp ${WXL_MODERN_ADT_HOLE_PATCHES} ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-split-tiles PRIVATE "${PROJECT_SOURCE_DIR}/src")
# A split tile's memory against its budget, and its reads' lifetime when purged or freed in flight.
wxl_add_stock_test(wxl-modern-adt-split-memory SOURCES SplitMemoryTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-split-memory PRIVATE "${PROJECT_SOURCE_DIR}/src")
# The split tiles' table past any count the client can hold, and a tile that cannot be taken refused whole: an empty
# tile the client reads, no header read at a wrong address (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-split-table SOURCES SplitTableTest.cpp ${WXL_MODERN_ADT_HOLE_PATCHES} ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-split-table PRIVATE "${PROJECT_SOURCE_DIR}/src")

# Every tile of a corpus through the split path, checked against the format readers (WXL_CORPUS_DIR, and
# WXL_LISTFILE for names by FileDataID; skipped without).
wxl_add_stock_test(wxl-modern-adt-split-corpus SOURCES SplitCorpus.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk wxl-modern-adt-format)
target_include_directories(wxl-modern-adt-split-corpus PRIVATE "${PROJECT_SOURCE_DIR}/src")
set(WXL_LISTFILE "$ENV{WXL_LISTFILE}" CACHE FILEPATH "A listfile (id;path) naming the corpus' files by FileDataID")
if(wxl-db2-tables_FOUND)
    target_link_libraries(wxl-modern-adt-split-corpus PRIVATE wxl-db2::tables)
    target_compile_definitions(wxl-modern-adt-split-corpus PRIVATE WXL_MODERN_ADT_DB2_TABLES)
endif()
set_tests_properties(wxl-modern-adt-split-corpus PROPERTIES LABELS corpus
                     ENVIRONMENT "WXL_CORPUS_DIR=${WXL_CORPUS_LIST};WXL_LISTFILE=${WXL_LISTFILE};WXL_DB2_FOLDERS=${WXL_DB2_LIST}")

# The readers of a chunk's layer count and of its tile's alpha scale beside Wow.exe's own, one-file and split
# (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-alpha-layers SOURCES AlphaLayersTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-alpha-layers PRIVATE "${PROJECT_SOURCE_DIR}/src")

# The low-detail map file beside Wow.exe's own, the client's layout and a newer one (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-wdl SOURCES WdlStockTest.cpp ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-wdl PRIVATE "${PROJECT_SOURCE_DIR}/src")
# Every .wdl of the corpora through the native load (WXL_CORPUS_DIR, folders separated by ';'; skipped without).
wxl_add_stock_test(wxl-modern-adt-wdl-corpus SOURCES WdlCorpus.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-wdl-corpus PRIVATE "${PROJECT_SOURCE_DIR}/src")
set_tests_properties(wxl-modern-adt-wdl-corpus PROPERTIES LABELS corpus
                     ENVIRONMENT "WXL_CORPUS_DIR=${WXL_CORPUS_LIST};WXL_LISTFILE=${WXL_LISTFILE};WXL_DB2_FOLDERS=${WXL_DB2_LIST}")
# A chunk's liquids beside Wow.exe's own: the client's formats byte for byte, the newer ones read where they lie,
# what the client's tables or the tile's data cannot take left out (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-liquids SOURCES LiquidsTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-liquids PRIVATE "${PROJECT_SOURCE_DIR}/src")
# Float results beside Wow.exe's own, bit for bit, on generated inputs: the natives', and the client's with its hole tests
# patched (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-x87 SOURCES X87Test.cpp X87PlacementTest.cpp ${WXL_MODERN_ADT_HOLE_PATCHES}
                   ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-x87 PRIVATE "${PROJECT_SOURCE_DIR}/src")
# The liquid material and settings banks and the viewer's liquid beside Wow.exe's own: the client's table byte for
# byte, a newer client's rows drawn by the client's materials (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-liquid-materials SOURCES LiquidMaterialsTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-liquid-materials PRIVATE "${PROJECT_SOURCE_DIR}/src")
# A tile's map object placement beside Wow.exe's own, the client's records byte for byte and a newer record's scale
# (WXL_STOCK_MODF: the client's own MODF records end to end, optional; skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-map-obj-scale SOURCES MapObjScaleTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-map-obj-scale PRIVATE "${PROJECT_SOURCE_DIR}/src")
set(WXL_STOCK_MODF "$ENV{WXL_STOCK_MODF}" CACHE FILEPATH "The client's own MODF records (64 bytes each, end to end)")
set_tests_properties(wxl-modern-adt-map-obj-scale PROPERTIES ENVIRONMENT "WXL_STOCK_MODF=${WXL_STOCK_MODF}")
# The map file's load beside Wow.exe's own: the client's layout and its global map object the same, bit for bit; a
# newer map's differences and the edge cases on the native alone (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-wdt SOURCES CleanroomWdtTest.cpp ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-wdt PRIVATE "${PROJECT_SOURCE_DIR}/src")

# A split tile's doodads made when the client could draw them, on made-up tiles: by distance, in file order, the map's
# sorted order, the per-frame cap, the loading screen, the guard, lifetimes (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-far-create SOURCES FarCreateTest.cpp ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-far-create PRIVATE "${PROJECT_SOURCE_DIR}/src")

# Far map objects on the horizon, on made-up tiles: the index, the client's horizon list, the occlusion heights through
# Wow.exe's own clip buffer, roots without levels, the group bound, lifetimes (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-far-horizon SOURCES FarHorizonTest.cpp ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-far-horizon PRIVATE "${PROJECT_SOURCE_DIR}/src")
# One map's densest tiles with FarCreate and a camera walked across them: the doodads the client would draw, beside
# those it draws with all made (WXL_SWEEP_MAP: a world/maps/<map> folder; skipped without it or $WXL_WOW_EXE).
set(WXL_SWEEP_MAP "$ENV{WXL_SWEEP_MAP}" CACHE PATH "A world/maps/<map> folder of split tiles with _obj1 for the far sweep")
wxl_add_stock_test(wxl-modern-adt-far-sweep SOURCES FarSweep.cpp ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-far-sweep PRIVATE "${PROJECT_SOURCE_DIR}/src")
set_tests_properties(wxl-modern-adt-far-sweep PROPERTIES LABELS corpus ENVIRONMENT "WXL_SWEEP_MAP=${WXL_SWEEP_MAP};WXL_LISTFILE=${WXL_LISTFILE}")

# The terrain's layer draws and chunk lists' draw beside Wow.exe's own, the device stood in for (skipped without
# $WXL_WOW_EXE); the layers past four, texture scale and upside-down ground on made-up retail chunks.
wxl_add_stock_test(wxl-modern-adt-draw SOURCES DrawStockTest.cpp ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-draw PRIVATE "${PROJECT_SOURCE_DIR}/src")
wxl_add_stock_test(wxl-modern-adt-layer-pass SOURCES LayerPassTest.cpp ${WXL_MODERN_ADT_NATIVE} LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-layer-pass PRIVATE "${PROJECT_SOURCE_DIR}/src")
# The height blend and the blend meshes on made-up retail chunks, beside the client's own draw where they do not
# apply, their programs compiled as the module compiles them at start (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-height-blend SOURCES HeightBlendTest.cpp HeightBlendDrawsTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   "${PROJECT_SOURCE_DIR}/src/draw/ProgramBuild.cpp" "${PROJECT_SOURCE_DIR}/src/draw/ProgramCache.cpp" LINK WarcraftXL::sdk)
wxl_modern_adt_embed_programs(wxl-modern-adt-height-blend)
target_include_directories(wxl-modern-adt-height-blend PRIVATE "${PROJECT_SOURCE_DIR}/src")
wxl_add_stock_test(wxl-modern-adt-blend-mesh SOURCES BlendMeshTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   "${PROJECT_SOURCE_DIR}/src/draw/ProgramBuild.cpp" "${PROJECT_SOURCE_DIR}/src/draw/ProgramCache.cpp" LINK WarcraftXL::sdk)
wxl_modern_adt_embed_programs(wxl-modern-adt-blend-mesh)
target_include_directories(wxl-modern-adt-blend-mesh PRIVATE "${PROJECT_SOURCE_DIR}/src")
# What the drawing features meet over corpora of maps, every chunk past four layers decoded as the pass decodes it
# (WXL_CORPUS_DIR, folders separated by ';'; skipped without).
add_executable(wxl-modern-adt-draw-corpus DrawCorpus.cpp DrawCorpusTile.cpp DrawCorpusBlend.cpp DrawCorpusHeight.cpp
               ${PROJECT_SOURCE_DIR}/src/draw/ExtraAlpha.cpp)
set_target_properties(wxl-modern-adt-draw-corpus PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_compile_definitions(wxl-modern-adt-draw-corpus PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_include_directories(wxl-modern-adt-draw-corpus PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(wxl-modern-adt-draw-corpus PRIVATE WarcraftXL::sdk)
add_test(NAME wxl-modern-adt-draw-corpus COMMAND wxl-modern-adt-draw-corpus "${WXL_CORPUS_ARG}")
set_tests_properties(wxl-modern-adt-draw-corpus PROPERTIES SKIP_RETURN_CODE 77 LABELS corpus ENVIRONMENT "WXL_LISTFILE=${WXL_LISTFILE}")
# A chunk's ground clutter and its doodads' models beside Wow.exe's own, the client's chunks bit for bit and a split
# tile's eight layers, holes and no-doodad cells (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-ground-effects SOURCES GroundEffectsTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-ground-effects PRIVATE "${PROJECT_SOURCE_DIR}/src")
wxl_add_stock_test(wxl-modern-adt-ground-split SOURCES GroundSplitTest.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-ground-split PRIVATE "${PROJECT_SOURCE_DIR}/src")

# The client's minimap name reader run again on a second translate table (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-minimap-names SOURCES MinimapNamesTest.cpp ${PROJECT_SOURCE_DIR}/src/bind/MinimapNames.cpp
                   LINK WarcraftXL::sdk)
target_include_directories(wxl-modern-adt-minimap-names PRIVATE "${PROJECT_SOURCE_DIR}/src")

# One map's map object placements end to end: every tile through the native load and refs into one set of client
# placements, each against Wow.exe's own placement of its record; the low-detail file's far objects beside them
# (WXL_PLACEMENT_MAP: one world/maps folder; skipped without).
set(WXL_PLACEMENT_MAP "$ENV{WXL_PLACEMENT_MAP}" CACHE PATH "A world/maps folder of one map for the placement check")
wxl_add_stock_test(wxl-modern-adt-placement-check SOURCES PlacementCheck.cpp ${WXL_MODERN_ADT_NATIVE}
                   LINK WarcraftXL::sdk wxl-modern-adt-format)
target_include_directories(wxl-modern-adt-placement-check PRIVATE "${PROJECT_SOURCE_DIR}/src")
set_tests_properties(wxl-modern-adt-placement-check PROPERTIES LABELS corpus
                     ENVIRONMENT "WXL_CORPUS_DIR=${WXL_PLACEMENT_MAP};WXL_LISTFILE=${WXL_LISTFILE}")

# The far object files: the reader, its pairing with the near records and the distance rules, on made-up files.
wxl_add_unit_test(wxl-modern-adt-far-rules SOURCES FarTest.cpp LINK wxl-modern-adt-far)
# Their reach by distance, the frustum's stretch, the pass over waiting lists, the guard, the per-tile table.
wxl_add_unit_test(wxl-modern-adt-far-defer SOURCES FarDeferTest.cpp LINK wxl-modern-adt-far)
# The rules' fade levels beside Wow.exe's own tables and its environment detail scaling (skipped without $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-far-fade SOURCES FarFadeTest.cpp LINK WarcraftXL::sdk wxl-modern-adt-far)
# Every far file of corpora of maps: read by tag, paired with its _obj0, its levels, its liquid heights against the
# root's liquids, its lod bytes counted (WXL_CORPUS_DIR, folders separated by ';'; skipped without).
add_executable(wxl-modern-adt-far-corpus FarCorpus.cpp)
set_target_properties(wxl-modern-adt-far-corpus PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_compile_definitions(wxl-modern-adt-far-corpus PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_link_libraries(wxl-modern-adt-far-corpus PRIVATE wxl-modern-adt-far)
add_test(NAME wxl-modern-adt-far-corpus COMMAND wxl-modern-adt-far-corpus "${WXL_CORPUS_ARG}")
set_tests_properties(wxl-modern-adt-far-corpus PROPERTIES SKIP_RETURN_CODE 77 LABELS corpus)
# A far doodad's fade level from its far bounds beside the one Wow.exe's own UpdateBounds gives its loaded model
# (WXL_CORPUS_DIR, and WXL_LISTFILE for names a map's own listfile lacks; skipped without them or $WXL_WOW_EXE).
wxl_add_stock_test(wxl-modern-adt-far-classes SOURCES FarClasses.cpp LINK wxl-modern-adt-far)
target_include_directories(wxl-modern-adt-far-classes PRIVATE "${PROJECT_SOURCE_DIR}/src")
set_tests_properties(wxl-modern-adt-far-classes PROPERTIES LABELS corpus
                     ENVIRONMENT "WXL_CORPUS_DIR=${WXL_CORPUS_LIST};WXL_LISTFILE=${WXL_LISTFILE}")

# A newer client texture blob laid for the client, the client hash and unload logic over it (WXL_TEXTURE_BLOB: a real
# <map>.tex, optional).
set(WXL_TEXTURE_BLOB "$ENV{WXL_TEXTURE_BLOB}" CACHE FILEPATH "A newer client .tex for the texture blob test")
wxl_add_unit_test(wxl-modern-adt-texture-blob SOURCES TextureBlobTest.cpp ${PROJECT_SOURCE_DIR}/src/bind/TextureBlob.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src ARGS "${WXL_TEXTURE_BLOB}")
wxl_add_stock_test(wxl-modern-adt-blob-stock SOURCES BlobStockTest.cpp LINK WarcraftXL::sdk)

# The extension's own programs: the families and the macros of their permutations, the container's form of a compiled
# program, every permutation of every family compiled through the SDK's helper (a vs_3_0 or ps_3_0 program reading its
# textures where its draw binds them) and read back from the cache, the blend mesh programs in the program interpreter
# (skipped, 77, without d3dcompiler_47.dll); with WXL_STOCK_SHADERS (a folder of the client's Pixel/ps_3_0/Terrain*.bls and
# Vertex/vs_3_0/Terrain.bls) the terrain programs also run beside the client's.
set(WXL_STOCK_SHADERS "$ENV{WXL_STOCK_SHADERS}" CACHE PATH "A folder of the client's Shaders (Pixel/ps_3_0, Vertex/vs_3_0) for the programs test")
wxl_add_unit_test(wxl-modern-adt-programs SOURCES ProgramsTest.cpp ProgramsFixture.cpp ProgramsTerrainTest.cpp
                  ProgramsBlendMeshTest.cpp ProgramsLightsVertexTest.cpp
                  "${PROJECT_SOURCE_DIR}/src/draw/ProgramBuild.cpp" "${PROJECT_SOURCE_DIR}/src/draw/ProgramCache.cpp"
                  "${PROJECT_SOURCE_DIR}/src/draw/ProgramCode.cpp" "${PROJECT_SOURCE_DIR}/src/draw/ProgramFamilies.cpp"
                  INCLUDE "${PROJECT_SOURCE_DIR}/src" LINK WarcraftXL::sdk ARGS "${WXL_STOCK_SHADERS}")
wxl_modern_adt_embed_programs(wxl-modern-adt-programs)
set_tests_properties(wxl-modern-adt-programs PROPERTIES SKIP_RETURN_CODE 77)
# The compiled programs' cache on disk: written, read back, a damaged or foreign file a miss and deleted, pruned.
wxl_add_unit_test(wxl-modern-adt-program-cache SOURCES ProgramCacheTest.cpp "${PROJECT_SOURCE_DIR}/src/draw/ProgramCache.cpp"
                  "${PROJECT_SOURCE_DIR}/src/draw/ProgramCode.cpp" INCLUDE "${PROJECT_SOURCE_DIR}/src")
# The retail water: its formulas against numbers from the disassembly. Given a folder of program containers (.bls) as an
# argument, it also runs them in the program interpreter; the build writes none (the programs compile when the extension starts).
wxl_add_unit_test(wxl-modern-adt-retail-water SOURCES RetailWaterTest.cpp RetailWaterNative.cpp RetailWaterPixel.cpp
                  RetailWaterSurface.cpp ${PROJECT_SOURCE_DIR}/src/water/WaterModel.cpp
                  ${PROJECT_SOURCE_DIR}/src/water/NativeWater.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src)
# The retail sound emitters: the client's grid, the rules, the lines, the index by chunk, and the rows read through the
# typed tables of wxl.db2, on made-up rows.
wxl_add_unit_test(wxl-modern-adt-sound-emitters SOURCES SoundEmittersTest.cpp LINK wxl-modern-adt-sound)

# The map lights of wxl.maplight packed for the renderer's shared lights (wxl.gxnative version 4): the 48-byte layout of a point
# and of a spot light. The map lights themselves (the file reader, the choice, the service) are the scene extension's tests.
wxl_add_unit_test(wxl-modern-adt-shared-lights SOURCES SharedLightsTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/NativeLight.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src)

# The retail water's own Direct3D 9 calls on a real hardware device (skipped, code 77, without one): the scene's copy and
# samplers, given back as the client's cache holds them, the device's Reset and Present vtable entries left in place.
# And the BC5 normal maps: a made-up BLP2 and, with WXL_BC5_BLP, a deployed one read and decoded; on the device, ATI2's
# support asked, a known block made as ATI2 and decoded, drawn and read back (which channel holds X), kept across a Reset.
set(WXL_BC5_BLP "$ENV{WXL_BC5_BLP}" CACHE FILEPATH "A deployed BC5 BLP (xtextures/11_toxicsludge/normals/version_02/fxntoxicsludge_1.blp)")
wxl_add_unit_test(wxl-modern-adt-water-device SOURCES WaterDeviceTest.cpp ${PROJECT_SOURCE_DIR}/src/water/WaterDevice.cpp
                  ${PROJECT_SOURCE_DIR}/src/water/Bc5Blp.cpp INCLUDE ${PROJECT_SOURCE_DIR}/src LINK d3d9 user32)
set_tests_properties(wxl-modern-adt-water-device PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "WXL_BC5_BLP=${WXL_BC5_BLP}")

# The fog passes' own Direct3D 9 calls on a real hardware device, their programs compiled as the module compiles them at
# start (skipped, code 77, without a device or without d3dcompiler_47.dll): the height fog and a fog volume, the fog wall,
# the volumetric fog, and a device Reset with the extension's default-pool objects alive then released.
set(WXL_MODERN_ADT_PROGRAM_LIBRARY "${PROJECT_SOURCE_DIR}/src/draw/ProgramBuild.cpp" "${PROJECT_SOURCE_DIR}/src/draw/ProgramCache.cpp"
    "${PROJECT_SOURCE_DIR}/src/draw/ProgramCode.cpp" "${PROJECT_SOURCE_DIR}/src/draw/ProgramFamilies.cpp" "${PROJECT_SOURCE_DIR}/src/draw/ProgramLibrary.cpp")
wxl_add_unit_test(wxl-modern-adt-fog-device SOURCES FogDeviceTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/FogDevice.cpp ${WXL_MODERN_ADT_PROGRAM_LIBRARY}
                  INCLUDE ${PROJECT_SOURCE_DIR}/src LINK WarcraftXL::sdk d3d9 user32)
wxl_add_unit_test(wxl-modern-adt-fog-wall-device SOURCES FogWallDeviceTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/FogWallDevice.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/FogWallShape.cpp ${WXL_MODERN_ADT_PROGRAM_LIBRARY} INCLUDE ${PROJECT_SOURCE_DIR}/src LINK WarcraftXL::sdk d3d9 user32)
wxl_add_unit_test(wxl-modern-adt-volume-fog-device SOURCES VolumeFogDeviceTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/VolumeFogDevice.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/VolumeFogData.cpp ${WXL_MODERN_ADT_PROGRAM_LIBRARY} INCLUDE ${PROJECT_SOURCE_DIR}/src LINK WarcraftXL::sdk d3d9 user32)
wxl_add_unit_test(wxl-modern-adt-device-reset SOURCES DeviceResetTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/VolumeFogDevice.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/VolumeFogData.cpp ${PROJECT_SOURCE_DIR}/src/water/WaterDevice.cpp ${PROJECT_SOURCE_DIR}/src/water/Bc5Blp.cpp
                  ${WXL_MODERN_ADT_PROGRAM_LIBRARY} INCLUDE ${PROJECT_SOURCE_DIR}/src LINK WarcraftXL::sdk d3d9 user32)
foreach(test wxl-modern-adt-fog-device wxl-modern-adt-fog-wall-device wxl-modern-adt-volume-fog-device wxl-modern-adt-device-reset)
    wxl_modern_adt_embed_programs(${test})
    set_tests_properties(${test} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()

# A character's water effects: the retail rows read through the typed tables of wxl.db2 and the client's record they
# become, on made-up rows.
wxl_add_unit_test(wxl-modern-adt-water-effects SOURCES WaterEffectsTest.cpp ${PROJECT_SOURCE_DIR}/src/effects/Sprays.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src)

# The retail fog's drawing: the height fog of the records wxl.scene.fog publishes against numbers from the disassembly, the
# fog volumes' formulas and surface, the native pass's parameter block.
wxl_add_unit_test(wxl-modern-adt-retail-fog SOURCES RetailFogTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/LiquidFogModel.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src)
# The fog wall at a map's frontier: the shapes' signed distance, its grid and coding, the march, the server's boundary file.
# The fog styles of the drawing: the file read or refused, the style chosen by map, zone, area and place, the shipped
# fog_styles.json giving the wall and the volumes as shipped but on map 2863.
wxl_add_unit_test(wxl-modern-adt-fog-styles SOURCES FogStylesTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/FogStyles.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(wxl-modern-adt-fog-styles PRIVATE "WXL_FOG_STYLES_FILE=\"${PROJECT_SOURCE_DIR}/fog_styles.json\"")

wxl_add_unit_test(wxl-modern-adt-fog-wall SOURCES FogWallTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/FogWallShape.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/FogWallFrontier.cpp INCLUDE ${PROJECT_SOURCE_DIR}/src)
# The fog wall's frontier from impassable chunks: a made-up mask's distances, its field, the native program's block and
# samples, and the volumetric block with the field as its frontier.
wxl_add_unit_test(wxl-modern-adt-fog-wall-chunks SOURCES FogWallChunksTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/FogWallChunks.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/FogWallShape.cpp ${PROJECT_SOURCE_DIR}/src/fog/VolumetricFog.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/VolumetricFogTwin.cpp ${PROJECT_SOURCE_DIR}/src/fog/VolumeFogData.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src)
# The volumetric fog: the froxels' grid, the parameter block as the native programs read it, the plain wall's
# density and integrated volume against the Direct3D 9 wall's.
wxl_add_unit_test(wxl-modern-adt-volumetric-fog SOURCES VolumetricFogTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/VolumetricFog.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/VolumetricFogTwin.cpp ${PROJECT_SOURCE_DIR}/src/fog/FogWallShape.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/FogWallChunks.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/VolumeFogData.cpp
                  INCLUDE ${PROJECT_SOURCE_DIR}/src)
# The volumetric fogs' data: _fogs.wdt read from a made-up file and, with WXL_FOGS_DIR (a world/maps/2706 folder), from map
# 2706's own; the boxes, rays, fades, noise and the lamps' grid summed from made-up wxl.maplight lamps (the surfaces' curve).
set(WXL_FOGS_DIR "$ENV{WXL_FOGS_DIR}" CACHE PATH "A world/maps/2706 folder holding 2706_fogs.wdt")
wxl_add_unit_test(wxl-modern-adt-volume-fog SOURCES VolumeFogTest.cpp ${PROJECT_SOURCE_DIR}/src/fog/VolumeFogData.cpp
                  ${PROJECT_SOURCE_DIR}/src/fog/VolumeLightGrid.cpp INCLUDE ${PROJECT_SOURCE_DIR}/src)
set_tests_properties(wxl-modern-adt-volume-fog PROPERTIES ENVIRONMENT "WXL_FOGS_DIR=${WXL_FOGS_DIR}")
