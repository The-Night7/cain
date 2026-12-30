#!/usr/bin/env python3
"""Envoie le cerveau de parole de Cain sur GitHub et dans le bot (appelé après ./cain entrainer).

    python3 parole/envoyer.py              envoie cerveau/cain.bin
    python3 parole/envoyer.py --recuperer  avant d'apprendre : prend le cerveau de GitHub s'il est plus avancé

1. cerveau/cain.bin et cerveau/jetons.bin -> dépôt cain (commit + push).
2. Les poids seuls (sans les mémoires d'Adam) -> revisions-bot/cain/parole.bin, avec cain/jetons.bin :
   Vercel met le bot à jour, et Cain répond à tes messages avec ce cerveau.
"""
import os, shutil, struct, subprocess, sys

ICI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CERVEAU, JETONS = os.path.join(ICI, "cerveau", "cain.bin"), os.path.join(ICI, "cerveau", "jetons.bin")
BOT = os.path.join(os.path.dirname(ICI), "revisions-bot")
BOT_URL = ("https://x-access-token:" + os.environ["CAIN_BOT_TOKEN"] + "@github.com/The-Night7/revisions-bot.git"
           if os.environ.get("CAIN_BOT_TOKEN") else "https://github.com/The-Night7/revisions-bot.git")
TETE = 36                                      # "CAINRES1", 5 entiers, l'étape


def git(dossier, *args):
    r = subprocess.run(["git", "-C", dossier, *args], capture_output=True, text=True)
    if r.returncode: raise RuntimeError(f"git {' '.join(args)} : {(r.stderr or r.stdout).strip()[-300:]}")
    return r.stdout


def etape(t):
    return struct.unpack("<q", t[28:36])[0] if len(t) >= TETE and t[:8] == b"CAINRES1" else None


def etape_distante():
    try:
        git(ICI, "fetch", "-q", "origin", "main")
        r = subprocess.run(["git", "-C", ICI, "cat-file", "-p", "origin/main:cerveau/cain.bin"], capture_output=True)
        return etape(r.stdout[:TETE]) if r.returncode == 0 else None
    except Exception:
        return None


def stats_dans_bot():
    try:
        sys.path.insert(0, os.path.join(ICI, "outils")); import stats
        return stats.copier_dans_bot()
    except Exception:
        return []


def main():
    if os.environ.get("CAIN_SANS_ENVOI"): return 0
    loc = etape(open(CERVEAU, "rb").read(TETE)) if os.path.exists(CERVEAU) else None
    dist = etape_distante()
    if "--recuperer" in sys.argv:
        if dist is not None and (loc is None or dist > loc):
            git(ICI, "checkout", "origin/main", "--", "cerveau/cain.bin", "cerveau/jetons.bin")
            print(f"Cerveau de parole récupéré sur GitHub (étape {dist}).")
        return 0
    if loc is None: print("Envoi : pas de cerveau de parole."); return 1
    ok = True
    try:
        if dist is not None and dist > loc:
            print(f"Envoi : GitHub a déjà un cerveau de parole plus avancé (étape {dist})."); return 0
        git(ICI, "add", "cerveau/cain.bin", "cerveau/jetons.bin")
        if subprocess.run(["git", "-C", ICI, "diff", "--cached", "--quiet"]).returncode:
            git(ICI, "commit", "-q", "-m", f"Cain parle : étape {loc}", "--", "cerveau/cain.bin", "cerveau/jetons.bin")
        git(ICI, "pull", "--rebase", "-X", "theirs", "--autostash", "-q", "origin", "main")
        git(ICI, "push", "-q", "origin", "HEAD:main")
        print(f"Envoi : cerveau de parole (étape {loc}) poussé sur le dépôt cain.")
    except Exception as e:
        ok = False; print(f"Envoi vers le dépôt cain raté : {e}")
    try:
        if not os.path.isdir(os.path.join(BOT, ".git")): subprocess.run(["git", "clone", "-q", BOT_URL, BOT], check=True)
        git(BOT, "pull", "--rebase", "--autostash", "-q")
        dest = os.path.join(BOT, "cain", "parole.bin")
        d = open(CERVEAU, "rb").read()
        n = (len(d) - TETE) // 4 // 3            # poids, puis les deux mémoires d'Adam (laissées de côté)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with open(dest, "wb") as f: f.write(d[:TETE + 4 * n])
        shutil.copyfile(JETONS, os.path.join(BOT, "cain", "jetons.bin"))
        fichiers = ["cain/parole.bin", "cain/jetons.bin"] + stats_dans_bot()      # + les points de la page de stats
        git(BOT, "add", *fichiers)
        if subprocess.run(["git", "-C", BOT, "diff", "--cached", "--quiet"]).returncode:
            git(BOT, "commit", "-q", "-m", f"Cain parle : étape {loc}", "--", *fichiers)
            git(BOT, "push", "-q")
        print(f"Envoi : cerveau de parole (étape {loc}) mis dans le bot.")
    except Exception as e:
        ok = False; print(f"Envoi vers le bot raté : {e}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
