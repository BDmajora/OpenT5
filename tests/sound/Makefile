# Software XAudio2 engine tests (src/sound/xaudio2_soft.cpp). From the repository root: make -C tests/sound check
#   check   mixer and cinematic decoder tests (no audio device needed)
ROOT := ../..
CXX ?= clang++
OUT := build
SAN ?=
SDL_FLAGS := $(shell pkg-config --cflags sdl3)
SDL_LIBS := $(shell pkg-config --libs sdl3)
FLAGS := -std=gnu++20 -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 \
	-DBO1_MP -DBO1_POSIX -DBO1_POSIX_SDL -DNDEBUG \
	-I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src $(SDL_FLAGS) $(SAN)
MEDIA_SRCS := $(ROOT)/src/platform/posix/media_process.cpp $(ROOT)/src/snd_out/snd_out_sdl.cpp
SRCS := xaudio2_soft_test.cpp $(ROOT)/src/sound/xaudio2_soft.cpp $(ROOT)/src/sound/xwma_decode.cpp $(MEDIA_SRCS) \
	$(wildcard $(ROOT)/src/platform/posix/win32_*.cpp) $(ROOT)/src/platform/posix/sdl_video.cpp
CINEMATIC_SRCS := ../runtime/bink_portable_test.cpp $(ROOT)/src/binklib/bink_portable.cpp $(MEDIA_SRCS)

.PHONY: check clean
check: $(OUT)/xaudio2_soft_test $(OUT)/bink_portable_test $(OUT)/ms_adpcm_test
	./$(OUT)/ms_adpcm_test
	SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy ./$(OUT)/xaudio2_soft_test
	python3 xwma_fixture_test.py ./$(OUT)/xaudio2_soft_test || test $$? -eq 77
	./$(OUT)/bink_portable_test || test $$? -eq 77
	python3 ../runtime/bink_stall_fixture_test.py ./$(OUT)/bink_portable_test

$(OUT)/xaudio2_soft_test: $(SRCS) $(ROOT)/src/sound/xaudio2_soft.h $(ROOT)/src/sound/snd_out_xaudio2_api.h \
                       $(ROOT)/src/sound/ms_adpcm.h $(ROOT)/src/sound/xwma_decode.h $(ROOT)/src/platform/posix/media_process.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) $(SRCS) $(SDL_LIBS) -ldl -pthread -o $@

$(OUT)/bink_portable_test: $(CINEMATIC_SRCS) $(ROOT)/src/binklib/bink_portable.h $(ROOT)/src/platform/posix/media_process.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) $(CINEMATIC_SRCS) $(SDL_LIBS) -pthread -o $@

$(OUT)/ms_adpcm_test: ms_adpcm_test.cpp $(ROOT)/src/sound/ms_adpcm.h
	mkdir -p $(OUT)
	$(CXX) -std=c++20 -O1 -g -Wall -Wextra $(SAN) ms_adpcm_test.cpp -o $@

clean:
	rm -rf $(OUT)
