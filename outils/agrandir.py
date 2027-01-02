#!/usr/bin/env python3
"""Agrandit le cerveau de parole sans perdre ce qu'il a appris.

    python3 outils/agrandir.py cerveau/ancien_petit.bin cerveau/cain.bin [largeur] [couches]

Le petit cerveau (largeur C, L couches) devient un cerveau plus large (2C) et plus profond :
- chaque nombre du flux principal est dédoublé (x -> [x, x]) : la normalisation voit la même moyenne et la même
  variance, donc chaque couche calcule exactement la même chose ;
- les poids qui lisent un flux dédoublé sont divisés par 2, l'attention est corrigée pour ses têtes deux fois plus larges,
  la normalisation finale est divisée par 2 (les plongements servent aussi à prédire le jeton suivant) ;
- les couches en plus commencent « transparentes » (projections de sortie à zéro) : elles n'ajoutent rien au départ ;
- un très léger bruit sépare les deux copies de chaque nombre, sinon elles apprendraient toujours la même chose.
Le nouveau cerveau garde l'étape du petit ; ses mémoires d'Adam repartent de zéro.
"""
import struct, sys
import numpy as np

TETE = 36


def lire(chemin):
    with open(chemin, "rb") as f:
        assert f.read(8) == b"CAINRES1", "pas un cerveau de parole"
        V, T, L, NH, C = struct.unpack("<5i", f.read(20)); (etape,) = struct.unpack("<q", f.read(8))
        formes = formes_de(V, T, L, C); n = sum(int(np.prod(s)) for _, s in formes)
        p = np.frombuffer(f.read(4 * n), "<f4")
    w, k = {}, 0
    for nom, s in formes:
        m = int(np.prod(s)); w[nom] = p[k:k + m].reshape(s).astype(np.float64); k += m
    return (V, T, L, NH, C, etape), w


def formes_de(V, T, L, C):
    return [("wte", (V, C)), ("wpe", (T, C)), ("ln1w", (L, C)), ("ln1b", (L, C)), ("qkvw", (L, 3 * C, C)),
            ("qkvb", (L, 3 * C)), ("projw", (L, C, C)), ("projb", (L, C)), ("ln2w", (L, C)), ("ln2b", (L, C)),
            ("fcw", (L, 4 * C, C)), ("fcb", (L, 4 * C)), ("fcpw", (L, C, 4 * C)), ("fcpb", (L, C)),
            ("lnfw", (C,)), ("lnfb", (C,))]


def agrandir(cfg, w, C2, L2, bruit=1e-3, graine=7):
    V, T, L, NH, C, etape = cfg
    assert C2 == 2 * C and L2 >= L
    hs, hs2 = C // NH, C2 // NH
    rng = np.random.default_rng(graine)
    r = np.arange(C2) % C                                          # flux principal : chaque nombre deux fois
    a = (np.arange(C2) // hs2) * hs + (np.arange(C2) % hs2) % hs    # dans une tête : ses nombres deux fois
    qkv = np.concatenate([a, a + C, a + 2 * C])
    m = np.arange(4 * C2) % (4 * C)                                # couche cachée du perceptron
    fq = np.sqrt(hs2) / (2 * np.sqrt(hs))                          # q.k double et l'échelle change : on corrige q
    n = {}
    n["wte"] = w["wte"][:, r]; n["wpe"] = w["wpe"][:, r]
    n["lnfw"] = w["lnfw"][r] / 2; n["lnfb"] = w["lnfb"][r] / 2
    Z = lambda *s: np.zeros(s)
    for k_, s in formes_de(V, T, L2, C2)[2:14]: n[k_] = Z(*s)
    e = 0.02
    for l in range(L2):
        if l < L:
            n["ln1w"][l], n["ln1b"][l] = w["ln1w"][l][r], w["ln1b"][l][r]
            n["ln2w"][l], n["ln2b"][l] = w["ln2w"][l][r], w["ln2b"][l][r]
            q = w["qkvw"][l][qkv][:, r] / 2; b = w["qkvb"][l][qkv].copy()
            q[:C2] *= fq; b[:C2] *= fq
            n["qkvw"][l], n["qkvb"][l] = q, b
            n["projw"][l] = w["projw"][l][r][:, a] / 2; n["projb"][l] = w["projb"][l][r]
            n["fcw"][l] = w["fcw"][l][m][:, r] / 2; n["fcb"][l] = w["fcb"][l][m]
            n["fcpw"][l] = w["fcpw"][l][r][:, m] / 2; n["fcpb"][l] = w["fcpb"][l][r]
        else:                                                      # couche en plus : transparente au départ
            n["ln1w"][l] = 1; n["ln2w"][l] = 1
            n["qkvw"][l] = rng.normal(0, e, (3 * C2, C2)); n["fcw"][l] = rng.normal(0, e, (4 * C2, C2))
    for k_ in ("wte", "wpe", "qkvw", "projw", "fcw", "fcpw"):       # sépare les deux copies
        x = n[k_]; sd = x.std() or e
        n[k_] = x + rng.normal(0, bruit * sd, x.shape) * (x != 0)
    return (V, T, L2, NH, C2, etape), n


def ecrire(chemin, cfg, n):
    V, T, L, NH, C, etape = cfg
    p = np.concatenate([n[k].astype("<f4").ravel() for k, _ in formes_de(V, T, L, C)])
    with open(chemin, "wb") as f:
        f.write(b"CAINRES1"); f.write(struct.pack("<5i", V, T, L, NH, C)); f.write(struct.pack("<q", etape))
        f.write(p.tobytes()); z = np.zeros(p.size, "<f4").tobytes(); f.write(z); f.write(z)   # mémoires d'Adam : zéro


if __name__ == "__main__":
    src, dst = sys.argv[1], sys.argv[2]
    C2 = int(sys.argv[3]) if len(sys.argv) > 3 else 512; L2 = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    cfg, w = lire(src)
    cfg2, n = agrandir(cfg, w, C2, L2)
    ecrire(dst, cfg2, n)
    print(f"{src} (largeur {cfg[4]}, {cfg[2]} couches, étape {cfg[5]}) -> {dst} (largeur {C2}, {L2} couches)")
