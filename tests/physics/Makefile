# Physics container tests (64-bit port). Run from the repository root: make -C tests/physics check
ROOT := ../..
CXX := clang++
OUT := build
FLAGS := -std=gnu++20 -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 $(SAN) \
	-DBO1_MP -DBO1_POSIX -DBO1_POSIX_SDL -DNDEBUG -DLTM_DESC -DLTC_NO_ASM \
	-I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src -I$(ROOT)/src/libs \
	-I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0 \
	$(shell pkg-config --cflags sdl3 2>/dev/null)

.PHONY: check clean
check: $(OUT)/avl_map_test $(OUT)/slot_pool_test $(OUT)/physpreset_load_test
	./$(OUT)/avl_map_test
	./$(OUT)/slot_pool_test
	./$(OUT)/physpreset_load_test

$(OUT)/avl_map_test: avl_map_test.cpp $(ROOT)/src/physics/phys_generic_avl_map.cpp $(wildcard $(ROOT)/src/physics/phys_local.h $(ROOT)/src/physics/phys_gjk.h)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) avl_map_test.cpp $(ROOT)/src/physics/phys_generic_avl_map.cpp -o $@

$(OUT)/slot_pool_test: slot_pool_test.cpp $(ROOT)/src/physics/phys_mem_new.cpp $(wildcard $(ROOT)/src/physics/phys_mem_new.h)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) slot_pool_test.cpp $(ROOT)/src/physics/phys_mem_new.cpp -o $@

$(OUT)/physpreset_load_test: physpreset_load_test.cpp $(ROOT)/src/physics/physpreset_load_obj.cpp $(ROOT)/src/universal/q_shared.cpp
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -ffunction-sections -fdata-sections $(filter %.cpp,$^) -Wl,--gc-sections -o $@

clean:
	rm -rf $(OUT)
