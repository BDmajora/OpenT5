VULKAN ?= 1
OPENGL ?= 1
SDL ?= 1
SDL_GPU ?= 0
SDL_TEST_DRIVER ?= offscreen
BUILD_DIR ?= build/vk$(VULKAN)-gl$(OPENGL)-sdl$(SDL)$(if $(filter 1,$(SDL_GPU)),-gpu)
CXXFLAGS ?= -O2 -g

src := ../../src
sources := gfx_rhi/rhi_common.cpp gfx_rhi/pipeline_store.cpp gfx_rhi/null/rhi_null.cpp \
           gfx_rhi/shader/dxso.cpp gfx_rhi/shader/dxbc.cpp gfx_d3d/r_device.cpp
backends := null
window_backends :=
packages :=
rhi_flags :=
rhi_libs :=

ifeq ($(SDL),1)
packages += sdl3
sources += gfx_rhi/sdl/rhi_sdl.cpp
rhi_flags += -DRHI_WITH_SDL3
endif

ifeq ($(SDL_GPU),1)
ifneq ($(SDL)$(VULKAN),11)
$(error SDL_GPU=1 requires SDL=1 and VULKAN=1)
endif
sources += gfx_rhi/sdl/rhi_sdl_gpu.cpp
rhi_flags += -DRHI_WITH_SDLGPU -DRHI_TEST_SDLGPU_VULKAN
endif

ifeq ($(VULKAN),1)
packages += vulkan spirv
sources += gfx_rhi/vulkan/rhi_vulkan.cpp gfx_rhi/shader/glsl_to_spirv.cpp
rhi_flags += -DRHI_WITH_VULKAN
rhi_libs += -lSPIRV -lglslang-default-resource-limits
backends += vulkan
window_backends += vulkan-sdl
endif

ifeq ($(OPENGL),1)
packages += egl gl
sources += gfx_rhi/gl/rhi_gl.cpp
rhi_flags += -DRHI_WITH_GL -DRHI_GL_EGL
backends += gl
window_backends += gl-sdl
endif

ifneq ($(strip $(packages)),)
pkg_cflags := $(shell pkg-config --cflags $(packages))
pkg_libs := $(shell pkg-config --libs $(packages))
endif

objects := $(addprefix $(BUILD_DIR)/,$(sources:.cpp=.o))
library := $(BUILD_DIR)/librhi.a
tests := device_selection_test rhi_triangle_test device_lifecycle_test r_device_test pipeline_store_test pipeline_cache_test
ifeq ($(VULKAN),1)
tests += shader_cache_test sdlgpu_layout_test
ifeq ($(SDL_GPU),0)
tests += vulkan_failure_test pipeline_cache_failure_test
endif
endif
ifeq ($(SDL),1)
tests += xinput_sdl_test
input_object := $(BUILD_DIR)/input/in_xinput_sdl.o
endif
binaries := $(addprefix $(BUILD_DIR)/,$(tests))
test_objects := $(addsuffix .o,$(binaries))

.PHONY: all check check-stress
all: $(binaries)

check-stress: $(BUILD_DIR)/device_lifecycle_test
	set -e; for backend in $(backends); do \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/device_lifecycle_test $$backend --stress; \
	done

.PHONY: check-sdl-gpu
ifeq ($(SDL_GPU),1)
check-sdl-gpu: $(BUILD_DIR)/r_device_test
	SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/r_device_test vulkan
else
check-sdl-gpu:
	$(MAKE) SDL=1 VULKAN=1 SDL_GPU=1 check-sdl-gpu check-menu
endif

check: $(binaries)
	$(BUILD_DIR)/device_selection_test
	set -e; scratch=$$(mktemp -d); trap 'rm -r "$$scratch"' EXIT; $(BUILD_DIR)/pipeline_store_test "$$scratch"
	set -e; cache=$$(mktemp -d); trap 'rm -r "$$cache"' EXIT; for backend in $(backends); do \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/pipeline_cache_test $$backend "$$cache/$$backend"; \
	done
	set -e; for backend in $(backends); do \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/rhi_triangle_test $$backend; \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/device_lifecycle_test $$backend; \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/r_device_test $$backend; \
	done
ifeq ($(VULKAN),1)
	$(BUILD_DIR)/sdlgpu_layout_test
ifeq ($(SDL_GPU),0)
	$(BUILD_DIR)/vulkan_failure_test
	set -e; cache=$$(mktemp -d); trap 'rm -r "$$cache"' EXIT; $(BUILD_DIR)/pipeline_cache_failure_test "$$cache"
endif
	set -e; cache=$$(mktemp -d); trap 'rm -r "$$cache"' EXIT; \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/shader_cache_test "$$cache"
endif
ifeq ($(SDL),1)
	SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/xinput_sdl_test
endif

# Vulkan validation layers (core checks plus synchronization validation) over the window suites:
#   make -C tests/rhi VALIDATION_LAYER_LIB=<path>/libVkLayer_khronos_validation.so check-validation
# (the Steam runtime ships one under steamrt64/). The layer writes to stdout; any "Validation Error", "Validation Warning",
# VUID or SYNC message fails the target. Suites that do not use Vulkan are unaffected by the layer.
.PHONY: check-validation
ifeq ($(strip $(VALIDATION_LAYER_LIB)),)
check-validation:
	$(error check-validation needs VALIDATION_LAYER_LIB=<path to libVkLayer_khronos_validation.so>)
else
check-validation: $(binaries)
	test -r "$(VALIDATION_LAYER_LIB)"
	mkdir -p $(BUILD_DIR)/validation-layer
	printf '{"file_format_version":"1.2.0","layer":{"name":"VK_LAYER_KHRONOS_validation","type":"GLOBAL","library_path":"%s","api_version":"1.4.0","implementation_version":"1","description":"Khronos validation"}}\n' \
		"$(abspath $(VALIDATION_LAYER_LIB))" > $(BUILD_DIR)/validation-layer/VkLayer_khronos_validation.json
	set -e; log=$$(mktemp); trap 'rm -f "$$log"' EXIT; \
	VK_ADD_LAYER_PATH="$(abspath $(BUILD_DIR))/validation-layer" VK_LOADER_LAYERS_ENABLE=VK_LAYER_KHRONOS_validation \
	VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT VK_LAYER_REPORT_FLAGS=error,warn,perf \
	VK_LAYER_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG VK_LAYER_LOG_FILENAME=stdout \
		$(MAKE) --no-print-directory check $(if $(filter 1,$(SDL)),check-sdl check-menu) > "$$log" 2>&1 || { cat "$$log"; exit 1; }; \
	if grep -a -E 'Validation (Error|Warning)|VUID-|SYNC-' "$$log"; then echo "validation layer reported problems"; exit 1; fi; \
	echo "PASS: no validation-layer messages ($$(grep -c '^PASS' "$$log") suites)"
endif

ifeq ($(SDL),1)
.PHONY: check-sdl menu check-menu
check-sdl: $(BUILD_DIR)/rhi_triangle_test $(BUILD_DIR)/device_lifecycle_test
ifeq ($(VULKAN)$(SDL_GPU),10)
check-sdl: $(BUILD_DIR)/vulkan_failure_test
endif
check-sdl:
	set -e; for backend in $(window_backends); do \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/rhi_triangle_test $$backend; \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/device_lifecycle_test $$backend; \
	done
ifeq ($(VULKAN)$(SDL_GPU),10)
	SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/vulkan_failure_test --window
endif

menu: $(BUILD_DIR)/graphics_menu

check-menu: $(BUILD_DIR)/graphics_menu $(BUILD_DIR)/r_device_test
	set -e; prefs=$$(mktemp -d); trap 'rm -r "$$prefs"' EXIT; \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/graphics_menu --check "$$prefs/backend.txt"; \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) $(BUILD_DIR)/r_device_test $(lastword $(backends)) "$$prefs/backend.txt"
ifeq ($(VULKAN)$(OPENGL),11)
	set -e; prefs=$$(mktemp -d); trap 'rm -r "$$prefs"' EXIT; \
		printf 'vulkan\n' > "$$prefs/backend.txt"; \
		SDL_VIDEODRIVER=$(SDL_TEST_DRIVER) VK_DRIVER_FILES=/dev/null $(BUILD_DIR)/graphics_menu --check-fallback "$$prefs/backend.txt"
endif

$(BUILD_DIR)/graphics_menu: $(BUILD_DIR)/graphics_menu.o $(library) $(input_object)
	$(CXX) $(LDFLAGS) $^ $(rhi_libs) $(pkg_libs) $(LDLIBS) -pthread -o $@

$(BUILD_DIR)/graphics_menu.o: ../../tools/graphics_menu.cpp
	$(compile)

$(BUILD_DIR)/xinput_sdl_test: $(input_object)

-include $(BUILD_DIR)/graphics_menu.d $(input_object:.o=.d)
endif

ifeq ($(VULKAN)$(SDL_GPU),10)
$(BUILD_DIR)/vulkan_failure_test $(BUILD_DIR)/pipeline_cache_failure_test: LDLIBS += -ldl
endif

# The engine link (tools/posix_build.py --link) takes the portable renderer from build/renderer, where the CMake build
# puts it; this target produces the same archive without CMake.
.PHONY: renderer-libs
renderer-libs: $(library)
	mkdir -p ../../build/renderer
	cp $(library) ../../build/renderer/librhi.a

$(library): Makefile $(objects)
	rm -f $@.tmp
	$(AR) rcs $@.tmp $(objects)
	mv $@.tmp $@

$(binaries): $(BUILD_DIR)/%: $(BUILD_DIR)/%.o $(library)
	$(CXX) $(LDFLAGS) $^ $(rhi_libs) $(pkg_libs) $(LDLIBS) -pthread -o $@

$(test_objects): $(BUILD_DIR)/%.o: %.cpp
	$(compile)

$(BUILD_DIR)/%.o: $(src)/%.cpp
	$(compile)

define compile
	@mkdir -p "$(@D)"
	$(CXX) $(CPPFLAGS) -I$(src) $(rhi_flags) $(pkg_cflags) $(CXXFLAGS) -std=c++20 -pthread -MMD -MP -c $< -o $@
endef

-include $(objects:.o=.d) $(test_objects:.o=.d)
