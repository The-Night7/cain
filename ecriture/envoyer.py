#!/usr/bin/env python3
"""Envoie le cerveau de Cain sur GitHub et dans le bot, tout seul (appelé à la fin de ./cain entrainer-ecriture).

    python3 ecriture/envoyer.py        (ou ./cain envoyer)
    python3 ecriture/envoyer.py --recuperer   (début d'apprentissage : prend le cerveau de GitHub s'il est plus avancé)

Deux machines apprennent (ton PC et GitHub Actions) : c'est toujours le cerveau le plus avancé qui gagne.

1. cerveau/yeux.bin -> dépôt cain (commit + push).
2. Les poids seuls (sans les mémoires d'Adam) -> ../revisions-bot/cain/yeux.bin (cloné s'il manque),
   commit + push : Vercel met le bot à jour et Cain lit tes copies avec ce cerveau.
Utilise tes identifiants git habituels. Une erreur est affichée, jamais bloquante.
"""
import os, shutil, struct, subprocess, sys

ICI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CERVEAU = os.path.join(ICI, "cerveau", "yeux.bin")
BOT = os.path.join(os.path.dirname(ICI), "revisions-bot")
BOT_URL = ("https://x-access-token:" + os.environ["CAIN_BOT_TOKEN"] + "@github.com/The-Night7/revisions-bot.git"
           if os.environ.get("CAIN_BOT_TOKEN") else "https://github.com/The-Night7/revisions-bot.git")


def git(dossier, *args):
    r = subprocess.run(["git", "-C", dossier, *args], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(f"git {' '.join(args)} : {(r.stderr or r.stdout).strip()[-300:]}")
    return r.stdout


def entete(chemin):
    with open(chemin, "rb") as f:
        t = f.read(44)
    if len(t) < 44 or t[:8] != b"CAINRES3":
        return None
    return struct.unpack("<q", t[36:44])[0]


def etape_distante():
    """Étape du cerveau sur GitHub (origin/main), ou None."""
    try:
        git(ICI, "fetch", "-q", "origin", "main")
        r = subprocess.run(["git", "-C", ICI, "cat-file", "-p", "origin/main:cerveau/yeux.bin"], capture_output=True)
        t = r.stdout[:44]
        return struct.unpack("<q", t[36:44])[0] if r.returncode == 0 and t[:8] == b"CAINRES3" else None
    except Exception:
        return None


def recuperer():
    """Avant d'apprendre : si GitHub a un cerveau plus avancé (l'autre machine a appris), on le prend."""
    loc = entete(CERVEAU) if os.path.exists(CERVEAU) else None
    dist = etape_distante()
    if dist is not None and (loc is None or dist > loc):
        try:
            git(ICI, "checkout", "origin/main", "--", "cerveau/yeux.bin")
            print(f"Cerveau plus avancé récupéré sur GitHub (étape {dist}" + (f", celui d'ici était à {loc})." if loc is not None else ")."))
        except Exception as e:
            print(f"Récupération du cerveau de GitHub ratée : {e}")
    return 0


def stats_dans_bot():
    try:
        sys.path.insert(0, os.path.join(ICI, "outils")); import stats
        return stats.copier_dans_bot()
    except Exception:
        return []


def main():
    if os.environ.get("CAIN_SANS_ENVOI"): return 0           # essais : rien n'est envoyé ni récupéré
    if "--recuperer" in sys.argv: return recuperer()
    etape = entete(CERVEAU) if os.path.exists(CERVEAU) else None
    if etape is None:
        print("Envoi : pas de cerveau au bon format (CAINRES3), rien envoyé."); return 1
    ok = True
    try:
        dist = etape_distante()
        if dist is not None and dist > etape:
            print(f"Envoi : GitHub a déjà un cerveau plus avancé (étape {dist} contre {etape}) : il est gardé.")
            return 0
        git(ICI, "add", "cerveau/yeux.bin")
        if subprocess.run(["git", "-C", ICI, "diff", "--cached", "--quiet"]).returncode:
            git(ICI, "commit", "-m", f"Cerveau de Cain : étape {etape}", "--", "cerveau/yeux.bin")
        git(ICI, "pull", "--rebase", "-X", "theirs", "--autostash", "-q", "origin", "main")
        git(ICI, "push", "-q", "origin", "HEAD:main")
        print(f"Envoi : cerveau (étape {etape}) poussé sur le dépôt cain.")
    except Exception as e:
        ok = False; print(f"Envoi vers le dépôt cain raté : {e}")
    # le bot lit ce cerveau directement dans ce dépôt (revisions-bot/cain_source.py) : rien à pousser dans le bot
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
