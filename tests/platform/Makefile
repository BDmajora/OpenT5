# Win32 compatibility layer tests (src/platform/posix/win32_*.cpp) and the console input reader. From the repository root: make -C tests/platform check
#   check   the layer against its Windows contract: kernel objects, threads, files, memory, strings, time, message queue
#   SAN     extra compiler flags, e.g. SAN="-fsanitize=address,undefined" (gcc) or SAN="-fsanitize=thread"
ROOT := ../..
CXX ?= clang++
OUT := build
SAN ?=
SDL_FLAGS := $(shell pkg-config --cflags sdl3)
SDL_LIBS := $(shell pkg-config --libs sdl3)
FLAGS := -std=gnu++20 -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 \
	-DBO1_MP -DBO1_POSIX -DBO1_POSIX_SDL -DNDEBUG \
	-I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src $(SDL_FLAGS) $(SAN)
SRCS := win32_compat_test.cpp $(ROOT)/tl/tl_system.cpp $(ROOT)/src/win32/win_shared.cpp $(wildcard $(ROOT)/src/platform/posix/win32_*.cpp) \
	$(ROOT)/src/platform/posix/sdl_video.cpp

.PHONY: check clean
check: $(OUT)/win32_compat_test $(OUT)/win32_kernel_test $(OUT)/win32_system_test $(OUT)/console_input_test $(OUT)/sdl_video_test
	SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy ./$(OUT)/win32_compat_test
	SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy ./$(OUT)/win32_kernel_test
	./$(OUT)/win32_system_test
	./$(OUT)/console_input_test
	./$(OUT)/sdl_video_test

# the KDE main-monitor lookup (kwinoutputconfig.json -> SDL display order); './build/sdl_video_test --live' prints
# what the running desktop resolves to
$(OUT)/sdl_video_test: sdl_video_test.cpp $(ROOT)/src/platform/posix/sdl_video.cpp $(ROOT)/src/platform/posix/sdl_video.h
	mkdir -p $(OUT)
	$(CXX) -std=c++20 -g -O1 -I$(ROOT)/src $(SDL_FLAGS) $(SAN) sdl_video_test.cpp $(ROOT)/src/platform/posix/sdl_video.cpp $(SDL_LIBS) -o $@

# the dedicated server's stdin line reader: it runs every frame, so it must never block
$(OUT)/console_input_test: console_input_test.cpp $(ROOT)/src/platform/posix/console_input.cpp $(ROOT)/src/platform/posix/console_input.h
	mkdir -p $(OUT)
	$(CXX) -std=c++20 -g -O1 -I$(ROOT)/src $(SAN) console_input_test.cpp $(ROOT)/src/platform/posix/console_input.cpp -o $@

$(OUT)/win32_compat_test: $(SRCS) $(wildcard $(ROOT)/src/platform/posix/win32_*.h) $(ROOT)/src/platform/win_types.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -I$(ROOT)/src/libs -I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0 \
		-ffunction-sections -fdata-sections -Wl,--gc-sections $(SRCS) $(SDL_LIBS) -ldl -pthread -o $@

KSRCS := win32_kernel_test.cpp $(filter-out win32_compat_test.cpp,$(SRCS))
$(OUT)/win32_kernel_test: $(KSRCS) $(wildcard $(ROOT)/src/platform/posix/win32_*.h) $(ROOT)/src/platform/win_types.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -I$(ROOT)/src/libs -I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0 \
		-ffunction-sections -fdata-sections -Wl,--gc-sections $(KSRCS) $(SDL_LIBS) -ldl -pthread -o $@

SSRCS := win32_system_test.cpp $(filter-out win32_compat_test.cpp,$(SRCS))
$(OUT)/win32_system_test: $(SSRCS) $(wildcard $(ROOT)/src/platform/posix/win32_*.h) $(ROOT)/src/platform/win_types.h
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -I$(ROOT)/src/libs -I$(ROOT)/src/libs/libtomcrypt-1.17/src/headers -I$(ROOT)/src/libs/libtommath-1.0 \
		-ffunction-sections -fdata-sections -Wl,--gc-sections $(SSRCS) $(SDL_LIBS) -ldl -pthread -o $@

clean:
	rm -rf $(OUT)
