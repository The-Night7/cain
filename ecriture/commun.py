"""Ce que la lecture d'écriture partage entre Python et le C de Cain.

Une ligne d'écriture devient une image de HAUT x (au plus) LARG pixels,
encre = 255, papier = 0. Cain la découpe en carreaux de 16x16 (yeux.c).
Le texte attendu est du LaTeX « canonique » (voir canonique) codé
caractère par caractère : 0 = rien, 1 = début, 2 = fin, 3.. = ALPHABET.

Format d'un échantillon dans un flux (Python -> ./cain) :
    uint16 largeur, uint16 nb_jetons, largeur*HAUT octets (ligne par ligne),
    nb_jetons * uint16 (petit-boutiste).
"""
import re
import struct

import numpy as np
from PIL import Image

HAUT, LARG = 48, 1024
MAX_TEXTE = 160           # caractères au plus par ligne
VOCAB = 160               # taille fixe du vocabulaire du réseau
DEBUT, FIN = 1, 2

ALPHABET = ([chr(c) for c in range(32, 127)] +
            list("àâäçéèêëîïôöùûüÿœæÀÂÄÇÉÈÊËÎÏÔÖÙÛÜŒÆ«»’…°µ€"))
assert len(ALPHABET) + 3 <= VOCAB
CODE = {c: i + 3 for i, c in enumerate(ALPHABET)}
REMPLACE = {"‘": "'", "“": '"', "”": '"', "–": "-", "—": "-", "\u00a0": " ", "\t": " ",
            "−": "-", "×": "\\times ", "≤": "\\le ", "≥": "\\ge ", "→": "\\rightarrow "}


def encoder(texte):
    t = "".join(REMPLACE.get(c, c) for c in texte)
    return [CODE.get(c, CODE["?"]) for c in t][:MAX_TEXTE]


def decoder(jetons):
    return "".join(ALPHABET[j - 3] for j in jetons if 3 <= j < 3 + len(ALPHABET))


# --------------------------------------------------------------------------
# LaTeX canonique : deux écritures qui se VOIENT pareil donnent le même texte
# --------------------------------------------------------------------------
SYNONYMES = [(r"\\longrightarrow\b", r"\\rightarrow"), (r"\\to\b", r"\\rightarrow"),
             (r"\\geq\b", r"\\ge"), (r"\\leq\b", r"\\le"), (r"\\ldots\b", r"\\dots"),
             (r"\\cdots\b", r"\\dots"), (r"\\ne\b", r"\\neq"), (r"\\epsilon\b", r"\\varepsilon"),
             (r"\\displaystyle\b", ""), (r"\\(?:Big|big|bigg|Bigg)\b", ""),
             (r"\\left\b|\\right\b", ""), (r"\\,|\\;|\\!|\\quad\b|\\qquad\b|\\ ", " ")]


def _maths(m):
    s = m.group(1)
    for a, b in SYNONYMES:
        s = re.sub(a, b, s)
    # on enlève les espaces, sauf entre une commande et une lettre qui la suit
    s = re.sub(r"(\\[A-Za-z]+)\s+(?=[A-Za-z])", lambda m: m.group(1) + "\x00", s)
    s = re.sub(r"\s+", "", s).replace("\x00", " ")
    return "$" + s + "$" if s else ""


def canonique(texte):
    t = "".join(REMPLACE.get(c, c) for c in texte.strip())
    t = re.sub(r"\$([^$]*)\$", _maths, t)
    t = re.sub(r"\$\s*\$", "", t)                 # $a$$b$ -> $ab$
    return re.sub(r"\s+", " ", t).strip()


# --------------------------------------------------------------------------
# Image : même traitement pour les vraies lignes et les lignes fabriquées
# --------------------------------------------------------------------------
def normaliser(gris):
    """gris : tableau uint8 (0 = noir). Renvoie uint8 HAUT x l, encre = 255."""
    g = 255.0 - np.asarray(gris, dtype=np.float32)
    fond = np.percentile(g, 50)
    haut = max(np.percentile(g, 99.7), fond + 40.0)
    v = np.clip((g - fond) / (haut - fond), 0.0, 1.0)
    # on rogne le papier vide autour de l'encre (sans couper les traits pâles)
    enc = v > 0.35
    lignes, cols = np.where(enc.any(1))[0], np.where(enc.any(0))[0]
    if len(lignes) and len(cols):
        v = v[max(0, lignes[0] - 2):lignes[-1] + 3, max(0, cols[0] - 2):cols[-1] + 3]
    h, w = v.shape
    s = HAUT / h
    if w * s > LARG:
        s = LARG / w
    nh, nw = max(1, min(HAUT, round(h * s))), max(1, min(LARG, round(w * s)))
    im = Image.fromarray((v * 255).astype(np.uint8)).resize((nw, nh), Image.BILINEAR)
    sortie = np.zeros((HAUT, nw), np.uint8)
    y = (HAUT - nh) // 2
    sortie[y:y + nh] = np.asarray(im)
    return sortie


def ecrire(flux, image, jetons=()):
    h, w = image.shape
    assert h == HAUT and 1 <= w <= LARG
    flux.write(struct.pack("<HH", w, len(jetons)))
    flux.write(np.ascontiguousarray(image, np.uint8).tobytes())
    if jetons:
        flux.write(struct.pack("<%dH" % len(jetons), *jetons))


def lire(flux):
    """Inverse d'ecrire (pour les tests) : renvoie (image, jetons) ou None."""
    t = flux.read(4)
    if len(t) < 4:
        return None
    w, n = struct.unpack("<HH", t)
    img = np.frombuffer(flux.read(HAUT * w), np.uint8).reshape(HAUT, w)
    jet = list(struct.unpack("<%dH" % n, flux.read(2 * n))) if n else []
    return img, jet


def erreur_caracteres(attendu, lu):
    """Taux d'erreur par caractère (distance d'édition / longueur attendue)."""
    a, b = attendu, lu
    prec = list(range(len(b) + 1))
    for i, ca in enumerate(a, 1):
        cour = [i] + [0] * len(b)
        for j, cb in enumerate(b, 1):
            cour[j] = min(prec[j] + 1, cour[j - 1] + 1, prec[j - 1] + (ca != cb))
        prec = cour
    return prec[-1] / max(1, len(a))
