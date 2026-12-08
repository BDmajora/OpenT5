# DemonWare core tests. Run from the repository root with make -C tests/demonware check
# SAN adds sanitizer flags such as SAN="-fsanitize=address,undefined" with CXX=g++
ROOT := ../..
CXX ?= clang++
CC ?= cc
OUT := build
SAN ?=
FLAGS := -std=gnu++20 -include $(ROOT)/src/platform/pcompat.h -fwrapv -fno-strict-aliasing -w -g -O1 \
	-DBO1_MP -DBO1_POSIX -DBO1_POSIX_SDL -DNDEBUG \
	-I$(ROOT)/src/platform/posix/include -I$(ROOT) -I$(ROOT)/src $(SAN)
DW := $(ROOT)/DemonWare
SRCS := dw_core_test.cpp \
	$(DW)/bdCore/bdContainers/bdBitBuffer.cpp $(DW)/bdCore/bdContainers/bdByteBuffer.cpp \
	$(DW)/bdCore/bdUtilities/bdBytePacker.cpp $(DW)/bdCore/bdMemory/bdMemory.cpp \
	$(DW)/bdCore/bdThread/bdMutex.cpp $(DW)/bdPlatform/bdPlatformThread/bdPlatformMutex.cpp \
	$(DW)/bdPlatform/bdPlatformLog/bdPlatformLog.cpp \
	$(ROOT)/src/platform/posix/win32_kernel.cpp $(ROOT)/src/platform/posix/win32_system.cpp

.PHONY: check clean
check: $(OUT)/dw_core_test $(OUT)/dw_cypher_test
	./$(OUT)/dw_core_test
	./$(OUT)/dw_cypher_test

$(OUT)/dw_core_test: $(SRCS) $(wildcard $(DW)/bdCore/*/*.h $(DW)/bdPlatform/*/*.h)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -ffunction-sections -fdata-sections -Wl,--gc-sections $(SRCS) -pthread -o $@

LTC := $(ROOT)/src/libs/libtomcrypt-1.17/src
LTC_SRCS := $(addprefix $(LTC)/,modes/cbc/cbc_start.c modes/cbc/cbc_setiv.c modes/cbc/cbc_encrypt.c \
	modes/cbc/cbc_decrypt.c misc/crypt/crypt_find_cipher.c misc/crypt/crypt_cipher_descriptor.c \
	misc/crypt/crypt_cipher_is_valid.c misc/crypt/crypt_register_cipher.c misc/crypt/crypt_unregister_cipher.c \
	misc/crypt/crypt_argchk.c misc/error_to_string.c)
LTC_FLAGS := -w -g -O1 -DLTC_NO_ASM -DNDEBUG -I$(LTC)/headers $(SAN)
CYPHER_SRCS := dw_cypher_test.cpp $(DW)/bdCore/bdCrypto/bdCypher3Des.cpp $(DW)/bdPlatform/bdPlatformLog/bdPlatformLog.cpp

$(OUT)/ltc/%.o: $(LTC)/%.c
	mkdir -p $(dir $@)
	$(CC) $(LTC_FLAGS) -c $< -o $@

$(OUT)/dw_cypher_test: $(CYPHER_SRCS) $(patsubst $(LTC)/%.c,$(OUT)/ltc/%.o,$(LTC_SRCS)) $(wildcard $(DW)/bdCore/bdCrypto/*.h)
	mkdir -p $(OUT)
	$(CXX) $(FLAGS) -I$(LTC)/headers $(CYPHER_SRCS) $(patsubst $(LTC)/%.c,$(OUT)/ltc/%.o,$(LTC_SRCS)) -o $@

clean:
	rm -rf $(OUT)
