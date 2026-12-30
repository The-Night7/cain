# =========================================================
#  Cain : réseau C et apprentissage sur les documents web
#    make                -> compile Cain
#    ./cain preparer     -> il lit tes livres (dossier livres/)
#    ./cain entrainer    -> il apprend (des heures : laisse tourner)
#    ./cain              -> ton réseau C avec outils documentaires
#    make interface      -> construit l'interface ; puis ./cain interface
#    ./cain labo         -> réseau expérimental C
#    make ocr            -> rend lisibles les PDF scannés de livres/
# =========================================================

CC      ?= gcc
CFLAGS  := -std=c11 -D_DEFAULT_SOURCE -O3 -march=native -fopenmp -Wall -Wextra
SOURCES := cain.c reseau.c jetons.c bibliotheque.c conversation.c calcul.c web_apprendre.c yeux.c corrections.c
ENTETES := reseau.h jetons.h bibliotheque.h conversation.h calcul.h web_apprendre.h yeux.h corrections.h

.PHONY: all interface installer-web installer-assistant test ocr ocr-estimer anciens nettoyer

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

# Contrôles sur un réseau miniature, sans toucher au cerveau personnel.
test: cain
	$(CC) $(CFLAGS) -I. -o /tmp/cain-reseau-test tests/reseau_test.c reseau.c -lm
	OMP_NUM_THREADS=1 /tmp/cain-reseau-test
	OMP_NUM_THREADS=1 ./cain verifier
	$(CC) $(CFLAGS) -I. -o /tmp/cain-conversation-test tests/conversation_test.c conversation.c jetons.c calcul.c -lm
	/tmp/cain-conversation-test
	python3 tests/dialogue_test.py
	python3 tests/web_native_test.py
	python3 tests/corrections_test.py
	python3 -m unittest discover -s tests -p 'test_*.py'

# Interface de discussion (TypeScript, il faut Node.js 20 ou plus) : ./cain interface
interface: cain
	cd interface && npm install --no-fund --no-audit && npm run build

installer-assistant: installer-web

installer-web:
	python3 -m venv .venv
	.venv/bin/python -m pip install -r requirements.txt
