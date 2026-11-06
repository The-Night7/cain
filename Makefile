# =========================================================
#  Cain v5 - compilation
#    make              -> télécharge et compile llama.cpp, puis Cain
#    make modele       -> télécharge le cerveau de Cain (Qwen 3.5 9B, ~5,7 Go)
#    make modele-leger -> plus rapide mais moins malin (Qwen 3.5 4B, ~2,7 Go)
#    make ocr          -> rend lisibles les PDF scannés de livres/
#    ./cain            -> discuter avec Cain
# =========================================================

LLAMA_DIR   := llama.cpp
LLAMA_TAG   := v0.9.0
LLAMA_BUILD := $(LLAMA_DIR)/build
LLAMA_LIB   := $(LLAMA_BUILD)/bin/libllama.so

MODELE_9B := https://huggingface.co/unsloth/Qwen3.5-9B-GGUF/resolve/main/Qwen3.5-9B-Q4_K_M.gguf
MODELE_4B := https://huggingface.co/unsloth/Qwen3.5-4B-GGUF/resolve/main/Qwen3.5-4B-Q4_K_M.gguf
MODELE_ANCIEN := https://huggingface.co/bartowski/Qwen2.5-7B-Instruct-GGUF/resolve/main/Qwen2.5-7B-Instruct-Q4_K_M.gguf

CC     ?= gcc
CFLAGS := -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Wextra

.PHONY: all modele modele-leger modele-ancien ocr ocr-estimer anciens nettoyer

all: cain

$(LLAMA_DIR)/include/llama.h:
	git clone --depth 1 --branch $(LLAMA_TAG) https://github.com/ggml-org/llama.cpp $(LLAMA_DIR)

$(LLAMA_LIB): $(LLAMA_DIR)/include/llama.h
	cmake -S $(LLAMA_DIR) -B $(LLAMA_BUILD) -DCMAKE_BUILD_TYPE=Release \
		-DBUILD_SHARED_LIBS=ON -DGGML_NATIVE=ON \
		-DLLAMA_BUILD_COMMON=OFF -DLLAMA_BUILD_TESTS=OFF -DLLAMA_BUILD_EXAMPLES=OFF \
		-DLLAMA_BUILD_TOOLS=OFF -DLLAMA_BUILD_SERVER=OFF -DLLAMA_BUILD_APP=OFF
	cmake --build $(LLAMA_BUILD) --config Release -j $$(nproc) --target llama

cain: cain.c bibliotheque.c bibliotheque.h web.c web.h $(LLAMA_LIB)
	$(CC) $(CFLAGS) -o $@ cain.c bibliotheque.c web.c -lm \
		-I$(LLAMA_DIR)/include -I$(LLAMA_DIR)/ggml/include \
		-L$(LLAMA_BUILD)/bin -lllama -Wl,-rpath,'$$ORIGIN/$(LLAMA_BUILD)/bin'

# (chaque modèle a son propre fichier : -C - reprend un téléchargement coupé)
modele:
	mkdir -p modeles
	curl -L --fail -C - -o modeles/qwen3.5-9b.gguf $(MODELE_9B)

modele-leger:
	mkdir -p modeles
	curl -L --fail -C - -o modeles/qwen3.5-4b.gguf $(MODELE_4B)

modele-ancien:
	mkdir -p modeles
	curl -L --fail -C - -o modeles/cain.gguf $(MODELE_ANCIEN)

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
