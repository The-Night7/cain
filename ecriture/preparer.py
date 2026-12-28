#!/usr/bin/env python3
"""Vraies lignes d'écriture -> format que lit Cain (voir commun.py).

    python3 ecriture/preparer.py --controle
        ecriture/donnees/controle.bin : les lignes de contrôle transcrites (controle.tsv),
        pour mesurer ce que Cain lit vraiment. Elles ne servent jamais à l'entraîner.
    python3 ecriture/preparer.py --vraies
        ecriture/donnees/vraies.bin : toutes tes lignes découpées (ecriture/lignes/), SAUF les
        300 lignes de contrôle, sans texte : Cain les lit lui-même (auto-apprentissage).
    python3 ecriture/preparer.py --flux copie.pdf ligne.png ...
        envoie sur la sortie standard les lignes à lire (utilisé par ./cain lire) ;
        une page entière (PDF ou grande image) est d'abord découpée en lignes.
"""
import csv
import os
import sys

import numpy as np
from PIL import Image

ICI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ICI)
import commun                                         # noqa: E402

LIGNES = os.path.join(ICI, "lignes")
DONNEES = os.path.join(ICI, "donnees")


def controle(nom_tsv="controle.tsv", nom_bin="controle.bin", quoi="lignes de contrôle"):
    tsv = os.path.join(ICI, nom_tsv)
    os.makedirs(DONNEES, exist_ok=True)
    sortie = os.path.join(DONNEES, nom_bin)
    n = manque = 0
    with open(sortie + ".tmp", "wb") as f, open(tsv, encoding="utf-8") as t:
        for ligne in t:
            nom, _, texte = ligne.rstrip("\n").partition("\t")
            if not texte or texte.startswith("##"):
                continue
            chemin = os.path.join(LIGNES, nom)
            if not os.path.exists(chemin):
                manque += 1
                continue
            img = commun.normaliser(np.asarray(Image.open(chemin).convert("L")))
            commun.ecrire(f, img, commun.encoder(commun.canonique(texte)))
            n += 1
    os.replace(sortie + ".tmp", sortie)
    print(f"{n} {quoi} prêtes dans {sortie}" +
          (f" ({manque} images absentes : lance d'abord ecriture/decouper.py sur tes copies)" if manque else ""),
          file=sys.stderr)
    return 0 if n else 1


def vraies():
    """Lignes non transcrites, pour l'auto-apprentissage. Les lignes de contrôle en sont exclues."""
    exclues = set()
    with open(os.path.join(ICI, "controle.tsv"), encoding="utf-8") as t:
        for ligne in t:
            exclues.add(ligne.split("\t", 1)[0])
    os.makedirs(DONNEES, exist_ok=True)
    sortie = os.path.join(DONNEES, "vraies.bin")
    noms = sorted(n for n in os.listdir(LIGNES) if n.endswith(".png") and n not in exclues) if os.path.isdir(LIGNES) else []
    n = 0
    with open(sortie + ".tmp", "wb") as f:
        for nom in noms:
            try:
                g = np.asarray(Image.open(os.path.join(LIGNES, nom)).convert("L"))
            except OSError:
                continue
            if g.shape[0] < 8 or g.shape[1] < 8:
                continue
            commun.ecrire(f, commun.normaliser(g))
            n += 1
    os.replace(sortie + ".tmp", sortie)
    print(f"{n} vraies lignes prêtes dans {sortie} (lignes de contrôle exclues)" +
          ("" if n else " : lance d'abord ecriture/decouper.py sur tes copies"), file=sys.stderr)
    return 0 if n else 1


def lignes_de(chemin):
    """Images de lignes (niveaux de gris) d'un fichier : PDF, page ou ligne seule."""
    import decouper
    if chemin.lower().endswith(".pdf"):
        pages = decouper.pages(chemin)
    else:
        img = Image.open(chemin).convert("RGB")
        if img.height < 250:                     # déjà une ligne
            yield np.asarray(img.convert("L"))
            return
        pages = [img]
    for img in pages:
        for (x0, y0, x1, y1) in decouper.lignes(img):
            m = 6
            yield np.asarray(img.crop((max(0, x0 - m), max(0, y0 - m), x1 + m, y1 + m)).convert("L"))


def flux(fichiers):
    sortie = sys.stdout.buffer
    for chemin in fichiers:
        for g in lignes_de(chemin):
            commun.ecrire(sortie, commun.normaliser(g))
    sortie.flush()


if __name__ == "__main__":
    if sys.argv[1:2] == ["--controle"]:
        sys.exit(controle())
    if sys.argv[1:2] == ["--transcrites"]:          # tes lignes transcrites (transcrites.tsv) : apprises avec le bon texte
        sys.exit(controle("transcrites.tsv", "transcrites.bin", "lignes transcrites"))
    if sys.argv[1:2] == ["--vraies"]:
        sys.exit(vraies())
    if sys.argv[1:2] == ["--flux"] and len(sys.argv) > 2:
        flux(sys.argv[2:])
        sys.exit(0)
    print(__doc__)
    sys.exit(1)
