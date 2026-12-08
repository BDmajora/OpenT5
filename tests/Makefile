# One entry point for the maintenance test suites (64-bit port). Run from anywhere: make -C tests check
#   check        every suite that needs no window or GPU adapter (layout, physics, zone stream, audio, Win32 layer, software XAudio2, MemFile LZO, custom maps scanner, Black Ops II zones/packs, RHI null/headless)
#   check-gpu    the RHI suites that open windows or use the SDL GPU backend (use a real display: SDL_TEST_DRIVER=wayland)
#   check-audit  `check` plus both audits over every translation unit, Release and Debug configurations
#   check-san    layout, physics, zone stream, audio and the RHI suite built with gcc AddressSanitizer + UndefinedBehaviorSanitizer
#   check-tsan   the audio, Win32-layer and software-XAudio2 suites under gcc ThreadSanitizer (the RHI is single-threaded; GPU drivers are not TSan-clean, see PORTING_ROADMAP.md)
#   check-maps   the World at War custom-map runtime suites (staged engine + maps in build/linux-native/bin/mods; slow: ~6 min per map)
#   check-validation  the RHI window suites under the Vulkan validation layers: make -C tests check-validation VALIDATION_LAYER_LIB=<libVkLayer_khronos_validation.so>
SDL_TEST_DRIVER ?= offscreen
SAN_FLAGS := -fsanitize=address,undefined -fno-sanitize-recover=undefined -fpermissive

.PHONY: check check-gpu check-audit check-san check-tsan check-validation check-maps
check:
	$(MAKE) -C layout check
	$(MAKE) -C physics check
	$(MAKE) -C zone check
	$(MAKE) -C snd_out check
	$(MAKE) -C platform check
	$(MAKE) -C sound check
	$(MAKE) -C memfile check
	$(MAKE) -C demonware check
	$(MAKE) -C universal check
	$(MAKE) -C custommaps check
	$(MAKE) -C t6zone check
	$(MAKE) -C rhi check

check-maps:
	cd .. && python3 tests/runtime/t4_sound_voice_test.py; s=$$?; test $$s -eq 0 -o $$s -eq 77
	cd .. && python3 tests/runtime/t4_render_test.py; s=$$?; test $$s -eq 0 -o $$s -eq 77

check-gpu:
	$(MAKE) -C rhi SDL_TEST_DRIVER=$(SDL_TEST_DRIVER) check-sdl check-menu
	$(MAKE) -C rhi SDL_GPU=1 SDL_TEST_DRIVER=$(SDL_TEST_DRIVER) check check-sdl check-menu

check-audit: check
	python3 audit/run_audit_tests.py --project

check-san:
	$(MAKE) -C layout clean
	$(MAKE) -C layout CXX=g++ CC=gcc SAN="$(SAN_FLAGS)" check
	$(MAKE) -C layout clean
	$(MAKE) -C physics clean
	$(MAKE) -C physics CXX=g++ SAN="$(SAN_FLAGS)" check
	$(MAKE) -C physics clean
	$(MAKE) -C zone clean
	$(MAKE) -C zone CXX=g++ SAN="$(SAN_FLAGS)" check
	$(MAKE) -C zone clean
	$(MAKE) -C snd_out clean
	$(MAKE) -C snd_out CXX=g++ SAN="$(SAN_FLAGS)" check
	$(MAKE) -C snd_out clean
	$(MAKE) -C platform clean
	$(MAKE) -C platform CXX=g++ SAN="$(SAN_FLAGS)" check
	$(MAKE) -C sound clean
	$(MAKE) -C sound CXX=g++ SAN="$(SAN_FLAGS)" check
	$(MAKE) -C sound clean
	$(MAKE) -C memfile clean
	$(MAKE) -C memfile CXX=g++ SAN="$(SAN_FLAGS)" check
	$(MAKE) -C memfile clean
	$(MAKE) -C demonware clean
	$(MAKE) -C demonware CXX=g++ CC=gcc SAN="$(SAN_FLAGS)" check
	$(MAKE) -C demonware clean
	$(MAKE) -C universal clean
	$(MAKE) -C universal CXX=g++ SAN="$(SAN_FLAGS)" check
	$(MAKE) -C universal clean
	$(MAKE) -C custommaps clean
	$(MAKE) -C custommaps CXX=g++ SAN="$(SAN_FLAGS)" check
	$(MAKE) -C custommaps clean
	ASAN_OPTIONS=detect_leaks=0 $(MAKE) -C rhi BUILD_DIR=build/asan CXX=g++ \
		CXXFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined" \
		LDFLAGS="-fsanitize=address,undefined" check

check-tsan:
	$(MAKE) -C snd_out clean
	$(MAKE) -C snd_out CXX=g++ SAN="-fsanitize=thread" check
	$(MAKE) -C snd_out clean
	$(MAKE) -C platform clean
	$(MAKE) -C platform CXX=g++ SAN="-fsanitize=thread" check
	$(MAKE) -C platform clean
	$(MAKE) -C sound clean
	$(MAKE) -C sound CXX=g++ SAN="-fsanitize=thread" check
	$(MAKE) -C sound clean

check-validation:
	$(MAKE) -C rhi check-validation
