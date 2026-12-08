# Zone loader stream test (64-bit port). Run from the repository root: make -C tests/zone check
ROOT := ../..
CXX := clang++
OUT := build
FLAGS := -std=gnu++20 -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 -ffunction-sections -fdata-sections \
	-DBO1_MP -DBO1_POSIX -DBO1_POSIX_SDL -DNDEBUG -DLTM_DESC -DLTC_NO_ASM \
	-I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src -I$(ROOT)/src/libs \
	-I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0 \
	$(shell pkg-config --cflags sdl3 2>/dev/null)
SRCS := zone_stream_test.cpp $(ROOT)/src/database/db_layout.cpp $(ROOT)/src/database/db_stream.cpp \
	$(ROOT)/src/database/db_stream_load.cpp

.PHONY: check
check: $(OUT)/zone_stream_test $(OUT)/zone_records_test
	./$(OUT)/zone_stream_test
	./$(OUT)/zone_records_test

RSRCS := zone_records_test.cpp $(filter-out zone_stream_test.cpp,$(SRCS))
$(OUT)/zone_records_test: $(RSRCS) $(wildcard $(ROOT)/src/database/db_layout*.h $(ROOT)/src/database/db_stream*.h)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) $(SAN) $(RSRCS) -Wl,--gc-sections -o $@

$(OUT)/zone_stream_test: $(SRCS) $(wildcard $(ROOT)/src/database/db_layout*.h $(ROOT)/src/database/db_layout_gen.inc $(ROOT)/src/database/db_stream*.h)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) $(SAN) $(SRCS) -Wl,--gc-sections -o $@

# Retail fastfiles (your own copy): make -C tests/zone check-zones ZONES=<zone dir> [FILTER="zombie_theater common_zombie"]
ZONES ?= $(ROOT)/../Call of Duty - Black Ops/zone
SAN ?=
.PHONY: check-zones
check-zones: $(OUT)/zone_file_test
	ASAN_OPTIONS=detect_leaks=0 python3 run_zones.py ./$(OUT)/zone_file_test "$(ZONES)" $(FILTER)

ZSRCS := zone_file_test.cpp $(filter-out zone_stream_test.cpp,$(SRCS)) $(ROOT)/src/database/db_load.cpp
$(OUT)/zone_file_test: $(ZSRCS) $(wildcard $(ROOT)/src/database/*.h $(ROOT)/src/database/*.inc)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) $(SAN) $(ZSRCS) -Wl,--gc-sections -o $@

.PHONY: clean
clean:
	rm -rf $(OUT)
