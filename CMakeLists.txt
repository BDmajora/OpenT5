cmake_minimum_required(VERSION 3.16)
project(BO1Zombies)

# This path is consumed only by the build. The engine opens the staged waw/ data.
set(default_waw_data "$ENV{WAW_DIR}")
if(NOT default_waw_data)
    foreach(parent IN ITEMS "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
        foreach(name IN ITEMS "Call of Duty World at War" "Call of Duty World At War")
            if(IS_DIRECTORY "${parent}/${name}/main" AND IS_DIRECTORY "${parent}/${name}/zone")
                set(default_waw_data "${parent}/${name}")
                break()
            endif()
        endforeach()
        if(default_waw_data)
            break()
        endif()
    endforeach()
endif()
set(BO1_WAW_DATA_DIR "${default_waw_data}" CACHE PATH "World at War installation to use as build input")

function(bo1_stage_world_at_war destination)
    if(POLICY CMP0112)
        cmake_policy(SET CMP0112 NEW)
    endif()
    if(NOT BO1_WAW_DATA_DIR)
        return()
    endif()
    add_custom_target(bo1_stage_waw_data
        COMMAND "${CMAKE_COMMAND}" "-Dsource=${BO1_WAW_DATA_DIR}" "-Ddestination=${destination}/waw"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/StageWorldAtWarAssets.cmake"
        COMMENT "Staging World at War dependencies beside the game data"
        VERBATIM
    )
    add_dependencies(BO1Zombies bo1_stage_waw_data)
endfunction()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_package(Threads REQUIRED)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        cmake_files.cmake tools/posix_build.py src/platform/posix_units.txt
        data/main/playlists_sp.info
    )
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/posix_build.py" --list
        OUTPUT_VARIABLE portable_units RESULT_VARIABLE portable_list_status OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT portable_list_status EQUAL 0)
        message(FATAL_ERROR "Could not read the POSIX engine source list.")
    endif()
    string(REPLACE "\n" ";" portable_units "${portable_units}")
    option(BUILD_TESTING "Build the standalone regression tests" OFF)
    if(BUILD_TESTING)
        add_subdirectory(src/gfx_rhi)
    else()
        add_subdirectory(src/gfx_rhi EXCLUDE_FROM_ALL)
    endif()
    if(NOT RHI_SDL)
        message(FATAL_ERROR "The POSIX engine target requires RHI_SDL (its window provider).")
    endif()

    # portable_units includes the platform units in src/platform/posix_units.txt
    add_executable(BO1Zombies ${portable_units})
    set_target_properties(BO1Zombies PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/bin>")
    install(TARGETS BO1Zombies RUNTIME DESTINATION bin)
    bo1_stage_world_at_war("${CMAKE_BINARY_DIR}/bin")
    install(DIRECTORY "${CMAKE_BINARY_DIR}/bin/waw" DESTINATION bin OPTIONAL)

    set(default_game_data "${CMAKE_CURRENT_SOURCE_DIR}/../Call of Duty - Black Ops")
    if(NOT IS_DIRECTORY "${default_game_data}")
        set(default_game_data "")
    endif()
    set(BO1_GAME_DATA_DIR "${default_game_data}" CACHE PATH "Black Ops game data to stage beside the Linux executable")
    if(BO1_GAME_DATA_DIR)
        add_custom_target(bo1_stage_linux_assets
            COMMAND "${CMAKE_COMMAND}"
                "-Dsource=${BO1_GAME_DATA_DIR}" "-Ddestination=${CMAKE_BINARY_DIR}/bin"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/StageLinuxAssets.cmake"
            COMMENT "Staging Black Ops data beside the Linux executable"
            VERBATIM
        )
        add_dependencies(BO1Zombies bo1_stage_linux_assets)
    endif()

    # Black Ops II maps (src/database/t6): the build reads the Black Ops II install, never the game. bo1_t6_stage
    # (tools/t6_stage.cpp) decrypts the zones the maps need and converts their textures into bin/bo2/ (zone/*.t6z,
    # images/*.iwi); the engine loads only that. Rewritten when a source zone changes.
    set(default_bo2_data "$ENV{BO2_DIR}")
    if(NOT default_bo2_data)
        foreach(name IN ITEMS "Call of Duty Black Ops II" "Call of Duty - Black Ops II")
            if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../${name}/zone/all")
                set(default_bo2_data "${CMAKE_CURRENT_SOURCE_DIR}/../${name}")
                break()
            endif()
        endforeach()
    endif()
    set(BO1_BO2_DATA_DIR "${default_bo2_data}" CACHE PATH "Black Ops II installation the build converts maps from")
    if(IS_SYMLINK "${CMAKE_BINARY_DIR}/bin/bo2")
        file(REMOVE "${CMAKE_BINARY_DIR}/bin/bo2") # earlier builds linked the install here
    endif()
    if(BO1_BO2_DATA_DIR AND IS_DIRECTORY "${BO1_BO2_DATA_DIR}/zone/all")
        file(GLOB bo1_zlib_sources "${CMAKE_CURRENT_SOURCE_DIR}/src/zlib/*.c")
        list(FILTER bo1_zlib_sources EXCLUDE REGEX "gzio\\.c$")
        add_executable(bo1_t6_stage
            tools/t6_stage.cpp
            src/database/t6/t6_fastfile.cpp
            src/database/t6/t6_zone.cpp
            src/database/t6/t6_ipak.cpp
            src/minilzo/minilzo.cpp
            ${bo1_zlib_sources}
        )
        target_include_directories(bo1_t6_stage PRIVATE src src/database/t6)
        target_compile_features(bo1_t6_stage PRIVATE cxx_std_20)
        set_target_properties(bo1_t6_stage PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
        add_custom_target(bo1_stage_bo2
            COMMAND bo1_t6_stage "${BO1_BO2_DATA_DIR}" "${CMAKE_BINARY_DIR}/bin/bo2"
            COMMENT "Converting Black Ops II maps into bin/bo2"
            VERBATIM
        )
        add_dependencies(BO1Zombies bo1_stage_bo2)
    endif()

    # The port's own data (data/main/: front-end pages, playlists) goes to main/ next to the executable, and the bundled
    # mods to mods/ (custom maps and mods are found there and in <profile>/mods; see src/qcommon/com_custommaps.h).
    # copy_directory merges: files a player added to bin/mods or bin/main stay.
    add_custom_target(bo1_stage_port_data ALL
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data/main" "${CMAKE_BINARY_DIR}/bin/main"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/mods" "${CMAKE_BINARY_DIR}/bin/mods"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/bin/usermaps"
        COMMENT "Copying data/main/ and mods/ beside the Linux executable"
        VERBATIM
    )
    add_dependencies(BO1Zombies bo1_stage_port_data)

    # Keep the offline playlist defaults available when only the executable is installed.
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/data/main/playlists_sp.info" zombie_playlist)
    file(CONFIGURE OUTPUT bo1_zombie_playlist.h CONTENT
        "inline constexpr char bo1_zombie_playlist[] = R\"playlist(@zombie_playlist@)playlist\";\n"
        @ONLY
    )
    target_compile_features(BO1Zombies PRIVATE c_std_11 cxx_std_20)
    target_compile_definitions(BO1Zombies PRIVATE BO1_MP BO1_POSIX BO1_POSIX_SDL BO1_EMBED_ZOMBIE_PLAYLIST LTM_DESC LTC_NO_ASM)
    target_compile_options(BO1Zombies PRIVATE
        -include "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/pcompat.h"
        -fwrapv -fno-strict-aliasing -fno-delete-null-pointer-checks
        $<$<CONFIG:Release>:-O1>
        $<$<COMPILE_LANG_AND_ID:C,Clang>:-Wno-incompatible-pointer-types;-Wno-incompatible-function-pointer-types;-Wno-implicit-function-declaration;-Wno-int-conversion>
        $<$<COMPILE_LANG_AND_ID:CXX,Clang>:-Wno-c++11-narrowing;-Werror=int-to-pointer-cast>
        $<$<COMPILE_LANG_AND_ID:CXX,GNU>:-fpermissive;-Wno-narrowing>
    )
    target_include_directories(BO1Zombies PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" src/platform/posix/include . src src/libs
        src/libs/libtomcrypt-1.17/src/headers src/libs/libtommath-1.0 src/libs/libvpx-1.5.0/include
    )
    if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|i.86)$")
        find_path(BO1_SIMDE_INCLUDE_DIR simde/x86/sse4.1.h REQUIRED)
        target_include_directories(BO1Zombies PRIVATE "${BO1_SIMDE_INCLUDE_DIR}")
    endif()
    target_link_libraries(BO1Zombies PRIVATE rhi Threads::Threads ${CMAKE_DL_LIBS})

    # Standalone layout / portability tests (tests/layout, tests/physics, tests/audit). enable_testing() is
    # directory scoped, so CTest is included here as well as in src/gfx_rhi.
    include(CTest)
    if(BUILD_TESTING)
        add_subdirectory(tests)
    endif()
    return()
endif()

# The old 32-bit MSVC target (Direct3D 9, June 2010 DirectX SDK, /machine:x86) is gone with the Direct3D code it
# linked. Every platform builds the portable engine above; Windows and ReactOS draw with Vulkan or OpenGL.
message(FATAL_ERROR "Only the portable engine target exists. A Windows build reuses it with the Vulkan and OpenGL "
    "backends; configure on Linux, or wire the Windows toolchain into the portable branch above.")
