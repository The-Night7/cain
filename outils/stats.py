#!/usr/bin/env python3
"""Mesures de l'entraînement de Cain, pour la page de stats du bot (interface.myriota.fr/stats).

    python3 outils/stats.py mesurer parole /tmp/parole.log    ajoute un point à cerveau/stats_parole.jsonl (dépôt cain)
    python3 outils/stats.py mesurer lecture /tmp/lecture.log  ajoute un point à cerveau/stats_lecture.jsonl
    python3 outils/stats.py miroir                            recopie ces fichiers dans le bot (revisions-bot/cain/)

Un point = l'heure (UTC), l'étape et les dernières mesures lues dans le journal d'entraînement.
Les fichiers de points sont petits : on les pousse toutes les heures sans alourdir les dépôts
(les cerveaux, eux, ne sont envoyés qu'en fin d'entraînement).
"""
import datetime, json, os, re, shutil, subprocess, sys

ICI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOT = os.path.join(os.path.dirname(ICI), "revisions-bot")


def git(dossier, *args):
    r = subprocess.run(["git", "-C", dossier, *args], capture_output=True, text=True)
    if r.returncode: raise RuntimeError(f"git {' '.join(args)} : {(r.stderr or r.stdout).strip()[-300:]}")
    return r.stdout


def dernier(motif, texte):
    m = re.findall(motif, texte)
    return m[-1] if m else None


def point(genre, journal):
    t = open(journal, encoding="utf-8", errors="replace").read().replace("\r", "\n")
    p = {"t": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")}
    if genre == "parole":
        e = dernier(r"Étape (\d+) \| erreur (\d+(?:\.\d+)?)", t)
        j = dernier(r"pages jamais lues : (\d+(?:\.\d+)?)", t)
        if e: p["etape"], p["erreur"] = int(e[0]), float(e[1])
        if j: p["jamais"] = float(j)
    else:
        e = dernier(r"étape (\d+)\s+perte (\d+(?:\.\d+)?)", t)
        c = dernier(r"contrôle\) : (\d+) lignes, (\d+(?:\.\d+)?) % de caractères justes, (\d+) lignes parfaites \(avec exposants et indices : (\d+(?:\.\d+)?) %\)", t)
        if e: p["etape"], p["perte"] = int(e[0]), float(e[1])
        if c: p["lignes"], p["car"], p["parfaites"], p["car_exp"] = int(c[0]), float(c[1]), int(c[2]), float(c[3])
    return p if "etape" in p else None


def pousser(dossier, fichiers, message):
    git(dossier, "add", *fichiers)
    if subprocess.run(["git", "-C", dossier, "diff", "--cached", "--quiet"]).returncode == 0: return False
    git(dossier, "commit", "-q", "-m", message, "--", *fichiers)
    for essai in range(4):
        try:
            git(dossier, "pull", "--rebase", "--autostash", "-q", "origin", "main"); git(dossier, "push", "-q", "origin", "HEAD:main"); return True
        except RuntimeError:
            if essai == 3: raise
    return True


def mesurer(genre, journal):
    p = point(genre, journal)
    if not p: print("Stats : pas encore de mesure dans le journal."); return 0
    f = os.path.join(ICI, "cerveau", f"stats_{genre}.jsonl")
    with open(f, "a", encoding="utf-8") as o: o.write(json.dumps(p, ensure_ascii=False) + "\n")
    try:
        pousser(ICI, [f"cerveau/stats_{genre}.jsonl"], f"Stats {genre} : étape {p['etape']}")
        print(f"Stats {genre} : étape {p['etape']} enregistrée.")
    except Exception as e:
        print(f"Stats {genre} : envoi raté ({e}).")
    return 0


def copier_dans_bot():
    """Recopie les fichiers de points dans le bot (sans commit) ; renvoie leurs chemins relatifs au bot."""
    out = []
    for g in ("parole", "lecture"):
        f = os.path.join(ICI, "cerveau", f"stats_{g}.jsonl")
        if os.path.exists(f):
            os.makedirs(os.path.join(BOT, "cain"), exist_ok=True)
            shutil.copyfile(f, os.path.join(BOT, "cain", f"stats_{g}.jsonl")); out.append(f"cain/stats_{g}.jsonl")
    return out


def miroir():
    try:
        git(BOT, "pull", "--rebase", "--autostash", "-q", "origin", "main")
        # derniers points des deux entraînements (l'autre tourne sur une autre machine), sans toucher aux cerveaux
        git(ICI, "fetch", "-q", "origin", "main")
        git(ICI, "checkout", "origin/main", "--", "cerveau/stats_parole.jsonl", "cerveau/stats_lecture.jsonl")
        f = copier_dans_bot()
        if f and pousser(BOT, f, "Stats de Cain"): print("Stats recopiées dans le bot.")
    except Exception as e:
        print(f"Stats : recopie dans le bot ratée ({e}).")
    return 0


if __name__ == "__main__":
    if os.environ.get("CAIN_SANS_ENVOI"): sys.exit(0)
    a = sys.argv[1:]
    if a[:1] == ["mesurer"] and len(a) == 3 and a[1] in ("parole", "lecture"): sys.exit(mesurer(a[1], a[2]))
    if a[:1] == ["miroir"]: sys.exit(miroir())
    print(__doc__); sys.exit(1)
