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

# Cain apprend à lire ce qui est DESSINÉ, pas le LaTeX : « \\partial » (8 caractères) est un seul
# signe ∂ sur la feuille. Les cases des caractères qui ne se dessinent jamais ($ ^ _ ` ~ @ &)
# et des majuscules accentuées jamais écrites servent aux signes mathématiques.
_ANCIEN = ([chr(c) for c in range(32, 127)] +
           list("àâäçéèêëîïôöùûüÿœæÀÂÄÇÉÈÊËÎÏÔÖÙÛÜŒÆ«»’…°µ€"))
MATHS = list("→∑∈∞√≤∂≥‖∀·⇒λθε∫⇔⊂α∼∃≠ρφπ×∉∪β∅δ∩ℓ∘←↦γℝℕℤℚℂ") + ["𝒞"]
_LIBRES = list("$^_`~@&€ÀÂÄËÎÏÔÖÙÛÜŒÆ«»")
ALPHABET = list(_ANCIEN)
_m = iter(MATHS)
for _i, _c in enumerate(ALPHABET):
    if _c in _LIBRES:
        ALPHABET[_i] = next(_m, _c)
ALPHABET += list(_m)
# Position des signes : « ↑ » ouvre ce qui est écrit plus haut (exposant, numérateur), « ↓ » ce qui est
# écrit plus bas (indice, dénominateur), « ⌋ » referme (retour à la hauteur d'avant). Ils prennent les
# cases de ä, ö et ü, jamais écrits dans tes copies.
MONTE, DESCEND, FERME = "↑", "↓", "⌋"
for _a, _b in (("ä", MONTE), ("ö", DESCEND), ("ü", FERME)): ALPHABET[ALPHABET.index(_a)] = _b
assert len(ALPHABET) + 3 <= VOCAB and len(set(ALPHABET)) == len(ALPHABET)
CODE = {c: i + 3 for i, c in enumerate(ALPHABET)}
REMPLACE = {"ä": "a", "ö": "o", "ü": "u", "‘": "'", "“": '"', "”": '"', "–": "-", "—": "-", "\u00a0": " ", "\t": " ",
            "−": "-", "×": "\\times ", "≤": "\\le ", "≥": "\\ge ", "→": "\\rightarrow "}


def encoder(texte):
    """Texte (avec LaTeX) -> jetons de ce qui est dessiné (voir visible)."""
    t = visible("".join(REMPLACE.get(c, c) for c in texte), niveaux=True)
    return [CODE.get(c, CODE["?"]) for c in t][:MAX_TEXTE]


def decoder(jetons, niveaux=False):
    t = "".join(ALPHABET[j - 3] for j in jetons if 3 <= j < 3 + len(ALPHABET))
    return t if niveaux else sans_niveaux(t)


def sans_niveaux(t):
    return t.replace(MONTE, "").replace(DESCEND, "").replace(FERME, "")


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
# Ce qui est dessiné : le LaTeX devient les signes tels qu'ils sont sur la feuille
# --------------------------------------------------------------------------
SIGNES = {
    "rightarrow": "→", "to": "→", "longrightarrow": "→", "hookrightarrow": "→", "searrow": "→",
    "Rightarrow": "⇒", "Longrightarrow": "⇒", "implies": "⇒", "Leftrightarrow": "⇔", "iff": "⇔",
    "leftarrow": "←", "longleftarrow": "←", "Leftarrow": "←", "mapsto": "↦", "longmapsto": "↦",
    "sum": "∑", "in": "∈", "notin": "∉", "infty": "∞", "le": "≤", "leq": "≤", "ge": "≥", "geq": "≥",
    "partial": "∂", "|": "‖", "Vert": "‖", "forall": "∀", "exists": "∃", "cdot": "·", "times": "×",
    "lambda": "λ", "theta": "θ", "varepsilon": "ε", "epsilon": "ε", "int": "∫", "subset": "⊂",
    "subseteq": "⊂", "subsetneq": "⊂", "sim": "∼", "simeq": "∼", "approx": "∼", "neq": "≠", "ne": "≠",
    "rho": "ρ", "varphi": "φ", "phi": "φ", "pi": "π", "alpha": "α", "beta": "β", "delta": "δ",
    "gamma": "γ", "eta": "n", "mu": "µ", "cup": "∪", "cap": "∩", "emptyset": "∅", "varnothing": "∅",
    "ell": "ℓ", "circ": "∘", "dots": "…", "ldots": "…", "cdots": "…", "setminus": "\\",
    "{": "{", "}": "}", "%": "%", "#": "#", "&": "&", "checkmark": "v",
}
_DOUBLES = {"R": "ℝ", "N": "ℕ", "Z": "ℤ", "Q": "ℚ", "C": "ℂ"}
_CONTENU = {"sqrt": "√", "overline": "", "bar": "", "tilde": "", "hat": "", "mathring": "", "vec": "",
            "souligne": "", "barre": "", "underline": "", "mathrm": "", "text": "", "textbf": "",
            "mathbf": "", "operatorname": "", "boxed": ""}
_RIEN = {"left", "right", "big", "Big", "bigg", "Bigg", "displaystyle", "not", "quad", "qquad",
         "limits", "nolimits", ",", ";", "!", " ", "\\", "begin", "end", "square"}


def _groupe(s, i):
    """Argument qui commence en s[i] : {…} ou un seul signe. Renvoie (contenu, fin)."""
    while i < len(s) and s[i] == " ":
        i += 1
    if i >= len(s):
        return "", i
    if s[i] == "{":
        prof, j = 1, i + 1
        while j < len(s) and prof:
            prof += {"{": 1, "}": -1}.get(s[j], 0)
            j += 1
        return s[i + 1:j - 1], j
    if s[i] == "\\":
        m = re.match(r"\\([A-Za-z]+|.)", s[i:])
        return m.group(0), i + len(m.group(0))
    return s[i], i + 1


def _formule(s, niveaux=False):
    """niveaux : marque les hauteurs (↑ … ⌋ pour un exposant, ↓ … ⌋ pour un indice)."""
    def f(x): return _formule(x, niveaux)
    M, D, F = (MONTE, DESCEND, FERME) if niveaux else ("", "", "")
    sortie, i = [], 0
    while i < len(s):
        c = s[i]
        if c == "\\":
            m = re.match(r"\\([A-Za-z]+|.)", s[i:])
            nom = m.group(1) if m else ""
            i += len(m.group(0)) if m else 1
            if nom in ("begin", "end"):
                _, i = _groupe(s, i)
            elif nom == "frac" or nom == "dfrac" or nom == "tfrac":
                a, i = _groupe(s, i)
                b, i = _groupe(s, i)
                sortie.append(M + f(a) + F + "/" + D + f(b) + F)
            elif nom in ("underset", "overset", "stackrel"):
                a, i = _groupe(s, i)
                b, i = _groupe(s, i)
                sortie.append(f(b) + (D if nom == "underset" else M) + f(a) + F)
            elif nom in ("xrightarrow", "xRightarrow"):
                dessous = ""
                if s[i:i + 1] == "[":                # \xrightarrow[dessous]{dessus}
                    j = s.find("]", i)
                    j = len(s) if j < 0 else j
                    dessous, i = _formule(s[i + 1:j]), j + 1
                a, i = _groupe(s, i)
                a = a + dessous
                sortie.append(_formule(a) + ("→" if nom == "xrightarrow" else "⇒"))
            elif nom == "mathbb":
                a, i = _groupe(s, i)
                sortie.append("".join(_DOUBLES.get(x, x) for x in f(a)))
            elif nom == "mathcal":
                a, i = _groupe(s, i)
                sortie.append("".join("𝒞" if x == "C" else x for x in f(a)))
            elif nom in _CONTENU:
                a, i = _groupe(s, i)
                sortie.append(_CONTENU[nom] + f(a))
            elif nom in SIGNES:
                sortie.append(SIGNES[nom])
            elif nom in _RIEN:
                pass
            else:                                    # \ln, \sin, \lim, \max… : les lettres écrites
                sortie.append(nom)
        elif c in "^_" and niveaux:
            a, i = _groupe(s, i + 1)
            sortie.append((M if c == "^" else D) + f(a) + F)
        elif c in "{}^_$~& ":                     # dans une formule, les espaces ne se voient pas
            i += 1
        else:
            sortie.append(c)
            i += 1
    return "".join(sortie)


def visible(texte, niveaux=False):
    """Texte tel qu'il est dessiné : '$\\partial_x f \\le 2$' -> '∂xf≤2'. Déjà visible : inchangé.
    niveaux : avec les marques de hauteur, '$e^{-x}$' -> 'e↑-x⌋' (ce que Cain apprend à lire)."""
    t = re.sub(r"\$([^$]*)\$", lambda m: _formule(m.group(1), niveaux), texte)
    t = t.replace("$", "").replace("\\{", "{").replace("\\}", "}")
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
