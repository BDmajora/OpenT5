# PCM playback/capture test (SDL3), the same build as src/snd_out/CMakeLists.txt without CMake.
#   make -C tests/snd_out check
ROOT := ../..
CXX ?= clang++
OUT := build
SDL_FLAGS := $(shell pkg-config --cflags sdl3)
SDL_LIBS := $(shell pkg-config --libs sdl3)

.PHONY: check clean
check: $(OUT)/snd_out_test
	SDL_AUDIODRIVER=dummy timeout 60 ./$(OUT)/snd_out_test

$(OUT)/snd_out_test: snd_out_test.cpp $(ROOT)/src/snd_out/snd_out_sdl.cpp $(wildcard $(ROOT)/src/snd_out/*.h)
	mkdir -p $(OUT)
	$(CXX) -std=c++20 -O1 -g $(SAN) -I$(ROOT)/src $(SDL_FLAGS) snd_out_test.cpp $(ROOT)/src/snd_out/snd_out_sdl.cpp $(SDL_LIBS) -pthread -o $@

clean:
	rm -rf $(OUT)
