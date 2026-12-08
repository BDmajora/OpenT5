# Standalone portability suites use engine headers and selected source files without linking the game.
set(BO1_TEST_ROOT "${CMAKE_SOURCE_DIR}")
set(BO1_TEST_INCLUDES
    "${BO1_TEST_ROOT}/src/platform/posix/include" "${BO1_TEST_ROOT}" "${BO1_TEST_ROOT}/src" "${BO1_TEST_ROOT}/src/libs"
    "${BO1_TEST_ROOT}/src/libs/libtomcrypt-1.17/src/headers" "${BO1_TEST_ROOT}/src/libs/libtommath-1.0")
find_package(SDL3 3.2 CONFIG REQUIRED)

function(bo1_standalone_test name)
    add_executable(${name} ${ARGN})
    target_compile_features(${name} PRIVATE cxx_std_20)
    target_compile_definitions(${name} PRIVATE BO1_MP BO1_POSIX BO1_POSIX_SDL NDEBUG LTM_DESC LTC_NO_ASM)
    target_compile_options(${name} PRIVATE -include "${BO1_TEST_ROOT}/src/platform/pcompat.h" -fwrapv -fno-strict-aliasing -w)
    target_include_directories(${name} PRIVATE ${BO1_TEST_INCLUDES})
    target_link_libraries(${name} PRIVATE SDL3::Headers)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

# centity_s / flameGeneric_s / GfxStaticModelDrawStream bit numbering (the flagBits views)
bo1_standalone_test(bitfield_layout_test layout/bitfield_layout_test.cpp)

# the vendored zlib and the stream size the engine passes to it
file(GLOB BO1_ZLIB_SOURCES "${BO1_TEST_ROOT}/src/zlib/*.c")
list(FILTER BO1_ZLIB_SOURCES EXCLUDE REGEX "gzio\\.c$")
bo1_standalone_test(zlib_stream_test layout/zlib_stream_test.cpp "${BO1_TEST_ROOT}/src/qcommon/unzip.cpp"
    "${BO1_TEST_ROOT}/src/universal/com_files.cpp" "${BO1_TEST_ROOT}/src/universal/q_shared.cpp"
    "${BO1_TEST_ROOT}/src/universal/com_shared.cpp"
    "${BO1_TEST_ROOT}/src/platform/posix/win32_system.cpp"
    "${BO1_TEST_ROOT}/src/clientscript/cscr_parser.cpp"
    "${BO1_TEST_ROOT}/src/qcommon/md4.cpp" ${BO1_ZLIB_SOURCES})
target_include_directories(zlib_stream_test PRIVATE "${BO1_TEST_ROOT}/src")
target_compile_options(zlib_stream_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(zlib_stream_test PRIVATE -Wl,--gc-sections)

# network Huffman tables
bo1_standalone_test(huffman_test layout/huffman_test.cpp "${BO1_TEST_ROOT}/src/qcommon/huffman.cpp")

# asset registry entry-pool indices (links were byte offsets scaled by the exe's 16-byte entry)
bo1_standalone_test(asset_entry_index_test layout/asset_entry_index_test.cpp)
bo1_standalone_test(crt_semantics_test layout/crt_semantics_test.cpp)
bo1_standalone_test(configstrings_test layout/configstrings_test.cpp "${BO1_TEST_ROOT}/src/universal/com_constantconfigstrings.cpp")
target_compile_options(configstrings_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(configstrings_test PRIVATE -Wl,--gc-sections)
bo1_standalone_test(thread_affinity_test layout/thread_affinity_test.cpp "${BO1_TEST_ROOT}/src/qcommon/threads.cpp")
target_compile_options(thread_affinity_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(thread_affinity_test PRIVATE -Wl,--gc-sections)
bo1_standalone_test(physicalmemory_free_test layout/physicalmemory_free_test.cpp "${BO1_TEST_ROOT}/src/universal/physicalmemory.cpp")
target_compile_options(physicalmemory_free_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(physicalmemory_free_test PRIVATE -Wl,--gc-sections)
bo1_standalone_test(ui_levelshot_test layout/ui_levelshot_test.cpp "${BO1_TEST_ROOT}/src/ui/ui_main_pc.cpp")
target_compile_options(ui_levelshot_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(ui_levelshot_test PRIVATE -Wl,--gc-sections)
bo1_standalone_test(occluder_test layout/occluder_test.cpp "${BO1_TEST_ROOT}/src/gfx_d3d/r_dpvs_static.cpp")
target_compile_options(occluder_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(occluder_test PRIVATE -Wl,--gc-sections)
bo1_standalone_test(stream_alloc_test layout/stream_alloc_test.cpp "${BO1_TEST_ROOT}/src/gfx_d3d/r_streamalloc.cpp")
target_compile_options(stream_alloc_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(stream_alloc_test PRIVATE -Wl,--gc-sections)

# the Win32 compatibility layer: kernel objects, threads, files, memory, message queue, desktop queries (SDL dummy driver)
file(GLOB BO1_WIN32_LAYER_SOURCES "${BO1_TEST_ROOT}/src/platform/posix/win32_*.cpp")
# the desktop bridge starts SDL video through the shared main-monitor lookup
list(APPEND BO1_WIN32_LAYER_SOURCES "${BO1_TEST_ROOT}/src/platform/posix/sdl_video.cpp")
bo1_standalone_test(hunk_memory_test layout/hunk_memory_test.cpp
    "${BO1_TEST_ROOT}/src/universal/com_memory.cpp" "${BO1_TEST_ROOT}/src/platform/posix/win32_system.cpp"
    "${BO1_TEST_ROOT}/src/platform/posix/win32_kernel.cpp")
target_compile_options(hunk_memory_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(hunk_memory_test PRIVATE -Wl,--gc-sections)
target_link_libraries(hunk_memory_test PRIVATE Threads::Threads)
bo1_standalone_test(win32_compat_test platform/win32_compat_test.cpp "${BO1_TEST_ROOT}/tl/tl_system.cpp"
    "${BO1_TEST_ROOT}/src/win32/win_shared.cpp" ${BO1_WIN32_LAYER_SOURCES})
target_compile_options(win32_compat_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(win32_compat_test PRIVATE -Wl,--gc-sections)
target_link_libraries(win32_compat_test PRIVATE SDL3::SDL3 ${CMAKE_DL_LIBS} Threads::Threads)
set_tests_properties(win32_compat_test PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

# the dedicated server's stdin line reader: it runs every frame, so it must never block
bo1_standalone_test(console_input_test platform/console_input_test.cpp "${BO1_TEST_ROOT}/src/platform/posix/console_input.cpp")
bo1_standalone_test(sdl_window_input_test platform/sdl_window_input_test.cpp
    "${BO1_TEST_ROOT}/src/platform/posix/sys_render_window_sdl.cpp" "${BO1_TEST_ROOT}/src/input/in_xinput_sdl.cpp"
    "${BO1_TEST_ROOT}/src/platform/posix/sdl_video.cpp")
# the KDE main-monitor lookup: kwinoutputconfig.json setups against the connected displays
bo1_standalone_test(sdl_video_test platform/sdl_video_test.cpp "${BO1_TEST_ROOT}/src/platform/posix/sdl_video.cpp")
target_link_libraries(sdl_video_test PRIVATE SDL3::SDL3)
target_link_libraries(sdl_window_input_test PRIVATE rhi Threads::Threads)
set_tests_properties(sdl_window_input_test PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy")

# the software XAudio2 engine (voices, submixes, XAPO effects, ADPCM) in manual-clock mode, and one real-time pass on SDL dummy audio
bo1_standalone_test(xaudio2_soft_test sound/xaudio2_soft_test.cpp "${BO1_TEST_ROOT}/src/sound/xaudio2_soft.cpp"
                    "${BO1_TEST_ROOT}/src/sound/xwma_decode.cpp" "${BO1_TEST_ROOT}/src/platform/posix/media_process.cpp"
                    "${BO1_TEST_ROOT}/src/snd_out/snd_out_sdl.cpp" ${BO1_WIN32_LAYER_SOURCES})
target_link_libraries(xaudio2_soft_test PRIVATE SDL3::SDL3 ${CMAKE_DL_LIBS} Threads::Threads)
set_tests_properties(xaudio2_soft_test PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
add_test(NAME xwma_mixer_test COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/sound/xwma_fixture_test.py"
                                     "$<TARGET_FILE:xaudio2_soft_test>")
set_tests_properties(xwma_mixer_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
bo1_standalone_test(bink_portable_test runtime/bink_portable_test.cpp "${BO1_TEST_ROOT}/src/binklib/bink_portable.cpp"
                    "${BO1_TEST_ROOT}/src/platform/posix/media_process.cpp" "${BO1_TEST_ROOT}/src/snd_out/snd_out_sdl.cpp")
target_link_libraries(bink_portable_test PRIVATE SDL3::SDL3 Threads::Threads)
set_tests_properties(bink_portable_test PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 15)
add_test(NAME bink_audio_stall_test COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/bink_stall_fixture_test.py" "$<TARGET_FILE:bink_portable_test>")
set_tests_properties(bink_audio_stall_test PROPERTIES TIMEOUT 12)

# generic AVL map used by movers, convex hulls and the gjk controller database
bo1_standalone_test(avl_map_test physics/avl_map_test.cpp "${BO1_TEST_ROOT}/src/physics/phys_generic_avl_map.cpp")
bo1_standalone_test(slot_pool_test physics/slot_pool_test.cpp "${BO1_TEST_ROOT}/src/physics/phys_mem_new.cpp")
bo1_standalone_test(physpreset_load_test physics/physpreset_load_test.cpp
    "${BO1_TEST_ROOT}/src/physics/physpreset_load_obj.cpp" "${BO1_TEST_ROOT}/src/universal/q_shared.cpp")
target_compile_options(physpreset_load_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(physpreset_load_test PRIVATE -Wl,--gc-sections)

bo1_standalone_test(zone_stream_test zone/zone_stream_test.cpp "${BO1_TEST_ROOT}/src/database/db_layout.cpp"
    "${BO1_TEST_ROOT}/src/database/db_stream.cpp" "${BO1_TEST_ROOT}/src/database/db_stream_load.cpp")
target_compile_options(zone_stream_test PRIVATE -ffunction-sections -fdata-sections)
target_link_options(zone_stream_test PRIVATE -Wl,--gc-sections)

bo1_standalone_test(lzo_length_slot_test memfile/lzo_length_slot_test.cpp "${BO1_TEST_ROOT}/src/minilzo/minilzo.cpp"
    "${BO1_TEST_ROOT}/src/universal/memfile.cpp")
bo1_standalone_test(snd_out_test snd_out/snd_out_test.cpp "${BO1_TEST_ROOT}/src/snd_out/snd_out_sdl.cpp")
target_link_libraries(snd_out_test PRIVATE SDL3::SDL3 Threads::Threads)
set_tests_properties(snd_out_test PROPERTIES ENVIRONMENT "SDL_AUDIODRIVER=dummy" TIMEOUT 60)

# the audit tools' detectors, and (slow) both audits over every translation unit
add_test(NAME audit-detectors COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/audit/run_audit_tests.py")
add_test(NAME audit-project COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/audit/run_audit_tests.py" --project)
set_tests_properties(audit-project PROPERTIES LABELS slow)
