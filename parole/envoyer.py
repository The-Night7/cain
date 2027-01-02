#!/usr/bin/env python3
"""Envoie le cerveau de parole de Cain sur GitHub et dans le bot (appelé après ./cain entrainer).

    python3 parole/envoyer.py              envoie cerveau/cain.bin
    python3 parole/envoyer.py --recuperer  avant d'apprendre : prend le cerveau de GitHub s'il est plus avancé

cerveau/cain.bin -> release « cerveaux » du dépôt cain (le bot le lit là, directement).
Avant d'apprendre : le cerveau de la release ; s'il n'y en a pas, cerveau/ancien_petit.bin agrandi (outils/agrandir.py).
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


RELEASE = "cerveaux"                           # le grand cerveau (≈ 330 Mo) dépasse la limite de 100 Mo d'un fichier du dépôt :
NOM = "cain.bin"                               # il est rangé dans une « release » GitHub du dépôt cain (pas d'historique, pas de limite)
REPO = os.environ.get("GITHUB_REPOSITORY", "The-Night7/cain")
ANCIEN = os.path.join(ICI, "cerveau", "ancien_petit.bin")


def gh(*args, capture=True):
    return subprocess.run(["gh", *args, "-R", REPO], capture_output=capture, text=True)


def etape_distante():
    """Étape du cerveau rangé dans la release (fichier cain.etape à côté du cerveau)."""
    d = "/tmp/cain_etape_release"
    os.makedirs(d, exist_ok=True)
    r = gh("release", "download", RELEASE, "-p", "cain.etape", "-D", d, "--clobber")
    try: return int(open(os.path.join(d, "cain.etape")).read().strip()) if r.returncode == 0 else None
    except Exception: return None


def envoyer_release(chemin, e):
    if gh("release", "view", RELEASE).returncode:
        gh("release", "create", RELEASE, "--title", "Cerveaux de Cain", "--notes", "Cerveau de parole de Cain (mis à jour par l'entraînement).")
    open("/tmp/cain.etape", "w").write(str(e))
    r = gh("release", "upload", RELEASE, f"{chemin}#{NOM}", "/tmp/cain.etape", "--clobber")
    if r.returncode: raise RuntimeError((r.stderr or r.stdout).strip()[-300:])


def main():
    if os.environ.get("CAIN_SANS_ENVOI"): return 0
    loc = etape(open(CERVEAU, "rb").read(TETE)) if os.path.exists(CERVEAU) else None
    dist = etape_distante()
    if "--recuperer" in sys.argv:
        if dist is not None and (loc is None or dist > loc):
            r = gh("release", "download", RELEASE, "-p", NOM, "-D", os.path.dirname(CERVEAU), "--clobber")
            if r.returncode == 0: print(f"Cerveau de parole récupéré (release, étape {dist})."); return 0
            print("Release illisible :", (r.stderr or r.stdout).strip()[-300:])
        if not os.path.exists(CERVEAU) and os.path.exists(ANCIEN):     # première fois : le petit cerveau agrandi, rien de perdu
            subprocess.run([sys.executable, os.path.join(ICI, "outils", "agrandir.py"), ANCIEN, CERVEAU, "512", "8"], check=True)
        return 0
    if loc is None: print("Envoi : pas de cerveau de parole."); return 1
    if dist is not None and dist > loc:
        print(f"Envoi : la release a déjà un cerveau de parole plus avancé (étape {dist})."); return 0
    try:
        envoyer_release(CERVEAU, loc)
        print(f"Envoi : cerveau de parole (étape {loc}) rangé dans la release « {RELEASE} ».")
        return 0
    except Exception as e:
        print(f"Envoi du cerveau de parole raté : {e}"); return 1


if __name__ == "__main__":
    sys.exit(main())
