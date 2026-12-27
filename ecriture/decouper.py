#!/usr/bin/env python3
"""Pages manuscrites (PDF / images) -> une image par ligne, pour entraîner Cain à lire ton écriture.

    python3 ecriture/decouper.py copies/*.pdf

Crée ecriture/lignes/<doc>_p<page>_L<n>.png (lignes en niveaux de gris),
ecriture/planches/<doc>_p<page>.png (page avec les numéros de ligne, pour transcrire)
et complète ecriture/transcriptions.tsv (fichier, texte) : une ligne vide par image à transcrire.
Le quadrillage clair du papier est ignoré : seule l'encre foncée compte.
"""
import os, sys, csv
import numpy as np
from collections import deque
from PIL import Image, ImageDraw
import fitz

ICI = os.path.dirname(os.path.abspath(__file__))
LIGNES, PLANCHES, TSV = (os.path.join(ICI, x) for x in ("lignes", "planches", "transcriptions.tsv"))

def pages(chemin):
    if chemin.lower().endswith(".pdf"):
        for p in fitz.open(chemin):
            pix = p.get_pixmap(dpi=150)
            yield Image.frombytes("RGB", (pix.width, pix.height), pix.samples)
    else:
        yield Image.open(chemin).convert("RGB")

def _blocs(img, f=None, dx=10, dy=1):
    """Lignes = groupes d'encre connexes après un flou horizontal (les mots d'une ligne se touchent, pas deux lignes)."""
    a = np.asarray(img.convert("RGB")).astype(int); H, W = a.shape[:2]; encre = a.mean(axis=2) < 115
    encre[int(H * 0.97):] = False
    f = f or max(2, W // 310); h, w = H // f, W // f
    m = encre[:h * f, :w * f].reshape(h, f, w, f).any(axis=(1, 3))
    c = np.cumsum(np.pad(m, ((0, 0), (dx, dx))).astype(int), axis=1); m2 = (c[:, 2 * dx:] - np.pad(c, ((0, 0), (1, 0)))[:, :w + 0][:, :c.shape[1] - 2 * dx]) > 0
    c = np.cumsum(np.pad(m2, ((dy, dy), (0, 0))).astype(int), axis=0); m3 = (c[2 * dy:] - np.pad(c, ((1, 0), (0, 0)))[:c.shape[0] - 2 * dy]) > 0
    lab = np.zeros(m3.shape, int); boxes = []
    for y in range(h):
        for x in range(w):
            if m3[y, x] and not lab[y, x]:
                k = len(boxes) + 1; q = deque([(y, x)]); lab[y, x] = k; y0 = y1 = y; x0 = x1 = x; n = 0
                while q:
                    cy, cx = q.popleft(); n += m[cy, cx]
                    y0, y1, x0, x1 = min(y0, cy), max(y1, cy), min(x0, cx), max(x1, cx)
                    for ny, nx in ((cy + 1, cx), (cy - 1, cx), (cy, cx + 1), (cy, cx - 1)):
                        if 0 <= ny < h and 0 <= nx < w and m3[ny, nx] and not lab[ny, nx]: lab[ny, nx] = k; q.append((ny, nx))
                if n >= 3: boxes.append([x0 * f, y0 * f, (x1 + 1) * f, (y1 + 1) * f])
    boxes.sort(key=lambda b: b[1]); out = []
    for b in boxes:                       # même ligne : recouvrement vertical > moitié de la plus petite
        for o in out:
            ov = min(o[3], b[3]) - max(o[1], b[1])
            if ov > 0.5 * min(o[3] - o[1], b[3] - b[1]): o[:] = [min(o[0], b[0]), min(o[1], b[1]), max(o[2], b[2]), max(o[3], b[3])]; break
        else: out.append(b)
    out = [o for o in out if o[3] - o[1] >= 0.006 * H and o[2] - o[0] >= 0.02 * W]
    return sorted(out, key=lambda b: b[1])
def lignes(img):
    """Une boîte (x0, y0, x1, y1) par ligne écrite."""
    return [tuple(b) for b in couper(img, _blocs(img))]
def couper(img, boxes):
    """Sépare deux lignes collées par une boucle de f ou de ℓ ; garde entières les accolades { (cas) qui couvrent plusieurs lignes."""
    if len(boxes) < 3: return boxes
    a = np.asarray(img.convert("RGB")).astype(int); encre = a.mean(axis=2) < 115; W = encre.shape[1]
    med = float(np.median([b[3] - b[1] for b in boxes])); out = []
    def rec(b):
        x0, y0, x1, y1 = b; h = y1 - y0
        if h < 1.8 * med: out.append(b); return
        zone = encre[y0:y1, x0:x1]; p = zone.sum(axis=1); lo, hi = int(0.5 * med), int(h - 0.5 * med)
        if hi <= lo: out.append(b); return
        cut = lo + int(np.argmin(p[lo:hi])); ref = np.median(p[p > 0]) if (p > 0).any() else 1
        if p[cut] > 0.25 * ref: out.append(b); return
        cols = np.where(zone[cut])[0]; s = int(0.6 * med)
        if len(cols) and cols.max() - cols.min() < 0.03 * W and zone[max(0, cut - s):cut + s, cols.min():cols.max() + 1].any(axis=1).all():
            out.append(b); return                                   # accolade : une seule ligne mathématique
        for part in ([x0, y0, x1, y0 + cut], [x0, y0 + cut, x1, y1]):
            sub = encre[part[1]:part[3], part[0]:part[2]]; c = np.where(sub.any(axis=0))[0]; r = np.where(sub.any(axis=1))[0]
            if len(c) and len(r): rec([part[0] + int(c.min()), part[1] + int(r.min()), part[0] + int(c.max()) + 1, part[1] + int(r.max()) + 1])
    for b in boxes: rec(b)
    return sorted(out, key=lambda b: b[1])

def main(fichiers):
    os.makedirs(LIGNES, exist_ok=True); os.makedirs(PLANCHES, exist_ok=True)
    deja = {}
    if os.path.exists(TSV):
        with open(TSV, encoding="utf-8") as f: deja = {r[0]: r[1] for r in csv.reader(f, delimiter="\t") if r}
    total = 0
    for chemin in fichiers:
        doc = os.path.splitext(os.path.basename(chemin))[0].replace(" ", "_")
        for p, img in enumerate(pages(chemin), 1):
            boites = lignes(img); planche = img.copy(); d = ImageDraw.Draw(planche)
            for n, (x0, y0, x1, y1) in enumerate(boites, 1):
                nom = f"{doc}_p{p}_L{n}.png"; m = 6
                img.crop((max(0, x0 - m), max(0, y0 - m), x1 + m, y1 + m)).convert("L").save(os.path.join(LIGNES, nom))
                deja.setdefault(nom, "")
                d.rectangle((x0 - 3, y0 - 3, x1 + 3, y1 + 3), outline=(220, 30, 30), width=2)
                d.rectangle((0, y0, 46, y0 + 22), fill=(220, 30, 30)); d.text((4, y0 + 4), f"L{n}", fill=(255, 255, 255))
            planche.save(os.path.join(PLANCHES, f"{doc}_p{p}.png")); total += len(boites)
            print(f"{doc} p{p} : {len(boites)} lignes")
    with open(TSV, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, delimiter="\t")
        for k in sorted(deja): w.writerow([k, deja[k]])
    print(f"{total} lignes découpées ; {sum(1 for v in deja.values() if not v)} à transcrire dans {TSV}")

if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    main(sys.argv[1:])
