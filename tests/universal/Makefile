# Shared string and info helper tests. Run from the repository root with make -C tests/universal check
# SAN adds sanitizer flags such as SAN="-fsanitize=address,undefined" with CXX=g++
ROOT := ../..
CXX ?= clang++
OUT := build
SAN ?=
FLAGS := -std=gnu++20 -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 \
	-DBO1_MP -DBO1_POSIX -DBO1_POSIX_SDL -DNDEBUG -DLTM_DESC -DLTC_NO_ASM \
	-I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src -I$(ROOT)/src/libs \
	-I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0 \
	$(shell pkg-config --cflags sdl3 2>/dev/null) $(SAN)
SRCS := q_shared_test.cpp $(ROOT)/src/universal/q_shared.cpp $(ROOT)/src/universal/com_shared.cpp \
	$(ROOT)/src/universal/com_math_anglevectors.cpp $(ROOT)/src/platform/posix/win32_system.cpp \
	$(ROOT)/src/platform/posix/win32_kernel.cpp

.PHONY: check clean
check: $(OUT)/q_shared_test $(OUT)/md4_test $(OUT)/com_math_test $(OUT)/ccs_test $(OUT)/stringtable_test $(OUT)/parse_test
	./$(OUT)/q_shared_test
	./$(OUT)/md4_test
	./$(OUT)/com_math_test
	./$(OUT)/ccs_test
	./$(OUT)/stringtable_test
	./$(OUT)/parse_test

$(OUT)/parse_test: parse_test.cpp $(ROOT)/src/universal/q_parse.cpp
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -ffunction-sections -fdata-sections $^ -Wl,--gc-sections -o $@

TABLE_SRCS := stringtable_test.cpp $(ROOT)/src/universal/com_stringtable.cpp $(ROOT)/src/universal/com_stringtable_obj.cpp \
	$(ROOT)/src/qcommon/md4.cpp $(ROOT)/src/universal/q_parse.cpp

$(OUT)/stringtable_test: $(TABLE_SRCS)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -ffunction-sections -fdata-sections $^ -Wl,--gc-sections -o $@

$(OUT)/ccs_test: ccs_test.cpp $(ROOT)/src/universal/com_constantconfigstrings.cpp
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -ffunction-sections -fdata-sections $^ -Wl,--gc-sections -o $@

MATH_SRCS := com_math_test.cpp $(ROOT)/src/universal/com_math.cpp $(ROOT)/src/universal/com_math_anglevectors.cpp

$(OUT)/com_math_test: $(MATH_SRCS) $(ROOT)/src/universal/com_math.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -ffunction-sections -fdata-sections $(MATH_SRCS) -Wl,--gc-sections -o $@

$(OUT)/md4_test: md4_test.cpp $(ROOT)/src/qcommon/md4.cpp $(ROOT)/src/qcommon/md4.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) md4_test.cpp $(ROOT)/src/qcommon/md4.cpp -o $@

$(OUT)/q_shared_test: $(SRCS) $(ROOT)/src/universal/q_shared.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -ffunction-sections -fdata-sections $(SRCS) -Wl,--gc-sections -pthread -o $@

clean:
	rm -rf $(OUT)
