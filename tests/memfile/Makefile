# MemFile LZO length-slot regression test (src/universal/memfile_lzo.h). From the repository root: make -C tests/memfile check
#   SAN   extra compiler flags, e.g. SAN="-fsanitize=address,undefined" (gcc)
# miniLZO reads 16/32-bit values from unaligned addresses on purpose (its x86 fast path), which UBSan's alignment check reports;
# that is the library's documented behaviour, not a defect of ours, so the library object alone is built without that one check.
ROOT := ../..
CXX ?= clang++
OUT := build
SAN ?=
FLAGS := -std=gnu++20 -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 \
	-DBO1_MP -DBO1_POSIX -DNDEBUG -I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src \
	-I$(ROOT)/src/libs -I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0

.PHONY: check clean
check: $(OUT)/lzo_length_slot_test $(OUT)/memfile_test
	./$(OUT)/lzo_length_slot_test
	./$(OUT)/memfile_test

$(OUT)/memfile_test: memfile_test.cpp $(ROOT)/src/universal/memfile.h $(ROOT)/src/universal/memfile.cpp $(OUT)/minilzo.o
	$(CXX) $(FLAGS) $(SAN) -ffunction-sections -fdata-sections $(filter %.cpp %.o,$^) -Wl,--gc-sections -o $@

$(OUT)/minilzo.o: $(ROOT)/src/minilzo/minilzo.cpp $(wildcard $(ROOT)/src/minilzo/*.h)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) $(SAN) $(if $(SAN),-fno-sanitize=alignment) -c $< -o $@

$(OUT)/lzo_length_slot_test: lzo_length_slot_test.cpp $(ROOT)/src/universal/memfile_lzo.h \
	$(ROOT)/src/universal/memfile.h $(ROOT)/src/universal/memfile.cpp $(OUT)/minilzo.o
	$(CXX) $(FLAGS) $(SAN) $(filter %.cpp %.o,$^) -o $@

clean:
	rm -rf $(OUT)
