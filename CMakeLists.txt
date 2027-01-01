cmake_minimum_required(VERSION 3.20)
project(NeoTS2 VERSION 0.4.9 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(NEOTS2_RELEASE "Stamp this build as the release in project() above, not a -dev build (see docs/code-guide.md)" OFF)
option(NEOTS2_FUZZ "Build libFuzzer targets with AddressSanitizer instead of the tools" OFF)
option(NEOTS2_ASAN "Build everything with AddressSanitizer, to catch memory errors while testing" OFF)
option(NEOTS2_COVERAGE "Measure which lines the tests run (Clang only; see tools/coverage.ps1)" OFF)
option(NEOTS2_STRICT "Treat compiler warnings as errors" OFF)
option(NEOTS2_HARDEN "Build with Windows exploit protections (Control Flow Guard, CET shadow stacks)" ON)
option(NEOTS2_ANALYZE "Run the compiler's code analysis on our code (MSVC; slow, for a separate check build)" OFF)
# Off, builds take longer but each build folder is about 2 GB smaller.
# Tools that read the exported compile commands, such as clang-tidy, can't use the compiler's headers.
set(NEOTS2_PCH_DEFAULT OFF)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND NOT NEOTS2_FUZZ AND NOT NEOTS2_ANALYZE AND NOT CMAKE_EXPORT_COMPILE_COMMANDS)
    set(NEOTS2_PCH_DEFAULT ON)
endif()
option(NEOTS2_PCH "Read the headers most files share once, as precompiled headers" ${NEOTS2_PCH_DEFAULT})
option(NEOTS2_STL_CHECKS "Check every index into standard containers (vector, array, span, string...) in all builds" ON)
# Crash reports on Linux and macOS need Crashpad, downloaded when CMake runs (and libcurl's headers on
# Linux). On by default in release builds only, so other builds need neither.
option(NEOTS2_CRASHPAD "Catch crashes on Linux and macOS with Crashpad, for crash reports" ${NEOTS2_RELEASE})

# An index past a container's end stops the program at once instead of reading or writing memory
# it shouldn't, so a bug a broken file reaches can't go further. Each standard library has its own switch.
if(NEOTS2_STL_CHECKS)
    add_compile_definitions(_MSVC_STL_HARDENING=1 _GLIBCXX_ASSERTIONS _LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST)
endif()

if(NEOTS2_FUZZ)
    if(MSVC)
        add_compile_options(/fsanitize=address /fsanitize=fuzzer /Zi)
        add_link_options(/INCREMENTAL:NO /DEBUG)
    else()
        add_compile_options(-fsanitize=address,fuzzer-no-link -g)
        add_link_options(-fsanitize=address,fuzzer)
    endif()
endif()

if(NEOTS2_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "NEOTS2_COVERAGE needs Clang (clang-cl on Windows)")
    endif()
    add_compile_options(-fprofile-instr-generate -fcoverage-mapping)
    if(MSVC)
        # clang-cl doesn't link its profile runtime itself when the linker is run directly.
        execute_process(COMMAND ${CMAKE_CXX_COMPILER} /clang:-print-resource-dir OUTPUT_VARIABLE clang_resources
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
        link_libraries("${clang_resources}/lib/windows/clang_rt.profile-x86_64.lib")
    else()
        add_link_options(-fprofile-instr-generate)
    endif()
endif()

if(NEOTS2_ASAN)
    if(MSVC)
        add_compile_options(/fsanitize=address /Zi)
        add_link_options(/INCREMENTAL:NO /DEBUG)
    else()
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

# Exploit protections for the programs people run, so that a bug a crafted file reaches is much harder
# to turn into running code. Test builds with sanitizers or coverage leave them out.
if(NEOTS2_HARDEN AND MSVC AND NOT NEOTS2_FUZZ AND NOT NEOTS2_ASAN AND NOT NEOTS2_COVERAGE)
    add_compile_options(/guard:cf)
    add_link_options(/guard:cf /CETCOMPAT /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT)
endif()

# Symbols for release builds too, so the crash reports testers send can be read (keep each release's
# .pdb files; they needn't ship). /OPT keeps the program as small and fast as without them.
if(MSVC AND NOT NEOTS2_FUZZ AND NOT NEOTS2_ASAN AND NOT NEOTS2_COVERAGE)
    # /FS: several compilers (or builds) may write one .pdb at once.
    add_compile_options($<$<CONFIG:Release>:/Zi> $<$<CONFIG:Release>:/FS>)
    # /PDBALTPATH keeps the build folder's path out of the exe. The linker's own %_PDB% gets extra percent signs
    # from Visual Studio's project files.
    add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>
                     $<$<CONFIG:Release>:/PDBALTPATH:$<TARGET_PROPERTY:NAME>.pdb>)
endif()

# The larger source files have more sections than an object file allows by default, more so in
# debug, sanitizer and fuzz builds.
if(MSVC)
    add_compile_options(/bigobj)
endif()

# The same on Linux and macOS when crashes are caught there: debug info, and on Linux a build id that
# matches a crash dump to its symbols. The packaging scripts keep the symbols and strip the programs.
if(NEOTS2_CRASHPAD AND NOT WIN32)
    add_compile_options($<$<CONFIG:Release>:-g>)
    if(NOT APPLE)
        add_link_options(-Wl,--build-id)
    endif()
endif()

# /MP compiles a project's files side by side. Without it Visual Studio builds them one at a time.
if(MSVC)
    add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/MP>)
endif()

find_package(Threads REQUIRED)
add_library(project_warnings INTERFACE)
target_link_libraries(project_warnings INTERFACE Threads::Threads)
if(MSVC)
    # /sdl: extra security checks and warnings in our own code (third-party code is left as it is).
    target_compile_options(project_warnings INTERFACE /W4 /permissive- /utf-8 $<$<CXX_COMPILER_ID:MSVC>:/sdl>
                           $<$<BOOL:${NEOTS2_STRICT}>:/WX>)
else()
    target_compile_options(project_warnings INTERFACE -Wall -Wextra -Wpedantic $<$<BOOL:${NEOTS2_STRICT}>:-Werror>)
endif()
# The compiler's code analysis on our own code (headers in <> such as SDL's and the standard library's
# are left out). Much slower to build, so for an occasional check build of its own, not every build.
if(NEOTS2_ANALYZE AND MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(project_warnings INTERFACE /analyze /analyze:external- /external:anglebrackets /external:W0)
endif()
# Float maths rounded step by step, never fused into one multiply-add, so results that copy the
# game's exactly (the indoor lighting, for one) come out the same with every compiler. MSVC already
# does this.
if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(project_warnings INTERFACE /clang:-ffp-contract=off)
elseif(NOT MSVC)
    target_compile_options(project_warnings INTERFACE -ffp-contract=off)
endif()

# Speex 1.2.1 (BSD, licence in third_party/licenses), fetched at its release tag: decodes the SPX1 voice
# resources. Its source tree has no CMake build, so only the decoder's files are compiled here.
include(FetchContent)
FetchContent_Declare(speex GIT_REPOSITORY https://github.com/xiph/speex.git
                     GIT_TAG 5dceaaf3e23ee7fd17c80cb5f02a838fd6c18e01  # Speex-1.2.1
                     SOURCE_SUBDIR no-cmake-build)
FetchContent_MakeAvailable(speex)
# What its configure step writes: the sized integer types.
file(WRITE ${CMAKE_BINARY_DIR}/speex_generated/speex_config_types.h
"#ifndef __SPEEX_TYPES_H__
#define __SPEEX_TYPES_H__
#include <stdint.h>
typedef int16_t spx_int16_t;
typedef uint16_t spx_uint16_t;
typedef int32_t spx_int32_t;
typedef uint32_t spx_uint32_t;
#endif
")
set(SPEEX_SOURCES bits cb_search exc_10_16_table exc_10_32_table exc_20_32_table exc_5_256_table exc_5_64_table
    exc_8_128_table filters gain_table gain_table_lbr hexc_10_32_table hexc_table high_lsp_tables lpc lsp
    lsp_tables_nb ltp modes modes_wb nb_celp quant_lsp sb_celp speex speex_callbacks speex_header stereo vbr vq window)
list(TRANSFORM SPEEX_SOURCES PREPEND ${speex_SOURCE_DIR}/libspeex/)
list(TRANSFORM SPEEX_SOURCES APPEND .c)
add_library(speex STATIC ${SPEEX_SOURCES})
target_include_directories(speex PUBLIC ${speex_SOURCE_DIR}/include ${CMAKE_BINARY_DIR}/speex_generated)
if(MSVC)
    # MSVC's C has no variable-length arrays; Speex's USE_ALLOCA path uses _alloca.
    target_compile_definitions(speex PRIVATE FLOATING_POINT USE_ALLOCA EXPORT=)
    target_compile_options(speex PRIVATE /W0)
else()
    target_compile_definitions(speex PRIVATE FLOATING_POINT VAR_ARRAYS EXPORT=)
    target_compile_options(speex PRIVATE -w)
endif()

# minimp3 (CC0, header only), fetched at a pinned commit: decodes the MP3 music.
FetchContent_Declare(minimp3 GIT_REPOSITORY https://github.com/lieff/minimp3.git
                     GIT_TAG a2ad968c94819fb98589cca8026e0a57958c963c
                     SOURCE_SUBDIR no-cmake-build)
FetchContent_MakeAvailable(minimp3)
add_library(minimp3 INTERFACE)
target_include_directories(minimp3 SYSTEM INTERFACE ${minimp3_SOURCE_DIR})

# The original Lua 5.0.3 interpreter, for the game's object scripts (third-party, MIT).
file(GLOB LUA_SOURCES third_party/lua-5.0.3/src/*.c third_party/lua-5.0.3/src/lib/*.c)
# Its memory goes through src/sim/lua_memory.c, which caps how much one script state may hold.
# It is built as C++ so that its errors are exceptions (src/sim/lua_error.h): a longjmp would skip
# the destructors of C++ functions that call it.
add_library(lua50 STATIC ${LUA_SOURCES} src/sim/lua_memory.c)
set_source_files_properties(${LUA_SOURCES} src/sim/lua_memory.c PROPERTIES LANGUAGE CXX)
target_include_directories(lua50 PUBLIC third_party/lua-5.0.3/include PRIVATE third_party/lua-5.0.3/src)
if(MSVC)
    target_compile_options(lua50 PRIVATE /W0 /FI${CMAKE_CURRENT_SOURCE_DIR}/src/sim/lua_memory.h
                                         /FI${CMAKE_CURRENT_SOURCE_DIR}/src/sim/lua_error.h)
    target_compile_definitions(lua50 PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(lua50 PRIVATE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/src/sim/lua_memory.h"
                                         "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/src/sim/lua_error.h")
endif()

# The run's log and the text of crash reports.
add_library(ts2diag src/diag/log.cpp src/diag/report.cpp src/diag/timing.cpp src/diag/upload.cpp src/diag/user.cpp)
target_include_directories(ts2diag PUBLIC src)
target_link_libraries(ts2diag PRIVATE project_warnings)

# Finds the game's installs and save folders without opening any game file. The launcher uses it,
# so it must never link the engine's other libraries.
add_library(ts2paths src/paths/steam_files.cpp src/paths/game_folders.cpp src/paths/save_folders.cpp
            src/paths/new_save_folder.cpp src/paths/registered_packs.cpp src/paths/languages.cpp src/paths/any_case.cpp
            src/paths/free_space.cpp)
target_include_directories(ts2paths PUBLIC src)
target_link_libraries(ts2paths PRIVATE project_warnings)
if(WIN32)
    target_sources(ts2paths PRIVATE src/paths/windows_folders.cpp)
    target_link_libraries(ts2paths PRIVATE shell32 ole32)
endif()

# The launcher's settings file, its look at release numbers and the settings it shares with the game. Like ts2paths, it must never link the engine's other libraries.
add_library(ts2settings src/settings/launcher_settings.cpp src/settings/newer_release.cpp src/settings/props_file.cpp
            src/settings/screen_choice.cpp)
target_include_directories(ts2settings PUBLIC src)
target_link_libraries(ts2settings PRIVATE ts2diag project_warnings)

add_library(ts2formats
    src/formats/movie.cpp
    src/formats/texture_writer.cpp
    src/formats/array3d.cpp
    src/formats/terrain.cpp
    src/formats/fami.cpp
    src/formats/famt.cpp
    src/formats/swaf.cpp
    src/formats/object_archive.cpp
    src/formats/want_trees.cpp
    src/formats/propset.cpp
    src/formats/png_encode.cpp
    src/formats/sims2pack.cpp
    src/formats/pe_version.cpp
    src/formats/anim.cpp
    src/formats/face_shape.cpp
    src/formats/rcol.cpp
    src/formats/reference_list.cpp
    src/formats/ttab.cpp
    src/formats/luascript.cpp
    src/formats/sdsc.cpp
    src/formats/slot.cpp
    src/formats/objf.cpp
    src/formats/simi.cpp
    src/formats/guid_table.cpp
    src/formats/neighbor_remap.cpp
    src/formats/package_index_order.cpp
    src/formats/business.cpp
    src/formats/weather.cpp
    src/formats/neighborhood_id.cpp
    src/formats/srel.cpp
    src/formats/ngbh.cpp
    src/formats/datatables.cpp
    src/formats/scenegraph.cpp
    src/formats/texture_float.cpp
    src/formats/dxt_mips.cpp
    src/formats/bcon.cpp
    src/formats/fcns.cpp
    src/formats/bhav.cpp
    src/formats/dbpf.cpp
    src/formats/dbpf_append.cpp
    src/formats/dbpf_writer.cpp
    src/formats/glob.cpp
    src/formats/hash.cpp
    src/formats/objd.cpp
    src/formats/objm.cpp
    src/formats/objt.cpp
    src/formats/po.cpp
    src/formats/qfs.cpp
    src/formats/resource_types.cpp
    src/formats/str.cpp
    src/formats/stringmap.cpp
    src/formats/namemap.cpp
    src/formats/fencepostlayer.cpp
    src/formats/roofs.cpp
    src/formats/walllayer.cpp
    src/formats/wallgraph.cpp
    src/formats/xobj.cpp
    src/formats/tga.cpp
    src/formats/reia.cpp
    src/formats/nhood_terrain.cpp
    src/formats/camera_config.cpp
    src/formats/cinematic_scene.cpp
    src/formats/cobject.cpp
    src/formats/cobject_record.cpp
    src/formats/lot_grid.cpp
    src/formats/world_db.cpp
    src/formats/lot_records.cpp
    src/formats/nhood_paint_rules.cpp
    src/formats/lot_description.cpp
    src/formats/nhood_objects.cpp
    src/formats/city_file.cpp
    src/formats/effects.cpp
    src/formats/effects_script.cpp
    src/formats/effects_script_blocks.cpp
    src/formats/effects_script_line.cpp
    src/formats/effects_script_particles.cpp
    src/formats/ui_script.cpp
    src/formats/cursor.cpp
    src/formats/saved_camera.cpp
)
target_include_directories(ts2formats PUBLIC src)
# The game's DXT writing rounds toward zero inside its loops, which GCC keeps only with this flag.
set_source_files_properties(src/formats/texture_float.cpp PROPERTIES COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:GNU>:-frounding-math>")
# stb_image (third-party, public domain / MIT) decodes the UI's PNG and bitmap images; jpeg.cpp
# decodes JPEGs as the game does, stb taking the kinds it does not read. stb_dxt (the same) compresses
# High lot imposter pictures and the recolours players make.
add_library(stb_image STATIC src/formats/image.cpp src/formats/jpeg.cpp src/formats/jpeg_encode.cpp src/formats/dxt_encode.cpp)
target_include_directories(stb_image PRIVATE src third_party/stb)
target_link_libraries(ts2formats PUBLIC stb_image)
# image.cpp calls tga::decode, which is in ts2formats. The two static libraries need each other, so
# CMake repeats them on the link line; without this GNU ld, which reads archives once in order, fails.
target_link_libraries(stb_image PRIVATE ts2formats)
target_link_libraries(ts2formats PRIVATE project_warnings)

add_library(ts2content
    src/content/animation_lists.cpp
    src/content/groups_cache.cpp
    src/content/install.cpp
    src/content/added_packages.cpp
    src/content/script_includes.cpp
    src/content/game_tips.cpp
    src/content/save_folder.cpp
    src/content/delete_neighborhood.cpp
    src/content/save_writer.cpp
    src/content/thumbnail_merge.cpp
    src/content/lot_import.cpp
    src/content/cameras.cpp src/content/lot_snapshots.cpp
    src/content/story_album.cpp
    src/content/snapshot_files.cpp
    src/content/family_snapshot.cpp
    src/content/photo_album.cpp
    src/content/video_capture.cpp
    src/content/user_props.cpp
    src/content/lighting.cpp
    src/content/lighting_state.cpp
    src/content/covering_catalog.cpp
    src/content/building_value.cpp
    src/content/covering_colors.cpp
    src/content/object_thumbnails.cpp
    src/content/material_scripts.cpp
    src/content/nhood_catalog.cpp
    src/content/build_scripts.cpp
    src/content/missing_walls.cpp
    src/content/wall_manager.cpp
    src/content/floor_edit.cpp
    src/content/awnings.cpp
    src/content/awning_edit.cpp
    src/content/storeys.cpp
    src/content/round_pool_corner.cpp
    src/content/terrain_edit.cpp
    src/content/terrain_brush.cpp
    src/content/seabed_paint.cpp
    src/content/cliff_paint.cpp
    src/content/ground_paints.cpp
    src/content/paint_brush.cpp
    src/content/ini_numbers.cpp
    src/content/wall_check.cpp
    src/content/stair_plan.cpp
    src/content/lot.cpp
    src/content/lot_pictures.cpp
    src/content/pencil_sketch.cpp
    src/content/custom_picture.cpp
    src/content/lot_build_save.cpp
    src/content/family_friends.cpp
    src/content/neighborhood.cpp
    src/content/household_wardrobes.cpp
    src/content/gift_codes.cpp
    src/content/genetics_catalog.cpp
    src/content/recolour_catalog.cpp
    src/content/material_shine.cpp
    src/content/recolour_name.cpp
    src/content/recolour_package.cpp
    src/content/text_tokens.cpp
    src/content/wants.cpp
    src/content/broadcasts.cpp
    src/content/scripts.cpp
    src/content/resource_index.cpp
    src/content/custom_sets.cpp
    src/content/download_scripts.cpp
    src/content/downloads.cpp
    src/content/lot_content.cpp
    src/content/download_index.cpp
    src/content/ui_data.cpp
    src/content/college_marks.cpp
    src/content/ui_meters.cpp
    src/content/date_meter.cpp
    src/content/turn_ons.cpp
    src/content/ui_queue.cpp
    src/content/ui_text.cpp
    src/content/target_pictures.cpp
    src/audio/wav.cpp
    src/audio/xa.cpp
    src/audio/movie_sound.cpp
    src/audio/spx.cpp
    src/audio/mp3.cpp
    src/audio/music.cpp
    src/audio/music_switch.cpp
    src/audio/custom_stations.cpp
    src/audio/song_settings.cpp
    src/audio/song_titles.cpp
    src/audio/bank.cpp
    src/audio/names.cpp
    src/audio/time_stretch.cpp
    src/audio/track.cpp
    src/audio/mix.cpp
    src/audio/audio_config.cpp
    src/audio/manager.cpp
    src/audio/ambience.cpp
    src/audio/ambient_score.cpp
    src/audio/stitcher.cpp
)
target_link_libraries(ts2content PUBLIC ts2formats ts2diag ts2paths ts2settings PRIVATE project_warnings speex minimp3)

add_library(ts2sim
    src/sim/index_code_source.cpp
    src/sim/lot_world.cpp
    src/sim/custom_use.cpp
    src/sim/recolour_rows.cpp
    src/sim/lifetime_benefits.cpp
    src/sim/want_refill.cpp
    src/sim/selection.cpp
    src/sim/lot_simulation.cpp
    src/sim/lot_value.cpp
    src/sim/stair_railing.cpp
    src/sim/lot_save.cpp
    src/sim/lot_save_interactions.cpp
    src/sim/lot_save_map.cpp
    src/sim/lot_save_objects.cpp
    src/sim/lot_save_outfits.cpp
    src/sim/lot_save_scene.cpp
    src/sim/lot_save_tiles.cpp
    src/sim/character_file.cpp
    src/sim/character_look.cpp
    src/sim/character_models.cpp
    src/sim/newborn_file.cpp
    src/sim/new_breed.cpp
    src/sim/pet_look_edit.cpp
    src/sim/sewn_outfit.cpp
    src/sim/young_adult_file.cpp
    src/sim/pet_file.cpp
    src/sim/pet_steps.cpp
    src/sim/newborn_save.cpp
    src/sim/hood_save.cpp
    src/sim/hood_save_made.cpp
    src/sim/hood_save_neighbors.cpp
    src/sim/sim_groups.cpp
    src/sim/lot_bulldoze.cpp
    src/sim/family_funds.cpp
    src/sim/household_combine.cpp
    src/sim/send_to_college.cpp
    src/sim/move_out.cpp
    src/sim/clear_place.cpp
    src/sim/delete_place.cpp
    src/sim/move_in_rules.cpp
    src/sim/neighbor_lot_click.cpp
    src/sim/empty_lot.cpp
    src/sim/lot_move.cpp
    src/sim/lot_move_roads.cpp
    src/sim/decoration_place.cpp
    src/sim/house_move.cpp
    src/sim/lot_household.cpp
    src/sim/lot_pack.cpp
    src/sim/lot_pack_household.cpp
    src/sim/lot_place.cpp
    src/sim/ground_edit.cpp
    src/sim/lot_first_entry.cpp
    src/sim/sub_neighborhood.cpp
    src/sim/city_import.cpp
    src/sim/new_neighborhood.cpp
    src/sim/made_household.cpp src/sim/made_pet.cpp src/sim/pet_size.cpp
    src/sim/made_wardrobe.cpp
    src/sim/template_households.cpp
    src/sim/template_records.cpp
    src/sim/template_lots.cpp
    src/sim/hood_first_load.cpp
    src/sim/hood_objects.cpp
    src/sim/template_wardrobes.cpp
    src/sim/template_sims.cpp
    src/sim/game_wide_save.cpp
    src/sim/family_picture.cpp
    src/sim/relationship_table.cpp
    src/sim/lot_save_types.cpp
    src/sim/look_at.cpp
    src/sim/ground_click.cpp
    src/sim/beach_objects.cpp
    src/sim/beach_shape.cpp
    src/sim/route_portals.cpp
    src/sim/step_over.cpp
    src/sim/pie_menu.cpp
    src/sim/cheats.cpp
    src/sim/cheat_script.cpp src/sim/cheat_value.cpp src/sim/cheat_history.cpp
    src/sim/lua_runtime.cpp
    src/sim/lua_script_values.cpp
    src/sim/lua_game_state.cpp
    src/sim/lua_business.cpp
    src/sim/lua_object_manager.cpp
    src/sim/lua_data_tables.cpp
    src/sim/lua_objects.cpp
    src/sim/lua_world.cpp
    src/sim/lua_inventory.cpp
    src/sim/rooms.cpp
    src/sim/room_access.cpp
    src/sim/lot_changes.cpp
    src/sim/lot_class.cpp
    src/sim/build_limits.cpp
    src/sim/lot_clearing.cpp
    src/sim/lot_residents.cpp
    src/sim/empty_apartments.cpp
    src/sim/destinations.cpp
    src/sim/lot_businesses.cpp
    src/sim/own_texts.cpp
    src/sim/shop_prices.cpp
    src/sim/business_perks.cpp
    src/sim/pet_learning.cpp
    src/sim/talent_badges.cpp
    src/sim/floor_support.cpp
    src/sim/chimney_plan.cpp
    src/sim/floor_check.cpp
    src/sim/placement_ground.cpp
    src/sim/placement_errors.cpp
    src/sim/lot_simulation_placement.cpp
    src/sim/snow_depth.cpp
    src/sim/placement_walls.cpp
    src/sim/elevator_shaft.cpp
    src/sim/street_placement.cpp
    src/sim/placement_roofs.cpp
    src/sim/vm.cpp
    src/sim/vm_values.cpp
    src/sim/vm_sims.cpp
    src/sim/vm_generic_calls.cpp
    src/sim/create_sim.cpp
    src/sim/create_sim_save.cpp
    src/sim/create_sim_ties.cpp
    src/sim/create_sim_tree_layout.cpp
    src/sim/made_person.cpp
    src/sim/vm_objects.cpp
    src/sim/vm_gift.cpp
    src/sim/vm_hiring.cpp
    src/sim/career_rewards.cpp src/sim/sim_cheats.cpp src/sim/build_cheats.cpp
    src/sim/vm_stock.cpp
    src/sim/vm_archive_restore.cpp
    src/sim/stored_objects.cpp src/sim/import_lot.cpp src/sim/food_contest.cpp src/sim/spellbook.cpp src/sim/synth_songs.cpp
    src/sim/vm_notifications.cpp
    src/sim/vm_inventory.cpp
    src/sim/clothing_token.cpp
    src/sim/shopping_cart.cpp
    src/sim/vm_set_to_next.cpp
    src/sim/vm_placement.cpp
    src/sim/vm_animation.cpp
    src/sim/vm_route_blocked.cpp
    src/sim/vm_routing.cpp
    src/sim/vm_interactions.cpp
    src/sim/animation.cpp
    src/sim/clock.cpp
    src/sim/route_grid.cpp
    src/sim/route_destinations.cpp
    src/sim/vm_along_route.cpp
    src/sim/come_and_see.cpp
    src/sim/delete_rules.cpp
    src/sim/route_goals.cpp
    src/sim/route_search.cpp
    src/sim/path_passes.cpp
    src/sim/ray_trace.cpp
    src/sim/route_items.cpp
    src/sim/object_footprint.cpp
    src/sim/type_signature.cpp
    src/sim/object_reset.cpp
    src/sim/route_world.cpp
    src/sim/find_location.cpp
    src/sim/object_model.cpp
    src/sim/forget_object.cpp
    src/sim/global_objects.cpp
    src/sim/linked_interactions.cpp
    src/sim/snap.cpp
    src/sim/in_view.cpp
    src/sim/happiness.cpp
    src/sim/genetics.cpp
    src/sim/memories.cpp
    src/sim/motive_update.cpp
    src/sim/room_score.cpp
    src/sim/advertisement.cpp
    src/sim/advertisers.cpp
    src/sim/find_best_interaction.cpp
    src/sim/social_bias.cpp
    src/sim/find_best_object.cpp
    src/sim/idle_spot.cpp
    src/sim/object_surroundings.cpp
    src/sim/cutscene.cpp
    src/sim/overlay_events.cpp
    src/sim/outside_grid.cpp
    src/sim/footsteps.cpp
    src/sim/sound_words.cpp
    src/sim/object_snow.cpp
    src/sim/turn.cpp
    src/sim/walk_path.cpp
    src/sim/walk_plan.cpp
    src/sim/walk_sweep.cpp
    src/sim/witch_lots.cpp
    src/sim/world.cpp
    src/sim/tv_links.cpp
)
target_link_libraries(ts2sim PUBLIC ts2content PRIVATE ts2scene lua50 project_warnings)

# Scenes to draw, built from the game's models and lots, independent of any graphics API.
add_library(ts2scene
    src/scene/scene.cpp
    src/scene/hood_drift.cpp
    src/scene/hood_flight.cpp
    src/scene/create_sim_camera.cpp
    src/scene/assets.cpp
    src/scene/builder.cpp
    src/scene/instance_merge.cpp
    src/scene/lot_scene.cpp
    src/scene/lot_scene_floors.cpp
    src/scene/lot_scene_objects.cpp
    src/scene/lot_scene_roofs.cpp
    src/scene/lot_scene_water.cpp
    src/scene/walls.cpp
    src/scene/roofs.cpp
    src/scene/pagoda_heights.cpp
    src/scene/roof_grid.cpp
    src/scene/auto_roof.cpp
    src/scene/roof_plan.cpp
    src/scene/roof_meeting.cpp
    src/scene/roof_snow.cpp
    src/scene/round_roofs.cpp
    src/scene/imposters.cpp
    src/scene/imposter_bake.cpp
    src/scene/imposter_layout.cpp
    src/scene/imposter_cache.cpp
    src/scene/house_light.cpp
    src/scene/lot_skirt.cpp
    src/scene/lot_snow.cpp
    src/scene/beach_sea_bed.cpp
    src/scene/sky_looks.cpp
    src/scene/curved_pool.cpp
    src/scene/ground_holes.cpp
    src/scene/pool_water.cpp
    src/scene/pool_ripples.cpp
    src/scene/prop_fade.cpp
    src/scene/object_fade.cpp
    src/scene/storey_cover.cpp
    src/scene/terrain_water.cpp
    src/scene/object_sun.cpp
    src/scene/pick.cpp
    src/scene/object_lights.cpp
    src/scene/object_shadow.cpp
    src/scene/family_picture_shadow.cpp
    src/scene/object_shadow_picture.cpp
    src/scene/outfit_properties.cpp
    src/scene/face_blend.cpp
    src/scene/newborn_face.cpp
    src/scene/newborn_face_shape.cpp
    src/scene/pet_shape.cpp
    src/scene/pet_parts.cpp
    src/scene/pet_sliders.cpp
    src/scene/pet_coat.cpp
    src/scene/pet_breeds.cpp
    src/scene/pet_build.cpp
    src/scene/face_sliders.cpp
    src/scene/overlay_fit.cpp
    src/scene/sim_content.cpp
    src/scene/sims.cpp
    src/scene/buy_collections.cpp
    src/scene/collection_edit.cpp
    src/scene/catalog_bins.cpp
    src/scene/outfit_catalog.cpp
    src/scene/age_data.cpp
    src/scene/outfit_hair.cpp
    src/scene/jewelry.cpp
    src/scene/edited_sim.cpp
    src/scene/business_outfit.cpp
    src/scene/sim_heads.cpp
    src/scene/texture_blend.cpp
    src/scene/composite_blocks.cpp
    src/scene/model_detail.cpp
    src/scene/sim_subdivide.cpp
    src/scene/lit_ground.cpp
    src/scene/lit_objects.cpp
    src/scene/lit_sims.cpp
    src/scene/normal_map.cpp
    src/scene/incidence_map.cpp
    src/scene/sim_builder.cpp
    src/scene/portrait.cpp
    src/scene/mesh_parts.cpp
    src/scene/part_colour.cpp
    src/scene/part_looks.cpp
    src/scene/part_patches.cpp
    src/scene/part_shade.cpp
    src/scene/part_pictures.cpp
    src/scene/censor.cpp
    src/scene/cas_picture.cpp
    src/scene/limb_ik.cpp
    src/scene/look_at.cpp
    src/scene/hair_swing.cpp
    src/scene/rig.cpp
    src/scene/scene_ray.cpp
    src/scene/rig_layers.cpp
    src/scene/animation_library.cpp
    src/scene/clock_hands.cpp
    src/scene/platform_turn.cpp
    src/scene/neighborhood_scene.cpp
    src/scene/lighter_mesh.cpp
    src/scene/tree_detail.cpp
    src/scene/season_look.cpp
    src/scene/season_dress.cpp
    src/scene/tree_shape.cpp
    src/scene/friend_arc.cpp
    src/scene/ground_decal.cpp
    src/scene/effect_models.cpp
    src/scene/car_routes.cpp
    src/scene/model_particles.cpp
    src/scene/pie_head.cpp
    src/scene/effect_collision.cpp
    src/scene/effect_motion.cpp
    src/scene/effect_sound.cpp
    src/scene/effect_terrain.cpp
    src/scene/neighborhood_decals.cpp
    src/scene/neighborhood_plumbobs.cpp
    src/scene/effect_player.cpp
    src/scene/effect_camera.cpp
    src/scene/effect_shake.cpp
    src/scene/meta_particles.cpp
    src/scene/object_effects.cpp
    src/scene/particle_emitter.cpp
    src/scene/particle_quads.cpp
    src/scene/neighborhood_paint.cpp
    src/scene/neighborhood_lighting.cpp
    src/scene/floor_light.cpp
    src/scene/light_grid.cpp
    src/scene/wall_runs.cpp
    src/scene/lamp_lights.cpp
    src/scene/portal_records.cpp
    src/scene/room_samples.cpp
    src/scene/wall_light.cpp
    src/scene/light_corners.cpp
    src/scene/lot_lighting.cpp
    src/scene/lot_light_objects.cpp
    src/scene/cutscene_lights.cpp
    src/scene/light_map_texels.cpp
    src/scene/lot_light_maps.cpp
    src/scene/lot_shadow.cpp
    src/scene/lot_shadow_inputs.cpp
    src/scene/room_light.cpp
    src/scene/window_light.cpp
    src/scene/sim_shadows.cpp
    src/scene/portable_math.cpp
    src/scene/view.cpp
)
# A lot in snow is drawn by the simulation's rule for what lies in the open, so the two need each other.
target_link_libraries(ts2scene PUBLIC ts2content PRIVATE ts2sim project_warnings)

# What every renderer shares, apart from any graphics API: the CPU side of a scene, culling and
# draw order, and the numbers each draw's shaders are given.
add_library(ts2renderplan src/render/frame_plan.cpp src/render/film_grain.cpp src/render/mesh_pack.cpp src/render/shared_state.cpp src/render/system_cards.cpp
            src/render/terrain_mesh.cpp src/render/censor_cells.cpp src/render/lamp_shadows.cpp)
target_link_libraries(ts2renderplan PUBLIC ts2scene PRIVATE project_warnings)

if(NEOTS2_FUZZ)
    foreach(target qfs_fuzz dbpf_fuzz cobject_fuzz bhav_fuzz str_fuzz bcon_fuzz fcns_fuzz glob_fuzz objd_fuzz
                   objt_fuzz objm_fuzz xobj_fuzz wallgraph_fuzz array3d_fuzz srel_fuzz sdsc_fuzz fami_fuzz famt_fuzz slot_fuzz swaf_fuzz want_trees_fuzz propset_fuzz ttab_fuzz luascript_fuzz ngbh_fuzz datatables_fuzz scenegraph_fuzz stringmap_fuzz walllayer_fuzz namemap_fuzz fencepostlayer_fuzz roofs_fuzz terrain_fuzz reia_fuzz
                   anim_fuzz image_fuzz lot_description_fuzz nhood_objects_fuzz nhood_terrain_fuzz objf_fuzz reference_list_fuzz simi_fuzz business_fuzz weather_fuzz neighborhood_id_fuzz camera_config_fuzz nhood_paint_rules_fuzz ui_script_fuzz cursor_fuzz effects_fuzz
                   neighbor_remap_fuzz face_shape_fuzz cinematic_scene_fuzz rcol_fuzz pe_version_fuzz city_file_fuzz effects_script_fuzz)
        add_executable(${target} fuzz/${target}.cpp)
        target_link_libraries(${target} PRIVATE ts2formats project_warnings)
    endforeach()
    # Engine code that is not a file reader but takes values from lots and objects.
    add_executable(xa_fuzz fuzz/xa_fuzz.cpp src/audio/xa.cpp)
    target_link_libraries(xa_fuzz PRIVATE ts2formats project_warnings)
    add_executable(wav_fuzz fuzz/wav_fuzz.cpp src/audio/wav.cpp)
    target_link_libraries(wav_fuzz PRIVATE ts2formats project_warnings)
    add_executable(movie_fuzz fuzz/movie_fuzz.cpp src/audio/movie_sound.cpp)
    target_link_libraries(movie_fuzz PRIVATE ts2formats project_warnings)
    add_executable(spx_fuzz fuzz/spx_fuzz.cpp src/audio/spx.cpp)
    target_link_libraries(spx_fuzz PRIVATE ts2formats speex project_warnings)
    add_executable(sound_data_fuzz fuzz/sound_data_fuzz.cpp src/audio/audio_config.cpp src/audio/names.cpp src/audio/track.cpp)
    target_link_libraries(sound_data_fuzz PRIVATE ts2content ts2formats project_warnings)
    add_executable(ground_decal_fuzz fuzz/ground_decal_fuzz.cpp src/scene/ground_decal.cpp)
    target_link_libraries(ground_decal_fuzz PRIVATE ts2formats project_warnings)
    add_executable(download_index_fuzz fuzz/download_index_fuzz.cpp src/content/download_index.cpp)
    target_link_libraries(download_index_fuzz PRIVATE ts2formats project_warnings)
    add_executable(house_light_fuzz fuzz/house_light_fuzz.cpp src/scene/house_light.cpp)
    target_link_libraries(house_light_fuzz PRIVATE ts2formats ts2diag project_warnings)
    add_executable(hood_drift_fuzz fuzz/hood_drift_fuzz.cpp src/scene/hood_drift.cpp)
    target_link_libraries(hood_drift_fuzz PRIVATE ts2formats project_warnings)
    add_executable(floorlight_fuzz fuzz/floorlight_fuzz.cpp src/scene/floor_light.cpp)
    target_link_libraries(floorlight_fuzz PRIVATE ts2formats ts2diag project_warnings)
    add_executable(walllight_fuzz fuzz/walllight_fuzz.cpp src/scene/wall_light.cpp src/scene/light_corners.cpp src/scene/floor_light.cpp src/scene/portable_math.cpp)
    target_link_libraries(walllight_fuzz PRIVATE ts2formats ts2diag project_warnings)
    add_executable(windowlight_fuzz fuzz/windowlight_fuzz.cpp src/scene/window_light.cpp)
    target_link_libraries(windowlight_fuzz PRIVATE ts2formats ts2diag project_warnings)
    add_executable(lightgrid_fuzz fuzz/lightgrid_fuzz.cpp src/scene/light_grid.cpp src/scene/wall_runs.cpp src/scene/floor_light.cpp)
    target_link_libraries(lightgrid_fuzz PRIVATE ts2content project_warnings)
    add_executable(wallruns_fuzz fuzz/wallruns_fuzz.cpp src/scene/wall_runs.cpp src/scene/wall_light.cpp src/scene/portable_math.cpp)
    target_link_libraries(wallruns_fuzz PRIVATE ts2content project_warnings)
    add_executable(lighting_fuzz fuzz/lighting_fuzz.cpp src/content/lighting.cpp src/content/lighting_state.cpp)
    target_link_libraries(lighting_fuzz PRIVATE ts2content ts2formats ts2diag project_warnings)
    add_executable(lamplights_fuzz fuzz/lamplights_fuzz.cpp src/scene/lamp_lights.cpp src/scene/portable_math.cpp)
    target_link_libraries(lamplights_fuzz PRIVATE ts2formats ts2diag project_warnings)
    add_executable(portalrecords_fuzz fuzz/portalrecords_fuzz.cpp src/scene/portal_records.cpp src/scene/lamp_lights.cpp src/scene/portable_math.cpp)
    target_link_libraries(portalrecords_fuzz PRIVATE ts2formats ts2diag project_warnings)
    add_executable(roomsamples_fuzz fuzz/roomsamples_fuzz.cpp src/scene/room_samples.cpp src/scene/room_light.cpp src/scene/wall_runs.cpp src/scene/wall_light.cpp src/scene/portable_math.cpp)
    target_link_libraries(roomsamples_fuzz PRIVATE ts2content project_warnings)
    add_executable(lotlighting_fuzz fuzz/lotlighting_fuzz.cpp src/scene/lot_shadow.cpp src/scene/neighborhood_lighting.cpp src/scene/lot_lighting.cpp src/scene/light_corners.cpp src/scene/light_grid.cpp src/scene/wall_runs.cpp src/scene/wall_light.cpp src/scene/floor_light.cpp src/scene/room_samples.cpp src/scene/room_light.cpp src/scene/window_light.cpp src/scene/portable_math.cpp src/content/lighting.cpp src/content/lot.cpp)
    target_link_libraries(lotlighting_fuzz PRIVATE ts2scene ts2formats ts2diag project_warnings)
    add_executable(route_search_fuzz fuzz/route_search_fuzz.cpp src/sim/route_grid.cpp src/sim/route_search.cpp src/sim/path_passes.cpp)
    target_link_libraries(route_search_fuzz PRIVATE ts2formats ts2diag project_warnings)
    add_executable(lua_runtime_fuzz fuzz/lua_runtime_fuzz.cpp)
    target_link_libraries(lua_runtime_fuzz PRIVATE ts2sim lua50 project_warnings)
    add_executable(vm_fuzz fuzz/vm_fuzz.cpp)
    target_link_libraries(vm_fuzz PRIVATE ts2sim project_warnings)
    add_executable(genetics_fuzz fuzz/genetics_fuzz.cpp)
    target_link_libraries(genetics_fuzz PRIVATE ts2sim project_warnings)
    add_executable(face_blend_fuzz fuzz/face_blend_fuzz.cpp)
    target_link_libraries(face_blend_fuzz PRIVATE ts2scene project_warnings)
    add_executable(lotlevels_fuzz fuzz/lotlevels_fuzz.cpp src/scene/pool_water.cpp)
    target_link_libraries(lotlevels_fuzz PRIVATE ts2content project_warnings)
    add_executable(objectsun_fuzz fuzz/objectsun_fuzz.cpp src/scene/object_sun.cpp src/scene/object_lights.cpp src/scene/lot_shadow.cpp src/scene/neighborhood_lighting.cpp src/scene/scene.cpp)
    target_link_libraries(objectsun_fuzz PRIVATE ts2scene ts2content project_warnings)
    add_executable(steam_files_fuzz fuzz/steam_files_fuzz.cpp)
    target_link_libraries(steam_files_fuzz PRIVATE ts2paths project_warnings)
    add_executable(launcher_settings_fuzz fuzz/launcher_settings_fuzz.cpp)
    target_link_libraries(launcher_settings_fuzz PRIVATE ts2settings project_warnings)
    add_executable(user_props_fuzz fuzz/user_props_fuzz.cpp)
    target_link_libraries(user_props_fuzz PRIVATE ts2content project_warnings)
else()
    # Reads every resource of an installation with the engine's readers and reports the result.
    add_executable(gamecheck tools/gamecheck/main.cpp)
    target_link_libraries(gamecheck PRIVATE ts2content lua50 project_warnings)

    add_executable(dbpfdump tools/dbpfdump/main.cpp)
    target_link_libraries(dbpfdump PRIVATE ts2formats lua50 project_warnings)

    add_executable(moviedump tools/moviedump/main.cpp)
    target_link_libraries(moviedump PRIVATE ts2content project_warnings)


    add_executable(lotview tools/lotview/main.cpp)
    target_link_libraries(lotview PRIVATE ts2sim project_warnings)

    add_executable(lotdump tools/lotdump/main.cpp)
    target_link_libraries(lotdump PRIVATE ts2sim project_warnings)

    add_executable(bhavdump tools/bhavdump/main.cpp)
    target_link_libraries(bhavdump PRIVATE ts2content project_warnings)


    add_executable(uidump tools/uidump/main.cpp)
    target_link_libraries(uidump PRIVATE ts2content project_warnings)

    add_executable(translate tools/translate/main.cpp)
    target_link_libraries(translate PRIVATE ts2content project_warnings)

    add_executable(ts2index tools/ts2index/main.cpp)
    target_link_libraries(ts2index PRIVATE ts2content project_warnings)

    add_executable(simrun tools/simrun/main.cpp tools/simrun/lot_household_check.cpp tools/simrun/made_household_check.cpp tools/simrun/hood_objects_check.cpp tools/simrun/pet_shape_check.cpp tools/simrun/save_fields.cpp tools/simrun/try_objects.cpp app/route_sources.cpp)
    target_link_libraries(simrun PRIVATE ts2sim ts2scene project_warnings)

    enable_testing()
    add_executable(vm_tests
        tests/test_main.cpp tests/vm_core_tests.cpp tests/vm_objects_tests.cpp tests/vm_interactions_tests.cpp
        tests/vm_scripts_tests.cpp tests/simulation_tests.cpp tests/route_planning_tests.cpp tests/vm_walking_tests.cpp
        tests/vm_set_to_next_tests.cpp tests/vm_animation_tests.cpp tests/formats_tests.cpp
        tests/models_and_images_tests.cpp tests/scene_tests.cpp tests/assets_tests.cpp tests/lighting_tests.cpp tests/render_plan_tests.cpp tests/content_tests.cpp
        tests/ui_and_diag_tests.cpp tests/paths_tests.cpp tests/placement_tests.cpp tests/fuzz_regressions_tests.cpp tests/audio_tests.cpp tests/movie_tests.cpp tests/new_neighborhood_tests.cpp tests/gift_codes_tests.cpp tests/mesh_parts_tests.cpp tests/part_colour_tests.cpp tests/recolour_package_tests.cpp tests/colour_wheel_tests.cpp tests/edge_scroll_tests.cpp tests/window_size_tests.cpp tests/move_in_rules_tests.cpp tests/send_to_college_tests.cpp tests/move_out_tests.cpp tests/hood_objects_tests.cpp tests/delete_place_tests.cpp tests/effect_weather_tests.cpp tests/neighborhood_weather_tests.cpp tests/effect_motion_tests.cpp tests/effects_script_tests.cpp tests/gamepad_tests.cpp tests/wall_tool_tests.cpp src/platform/gamepad.cpp src/ui/pie_layout.cpp src/ui/tip_layout.cpp src/ui/world_tip.cpp src/ui/font_metrics.cpp src/ui/drag_arrow.cpp src/ui/scroll_bar.cpp src/ui/animated_bitmap.cpp src/ui/accelerators.cpp app/colour_wheel.cpp app/object_materials.cpp app/placement_errors.cpp app/pad_controls.cpp app/wall_tool.cpp)
    target_link_libraries(vm_tests PRIVATE ts2renderplan ts2sim ts2scene ts2paths ts2settings lua50 project_warnings)
    # Every fuzz target's entry point under its own name, so the tests replay the inputs kept in
    # fuzz/regressions/<target> through the same code the fuzzer ran.
    file(GLOB fuzz_harnesses fuzz/*_fuzz.cpp)
    set(fuzz_entries "")
    foreach(harness ${fuzz_harnesses})
        get_filename_component(fuzz_name ${harness} NAME_WE)
        string(REGEX REPLACE "_fuzz$" "" fuzz_name ${fuzz_name})
        set_source_files_properties(${harness} PROPERTIES COMPILE_DEFINITIONS "LLVMFuzzerTestOneInput=neots2_fuzz_${fuzz_name}")
        string(APPEND fuzz_entries "FUZZ_TARGET(${fuzz_name})\n")
    endforeach()
    file(WRITE ${CMAKE_BINARY_DIR}/generated/fuzz_targets.inc.new "${fuzz_entries}")
    configure_file(${CMAKE_BINARY_DIR}/generated/fuzz_targets.inc.new ${CMAKE_BINARY_DIR}/generated/fuzz_targets.inc COPYONLY)
    target_sources(vm_tests PRIVATE ${fuzz_harnesses})
    target_include_directories(vm_tests PRIVATE ${CMAKE_BINARY_DIR}/generated)
    target_compile_definitions(vm_tests PRIVATE NEOTS2_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    # The tests in 4 groups, which ctest -j runs side by side. Each test still runs once.
    set(test_groups 4)
    foreach(group RANGE 1 ${test_groups})
        add_test(NAME vm_tests_${group} COMMAND vm_tests --group ${group}/${test_groups})
    endforeach()

    add_executable(fuzzseeds tools/fuzzseeds/main.cpp)
    target_link_libraries(fuzzseeds PRIVATE ts2formats project_warnings)

    # The renderer and the game app need a window, the keyboard and mouse and an OpenGL context from
    # SDL 3 (set SDL3_DIR to its cmake folder), or from SDL 1.2 where there is no SDL 3 (Mac OS X 10.4 and
    # 10.5 on PowerPC). NEOTS2_PLATFORM picks: sdl3, sdl12, or auto, which takes SDL 3 when it is there (and SDL 1.2 on a Mac).
    # SDL 1.2 has the OpenGL 2 renderer only (the SDL GPU renderer needs SDL 3).
    # They also need a shader compiler for HLSL (dxc, from the Windows SDK on Windows).
    set(NEOTS2_PLATFORM auto CACHE STRING "Where the window and input come from: sdl3, sdl12 or auto")
    set_property(CACHE NEOTS2_PLATFORM PROPERTY STRINGS auto sdl3 sdl12)
    if(NOT NEOTS2_PLATFORM MATCHES "^(auto|sdl3|sdl12)$")
        message(FATAL_ERROR "NEOTS2_PLATFORM is '${NEOTS2_PLATFORM}': use auto, sdl3 or sdl12")
    endif()
    find_package(SDL3 CONFIG QUIET)
    set(platform_name "")
    if(NEOTS2_PLATFORM STREQUAL "sdl3" OR NEOTS2_PLATFORM STREQUAL "auto")
        if(SDL3_FOUND)
            set(platform_name sdl3)
        endif()
    endif()
    # Without our Direct3D 12 patch (third_party/sdl/README.md), SDL can crash the graphics driver on large scenes.
    # The patch marks the SDL it went into with NEOTS2_D3D12_HEAP_FIX in SDL_version.h, and its newer version also with
    # NEOTS2_D3D12_SUBMIT_UNLOCK (without it, a failed submit freezes the app), NEOTS2_D3D12_HEAP_GUARD (without it,
    # running out of video memory crashes the app) and NEOTS2_D3D12_BLOCK_COPY (without it, Windows 10 refuses the
    # uploads of compressed textures' smallest mips).
    option(NEOTS2_ALLOW_ANY_SDL3 "Build the Windows app with an SDL 3 that lacks our Direct3D 12 patch" OFF)
    if(platform_name STREQUAL "sdl3" AND WIN32)
        set(sdl3_patched OFF)
        set(sdl3_unlocks OFF)
        set(sdl3_guards OFF)
        set(sdl3_block_copies OFF)
        if(TARGET SDL3::Headers)
            get_target_property(sdl3_includes SDL3::Headers INTERFACE_INCLUDE_DIRECTORIES)
            foreach(dir IN LISTS sdl3_includes)
                if(EXISTS "${dir}/SDL3/SDL_version.h")
                    file(STRINGS "${dir}/SDL3/SDL_version.h" sdl3_marker REGEX "^#define NEOTS2_D3D12_HEAP_FIX 1")
                    if(sdl3_marker)
                        set(sdl3_patched ON)
                    endif()
                    file(STRINGS "${dir}/SDL3/SDL_version.h" sdl3_unlock_marker REGEX "^#define NEOTS2_D3D12_SUBMIT_UNLOCK 1")
                    if(sdl3_unlock_marker)
                        set(sdl3_unlocks ON)
                    endif()
                    file(STRINGS "${dir}/SDL3/SDL_version.h" sdl3_guard_marker REGEX "^#define NEOTS2_D3D12_HEAP_GUARD 1")
                    if(sdl3_guard_marker)
                        set(sdl3_guards ON)
                    endif()
                    file(STRINGS "${dir}/SDL3/SDL_version.h" sdl3_block_marker REGEX "^#define NEOTS2_D3D12_BLOCK_COPY 1")
                    if(sdl3_block_marker)
                        set(sdl3_block_copies ON)
                    endif()
                endif()
            endforeach()
        endif()
        if(NOT sdl3_patched)
            if(NEOTS2_ALLOW_ANY_SDL3)
                message(WARNING "SDL ${SDL3_VERSION} in ${SDL3_DIR} lacks third_party/sdl/d3d12-descriptor-heap.patch, "
                    "and this build can crash the graphics driver on large scenes.")
            else()
                message(FATAL_ERROR "SDL ${SDL3_VERSION} in ${SDL3_DIR} lacks third_party/sdl/d3d12-descriptor-heap.patch. "
                    "Without it, NeoTS2 on Windows can crash the graphics driver on large scenes. "
                    "See third_party/sdl/README.md to build SDL 3.4.22 with the patch, and set SDL3_DIR "
                    "to its cmake folder. To build anyway, set -DNEOTS2_ALLOW_ANY_SDL3=ON.")
            endif()
        elseif(NOT sdl3_unlocks OR NOT sdl3_guards OR NOT sdl3_block_copies)
            message(WARNING "SDL ${SDL3_VERSION} in ${SDL3_DIR} has an older third_party/sdl/d3d12-descriptor-heap.patch. "
                "This build can freeze after a graphics error, crash when video memory runs out, or lose small "
                "texture mips on Windows 10. "
                "Build SDL again with the current patch.")
        endif()
    endif()
    # Auto takes SDL 1.2 on a Mac only: elsewhere SDL 1.2 is there for other reasons, and it is asked for by name.
    if(NOT platform_name AND (NEOTS2_PLATFORM STREQUAL "sdl12" OR (NEOTS2_PLATFORM STREQUAL "auto" AND APPLE)))
        # SDL 1.2 has no CMake package: its header, library and the main() it starts a Mac program from.
        find_path(NEOTS2_SDL12_INCLUDE_DIR SDL.h PATH_SUFFIXES SDL)
        find_library(NEOTS2_SDL12_LIBRARY NAMES SDL)
        find_library(NEOTS2_SDL12_MAIN_LIBRARY NAMES SDLmain)
        if(NEOTS2_SDL12_INCLUDE_DIR AND NEOTS2_SDL12_LIBRARY)
            set(platform_name sdl12)
        endif()
    endif()
    find_program(NEOTS2_DXC dxc)
    set(NEOTS2_SHADER_COMPILER ${NEOTS2_DXC})
    set(NEOTS2_SHADER_COMPILER_KIND dxc)
    if(NOT NEOTS2_DXC AND WIN32)
        file(GLOB sdk_dxc "C:/Program Files (x86)/Windows Kits/10/bin/10.*/x64/dxc.exe")
        list(SORT sdk_dxc ORDER DESCENDING)
        list(GET sdk_dxc 0 NEOTS2_DXC)
        set(NEOTS2_SHADER_COMPILER ${NEOTS2_DXC})
    endif()
    # DXC's release archives have no macOS executable and most Linux systems don't package it.
    # Shaderc's glslc accepts the same HLSL sources and makes the SPIR-V that SDL's Vulkan backend
    # loads, and that SPIRV-Cross turns into MSL for Metal on macOS.
    if(NOT NEOTS2_SHADER_COMPILER AND NOT WIN32)
        find_program(NEOTS2_GLSLC glslc)
        if(NEOTS2_GLSLC)
            set(NEOTS2_SHADER_COMPILER ${NEOTS2_GLSLC})
            set(NEOTS2_SHADER_COMPILER_KIND glslc)
        endif()
    endif()
    if(APPLE)
        # SDL's Metal backend takes MSL rather than SPIR-V. SPIRV-Cross converts the
        # intermediate generated by glslc (or DXC) into that format.
        find_program(NEOTS2_SPIRV_CROSS spirv-cross)
    endif()
    if(platform_name AND NEOTS2_SHADER_COMPILER AND (NOT APPLE OR NEOTS2_SPIRV_CROSS))
        add_library(ts2platform src/platform/time.cpp src/platform/gamepad.cpp)
        target_include_directories(ts2platform PUBLIC src)
        if(platform_name STREQUAL "sdl3")
            target_sources(ts2platform PRIVATE src/platform/sdl3/platform_sdl3.cpp src/platform/sdl3/gamepad_sdl3.cpp
                           src/platform/sdl3/window_room.cpp src/platform/sdl3/documents_folder.cpp)
            target_link_libraries(ts2platform PUBLIC SDL3::SDL3 PRIVATE project_warnings)
            if(WIN32)
                target_sources(ts2platform PRIVATE src/platform/sdl3/window_frame_win32.cpp)
                target_link_libraries(ts2platform PRIVATE dwmapi)
            endif()
            target_compile_definitions(ts2platform PUBLIC NEOTS2_PLATFORM_SDL3=1)
        else()
            target_sources(ts2platform PRIVATE src/platform/sdl12/platform_sdl12.cpp src/platform/sdl12/png.cpp src/platform/sdl12/system_unix.cpp)
            target_include_directories(ts2platform PUBLIC ${NEOTS2_SDL12_INCLUDE_DIR})
            # SDLmain goes before SDL itself: it holds the main() that starts the program (a Mac program must be started through it).
            set(sdl12_libraries ${NEOTS2_SDL12_LIBRARY})
            if(NEOTS2_SDL12_MAIN_LIBRARY)
                set(sdl12_libraries ${NEOTS2_SDL12_MAIN_LIBRARY} ${NEOTS2_SDL12_LIBRARY})
            endif()
            target_link_libraries(ts2platform PUBLIC ${sdl12_libraries} PRIVATE project_warnings)
            if(APPLE)
                # What a static SDL 1.2 needs of the system (sdl-config --static-libs).
                target_link_libraries(ts2platform PUBLIC "-framework Cocoa" "-framework OpenGL" "-framework ApplicationServices"
                                      "-framework Carbon" "-framework AudioToolbox" "-framework AudioUnit" "-framework CoreAudio"
                                      "-framework CoreFoundation" "-framework IOKit")
            endif()
            target_compile_definitions(ts2platform PUBLIC NEOTS2_PLATFORM_SDL12=1)
        endif()
        message(STATUS "Window and input from ${platform_name}")
        set(sdlgpu_enabled OFF)
        if(platform_name STREQUAL "sdl3")
            set(sdlgpu_enabled ON)
        endif()

        set(shader_dir ${CMAKE_CURRENT_BINARY_DIR}/shaders)
        set(shader_outputs)
        # The shaders the OpenGL 2 renderer draws with (skinned ones are posed on the CPU there).
        set(gl2_shaders scene.vert scene.frag ui.vert ui.frag particle.vert particle.frag terrain.vert terrain.frag sky.vert sky.frag road.vert road.frag imposter.vert imposter.frag water.vert water.frag)
        # Metal numbers storage buffers its own way (see STORAGE in sdl_gpu.hlsli).
        set(metal_define)
        if(APPLE)
            set(metal_define -DNEOTS2_METAL=1)
        endif()
        if(sdlgpu_enabled)
        set(metal_numbers ${CMAKE_CURRENT_SOURCE_DIR}/cmake/metal_numbers.cmake)
        foreach(shader ao_depth.frag ao_solid.frag ao.frag ao_blur.frag ao_halfdepth.frag ao_upsample.frag bounce.frag bounce_up.frag scene.vert scene_repeated.vert skinned.vert scene.frag ui.vert ui.frag particle.vert particle.frag terrain.vert terrain.frag sky.vert sky.frag water.vert water.frag pool.vert pool.frag sea.vert sea.frag pond.vert pond.frag mirror.vert mirror.frag caustics.frag pool_shadow.frag sun_caster.frag road.vert road.frag imposter.vert imposter.frag shadow_caster.frag shadow_blur.frag object_blur.frag film_blur.frag film_bloom.frag film_cover.frag film_view.frag)
            if(shader MATCHES "vert$")
                set(profile vs_6_0)
            else()
                set(profile ps_6_0)
            endif()
            set(source ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/${shader}.hlsl)
            # SDL starts Vulkan 1.0, which takes no shaders made for a later version. On macOS they only become Metal's.
            if(APPLE)
                set(vulkan_target vulkan1.1)
            else()
                set(vulkan_target vulkan1.0)
            endif()
            if(WIN32)
                set(output ${shader_dir}/${shader}.dxil)
                set(shader_target -Fc ${output}.txt)
                set(shader_check COMMAND ${CMAKE_COMMAND} -DLISTING=${output}.txt -DOUTPUT=${output} -DSOURCE=${source} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/no_doubles.cmake)
            else()
                set(output ${shader_dir}/${shader}.spv)
                set(shader_target -spirv -fspv-target-env=${vulkan_target})
                set(shader_check)
            endif()
            if(NEOTS2_SHADER_COMPILER_KIND STREQUAL "glslc")
                if(shader MATCHES "vert$")
                    set(stage vert)
                else()
                    set(stage frag)
                endif()
                add_custom_command(OUTPUT ${output}
                    COMMAND ${CMAKE_COMMAND} -DSOURCE=${source} -P ${metal_numbers}
                    COMMAND ${CMAKE_COMMAND} -E make_directory ${shader_dir}
                    COMMAND ${NEOTS2_SHADER_COMPILER} -x hlsl -DNEOTS2_SPIRV=1 ${metal_define} -fshader-stage=${stage} -fentry-point=main --target-env=${vulkan_target} -o ${output} ${source}
                    DEPENDS ${source} ${metal_numbers} ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/object_light.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/scene.vert.hlsl
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/sdl_gpu.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/pool_sea.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/ground_tiling.hlsli
                    COMMENT "Compiling ${shader}.hlsl")
            else()
                add_custom_command(OUTPUT ${output}
                    COMMAND ${CMAKE_COMMAND} -DSOURCE=${source} -P ${metal_numbers}
                    COMMAND ${CMAKE_COMMAND} -E make_directory ${shader_dir}
                    COMMAND ${NEOTS2_SHADER_COMPILER} -nologo ${shader_target} ${metal_define} -T ${profile} -E main -Fo ${output} ${source}
                    ${shader_check}
                    DEPENDS ${source} ${metal_numbers} ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/object_light.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/scene.vert.hlsl
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/sdl_gpu.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/pool_sea.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/ground_tiling.hlsli
                    COMMENT "Compiling ${shader}.hlsl")
            endif()
            list(APPEND shader_outputs ${output})
            if(APPLE)
                set(msl_output ${shader_dir}/${shader}.msl)
                set(msl_binding_options)
                if(shader MATCHES "frag$")
                    # Fragment shaders sample SDL slot n from Metal texture and sampler n.
                    # Keep the HLSL register numbers instead of compacting active resources.
                    set(msl_binding_options --msl-decoration-binding)
                endif()
                add_custom_command(OUTPUT ${msl_output}
                    COMMAND ${NEOTS2_SPIRV_CROSS} ${output} --msl --msl-version 23000 ${msl_binding_options} --output ${msl_output}
                    DEPENDS ${output}
                    COMMENT "Making Metal shader ${shader}.hlsl")
                list(APPEND shader_outputs ${msl_output})
            endif()
        endforeach()
        add_custom_target(neots2_shaders DEPENDS ${shader_outputs})
        endif()

        # The OpenGL 2 renderer (for systems with no more) draws with GLSL 1.20 made from the same HLSL,
        # which needs SPIRV-Cross (the spirv-cross tool, from the Vulkan SDK or a package) and glslc or a dxc built with SPIR-V.
        option(NEOTS2_GL2 "Build the OpenGL 2 renderer (needs spirv-cross)" OFF)
        find_program(NEOTS2_SPIRV_CROSS spirv-cross)
        set(gl2_enabled OFF)
        # Without SDL 3 it is the only renderer there is, so it is built whatever NEOTS2_GL2 says.
        set(gl2_wanted ${NEOTS2_GL2})
        if(NOT sdlgpu_enabled)
            set(gl2_wanted ON)
        endif()
        if(gl2_wanted AND NEOTS2_SPIRV_CROSS)
            set(gl2_enabled ON)
            set(gl_shader_outputs)
            foreach(shader ${gl2_shaders})
                if(shader MATCHES "vert$")
                    set(profile vs_6_0)
                    set(stage vert)
                else()
                    set(profile ps_6_0)
                    set(stage frag)
                endif()
                set(source ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/${shader}.hlsl)
                set(output ${shader_dir}/${shader}.glsl)
                add_custom_command(OUTPUT ${output}
                    COMMAND ${CMAKE_COMMAND} -E make_directory ${shader_dir}
                    COMMAND ${CMAKE_COMMAND} -DSHADER_COMPILER=${NEOTS2_SHADER_COMPILER} -DSHADER_COMPILER_KIND=${NEOTS2_SHADER_COMPILER_KIND}
                            -DSPIRV_CROSS=${NEOTS2_SPIRV_CROSS} -DSOURCE=${source} -DPROFILE=${profile}
                            -DSTAGE=${stage} -DSPIRV=${CMAKE_CURRENT_BINARY_DIR}/gl/${shader}.spv -DOUTPUT=${output}
                            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/glsl_shader.cmake
                    DEPENDS ${source} ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/object_light.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/sdl_gpu.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/pool_sea.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/src/render/shaders/ground_tiling.hlsli
                            ${CMAKE_CURRENT_SOURCE_DIR}/cmake/glsl_shader.cmake
                    COMMENT "Making GLSL for ${shader}.hlsl")
                list(APPEND gl_shader_outputs ${output})
            endforeach()
            file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/gl)
            add_custom_target(neots2_gl_shaders DEPENDS ${gl_shader_outputs})
        elseif(gl2_wanted)
            message(STATUS "spirv-cross not found: the OpenGL 2 renderer is not built")
        endif()
        if(NOT sdlgpu_enabled AND NOT gl2_enabled)
            message(FATAL_ERROR "With ${platform_name} the game draws with the OpenGL 2 renderer, which needs spirv-cross (set NEOTS2_SPIRV_CROSS)")
        endif()

        add_library(ts2render src/render/make_renderer.cpp)
        target_link_libraries(ts2render PUBLIC ts2renderplan ts2platform PRIVATE project_warnings)
        if(sdlgpu_enabled)
            target_sources(ts2render PRIVATE src/render/renderer.cpp src/render/renderer_pipelines.cpp src/render/renderer_scene.cpp
                           src/render/renderer_upload.cpp src/render/upload_pass.cpp src/render/gpu_report.cpp src/render/renderer_draw.cpp src/render/renderer_object_shadows.cpp src/render/renderer_sun_shadows.cpp src/render/renderer_lamp_shadows.cpp src/render/renderer_occlusion.cpp src/render/renderer_film.cpp src/render/renderer_inset.cpp src/render/renderer_censor.cpp)
            target_link_libraries(ts2render PUBLIC SDL3::SDL3)
            target_compile_definitions(ts2render PUBLIC NEOTS2_SDLGPU=1)
        endif()
        if(gl2_enabled)
            add_library(ts2render_gl src/render/gl/gl_api.cpp src/render/gl/gl_renderer.cpp src/render/gl/gl_shaders.cpp
                        src/render/gl/gl_upload.cpp src/render/gl/gl_draw.cpp src/render/gl/gl_terrain.cpp)
            target_link_libraries(ts2render_gl PUBLIC ts2renderplan ts2platform PRIVATE project_warnings)
            target_link_libraries(ts2render PUBLIC ts2render_gl)
            target_compile_definitions(ts2render PUBLIC NEOTS2_GL2=1)
        endif()

        # The game's UI: its fonts are drawn with FreeType (set freetype_DIR to its cmake folder).
        # Some distributions (Arch) ship no CMake config, so fall back to CMake's own FindFreetype
        # module (which uses pkg-config/headers) and expose it under the same target name.
        find_package(freetype CONFIG QUIET)
        if(NOT TARGET freetype)
            find_package(Freetype REQUIRED)
            add_library(freetype INTERFACE IMPORTED)
            target_link_libraries(freetype INTERFACE Freetype::Freetype)
        endif()
        add_library(ts2ui src/ui/fonts.cpp src/ui/font_metrics.cpp src/ui/line_breaks.cpp src/ui/screen.cpp src/ui/edge_upscale.cpp src/ui/pie_layout.cpp src/ui/tip_layout.cpp src/ui/world_tip.cpp src/ui/drag_arrow.cpp src/ui/scroll_bar.cpp src/ui/animated_bitmap.cpp src/ui/accelerators.cpp)
        target_link_libraries(ts2ui PUBLIC ts2content PRIVATE freetype project_warnings)
        # Text layout is tested with our own small font (tests/data), so only where the UI builds.
        target_sources(vm_tests PRIVATE tests/text_layout_tests.cpp)
        target_link_libraries(vm_tests PRIVATE ts2ui)
        target_compile_definitions(vm_tests PRIVATE NEOTS2_TEXT_LAYOUT_TESTS)

        add_executable(neots2 app/main.cpp app/menu.cpp app/custom_picture_dialog.cpp app/game_custom_picture.cpp app/create_sim_strip.cpp app/create_sim_collections.cpp app/game_create_sim_collections.cpp app/game_lot_dialogs.cpp app/game_build_shop.cpp app/game_hover_tip.cpp app/game_sim_pictures.cpp app/game_business_outfit.cpp app/business_outfit_dialog.cpp app/game_buy_clothes.cpp app/shop_dialog.cpp app/buy_clothes_dialog.cpp app/buy_jewelry_dialog.cpp app/buy_collar_dialog.cpp app/game_neighborhood.cpp app/game_lot_save.cpp app/game_lot_load.cpp app/game_input.cpp app/game_gamepad.cpp app/pad_controls.cpp app/game_create_sim.cpp app/game_create_sim_editor.cpp app/game_create_sim_person.cpp app/sims_in_view.cpp app/game_create_sim_household.cpp app/game_create_sim_save.cpp app/game_create_sim_cosmetics.cpp app/create_sim_cosmetics.cpp app/game_create_sim_clothes.cpp app/game_create_sim_delete.cpp app/create_sim_clothes.cpp app/game_create_sim_hair.cpp app/create_sim_hair.cpp app/game_create_sim_face_sliders.cpp app/face_slider_component.cpp app/face_preset_component.cpp app/game_create_sim_head_bin.cpp app/create_sim_head_bin.cpp app/game_create_sim_make_child.cpp app/create_sim_make_child.cpp app/create_sim_window.cpp app/create_pet_pages.cpp app/create_pet_body.cpp app/pet_coat_shape.cpp app/game_create_pet_files.cpp app/game_create_pet_body.cpp app/game_create_pet.cpp app/create_sim_options.cpp app/create_sim_bar.cpp app/create_sim_family_tree.cpp app/create_sim_tie_chooser.cpp app/create_sim_sides.cpp app/create_sim_widen.cpp app/game_tv.cpp app/tv_stations.cpp app/game_audio.cpp app/game_ambience.cpp app/game_effects.cpp app/game_cutscene.cpp app/game_picture.cpp app/picture_window.cpp app/game_snow.cpp app/lot_snow_places.cpp app/neighbor_snow.cpp app/game_move_lot.cpp app/game_edit_ground.cpp app/game_place_lot.cpp app/game_decorations.cpp app/game_decoration_effects.cpp app/move_lot_tool.cpp app/game_surroundings.cpp app/game_graphics.cpp app/neighborhood.cpp app/neighborhood_ui.cpp app/card_sims.cpp app/household_info_page.cpp app/game_friends.cpp app/game_lot_outlines.cpp app/game_lot_card.cpp app/package_breed_dialog.cpp app/package_lot_dialog.cpp app/aspiration_names.cpp app/lot_life.cpp app/lot_life_clips.cpp app/lot_life_effects.cpp app/lot_life_cutscene.cpp app/lot_life_panels.cpp app/lot_life_objects.cpp app/lot_life_sims.cpp app/lot_life_hand.cpp app/lot_life_shop.cpp app/lot_life_sale_looks.cpp app/buy_hand.cpp app/chimney_hand.cpp app/lot_life_chimney.cpp app/game_chimney.cpp app/money_text.cpp app/cost_labels.cpp app/wall_tool.cpp app/game_walls.cpp app/game_cancel_tool.cpp app/game_hand_plan.cpp app/game_floors.cpp app/game_platforms.cpp app/game_platform_tool.cpp app/game_round_corner_tool.cpp app/game_roof_tool.cpp app/game_dormer_tool.cpp app/game_garden_plots.cpp app/game_awning_tool.cpp app/game_level_tool.cpp app/game_sculpt_tool.cpp app/game_ground_paint_tool.cpp app/platform_area.cpp app/game_paint.cpp app/game_stairs.cpp app/game_railing_tool.cpp app/game_ship_decks.cpp app/floor_tool.cpp app/lot_wall_rebuild.cpp app/lot_floor_rebuild.cpp app/pose_numbers.cpp app/object_materials.cpp app/sim_loader.cpp app/skin_catalogs.cpp app/lot_light.cpp app/lot_casters.cpp app/house_light_key.cpp app/street_shadow.cpp app/imposter_baker.cpp app/lot_daylight.cpp app/route_sources.cpp app/lot_ui.cpp app/game_options_panel.cpp app/graphics_options_panel.cpp app/audio_options_panel.cpp app/camera_options_panel.cpp app/game_tips_panel.cpp app/credits_panel.cpp app/options_list.cpp app/list_box_rows.cpp app/live_panel.cpp app/roommate_panel.cpp app/away_tips.cpp app/pet_panel.cpp app/job_panel.cpp app/business_panel.cpp app/badge_list.cpp app/cell_list.cpp app/career_view.cpp app/pet_job_page.cpp app/command_list.cpp app/behavior_page.cpp app/college_page.cpp app/memories_page.cpp app/age_meter.cpp app/season_indicator.cpp app/queue_panel.cpp app/pie_menu_ui.cpp app/mood_meter.cpp app/aspiration_bars.cpp app/aspiration_popup.cpp app/hover_popup.cpp app/click_popup.cpp app/reputation_popup.cpp app/bio_popup.cpp app/hobby_popup.cpp app/major_popup.cpp app/influence_popup.cpp app/lta_popup.cpp app/mood_popup.cpp app/popup_fade.cpp app/popup_layout.cpp app/pause_frame.cpp app/baby_name_dialog.cpp app/phone_book_dialog.cpp app/benefit_popup.cpp app/lifetime_benefits_dialog.cpp app/business_perks_dialog.cpp app/benefit_cell.cpp app/secondary_aspiration_dialog.cpp app/aspiration_panel.cpp app/aspiration_dialog.cpp app/price_dialog.cpp app/game_price.cpp app/sliding_panel.cpp app/major_dialog.cpp app/game_major.cpp app/purchase_dialog.cpp app/game_purchase.cpp app/leftovers_dialog.cpp app/game_leftovers.cpp app/rack_dialog.cpp app/game_rack.cpp app/naming_dialog.cpp app/novel_dialog.cpp app/bug_box_dialog.cpp app/song_dialog.cpp app/text_list.cpp app/station_editor.cpp app/custom_stations_window.cpp app/game_custom_stations.cpp app/spellbook_dialog.cpp app/adopt_pet_dialog.cpp app/game_adoption.cpp app/photo_album_dialogs.cpp app/story_editor_dialog.cpp app/game_photo_album.cpp app/game_story_editor.cpp app/group_dialog.cpp app/roommate_dialog.cpp app/game_roommate.cpp app/register_breed_dialog.cpp app/game_register_breed.cpp app/custom_clothing_dialog.cpp app/game_custom_clothing.cpp app/pet_coat_layers.cpp app/zodiac_wheel.cpp app/pet_look_dialog.cpp app/game_pet_look.cpp app/lot_life_pet_look.cpp app/lot_life_detail.cpp app/cage_pet_dialog.cpp app/game_cage_pet.cpp app/game_custom_content.cpp app/colour_wheel.cpp app/recolour_window.cpp app/object_recolour.cpp app/game_recolour_window.cpp app/game_groups.cpp app/game_naming.cpp app/game_novel.cpp app/game_bug_box.cpp app/game_song.cpp app/game_spellbook.cpp app/game_business_info.cpp app/game_snapshot.cpp app/game_lot_pictures.cpp app/camera_flash.cpp app/stock_dialog.cpp app/game_stock.cpp app/game_gift.cpp app/game_hiring.cpp app/game_lot_cheats.cpp app/hire_dialog.cpp app/gift_dialog.cpp app/family_tree_dialog.cpp app/type_picker_dialog.cpp app/sim_picker_dialog.cpp app/trip_planner_dialog.cpp app/vacation_benefits_dialog.cpp app/vacation_mementos_dialog.cpp app/destination_dialog.cpp app/college_dialogs.cpp app/corner_sims.cpp app/season_chooser.cpp app/story_album_dialog.cpp app/sub_hood_chooser.cpp app/new_neighborhood_dialogs.cpp app/apartment_choice_dialog.cpp app/game_move_in.cpp app/game_neighbor_lots.cpp app/game_enter_lot.cpp app/gift_codes_dialog.cpp app/game_gift_codes.cpp app/send_to_college_dialog.cpp app/game_send_to_college.cpp app/sim_clothes.cpp app/game_move_out.cpp app/game_move_house.cpp app/make_neighborhood.cpp app/game_custom_neighborhood.cpp app/game_delete_neighborhood.cpp app/change_appearance_dialog.cpp app/surgery_dialog.cpp app/game_surgery.cpp app/face_edit.cpp app/jewelry_page.cpp app/overlay_rows.cpp app/hair_component.cpp app/plan_outfit_dialog.cpp app/notification_stack.cpp app/dialog_fills.cpp app/description_box.cpp app/name_box.cpp app/place_lot_dialog.cpp app/cheat_console.cpp app/needs_panel.cpp app/personality_page.cpp app/relationships_panel.cpp app/rewards_panel.cpp app/reward_popup.cpp app/stack_popup.cpp app/catalog_grid.cpp app/decoration_bin.cpp app/buy_panel.cpp app/collection_page.cpp app/collection_windows.cpp app/lot_ui_collections.cpp app/lot_ui_cells.cpp app/lot_ui_custom.cpp app/lot_ui_business.cpp app/lot_ui_date.cpp app/date_meter.cpp app/build_panel.cpp app/simology_panel.cpp app/interests_page.cpp app/hobbies_page.cpp app/chemistry_page.cpp app/trait_slider.cpp app/create_sim_personality.cpp app/turn_on_dialog.cpp app/lifetime_wants.cpp app/meter_bar.cpp app/skewer.cpp app/wants_panel.cpp app/portraits.cpp app/family_picture_save.cpp app/tenant_portraits.cpp app/cursors.cpp app/swatch_strip.cpp app/design_dialog.cpp app/placement_errors.cpp app/first_load.cpp app/loading_screen.cpp app/game_neighborhood_texts.cpp app/game_hood_flight.cpp
                       app/diagnostics.cpp app/crash_handler.cpp app/crash_dialog.cpp app/describe_dialog.cpp app/unexpected_exit.cpp app/hang_watch.cpp app/report_upload.cpp app/message_box.cpp app/open_renderer.cpp)
        target_link_libraries(neots2 PRIVATE ts2render ts2ui ts2sim ts2diag project_warnings)
        # Audio output needs SDL 3; the SDL 1.2 build keeps the same interface silent.
        if(platform_name STREQUAL "sdl3")
            target_sources(neots2 PRIVATE src/audio/system.cpp)
        else()
            target_sources(neots2 PRIVATE src/audio/system_none.cpp)
        endif()
        add_dependencies(neots2 neots2_version)
        if(sdlgpu_enabled)
            add_dependencies(neots2 neots2_shaders)
        endif()
        if(gl2_enabled)
            add_dependencies(neots2 neots2_gl_shaders)
        endif()
        target_include_directories(neots2 PRIVATE ${CMAKE_BINARY_DIR}/generated)
        if(WIN32)
            # Minidumps and stacks (dbghelp), opening the report's folder and link (shell32), the message
            # (comctl32), what Windows noted of a run that ended without a word (wevtapi).
            # Sending a report (winhttp, and bcrypt for its MD5).
            target_link_libraries(neots2 PRIVATE dbghelp shell32 comctl32 wevtapi winhttp bcrypt)
        endif()
        if(WIN32)
            target_sources(neots2 PRIVATE app/icon/neots2.rc app/neots2.manifest)
        endif()
        # The crash catcher (app/crash_catcher.cpp) is the only code that includes Crashpad's headers,
        # as system headers, so its warnings and build settings stay out of ours.
        add_library(neots2_catcher STATIC app/crash_catcher.cpp)
        target_link_libraries(neots2_catcher PRIVATE ts2diag project_warnings)
        target_link_libraries(neots2 PRIVATE neots2_catcher)
        if(NEOTS2_CRASHPAD AND NOT WIN32 AND platform_name STREQUAL "sdl3")
            # Sentry's copy of Crashpad (Apache-2.0), which builds with CMake, at a fixed commit.
            include(FetchContent)
            set(CRASHPAD_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
            set(CRASHPAD_ENABLE_INSTALL_DEV OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(crashpad GIT_REPOSITORY https://github.com/getsentry/crashpad.git
                                 GIT_TAG db81331bc0dd5904cbf84de59f96e87e8366f182)
            FetchContent_MakeAvailable(crashpad)
            target_include_directories(neots2_catcher SYSTEM PRIVATE ${crashpad_SOURCE_DIR}
                                       ${crashpad_SOURCE_DIR}/third_party/mini_chromium/mini_chromium)
            target_compile_definitions(neots2_catcher PRIVATE NEOTS2_CRASHPAD=1
                                       $<TARGET_PROPERTY:crashpad_interface,INTERFACE_COMPILE_DEFINITIONS>)
            target_link_libraries(neots2_catcher PRIVATE crashpad::client crashpad::util)
            target_compile_definitions(neots2 PRIVATE NEOTS2_CRASHPAD=1)
            # The launcher's built-in Noto Sans (made below), for the window shown while a report is sent.
            target_sources(neots2 PRIVATE ${CMAKE_BINARY_DIR}/generated/noto_sans_Regular.cpp
                           ${CMAKE_BINARY_DIR}/generated/noto_sans_SemiBold.cpp)
            # The handler program goes beside the game, where the catcher starts it from.
            add_dependencies(neots2 crashpad_handler)
            add_custom_command(TARGET neots2 POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:crashpad_handler> $<TARGET_FILE_DIR:neots2>)
        endif()
        # The app loads its shaders and SDL from beside itself (SDL 1.2 is linked in).
        add_custom_command(TARGET neots2 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${shader_dir} $<TARGET_FILE_DIR:neots2>/shaders)
        if(platform_name STREQUAL "sdl3")
            add_custom_command(TARGET neots2 POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3> $<TARGET_FILE_DIR:neots2>)
        endif()

        # Every header compiles on its own (it includes what it uses), so any of them can be included
        # first. Built on request: cmake --build build --config Release --target header_check
        file(GLOB_RECURSE all_headers CONFIGURE_DEPENDS src/*.hpp app/*.hpp)
        # What is for SDL 3 only (the SDL GPU renderer, the launcher) can't be included where it isn't.
        if(NOT platform_name STREQUAL "sdl3")
            list(FILTER all_headers EXCLUDE REGEX "/(src/platform/sdl3/|src/render/renderer(_internals)?\\.hpp$|app/launcher/)")
        endif()
        set(header_sources "")
        foreach(header ${all_headers})
            file(RELATIVE_PATH name ${CMAKE_SOURCE_DIR} ${header})
            string(REGEX REPLACE "[/.]" "_" name ${name})
            set(source ${CMAKE_BINARY_DIR}/header_check/${name}.cpp)
            file(CONFIGURE OUTPUT ${source} CONTENT "#include \"${header}\"\n")
            list(APPEND header_sources ${source})
        endforeach()
        add_library(header_check OBJECT EXCLUDE_FROM_ALL ${header_sources})
        target_link_libraries(header_check PRIVATE ts2render ts2ui ts2sim lua50 freetype project_warnings)
        target_include_directories(header_check PRIVATE ${CMAKE_BINARY_DIR}/generated)
        add_dependencies(header_check neots2_version)
    else()
        message(WARNING "SDL3, a shader compiler (dxc, or glslc off Windows), or spirv-cross on macOS not found: the renderer and the neots2 app are not built")
    endif()

    # The build's version (release number and commit), for logs, crash reports, the exe's details, the
    # screen and the launcher (remade on every build).
    set(version_header ${CMAKE_BINARY_DIR}/generated/neots2_version.hpp)
    add_custom_target(neots2_version
        COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_SOURCE_DIR} -DOUTPUT=${version_header} -DRELEASE=${PROJECT_VERSION}
                -DIS_RELEASE=${NEOTS2_RELEASE} -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake
        BYPRODUCTS ${version_header}
        COMMENT "Stamping the build's version")

    if(SDL3_FOUND)
        add_library(imgui STATIC third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp
                    third_party/imgui/imgui_tables.cpp third_party/imgui/imgui_widgets.cpp
                    third_party/imgui/backends/imgui_impl_sdl3.cpp third_party/imgui/backends/imgui_impl_sdlrenderer3.cpp)
        target_include_directories(imgui PUBLIC third_party/imgui)
        target_link_libraries(imgui PUBLIC SDL3::SDL3)

        # The launcher is its own program. It links only SDL, ImGui, ts2paths and ts2settings (with its log), so it opens even
        # when the game's files or the graphics driver are broken.
        # Its fonts are built into the exe, so it needs no font file when it runs.
        set(launcher_font_sources "")
        foreach(font Regular SemiBold)
            set(font_source ${CMAKE_BINARY_DIR}/generated/noto_sans_${font}.cpp)
            add_custom_command(OUTPUT ${font_source}
                COMMAND ${CMAKE_COMMAND} -DINPUT=${CMAKE_SOURCE_DIR}/third_party/fonts/NotoSans-${font}.ttf
                        -DOUTPUT=${font_source} -DNAME=notoSans${font} -P ${CMAKE_SOURCE_DIR}/cmake/embed_file.cmake
                DEPENDS ${CMAKE_SOURCE_DIR}/third_party/fonts/NotoSans-${font}.ttf ${CMAKE_SOURCE_DIR}/cmake/embed_file.cmake
                COMMENT "Building NotoSans-${font}.ttf into the launcher")
            list(APPEND launcher_font_sources ${font_source})
        endforeach()

        add_executable(neots2-launcher WIN32 app/launcher/main.cpp app/launcher/launcher_ui.cpp app/launcher/game_start.cpp
                       app/launcher/launcher_style.cpp app/launcher/running_games.cpp app/launcher/release_check.cpp
                       src/platform/sdl3/window_room.cpp src/platform/sdl3/documents_folder.cpp ${launcher_font_sources})
        target_include_directories(neots2-launcher PRIVATE app ${CMAKE_BINARY_DIR}/generated)
        add_dependencies(neots2-launcher neots2_version)
        target_link_libraries(neots2-launcher PRIVATE ts2paths ts2settings imgui SDL3::SDL3 project_warnings)
        if(gl2_enabled)
            # So that it offers the OpenGL 2 choice only when the game has that renderer.
            target_compile_definitions(neots2-launcher PRIVATE NEOTS2_GL2=1)
        endif()
        if(NEOTS2_CRASHPAD)
            # So that it offers to report a problem only when the game can send one.
            target_compile_definitions(neots2-launcher PRIVATE NEOTS2_CRASHPAD=1)
        endif()
        if(WIN32)
            target_sources(neots2-launcher PRIVATE app/launcher/launcher.rc app/launcher/launcher.manifest src/platform/sdl3/window_frame_win32.cpp)
            target_link_libraries(neots2-launcher PRIVATE dwmapi winhttp)  # asking for the newest release
        endif()
        if(MSVC)
            # SDL3.dll is loaded on first use, so the launcher can say what to do when it's missing.
            target_link_options(neots2-launcher PRIVATE /DELAYLOAD:SDL3.dll)
            target_link_libraries(neots2-launcher PRIVATE delayimp comctl32)
        endif()
        add_custom_command(TARGET neots2-launcher POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3> $<TARGET_FILE_DIR:neots2-launcher>)

        foreach(target neots2-launcher ts2paths ts2settings)
            get_target_property(linked ${target} LINK_LIBRARIES)
            foreach(library ts2render ts2render_gl ts2renderplan ts2ui ts2sim ts2scene ts2content ts2formats lua50)
                if(library IN_LIST linked)
                    message(FATAL_ERROR "${target} must not link ${library}: the launcher stays apart from the engine")
                endif()
            endforeach()
        endforeach()
    endif()
endif()

# Precompiled headers. Only the standard library's go in, as a change to one of our own headers would
# compile a whole library again. app/game.hpp brings in most of the game, so the files that include it
# are a group of their own that shares it. They all compile again when it changes anyway.
if(NEOTS2_PCH)
    set(common_headers algorithm array atomic bit cctype charconv chrono cmath cstddef cstdint cstdio cstdlib cstring
        exception filesystem format fstream functional iterator limits map memory optional random set span
        stdexcept string string_view system_error tuple unordered_map unordered_set utility vector)
    list(TRANSFORM common_headers REPLACE "(.+)" "$<$<COMPILE_LANGUAGE:CXX>:<\\1$<ANGLE-R>>")
    foreach(target ts2formats ts2content ts2sim ts2scene ts2ui neots2 vm_tests)
        if(TARGET ${target})
            target_precompile_headers(${target} PRIVATE ${common_headers})
        endif()
    endforeach()
    if(TARGET neots2)
        get_target_property(app_sources neots2 SOURCES)
        set(game_sources)
        foreach(source ${app_sources})
            if(source MATCHES "^app/.*[.]cpp$")
                file(STRINGS ${source} game_include REGEX "^#include \"game[.]hpp\"" LIMIT_COUNT 1)
                if(game_include)
                    list(APPEND game_sources ${source})
                endif()
            endif()
        endforeach()
        list(REMOVE_ITEM app_sources ${game_sources})
        add_library(neots2_game OBJECT ${game_sources})
        set_property(TARGET neots2 PROPERTY SOURCES ${app_sources} $<TARGET_OBJECTS:neots2_game>)
        target_link_libraries(neots2_game PRIVATE ts2render ts2ui ts2sim ts2diag project_warnings)
        target_include_directories(neots2_game PRIVATE $<TARGET_PROPERTY:neots2,INCLUDE_DIRECTORIES>)
        target_compile_definitions(neots2_game PRIVATE $<TARGET_PROPERTY:neots2,COMPILE_DEFINITIONS>)
        get_target_property(app_needs neots2 MANUALLY_ADDED_DEPENDENCIES)
        add_dependencies(neots2_game ${app_needs})
        target_precompile_headers(neots2_game PRIVATE ${common_headers} app/game.hpp)
    endif()
endif()

# Machine-specific additions, if any.
include(${CMAKE_CURRENT_SOURCE_DIR}/local.cmake OPTIONAL)
