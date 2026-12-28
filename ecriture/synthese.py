#!/usr/bin/env python3
"""Fabrique des lignes manuscrites dont on connaît le texte exact, pour apprendre à Cain à lire.

    python3 ecriture/synthese.py --apercu 24       image d'exemples : ecriture/apercu_synthese.png
    python3 ecriture/synthese.py --flux            flux sans fin pour ./cain entrainer-ecriture

Textes : tes fiches de cours (corpus/fiches.txt) et une grammaire de phrases et de
formules du programme (séries, analyse dans R^n). Rendu : 25 polices manuscrites libres
(polices/, licence OFL), inclinaison, épaisseur, ligne de base qui ondule, papier à carreaux,
morceaux des lignes voisines. Les 300 lignes de contrôle ne sont jamais utilisées ici.
"""
import argparse
import glob
import io
import os
import random
import re
import sys

import numpy as np
from PIL import Image, ImageFilter

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt                      # noqa: E402
from matplotlib import font_manager                  # noqa: E402
import logging                                       # noqa: E402
logging.getLogger("matplotlib.font_manager").setLevel(logging.ERROR)

ICI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ICI)
import commun                                        # noqa: E402

POLICES = sorted(glob.glob(os.path.join(ICI, "polices", "*.ttf")))

# ------------------------------------------------------------------------
# Textes
# ------------------------------------------------------------------------
def _corpus():
    lignes = []
    for chemin in glob.glob(os.path.join(ICI, "corpus", "*.txt")):
        for l in open(chemin, encoding="utf-8"):
            l = l.strip()
            if not l or l.startswith("# ") or l.startswith("#"):
                l = l.lstrip("#").strip()
                if "|" in l or not l:
                    continue
            l = re.sub(r"^##\s*", "", l)
            if "\\begin" in l:
                continue
            lignes.append(commun.canonique(l))
    return [l for l in lignes if l]


def _morceaux(ligne):
    """Coupe une ligne en morceaux (mots ou formules entières)."""
    return re.findall(r"\$[^$]*\$|[^\s$]+", ligne)


def extrait(rng, ligne, maxi):
    m = _morceaux(ligne)
    if not m:
        return ""
    i = rng.randrange(len(m))
    out = []
    while i < len(m) and len(" ".join(out + [m[i]])) <= maxi:
        out.append(m[i])
        i += 1
    return " ".join(out) if out else m[i - 1 if i else 0][:maxi]


VARS = ["x", "y", "z", "t", "n", "k", "a", "b", "u_n", "v_n", "x_n", "f(x)", "f_n(x)", "S_n", "R_n", "g(x)"]
FONCS = ["\\ln", "\\sin", "\\cos", "\\exp", "\\sqrt", "e^"]
PHRASES_DEBUT = ["Soit", "On a", "Donc", "Alors", "Ainsi", "D'où", "Or", "Comme", "Par le cours,", "D'après le cours,",
                 "On pose", "Montrons que", "Mq", "On en déduit que", "Par récurrence,", "Par comparaison,",
                 "D'après le TD,", "Par le théorème de", "Posons", "Il reste à voir que", "On veut", "Par conséquent,",
                 "Pour", "Si", "Sinon", "Cas", "Considérons", "Par croissance comparée,", "Puisque", "Ici", "Sur"]
PHRASES_MILIEU = ["donc", "alors", "et", "ou", "car", "tel que", "tq", "avec", "pour tout", "pour", "sur", "si",
                  "quand", "on a", "d'où", "est", "n'est pas", "converge", "diverge", "cv", "cvu", "cvn", "cvs",
                  "est continue", "est dérivable", "est bornée", "est un ouvert", "est un fermé", "est compact",
                  "uniformément", "normalement", "simplement", "absolument", "la série", "la suite", "la fonction",
                  "le terme général", "de Riemann", "géométrique", "harmonique", "alternée", "en", "au voisinage de",
                  "admet un extremum", "point critique", "minimum local", "maximum", "par continuité", "le long de",
                  "en polaires", "la norme", "la boule", "l'adhérence", "l'intérieur", "est équivalente à",
                  "ne dépend pas de", "tend vers", "par le TSSA", "par le critère de d'Alembert", "majorée par",
                  "minorée par", "de signe constant", "positive", "décroissante", "croissante", "fini", "vraie"]
FINS = [".", "", "", ",", " :", ".", "", " !", " ?"]


def nombre(rng):
    r = rng.random()
    if r < 0.6:
        return str(rng.choice([0, 1, 1, 2, 2, 3, 4, 5, 6, 8, 10, 12]))
    if r < 0.8:
        return str(rng.randrange(0, 100))
    return rng.choice(["\\pi", "\\infty", "e", "\\frac{1}{2}", "\\frac{\\pi}{4}", "0,5"])


def atome(rng):
    r = rng.random()
    if r < 0.45:
        v = rng.choice(VARS)
    elif r < 0.75:
        v = nombre(rng)
    elif r < 0.85:
        v = rng.choice(["\\alpha", "\\beta", "\\lambda", "\\varepsilon", "\\theta", "\\rho", "r", "M"])
    else:
        v = rng.choice(["x", "y", "n", "t"]) + "^" + rng.choice(["2", "3", "n", "{n+1}", "{-1}", "\\alpha"])
    return v


def expr(rng, prof=0):
    r = rng.random()
    if prof > 2 or r < 0.25:
        return atome(rng)
    if r < 0.40:
        return expr(rng, prof + 1) + rng.choice(["+", "-", "+", "-", "\\cdot ", "\\times "]) + expr(rng, prof + 1)
    if r < 0.55:
        return "\\frac{" + expr(rng, prof + 1) + "}{" + expr(rng, prof + 1) + "}"
    if r < 0.62:
        return "\\sqrt{" + expr(rng, prof + 1) + "}"
    if r < 0.70:
        return "(" + expr(rng, prof + 1) + ")" + rng.choice(["", "", "^2", "^n", "^{n-1}"])
    if r < 0.76:
        return "|" + expr(rng, prof + 1) + "|"
    if r < 0.84:
        f = rng.choice(FONCS)
        if f == "\\sqrt":
            return "\\sqrt{" + expr(rng, prof + 1) + "}"
        if f == "e^":
            return "e^{" + expr(rng, prof + 1) + "}"
        return f + "(" + expr(rng, prof + 1) + ")"
    if r < 0.88:
        return "(-1)^n" + atome(rng)
    if r < 0.92:
        return "\\|" + rng.choice(["x", "y", "x-y", "f", "x+y", "\\lambda x"]) + "\\|" + rng.choice(["", "_1", "_2", "_\\infty"])
    return expr(rng, prof + 1) + rng.choice(["^2", "^n", "_n", "'", "^{-1}"])


def formule(rng):
    r = rng.random()
    rel = rng.choice(["=", "=", "=", "\\le ", "\\ge ", "<", ">", "\\sim ", "\\rightarrow ", "\\neq ", "\\Rightarrow ",
                      "\\Leftrightarrow "])
    if r < 0.30:
        f = expr(rng) + rel + expr(rng)
        if rng.random() < 0.3:
            f += rng.choice(["=", "\\le ", "\\rightarrow "]) + expr(rng)
        return f
    if r < 0.40:
        k = rng.choice(["k", "n", "i", "j"])
        return ("\\sum_{" + k + "=" + rng.choice(["0", "1", "2"]) + "}^{" + rng.choice(["n", "+\\infty", "N", "n-1"]) +
                "}" + expr(rng) + rng.choice(["", "=" + expr(rng), "\\le " + expr(rng)]))
    if r < 0.48:
        v = rng.choice(["t", "x", "u"])
        return ("\\int_{" + nombre(rng) + "}^{" + rng.choice(["1", "x", "n", "+\\infty", "\\pi"]) + "}" + expr(rng) +
                "\\," + "d" + v + rng.choice(["", "=" + expr(rng)]))
    if r < 0.58:
        v, b = rng.choice([("n", "+\\infty"), ("x", "0"), ("x", "0^+"), ("x", "+\\infty"), ("(x,y)", "(0,0)")])
        return "\\lim_{" + v + "\\rightarrow " + b + "}" + expr(rng) + rng.choice(["=" + nombre(rng), "=" + expr(rng), ""])
    if r < 0.64:
        return ("\\sup_{x\\in " + rng.choice(["[0,1]", "\\mathbb{R}", "[a,+\\infty[", "\\mathbb{R}_+", "E"]) + "}|f_n(x)-f(x)|" +
                rng.choice(["=", "\\le "]) + expr(rng) + rng.choice(["", "\\rightarrow 0"]))
    if r < 0.70:
        return ("\\forall " + rng.choice(["x", "n", "\\varepsilon>0", "x\\in E", "n\\in\\mathbb{N}", "(x,y)\\in\\mathbb{R}^2"]) +
                "," + expr(rng) + rel + expr(rng))
    if r < 0.75:
        return ("\\exists " + rng.choice(["N", "(\\alpha,\\beta)\\in\\mathbb{R}^2", "M>0", "r>0", "x_0"]) + "," +
                expr(rng) + rel + expr(rng))
    if r < 0.80:
        d = rng.choice(["x", "y"])
        return "\\partial_" + d + " f(x,y)=" + expr(rng)
    if r < 0.85:
        return rng.choice(["f_n", "\\sum f_n", "u_n", "S_n"]) + "\\xrightarrow{" + rng.choice(["cvu", "cvs", "cvn", "cv"]) + "}" + \
            rng.choice(["f", "0", "S", "l"])
    if r < 0.90:
        e = rng.choice(["A", "B", "C", "D", "E", "F", "I", "U"])
        return rng.choice(["\\overline{" + e + "}", "\\mathring{" + e + "}", e + "\\setminus " + rng.choice(["A", "B", "D"]),
                           "B(a,r)", "\\overline{B}(a,r)", e + "\\cap " + rng.choice(["F", "D"]), e + "\\cup\\{0\\}"]) + \
            rng.choice(["=", "\\subset ", "\\neq "]) + rng.choice(["\\emptyset", "[0,1]", "]0,1[", "B(a,r)", "\\mathbb{R}^2",
                                                                   "\\{0\\}\\cup\\{1\\}", e])
    if r < 0.95:
        return rng.choice(["x", "n", "a", "(x,y)", "f"]) + "\\in " + rng.choice(
            ["[0,1]", "]0,1[", "\\mathbb{R}", "\\mathbb{N}^*", "\\mathbb{R}^2", "[a,b]", "E", "\\mathbb{R}_+^*", "\\mathcal{C}^1"])
    return expr(rng) + "=" + "o(" + expr(rng) + ")"


def phrase(rng):
    morceaux = []
    if rng.random() < 0.25:
        morceaux.append(rng.choice(["1)", "2)", "3)", "4)", "1.", "2.", "3.", "4.", "5.", "a)", "b)", "c)", "Q1", "Ex 3 :",
                                    "Exercice 2 :", "\\rightarrow", "\\Rightarrow", "*", "-", "\\cdot"]))
        if morceaux[-1].startswith("\\"):
            morceaux[-1] = "$" + morceaux[-1] + "$"
    morceaux.append(rng.choice(PHRASES_DEBUT))
    for _ in range(rng.randrange(1, 5)):
        if rng.random() < 0.55:
            morceaux.append("$" + (formule(rng) if rng.random() < 0.5 else expr(rng)) + "$")
        morceaux.append(rng.choice(PHRASES_MILIEU))
    if rng.random() < 0.6:
        morceaux.append("$" + formule(rng) + "$")
    return " ".join(morceaux) + rng.choice(FINS)


CORPUS = None


MOTS = None


def charabia(rng):
    """Texte impossible à deviner sans lire l'image : force le réseau à regarder."""
    global MOTS
    if MOTS is None:
        MOTS = sorted({w for l in (CORPUS or []) for w in re.findall(r"[A-Za-zÀ-ÿ']{2,}", re.sub(r"\$[^$]*\$", " ", l))}) or ["Soit"]
    r = rng.random()
    if r < 0.4:                                   # mots tirés au hasard, dans le désordre
        return " ".join(rng.choice(MOTS) for _ in range(rng.randrange(1, 6)))
    if r < 0.7:                                   # lettres et chiffres au hasard
        alpha = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789éèàç"
        return " ".join("".join(rng.choice(alpha) for _ in range(rng.randrange(1, 7))) for _ in range(rng.randrange(1, 5)))
    # petite formule avec des symboles au hasard
    sym = ["x", "y", "n", "k", "2", "3", "1", "0", "a", "b", "+", "-", "=", "<", "(", ")", "\\le ", "\\ge ", "\\in ", "\\infty",
           "\\alpha", "\\lambda", "\\pi", "|", ","]
    f = "".join(rng.choice(sym) for _ in range(rng.randrange(2, 10)))
    f = f.replace("||", "|")
    if rng.random() < 0.3:
        f = "\\frac{" + f + "}{" + rng.choice(["n", "2", "x+1", "k^2"]) + "}"
    return "$" + f + "$"


import time
DEPART = time.time()       # progression : lignes très courtes au début, puis de plus en plus longues


def court(rng):
    """Un mot, quelques caractères ou un petit symbole : le lien image -> texte est évident."""
    r = rng.random()
    if r < 0.35:
        return rng.choice(MOTS)
    if r < 0.6:
        alpha = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
        return "".join(rng.choice(alpha) for _ in range(rng.randrange(1, 5)))
    if r < 0.85:
        return "$" + atome(rng) + "$"
    return "$" + rng.choice(["\\frac{1}{n}", "\\sqrt{x}", "\\sum u_n", "x^2", "u_n", "\\infty", "\\le", "\\in", "e^x", "\\ln(x)",
                             "f(x)", "(-1)^n", "\\alpha", "\\mathbb{R}", "|x|", "\\|x\\|"]) + "$"


def texte_aleatoire(rng):
    global CORPUS
    if CORPUS is None:
        CORPUS = _corpus()
    if MOTS is None:
        charabia(rng)
    minutes = (time.time() - DEPART) / 60
    if rng.random() < max(0.15, 0.8 - minutes / 90):
        t = commun.canonique(court(rng))
        if t.replace("$", "").strip():
            return t
    if rng.random() < 0.35:
        t = commun.canonique(charabia(rng))
        if 2 <= len(t.replace("$", "").strip()) and len(commun.encoder(t)) < commun.MAX_TEXTE:
            return t
    r = rng.random()
    maxi = rng.choice([20, 35, 50, 60, 70, 80, 90])
    if r < 0.35 and CORPUS:
        t = extrait(rng, rng.choice(CORPUS), maxi)
    elif r < 0.75:
        t = phrase(rng)
    else:
        t = "$" + formule(rng) + "$"
    t = commun.canonique(t)
    if len(commun.encoder(t)) >= commun.MAX_TEXTE or len(t.replace("$", "").strip()) < 2:
        return texte_aleatoire(rng)
    return t


# ------------------------------------------------------------------------
# Rendu
# ------------------------------------------------------------------------
NON_RENDUS = [(r"\\le\b", r"\\leq"), (r"\\ge\b", r"\\geq"), (r"\\xrightarrow\{([^}]*)\}", r"\\overset{\1}{\\rightarrow}"),
              (r"\\iff\b", r"\\Leftrightarrow"), (r"\{,\}", ",")]


def pour_rendu(t):
    for a, b in NON_RENDUS:
        t = re.sub(a, b, t)
    return t


class Rendu:
    def __init__(self):
        self.fig = plt.figure(figsize=(22, 2.2), dpi=100)
        self.noms = []
        for p in POLICES:
            font_manager.fontManager.addfont(p)
            self.noms.append(font_manager.FontProperties(fname=p).get_name())

    def encre(self, texte, police, taille):
        """Masque d'encre (float 0..1) du texte, rogné."""
        plt.rcParams.update({"mathtext.fontset": "custom", "mathtext.rm": police, "mathtext.it": police,
                             "mathtext.bf": police, "mathtext.sf": police, "mathtext.cal": police,
                             "mathtext.fallback": "stixsans"})
        self.fig.clear()
        self.fig.text(0.005, 0.5, pour_rendu(texte), fontsize=taille, family=police, va="center", color="black")
        self.fig.canvas.draw()
        a = np.asarray(self.fig.canvas.buffer_rgba())[:, :, 0].astype(np.float32)
        m = 1.0 - a / 255.0
        ys, xs = np.where(m > 0.1)
        if len(xs) == 0 or xs.max() > m.shape[1] - 5:
            return None
        return m[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def deformer(rng, m):
    """Inclinaison, rotation, épaisseur, ligne de base qui ondule."""
    h, w = m.shape
    im = Image.fromarray((m * 255).astype(np.uint8))
    pad = int(h * 0.5) + 6
    grand = Image.new("L", (w + 2 * pad, h + 2 * pad), 0)
    grand.paste(im, (pad, pad))
    sh = rng.uniform(-0.28, 0.22)
    ang = rng.uniform(-1.8, 1.8)
    sy = rng.uniform(0.85, 1.15)
    W, H = grand.size
    grand = grand.transform((W, H), Image.AFFINE, (1, sh, -sh * H / 2, 0, 1 / sy, (1 - 1 / sy) * H / 2), Image.BILINEAR)
    grand = grand.rotate(ang, Image.BILINEAR)
    r = rng.random()
    if r < 0.25:
        grand = grand.filter(ImageFilter.MaxFilter(3))
    elif r < 0.35:
        grand = grand.filter(ImageFilter.MinFilter(3)).filter(ImageFilter.MaxFilter(3))
    a = np.asarray(grand).astype(np.float32) / 255.0
    # ligne de base qui ondule : décalage vertical lent par colonne
    if rng.random() < 0.7:
        amp = rng.uniform(0.5, 3.0)
        per = rng.uniform(80, 400)
        ph = rng.uniform(0, 6.28)
        dec = (amp * np.sin(np.arange(a.shape[1]) / per * 6.28 + ph)).round().astype(int)
        b = np.zeros_like(a)
        for d in np.unique(dec):
            cols = dec == d
            b[:, cols] = np.roll(a[:, cols], d, axis=0)
        a = b
    ys, xs = np.where(a > 0.1)
    if len(xs) == 0:
        return m
    return a[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def papier(rng, h, w):
    """Papier à petits carreaux (ou blanc), en niveaux de gris 0..255."""
    fond = rng.uniform(225, 255)
    p = np.full((h, w), fond, np.float32)
    p += np.linspace(0, rng.uniform(-12, 12), w)[None, :]
    if rng.random() < 0.85:
        pas = rng.uniform(24, 36)
        gris = rng.uniform(150, 225)
        ox, oy = rng.uniform(0, pas), rng.uniform(0, pas)
        for x in np.arange(ox, w, pas):
            p[:, int(x)] = np.minimum(p[:, int(x)], gris)
        for y in np.arange(oy, h, pas):
            p[int(y), :] = np.minimum(p[int(y), :], gris)
        if rng.random() < 0.15:                       # marge rouge, plus foncée en gris
            x = int(rng.uniform(0, min(60, w - 1)))
            p[:, x:x + 2] = np.minimum(p[:, x:x + 2], rng.uniform(120, 170))
    return p


def ligne_synthetique(rng, rendu, texte=None):
    texte = texte or texte_aleatoire(rng)
    police = rng.choice(rendu.noms)
    m = rendu.encre(texte, police, rng.uniform(19, 30))
    if m is None:
        return None, texte
    m = deformer(rng, m)
    h, w = m.shape
    my, mx = rng.randrange(4, 12), rng.randrange(4, 12)
    H, W = h + 2 * my, w + 2 * mx
    enc = np.zeros((H, W), np.float32)
    enc[my:my + h, mx:mx + w] = m
    # bouts des lignes voisines (jambages, haut des lettres) en haut ou en bas
    if rng.random() < 0.35:
        voisin = rendu.encre(texte_aleatoire(rng), police, rng.uniform(19, 30))
        if voisin is not None:
            k = rng.randrange(3, max(4, min(voisin.shape[0], my + 6)))
            morceau = voisin[-k:] if rng.random() < 0.5 else voisin[:k]
            x0 = rng.randrange(0, max(1, W - 10))
            largeur = min(W - x0, morceau.shape[1])
            if morceau is voisin[-k:]:
                enc[:k, x0:x0 + largeur] = np.maximum(enc[:k, x0:x0 + largeur], morceau[:, :largeur])
            else:
                enc[-k:, x0:x0 + largeur] = np.maximum(enc[-k:, x0:x0 + largeur], morceau[:, :largeur])
    p = papier(rng, H, W)
    teinte = rng.uniform(0, 110)
    img = p * (1 - enc) + teinte * enc
    img += np.random.normal(0, rng.uniform(0, 6), img.shape)
    im = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8))
    if rng.random() < 0.5:
        im = im.filter(ImageFilter.GaussianBlur(rng.uniform(0.3, 0.9)))
    return commun.normaliser(np.asarray(im)), texte


# ------------------------------------------------------------------------
# Programme
# ------------------------------------------------------------------------
def _travailleur(args):
    graine, n = args
    rng = random.Random(graine)
    np.random.seed(graine % (2 ** 32))
    global _RENDU
    try:
        _RENDU
    except NameError:
        _RENDU = Rendu()
    buf = io.BytesIO()
    for _ in range(n):
        try:
            img, t = ligne_synthetique(rng, _RENDU)
        except Exception:
            continue
        if img is not None:
            commun.ecrire(buf, img, commun.encoder(t))
    return buf.getvalue()


def flux(processus, graine):
    import multiprocessing as mp
    sortie = sys.stdout.buffer
    from collections import deque
    with mp.Pool(processus) as pool:
        try:
            # au plus 2 paquets d'avance par processus : quand Cain ne lit plus (mesures,
            # relecture de tes lignes), l'écriture bloque et le générateur se met en pause
            en_cours, i = deque(), 0
            while True:
                while len(en_cours) < 2 * processus:
                    en_cours.append(pool.apply_async(_travailleur, ((graine * 1000003 + i, 16),)))
                    i += 1
                sortie.write(en_cours.popleft().get())
                sortie.flush()
        except (BrokenPipeError, KeyboardInterrupt):
            pool.terminate()
            try:
                sys.stdout = None
            except Exception:
                pass


def apercu(n, graine):
    rng = random.Random(graine)
    rendu = Rendu()
    from PIL import ImageDraw, ImageFont
    police = ImageFont.truetype(os.path.join(ICI, "polices", "Kalam-Regular.ttf"), 1) if False else None
    rangs = []
    while len(rangs) < n:
        try:
            img, t = ligne_synthetique(rng, rendu)
        except Exception:
            continue
        if img is None:
            continue
        rang = Image.new("L", (commun.LARG, commun.HAUT + 18), 255)
        rang.paste(Image.fromarray(255 - img), (0, 0))
        ImageDraw.Draw(rang).text((2, commun.HAUT + 2), t[:170], fill=0, font=police)
        rangs.append(rang)
    planche = Image.new("L", (commun.LARG, len(rangs) * (commun.HAUT + 22)), 200)
    for i, r in enumerate(rangs):
        planche.paste(r, (0, i * (commun.HAUT + 22)))
    chemin = os.path.join(ICI, "apercu_synthese.png")
    planche.save(chemin)
    print(chemin)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--flux", action="store_true")
    ap.add_argument("--apercu", type=int, default=0)
    ap.add_argument("--processus", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument("--graine", type=int, default=1)
    a = ap.parse_args()
    if a.flux:
        flux(a.processus, a.graine)
    elif a.apercu:
        apercu(a.apercu, a.graine)
    else:
        ap.print_help()
