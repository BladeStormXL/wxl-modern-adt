# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
project(wxl-modern-adt LANGUAGES CXX)

find_package(WarcraftXL 1.2 CONFIG REQUIRED)

file(GLOB_RECURSE WXL_MODERN_ADT_SRC CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

# The readers alone (no client code): linked by the DLL and by the tests.
file(GLOB_RECURSE WXL_MODERN_ADT_FORMAT CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/format/*.cpp")
add_library(wxl-modern-adt-format STATIC ${WXL_MODERN_ADT_FORMAT})
set_target_properties(wxl-modern-adt-format PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(wxl-modern-adt-format PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(wxl-modern-adt-format PUBLIC WarcraftXL::sdk)
list(REMOVE_ITEM WXL_MODERN_ADT_SRC ${WXL_MODERN_ADT_FORMAT})

# The far object files and what distance decides for their placements (no client code): linked by the DLL and the tests.
file(GLOB_RECURSE WXL_MODERN_ADT_FAR CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/far/*.cpp")
add_library(wxl-modern-adt-far STATIC ${WXL_MODERN_ADT_FAR})
set_target_properties(wxl-modern-adt-far PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(wxl-modern-adt-far PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(wxl-modern-adt-far PUBLIC WarcraftXL::sdk)
list(REMOVE_ITEM WXL_MODERN_ADT_SRC ${WXL_MODERN_ADT_FAR})

# The retail sound emitters as rows (the typed tables of wxl.db2) and their place on the map grid (no client code;
# src/sound/play/ is the client's side, in the DLL): linked by the DLL and the tests.
file(GLOB WXL_MODERN_ADT_SOUND CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/sound/*.cpp")
add_library(wxl-modern-adt-sound STATIC ${WXL_MODERN_ADT_SOUND})
set_target_properties(wxl-modern-adt-sound PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_include_directories(wxl-modern-adt-sound PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(wxl-modern-adt-sound PUBLIC WarcraftXL::sdk)
list(REMOVE_ITEM WXL_MODERN_ADT_SRC ${WXL_MODERN_ADT_SOUND})

wxl_add_extension(wxl-modern-adt
    SOURCES ${WXL_MODERN_ADT_SRC}
    MANIFEST wxl.json
    SETTINGS src/native/NativeSettings.hpp
             src/far/FarSettings.hpp
             src/fog/FogSettings.hpp
             src/water/WaterSettings.hpp
             src/sound/SoundSettings.hpp
             src/draw/DiagnosticsSettings.hpp
    LINK WarcraftXL::offsets wxl-modern-adt-format wxl-modern-adt-far wxl-modern-adt-sound)
target_include_directories(wxl-modern-adt PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

# The extension's own Direct3D 9 programs: the HLSL of programs/ (the terrain families, the blend meshes, the retail water
# and surface liquids) and of shaders/ (the fog passes, and RetailFog.hlsli they include) embedded as text
# (TerrainPixel.hlsl.hpp and the others, constants kTerrainPixelHlsl and the others) and compiled to shader model 3.0 when
# the extension starts (src/draw/ProgramBuild.cpp, cached under the client's Cache\wxl-modern-adt). A feature whose
# programs are not ready draws with the client's programs or stays off (src/draw/ProgramLibrary.hpp). Every target that
# builds src/draw/ProgramBuild.cpp embeds them.
#
# The embedded headers change at configure time, and the Visual Studio generators cannot make an object depend on them
# (OBJECT_DEPENDS is for Makefiles and Ninja; MSBuild's own tracking of the headers missed them, and a test kept an old
# fog wall). So the file that includes them, ProgramBuild.cpp, is compiled with a hash of the programs' texts on its
# command line: a program's change changes the command, and every generator compiles it again.
function(wxl_modern_adt_embed_programs target)
    set(texts "")
    foreach(name BlendMesh RetailSurface RetailWater TerrainPixel TerrainVertex)
        wxl_embed_text(${target} "${name}.hlsl.hpp" "k${name}Hlsl" "${PROJECT_SOURCE_DIR}/programs/${name}.hlsl")
        list(APPEND texts "${PROJECT_SOURCE_DIR}/programs/${name}.hlsl")
    endforeach()
    foreach(name FogVolume FogWall RetailFog VolumeFogComposite VolumeFogMarch)
        wxl_embed_text(${target} "${name}.hlsl.hpp" "k${name}Hlsl" "${PROJECT_SOURCE_DIR}/shaders/${name}.hlsl")
        list(APPEND texts "${PROJECT_SOURCE_DIR}/shaders/${name}.hlsl")
    endforeach()
    wxl_embed_text(${target} "RetailFog.hlsli.hpp" "kRetailFogHlsli" "${PROJECT_SOURCE_DIR}/shaders/RetailFog.hlsli")
    list(APPEND texts "${PROJECT_SOURCE_DIR}/shaders/RetailFog.hlsli")
    set(all "")
    foreach(text IN LISTS texts)
        file(SHA256 "${text}" one)
        string(APPEND all "${one}")
    endforeach()
    string(SHA256 hash "${all}")
    string(SUBSTRING "${hash}" 0 16 hash)
    set_source_files_properties("${PROJECT_SOURCE_DIR}/src/draw/ProgramBuild.cpp" TARGET_DIRECTORY ${target}
        PROPERTIES COMPILE_DEFINITIONS "WXL_MODERN_ADT_PROGRAMS_TEXT=0x${hash}ull")
endfunction()
wxl_modern_adt_embed_programs(wxl-modern-adt)

set(WXL_MODERN_ADT_OUTPUT_DIR "${CMAKE_BINARY_DIR}/Extensions/wxl-modern-adt")

# The fog styles of the drawing (fog/FogStyles.hpp: the wall and the volumes; the height fog's are the scene extension's):
# the file the extension reads beside its DLL, copied beside the build's DLL and installed with it.
set(WXL_MODERN_ADT_FOG_STYLES "${CMAKE_CURRENT_SOURCE_DIR}/fog_styles.json")
configure_file("${WXL_MODERN_ADT_FOG_STYLES}" "${WXL_MODERN_ADT_OUTPUT_DIR}/fog_styles.json" COPYONLY)
install(FILES "${WXL_MODERN_ADT_FOG_STYLES}" DESTINATION "Extensions/wxl-modern-adt")

enable_testing()

# The native programs (wxl.gxnative, run by the Vulkan renderer): shaders/native/*.hlsl to SPIR-V beside the DLL.
wxl_add_native_programs(wxl-modern-adt NAME wxl-modern-adt DIR shaders/native DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/RetailFog.hlsli")

wxl_add_load_test(wxl-modern-adt)
add_subdirectory(tests)
