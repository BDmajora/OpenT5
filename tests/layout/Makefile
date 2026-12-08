# Layout and portability regression tests (64-bit port). Run from the repository root: make -C tests/layout check
#   check        bit-field layout, zlib stream setup, Huffman tables, and the audit detectors' synthetic fixtures
#   check-audit  the above audit tests plus both audits over every translation unit (about 30 s)
ROOT := ../..
CXX := clang++
CC := clang
OUT := build
COMMON := -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 \
	-DBO1_MP -DBO1_POSIX -DBO1_POSIX_SDL -DNDEBUG -DLTM_DESC -DLTC_NO_ASM \
	-I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src -I$(ROOT)/src/libs \
	-I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0 \
	$(shell pkg-config --cflags sdl3 2>/dev/null)
CXXFLAGS := -std=gnu++20 $(COMMON) $(SAN)
CFLAGS := -std=gnu11 -fPIC -w -g -O1 -I$(ROOT)/src $(SAN)
ZLIB_OBJS := $(patsubst $(ROOT)/src/zlib/%.c,$(OUT)/zlib/%.o,$(filter-out $(ROOT)/src/zlib/gzio.c,$(wildcard $(ROOT)/src/zlib/*.c)))

.PHONY: check check-audit clean
check: $(OUT)/bitfield_layout_test $(OUT)/zlib_stream_test $(OUT)/unzip_test $(OUT)/huffman_test $(OUT)/asset_entry_index_test $(OUT)/crt_semantics_test $(OUT)/configstrings_test $(OUT)/thread_affinity_test $(OUT)/threads_test $(OUT)/physicalmemory_free_test $(OUT)/hunk_memory_test $(OUT)/com_memory_test $(OUT)/ui_levelshot_test $(OUT)/occluder_test $(OUT)/stream_alloc_test
	./$(OUT)/bitfield_layout_test
	./$(OUT)/asset_entry_index_test
	./$(OUT)/crt_semantics_test
	./$(OUT)/configstrings_test
	./$(OUT)/thread_affinity_test
	./$(OUT)/threads_test
	./$(OUT)/physicalmemory_free_test
	./$(OUT)/hunk_memory_test
	./$(OUT)/com_memory_test
	./$(OUT)/ui_levelshot_test
	./$(OUT)/occluder_test
	./$(OUT)/stream_alloc_test
	./$(OUT)/zlib_stream_test
	./$(OUT)/unzip_test
	./$(OUT)/huffman_test
	python3 $(ROOT)/tests/audit/run_audit_tests.py

check-audit: check
	python3 $(ROOT)/tests/audit/run_audit_tests.py --project

$(OUT)/bitfield_layout_test: bitfield_layout_test.cpp $(ROOT)/src/qcommon/script_mover_scale.h $(wildcard $(ROOT)/src/bgame/bg_local.h $(ROOT)/src/flame/flame_system.h)
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $< -o $@

$(OUT)/asset_entry_index_test: asset_entry_index_test.cpp $(ROOT)/src/database/db_registry.h
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $< -o $@

$(OUT)/crt_semantics_test: crt_semantics_test.cpp $(ROOT)/src/platform/pcompat.h
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $< -o $@

$(OUT)/configstrings_test: configstrings_test.cpp $(ROOT)/src/universal/com_constantconfigstrings.cpp $(ROOT)/src/universal/com_constantconfigstrings.h
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections $(filter %.cpp,$^) -o $@

$(OUT)/thread_affinity_test: thread_affinity_test.cpp $(ROOT)/src/qcommon/threads.cpp $(ROOT)/src/qcommon/threads.h
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections $(filter %.cpp,$^) -o $@

$(OUT)/threads_test: threads_test.cpp $(ROOT)/src/qcommon/threads.cpp $(ROOT)/src/qcommon/threads.h $(ROOT)/src/platform/posix/win32_kernel.cpp $(ROOT)/src/platform/posix/win32_system.cpp
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread $(filter %.cpp,$^) -o $@

$(OUT)/physicalmemory_free_test: physicalmemory_free_test.cpp $(ROOT)/src/universal/physicalmemory.cpp $(ROOT)/src/universal/physicalmemory.h
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections $(filter %.cpp,$^) -o $@

$(OUT)/hunk_memory_test: hunk_memory_test.cpp $(ROOT)/src/universal/com_memory.cpp $(ROOT)/src/universal/com_memory.h $(ROOT)/src/platform/posix/win32_system.cpp $(ROOT)/src/platform/posix/win32_kernel.cpp
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread $(filter %.cpp,$^) -o $@

$(OUT)/com_memory_test: com_memory_test.cpp $(ROOT)/src/universal/com_memory.cpp $(ROOT)/src/universal/com_memory.h $(ROOT)/src/platform/posix/win32_system.cpp $(ROOT)/src/platform/posix/win32_kernel.cpp
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread $(filter %.cpp,$^) -o $@

$(OUT)/ui_levelshot_test: ui_levelshot_test.cpp $(ROOT)/src/ui/ui_main_pc.cpp
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections $^ -o $@

$(OUT)/occluder_test: occluder_test.cpp $(ROOT)/src/gfx_d3d/r_dpvs_static.cpp
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections $^ -o $@

$(OUT)/stream_alloc_test: stream_alloc_test.cpp $(ROOT)/src/gfx_d3d/r_streamalloc.cpp
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections $^ -o $@

$(OUT)/huffman_test: huffman_test.cpp $(ROOT)/src/qcommon/huffman.cpp $(ROOT)/src/qcommon/huffman.h
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) huffman_test.cpp $(ROOT)/src/qcommon/huffman.cpp -o $@

$(OUT)/zlib_stream_test: zlib_stream_test.cpp $(ROOT)/src/qcommon/unzip.cpp \
	$(ROOT)/src/universal/com_files.cpp $(ROOT)/src/universal/com_shared.cpp $(ROOT)/src/universal/q_shared.cpp \
	$(ROOT)/src/platform/posix/win32_system.cpp \
	$(ROOT)/src/clientscript/cscr_parser.cpp $(ROOT)/src/clientscript/cscr_compression.h \
	$(ROOT)/src/qcommon/md4.cpp $(ROOT)/src/universal/com_files.h $(ROOT)/src/universal/com_shared.h $(ZLIB_OBJS)
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections $(filter %.cpp %.o,$^) -o $@

$(OUT)/unzip_test: unzip_test.cpp $(ROOT)/src/qcommon/unzip.cpp $(ROOT)/src/qcommon/unzip.h $(ZLIB_OBJS)
	mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=calloc $(filter %.cpp %.o,$^) -o $@

$(OUT)/zlib/%.o: $(ROOT)/src/zlib/%.c
	mkdir -p $(OUT)/zlib
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -rf $(OUT)
