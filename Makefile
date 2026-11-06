# =========================================================
#  Cain v6 - ton IA à toi (aucun modèle pré-entraîné)
#    make                -> compile Cain
#    ./cain preparer     -> il lit tes livres (dossier livres/)
#    ./cain entrainer    -> il apprend (des heures : laisse tourner)
#    ./cain              -> tu lui parles
#    make ocr            -> rend lisibles les PDF scannés de livres/
# =========================================================

CC      ?= gcc
CFLAGS  := -std=c11 -D_DEFAULT_SOURCE -O3 -march=native -fopenmp -Wall -Wextra
SOURCES := cain.c reseau.c jetons.c bibliotheque.c
ENTETES := reseau.h jetons.h bibliotheque.h

.PHONY: all ocr ocr-estimer anciens nettoyer

all: cain

cain: $(SOURCES) $(ENTETES)
	$(CC) $(CFLAGS) -o $@ $(SOURCES) -lm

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
