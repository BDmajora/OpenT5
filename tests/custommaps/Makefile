# Custom Zombies maps and mods scanner (src/qcommon/com_custommaps.cpp). From the repository root: make -C tests/custommaps check
#   SAN   extra compiler flags, e.g. SAN="-fsanitize=address,undefined" (gcc)
ROOT := ../..
CXX ?= clang++
OUT := build
SAN ?=
FLAGS := -std=gnu++20 -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 \
	-DBO1_MP -DBO1_POSIX -DNDEBUG -I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src \
	-I$(ROOT)/src/libs -I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0

.PHONY: check clean
check: $(OUT)/custommaps_test
	./$(OUT)/custommaps_test

$(OUT)/custommaps_test: custommaps_test.cpp $(ROOT)/src/qcommon/com_custommaps.cpp $(ROOT)/src/qcommon/com_custommaps.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) $(SAN) $(filter %.cpp,$^) -o $@

clean:
	rm -rf $(OUT)
