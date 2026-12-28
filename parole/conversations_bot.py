#!/usr/bin/env python3
"""Récupère les réponses que tu as corrigées (page web de Cain ou /corrige sur Telegram) -> parole/apprises.tsv.

Appelé chaque nuit par GitHub Actions (avec la clé CLE_BOT), avant l'entraînement : le fichier est poussé sur
le dépôt cain, et parole/fabriquer.py le met dans les conversations de Cain (répété, pour qu'il le retienne).
Jamais bloquant : sans clé ou sans bot joignable, rien ne change.
"""
import json, os, subprocess, sys

ICI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ICI, "ecriture"))
from copies_bot import HOTES, lire                     # mêmes adresses du bot que pour les copies

SORTIE = os.path.join(ICI, "parole", "apprises.tsv")


def net(t): return " ".join(str(t).split())


def main():
    try: cle = open(os.path.join(ICI, "ecriture", ".cle_bot")).read().strip()
    except OSError: print("Conversations du bot : pas de clé, rien récupéré."); return 0
    for h in [os.environ.get("CAIN_BOT_HOTE")] + HOTES:
        if not h: continue
        try: corrections = json.loads(lire(f"https://{h}/api/index.py?r=conversations&key={cle}")); break
        except Exception: continue
    else:
        print("Conversations du bot : bot injoignable, rien récupéré."); return 0
    lignes = sorted({f"{net(c['q'])}\t{net(c['r'])}" for c in corrections if net(c.get("q")) and net(c.get("r"))})
    ancien = open(SORTIE, encoding="utf-8").read().splitlines() if os.path.exists(SORTIE) else []
    tout = sorted(set(ancien) | set(lignes))
    if tout == sorted(ancien): print(f"Conversations du bot : rien de nouveau ({len(tout)} réponses corrigées)."); return 0
    with open(SORTIE, "w", encoding="utf-8") as f: f.write("\n".join(tout) + "\n")
    print(f"Conversations du bot : {len(tout) - len(ancien)} nouvelle(s) réponse(s) corrigée(s), {len(tout)} en tout.")
    try:
        subprocess.run(["git", "-C", ICI, "add", "parole/apprises.tsv"], check=True)
        subprocess.run(["git", "-C", ICI, "commit", "-q", "-m", f"Parole : {len(tout)} réponses corrigées à apprendre", "--", "parole/apprises.tsv"], check=True)
        subprocess.run(["git", "-C", ICI, "pull", "-q", "--rebase", "--autostash", "origin", "main"], check=True)
        subprocess.run(["git", "-C", ICI, "push", "-q", "origin", "HEAD:main"], check=True)
    except Exception as e:
        print(f"Conversations du bot : envoi sur GitHub raté ({e}).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
