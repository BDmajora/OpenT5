# Black Ops II zone reader: SHA-1 / Salsa20 vectors, then every Black Ops II zone in BO2_ZONES that the map port uses.
ROOT := ../..
CXX ?= g++
CXXFLAGS ?= -std=c++20 -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-variable
SRC := $(ROOT)/src/database/t6/t6_fastfile.cpp $(ROOT)/src/database/t6/t6_zone.cpp $(ROOT)/src/database/t6/t6_ipak.cpp \
	$(ROOT)/src/minilzo/minilzo.cpp t6zone_tool.cpp
DEPS := $(SRC) $(wildcard $(ROOT)/src/database/t6/*.h $(ROOT)/src/database/t6/*.inc)
BO2_ZONES ?= $(ROOT)/../Call of Duty Black Ops II/zone/all
ZONES ?= zm_transit_patch common_zm so_zsurvival_zm_transit zm_transit

GLSLANG_LIBS ?= -lglslang -lglslang-default-resource-limits -lMachineIndependent -lGenericCodeGen -lOSDependent \
	-lSPIRV -lSPIRV-Tools-opt -lSPIRV-Tools -lpthread
STAGED ?= $(ROOT)/build/linux-native/bin/bo2/zone

# the DXBC translator over every shader of the staged Black Ops II zones (Vulkan GLSL and GL 3.3, glslang-validated)
build/dxbc_corpus_test: ../rhi/dxbc_corpus_test.cpp $(ROOT)/src/gfx_rhi/shader/dxbc.cpp $(ROOT)/src/gfx_rhi/shader/dxbc.h \
		$(ROOT)/src/gfx_rhi/shader/dxso.cpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) -I$(ROOT)/src -o $@ ../rhi/dxbc_corpus_test.cpp $(ROOT)/src/gfx_rhi/shader/dxbc.cpp \
		$(ROOT)/src/gfx_rhi/shader/dxso.cpp $(GLSLANG_LIBS)

check-dxbc: build/t6zone_tool build/dxbc_corpus_test
	@if ls "$(STAGED)"/*.t6z >/dev/null 2>&1; then set -e; rm -rf build/dxbc; mkdir -p build/dxbc; \
		for z in "$(STAGED)"/*.t6z; do ./build/t6zone_tool --shaders "$$z" build/dxbc; done; \
		./build/dxbc_corpus_test build/dxbc; \
	else echo "SKIP: no staged Black Ops II zones in $(STAGED) (build the game first)"; fi

build/t6zone_tool: $(DEPS)
	mkdir -p build
	$(CXX) $(CXXFLAGS) -I$(ROOT)/src/database/t6 -I$(ROOT)/src/minilzo -o $@ $(SRC) -lz

check: build/t6zone_tool check-dxbc
	./build/t6zone_tool --selftest
	@if [ -d "$(BO2_ZONES)" ]; then for z in $(ZONES); do ./build/t6zone_tool --zone "$(BO2_ZONES)/$$z.ff" || exit 1; done; \
		./build/t6zone_tool --images "$(BO2_ZONES)/zm_transit.ff" "$(BO2_ZONES)" || exit 1; \
	else echo "SKIP: no Black Ops II zones in $(BO2_ZONES)"; fi

# every zone in BO2_ZONES (191 on the retail PC install; ~3 min)
check-all: build/t6zone_tool
	@n=0; for f in "$(BO2_ZONES)"/*.ff; do ./build/t6zone_tool --zone "$$f" | grep -q "parsed$$" || { echo "FAIL: $$f"; exit 1; }; n=$$((n+1)); done; echo "PASS: $$n Black Ops II zones parse"

.PHONY: check check-all check-dxbc
