#!/usr/bin/env python3
"""Mesures de l'entraînement de Cain, pour la page de stats du bot (interface.myriota.fr/stats).

    python3 outils/stats.py mesurer parole /tmp/parole.log    ajoute un point à cerveau/stats_parole.jsonl (dépôt cain)
    python3 outils/stats.py mesurer lecture /tmp/lecture.log  ajoute un point à cerveau/stats_lecture.jsonl
    python3 outils/stats.py miroir                            recopie ces fichiers dans le bot (revisions-bot/cain/)

Toutes les mesures du journal d'entraînement, datées (une seule fois chacune, même relu toutes les heures).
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


def points(genre, journal, maintenant=None):
    """Toutes les mesures du journal, datées : chaque contrôle (lecture) ou chaque « pages jamais lues » (parole),
    et l'erreur d'entraînement en moyenne par tranche de 5 minutes (toutes les lignes du journal y entrent).
    L'heure se déduit du temps écoulé (lecture : « N min ») ou restant (parole : « reste XhYY »), affiché à chaque ligne."""
    maintenant = maintenant or datetime.datetime.now(datetime.timezone.utc)
    lignes = open(journal, encoding="utf-8", errors="replace").read().replace("\r", "\n").split("\n")
    pas = []                                                     # (indice de ligne, étape, erreur, minutes écoulées)
    for k, l in enumerate(lignes):
        if genre == "parole":
            m = re.search(r"Étape (\d+) \| erreur (\d+(?:\.\d+)?).*reste (\d+)h(\d+)", l)
            if m: pas.append((k, int(m[1]), float(m[2]), -(int(m[3]) * 60 + int(m[4]))))
        else:
            m = re.search(r"étape (\d+)\s+perte (\d+(?:\.\d+)?).*?(\d+) min", l)
            if m: pas.append((k, int(m[1]), float(m[2]), int(m[3])))
    if not pas: return []
    fin = pas[-1][3]
    quand = lambda mn: maintenant - datetime.timedelta(minutes=fin - mn)
    iso = lambda d: d.strftime("%Y-%m-%dT%H:%M:%SZ")
    out, tranche = [], {}
    for _, e, err, mn in pas:                                    # erreur d'entraînement : moyenne par tranche de 5 min complète
        tranche.setdefault(mn // 5, []).append((e, err, mn))
    for b, v in sorted(tranche.items())[:-1]:                    # la dernière tranche n'est pas finie
        out.append({"t": iso(quand(v[-1][2])), "etape": v[-1][0], ("erreur" if genre == "parole" else "perte"): round(sum(x[1] for x in v) / len(v), 4), "src": "journal"})
    suivant = lambda k: next((x for x in pas if x[0] > k), pas[-1])
    for k, l in enumerate(lignes):                               # chaque mesure sur des données jamais apprises
        if genre == "parole":
            m = re.search(r"pages jamais lues : (\d+(?:\.\d+)?)", l)
            if m: x = suivant(k); out.append({"t": iso(quand(x[3])), "etape": x[1], "jamais": float(m[1]), "src": "journal"})
        else:
            m = re.search(r"contrôle\) : (\d+) lignes, (\d+(?:\.\d+)?) % de caractères justes, (\d+) lignes parfaites \(avec exposants et indices : (\d+(?:\.\d+)?) %\)", l)
            if m: x = suivant(k); out.append({"t": iso(quand(x[3])), "etape": x[1], "lignes": int(m[1]), "car": float(m[2]), "parfaites": int(m[3]), "car_exp": float(m[4]), "src": "journal"})
    return out


def cle(p):
    """Une mesure n'est enregistrée qu'une fois, même si le journal est relu toutes les heures."""
    sorte = next((k for k in ("car", "jamais", "perte", "erreur") if k in p), "etape")
    return (sorte, p.get("etape"))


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
    f = os.path.join(ICI, "cerveau", f"stats_{genre}.jsonl")
    deja = set()
    if os.path.exists(f):
        for l in open(f, encoding="utf-8"):
            try: deja.add(cle(json.loads(l)))
            except Exception: pass
    neufs = [p for p in points(genre, journal) if cle(p) not in deja]
    if not neufs: print("Stats : rien de nouveau dans le journal."); return 0
    with open(f, "a", encoding="utf-8") as o:
        for p in neufs: o.write(json.dumps(p, ensure_ascii=False) + "\n")
    try:
        pousser(ICI, [f"cerveau/stats_{genre}.jsonl"], f"Stats {genre} : {len(neufs)} mesures, jusqu'à l'étape {max(p['etape'] for p in neufs)}")
        print(f"Stats {genre} : {len(neufs)} nouvelles mesures enregistrées.")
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
    return 0                  # le bot lit cerveau/stats_*.jsonl directement dans ce dépôt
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


def direct(genre, journal):
    """Envoie au bot les points du journal (à chaque tour de surveillance) : la page de stats est à jour sans redéploiement."""
    import json, urllib.request
    try:
        pts = points(genre, journal)[-400:]
        req = urllib.request.Request("https://revisions-bot.vercel.app/api/index.py?r=stats_point", data=json.dumps({"g": genre, "points": pts}).encode(),
                                     headers={"Content-Type": "application/json"}, method="POST")
        print("Stats en direct :", urllib.request.urlopen(req, timeout=30).read().decode())
    except Exception as e: print(f"Stats en direct : envoi raté ({e}).")
    return 0


if __name__ == "__main__":
    if os.environ.get("CAIN_SANS_ENVOI"): sys.exit(0)
    a = sys.argv[1:]
    if a[:1] == ["mesurer"] and len(a) == 3 and a[1] in ("parole", "lecture"): sys.exit(mesurer(a[1], a[2]))
    if a[:1] == ["miroir"]: sys.exit(miroir())
    if a[:1] == ["direct"] and len(a) == 3 and a[1] in ("parole", "lecture"): sys.exit(direct(a[1], a[2]))
    print(__doc__); sys.exit(1)
