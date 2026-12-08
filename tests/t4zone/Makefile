# World at War zone reader. The default checks the staged custom-map corpus.
ROOT := ../..
CXX ?= g++
CXXFLAGS ?= -std=c++20 -O2 -g -Wall -Wextra -Wno-unused-parameter
SRC := $(ROOT)/src/database/t4/t4_zone.cpp t4zone_tool.cpp
DEPS := $(SRC) $(wildcard $(ROOT)/src/database/t4/*.h $(ROOT)/src/database/t4/*.inc)
T4_ZONES ?= "$(ROOT)/build/linux-native/bin/mods"

build/t4zone_tool: $(DEPS)
	mkdir -p build
	$(CXX) $(CXXFLAGS) -I$(ROOT)/src/database/t4 -o $@ $(SRC) -lz

check: build/t4zone_tool
	./build/t4zone_tool $(T4_ZONES)

.PHONY: check
