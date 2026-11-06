# =========================================================
#  Cain v5 - compilation
#    make              -> télécharge et compile llama.cpp, puis Cain
#    make modele       -> télécharge le cerveau de Cain (Qwen2.5 7B, ~4,7 Go)
#    make modele-leger -> plus rapide mais moins malin (Qwen2.5 3B, ~1,9 Go)
#    ./cain            -> discuter avec Cain
# =========================================================

LLAMA_DIR   := llama.cpp
LLAMA_TAG   := v0.9.0
LLAMA_BUILD := $(LLAMA_DIR)/build
LLAMA_LIB   := $(LLAMA_BUILD)/bin/libllama.so

MODELE_7B := https://huggingface.co/bartowski/Qwen2.5-7B-Instruct-GGUF/resolve/main/Qwen2.5-7B-Instruct-Q4_K_M.gguf
MODELE_3B := https://huggingface.co/bartowski/Qwen2.5-3B-Instruct-GGUF/resolve/main/Qwen2.5-3B-Instruct-Q4_K_M.gguf

CC     ?= gcc
CFLAGS := -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra

.PHONY: all modele modele-leger ocr ocr-estimer anciens nettoyer

all: cain

$(LLAMA_DIR)/include/llama.h:
	git clone --depth 1 --branch $(LLAMA_TAG) https://github.com/ggml-org/llama.cpp $(LLAMA_DIR)

$(LLAMA_LIB): $(LLAMA_DIR)/include/llama.h
	cmake -S $(LLAMA_DIR) -B $(LLAMA_BUILD) -DCMAKE_BUILD_TYPE=Release \
		-DBUILD_SHARED_LIBS=ON -DGGML_NATIVE=ON \
		-DLLAMA_BUILD_COMMON=OFF -DLLAMA_BUILD_TESTS=OFF -DLLAMA_BUILD_EXAMPLES=OFF \
		-DLLAMA_BUILD_TOOLS=OFF -DLLAMA_BUILD_SERVER=OFF -DLLAMA_BUILD_APP=OFF
	cmake --build $(LLAMA_BUILD) --config Release -j $$(nproc) --target llama

cain: cain.c bibliotheque.c bibliotheque.h $(LLAMA_LIB)
	$(CC) $(CFLAGS) -o $@ cain.c bibliotheque.c -lm \
		-I$(LLAMA_DIR)/include -I$(LLAMA_DIR)/ggml/include \
		-L$(LLAMA_BUILD)/bin -lllama -Wl,-rpath,'$$ORIGIN/$(LLAMA_BUILD)/bin'

modele:
	mkdir -p modeles
	curl -L --fail -C - -o modeles/cain.gguf $(MODELE_7B)

modele-leger:
	mkdir -p modeles
	curl -L --fail -C - -o modeles/cain-leger.gguf $(MODELE_3B)

# Rend lisibles les PDF scannés de livres/ (voir ocr_livres.sh)
ocr:
	./ocr_livres.sh livres

ocr-estimer:
	./ocr_livres.sh --estimer livres

# Les anciennes versions de Cain (réseau XOR, chatbot à mots-clés)
anciens:
	$(CC) -O2 -o ia_xor ia_xor.c -lm
	$(CC) -O2 -o ia_conv ia_conv.c
	$(CC) -O2 -o cain_train cain_train.c

nettoyer:
	rm -f cain
	rm -rf $(LLAMA_BUILD)
