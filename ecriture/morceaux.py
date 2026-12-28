#!/usr/bin/env python3
"""Tes lettres et tes mots, découpés dans tes lignes transcrites (transcrites.tsv).

    python3 ecriture/morceaux.py            -> ecriture/donnees/morceaux.bin
    python3 ecriture/morceaux.py --planche DOSSIER   (+ planches d'images pour vérifier à l'œil)

1. Chaque ligne est mise à l'échelle comme pour la lecture (commun.normaliser), puis coupée
   aux blancs entre les mots. Une ligne n'est gardée que si le nombre de morceaux d'encre
   est exactement le nombre de mots du texte, et que leurs largeurs suivent les longueurs
   des mots : chaque morceau reçoit alors son mot.
2. Dans les mots en lettres (pas les formules), la largeur de chacune de tes lettres est
   estimée sur tous tes mots (moindres carrés), puis chaque mot est coupé là où l'encre
   est la plus fine près de la frontière attendue : ce sont tes lettres.
Les morceaux gardent la hauteur de la ligne (même échelle qu'en lecture).
"""
import os
import re
import sys

import numpy as np
from PIL import Image

ICI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, ICI)
import commun                                         # noqa: E402

LIGNES = os.path.join(ICI, "lignes")
SORTIE = os.path.join(ICI, "donnees", "morceaux.bin")
LETTRES = set("abcdefghijklmnopqrstuvwxyzàâäçéèêëîïôöùûüœ")


def mots_du_texte(texte):
    """Découpe le texte canonique en mots ; une formule $...$ sans espace reste un mot."""
    t = commun.canonique(texte)
    morceaux, i = [], 0
    for m in re.finditer(r"\$[^$]*\$|\S+", t):
        pass
    # on colle les formules aux ponctuations voisines comme elles sont écrites
    return [m for m in re.split(r" (?![^$]*\$(?:[^$]*\$[^$]*\$)*[^$]*$)", t) if m]


def segments(img, seuil):
    encre = (img > 90).sum(0) > 0
    segs, debut, blanc = [], None, 0
    for x, e in enumerate(encre):
        if e:
            if debut is None:
                debut = x
            elif blanc >= seuil:
                segs.append([debut, fin])
                debut = x
            fin, blanc = x + 1, 0
        else:
            blanc += 1
    if debut is not None:
        segs.append([debut, fin])
    return segs


def apparier(img, mots):
    """Seuil de blanc pour lequel les morceaux d'encre sont exactement les mots."""
    longs = np.array([len(m) for m in mots], float)
    meilleur = None
    for seuil in range(5, 26):
        s = segments(img, seuil)
        if len(s) != len(mots):
            continue
        larg = np.array([b - a for a, b in s], float)
        if len(mots) >= 3:
            c = np.corrcoef(larg, longs)[0, 1]
            if not c > 0.85:
                continue
        r = larg / np.maximum(longs, 1)
        if r.max() / max(r.min(), 1e-6) > 4:           # un mot trop large ou trop étroit : douteux
            continue
        meilleur = s
        break
    return meilleur


def lettres_dun_mot(bloc, mot, largeur):
    """Coupe un mot en lettres : frontières attendues, recalées sur l'encre la plus fine."""
    w = bloc.shape[1]
    attendu = np.array([largeur[c] for c in mot])
    bornes = np.concatenate([[0], np.cumsum(attendu) / attendu.sum() * w])
    prof = (bloc.astype(float) / 255).sum(0)
    coupes = [0]
    for k in range(1, len(mot)):
        x = bornes[k]
        r = max(2, int(0.3 * min(attendu[k - 1], attendu[k]) / attendu.sum() * w))
        a, b = max(coupes[-1] + 2, int(x) - r), min(w - 2, int(x) + r)
        if a >= b:
            return None
        coupes.append(a + int(np.argmin(prof[a:b + 1])))
    coupes.append(w)
    return [(coupes[k], coupes[k + 1]) for k in range(len(mot))]


def signature(im):
    """Forme d'une lettre : image floutée et réduite (hauteur de ligne gardée)."""
    i = Image.fromarray(im).resize((12, 24), Image.BILINEAR)
    v = np.asarray(i, np.float32) / 255
    return v.ravel() / (np.linalg.norm(v) + 1e-6)


def trier(lettres, garder=0.8, tours=4):
    """Ne garde que les lettres qui ressemblent le plus à leurs semblables.

    Une lettre mal coupée (un r rangé avec les e, un o avec les s) est plus proche
    d'une autre lettre que de la sienne, ou loin de toutes les siennes : on l'écarte.
    """
    if not lettres:
        return lettres
    sig = np.stack([signature(x[0]) for x in lettres])
    noms = sorted({x[1] for x in lettres})
    lab = np.array([noms.index(x[1]) for x in lettres])
    actif = np.ones(len(lettres), bool)
    for _ in range(tours):
        centres = np.stack([sig[actif & (lab == k)].mean(0) if (actif & (lab == k)).sum() >= 5
                            else np.full(sig.shape[1], np.nan) for k in range(len(noms))])
        d = ((sig[:, None, :] - centres[None]) ** 2).sum(-1)
        d = np.where(np.isnan(d), np.inf, d)
        propre = d[np.arange(len(lab)), lab]
        actif = d.argmin(1) == lab                      # plus proche de sa lettre que de toute autre
        for k in range(len(noms)):
            m = actif & (lab == k)
            if m.sum() >= 5:
                seuil = np.quantile(propre[m], garder)
                actif &= ~((lab == k) & (propre > seuil))
    return [x for x, a in zip(lettres, actif) if a]


def planches(lettres, dossier):
    """Une planche numérotée par lettre (agrandie), pour la vérifier à l'œil."""
    from PIL import ImageDraw
    os.makedirs(dossier, exist_ok=True)
    par = {}
    for im, c, ident in lettres:
        par.setdefault(c, []).append((im, ident))
    index = []
    for n, (c, liste) in enumerate(sorted(par.items())):
        for p in range(0, len(liste), 50):
            bloc = liste[p:p + 50]
            cw = max(i.shape[1] for i, _ in bloc) * 2 + 8
            feuille = Image.new("L", (cw * 10, 118 * ((len(bloc) + 9) // 10)), 255)
            d = ImageDraw.Draw(feuille)
            for k, (im, ident) in enumerate(bloc):
                r, col = divmod(k, 10)
                v = Image.fromarray(255 - im).resize((im.shape[1] * 2, 96))
                feuille.paste(v, (col * cw + 4, r * 118 + 18))
                d.text((col * cw + 4, r * 118 + 2), str(p + k), fill=0)
                index.append(f"{n:03d}_{p // 50}\t{p + k}\t{c}\t{ident}")
            feuille.save(os.path.join(dossier, f"{n:03d}_{p // 50}.png"))
    with open(os.path.join(dossier, "index.tsv"), "w", encoding="utf-8") as f:
        f.write("\n".join(index) + "\n")


def main():
    planche = sys.argv[2] if sys.argv[1:2] == ["--planche"] else None
    tsv = os.path.join(ICI, "transcrites.tsv")
    mots_images = []                                  # (image 48 x l, texte)
    n_lignes = gardees = 0
    with open(tsv, encoding="utf-8") as t:
        for ligne in t:
            nom, _, texte = ligne.rstrip("\n").partition("\t")
            chemin = os.path.join(LIGNES, nom)
            if not texte or not os.path.exists(chemin):
                continue
            n_lignes += 1
            img = commun.normaliser(np.asarray(Image.open(chemin).convert("L")))
            mots = mots_du_texte(texte)
            s = apparier(img, mots) if mots else None
            if not s:
                continue
            gardees += 1
            for i, ((a, b), m) in enumerate(zip(s, mots)):
                mots_images.append((img[:, max(0, a - 1):b + 1], m, f"{nom}:{i}"))
    # largeur de chaque lettre (moindres carrés sur les mots en lettres)
    simples = [(im, m, ident) for im, m, ident in mots_images
               if 2 <= len(m) <= 14 and all(c in LETTRES for c in m.lower())]
    index = {c: i for i, c in enumerate(sorted({c for _, m, _ in simples for c in m}))}
    A = np.zeros((len(simples), len(index)))
    y = np.zeros(len(simples))
    for k, (im, m, _) in enumerate(simples):
        for c in m:
            A[k, index[c]] += 1
        y[k] = im.shape[1]
    sol, *_ = np.linalg.lstsq(A, y, rcond=None)
    moy = np.median(sol[sol > 0]) if (sol > 0).any() else 10
    largeur = {c: (sol[i] if sol[i] > 2 else moy) for c, i in index.items()}
    # largeurs figées : les lettres déjà vérifiées à l'œil restent coupées exactement pareil
    import json
    fl = os.path.join(ICI, "largeurs_lettres.json")
    if os.path.exists(fl):
        figees = json.load(open(fl, encoding="utf-8"))
        largeur = {c: figees.get(c, w) for c, w in largeur.items()}
        figees.update({c: w for c, w in largeur.items() if c not in figees})
    else:
        figees = dict(largeur)
    if os.environ.get("MORCEAUX_FIGER", "1") == "1":
        json.dump({c: float(w) for c, w in figees.items()}, open(fl, "w", encoding="utf-8"), ensure_ascii=False, indent=0)
    lettres = []
    for im, m, ident in simples:
        coupes = lettres_dun_mot(im, m, largeur)
        if not coupes:
            continue
        for j, ((a, b), c) in enumerate(zip(coupes, m)):
            if b - a >= 3:
                lettres.append((im[:, max(0, a - 1):b + 1], c, f"{ident}:{j}"))
    toutes = list(lettres)
    lettres = trier(lettres)
    # mots isolés d'un seul signe (x, X, =, 1, ...) : déjà des lettres
    lettres += [(im, m, i) for im, m, i in mots_images if len(m) == 1 or (len(m) == 3 and m[0] == m[2] == "$")]
    # vérification à l'œil : seules les lettres validées (ecriture/morceaux_verifies.txt) sont gardées
    bonnes, vues = set(), set()
    fv = os.path.join(ICI, "morceaux_verifies.txt")
    if os.path.exists(fv):
        for l in open(fv, encoding="utf-8"):
            etat, _, ident = l.rstrip("\n").partition("\t")
            vues.add(ident)
            if etat == "ok":
                bonnes.add(ident)
    seuls = [(im, m, i) for im, m, i in mots_images if len(m) == 1 or (len(m) == 3 and m[0] == m[2] == "$")]
    candidates = [x for x in lettres if x[2] not in vues]          # à vérifier
    lettres = [x for x in toutes + seuls if x[2] in bonnes]
    os.makedirs(os.path.dirname(SORTIE), exist_ok=True)
    with open(SORTIE + ".tmp", "wb") as f:
        for im, m, _ in lettres + mots_images:
            if 1 <= im.shape[1] <= commun.LARG:
                commun.ecrire(f, im, commun.encoder(m))
    os.replace(SORTIE + ".tmp", SORTIE)
    print(f"{n_lignes} lignes : {gardees} coupées en mots ; {len(mots_images)} mots et "
          f"{len(lettres)} lettres vérifiées ({len(candidates)} nouvelles à vérifier) dans {SORTIE}", file=sys.stderr)
    if planche:
        planches(candidates, planche)
    return 0


if __name__ == "__main__":
    sys.exit(main())
