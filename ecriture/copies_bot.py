#!/usr/bin/env python3
"""Copies envoyées au bot -> nouvelles vraies lignes pour l'auto-apprentissage (lancé tout seul par ./cain entrainer-ecriture).

1. Lit la clé dans ecriture/.cle_bot (donnée une fois par le bot : /cle_cain ; jamais sur GitHub).
2. Demande au bot (Vercel) la liste des copies reçues (/fin) et télécharge celles qui manquent
   dans ecriture/copies/bot/.
3. Découpe les nouvelles pages en lignes (decouper.py) puis refait ecriture/donnees/vraies.bin.
Sans réseau ou sans bot : affiche pourquoi et continue (l'apprentissage n'est jamais bloqué).
"""
import json, os, re, subprocess, sys, urllib.request

ICI = os.path.dirname(os.path.abspath(__file__))
RACINE = os.path.dirname(ICI)
BOT = os.path.join(os.path.dirname(RACINE), "revisions-bot")
BOT_URL = "https://github.com/The-Night7/revisions-bot.git"
DOSSIER = os.path.join(ICI, "copies", "bot")
HOTES = ["revisions-bot.vercel.app", "revisions-bot-myriams-projects-60e15fee.vercel.app"]


def lire(url, binaire=False):
    with urllib.request.urlopen(url, timeout=120) as r:
        d = r.read()
    return d if binaire else d.decode("utf-8")


def main():
    try:
        cle = open(os.path.join(ICI, ".cle_bot")).read().strip()
    except OSError:
        print("Copies du bot : pas de clé. Envoie /cle_cain au bot et lance la commande qu'il te donne (une seule fois)."); return 0
    hote = None
    for h in [os.environ.get("CAIN_BOT_HOTE")] + HOTES:
        if not h: continue
        try:
            if "Bot de révision" in lire(f"https://{h}/api/index.py"):
                hote = h; break
        except Exception:
            continue
    if not hote:
        print("Copies du bot : bot injoignable (réseau ?), on continue sans."); return 0
    try:
        copies = json.loads(lire(f"https://{hote}/api/index.py?r=copies&key={cle}"))
    except Exception as e:
        print(f"Copies du bot : liste illisible ({e}), on continue sans."); return 0
    os.makedirs(DOSSIER, exist_ok=True)
    nouveaux = []
    for c in copies:
        base = re.sub(r"[^A-Za-z0-9-]", "", f"bot-{c.get('date') or ''}-{c.get('seance') or 'copie'}-{c['i']}")
        for k, p in enumerate(c.get("pages", []), 1):
            nom = os.path.join(DOSSIER, f"{base}_{k}.{'pdf' if p.get('t') == 'pdf' else 'jpg'}")
            if os.path.exists(nom): continue
            try:
                d = lire(f"https://{hote}/api/index.py?r=fichier&key={cle}&f={urllib.request.quote(p['f'])}", binaire=True)
                with open(nom + ".tmp", "wb") as f: f.write(d)
                os.replace(nom + ".tmp", nom); nouveaux.append(nom)
            except Exception as e:
                print(f"Copies du bot : page {os.path.basename(nom)} pas téléchargée ({e}).")
    if not nouveaux:
        print(f"Copies du bot : rien de nouveau ({len(copies)} copie(s) déjà prises)."); return 0
    print(f"Copies du bot : {len(nouveaux)} nouvelle(s) page(s), découpage en lignes…")
    subprocess.run([sys.executable, os.path.join(ICI, "decouper.py"), *nouveaux], check=False, stdout=subprocess.DEVNULL)
    subprocess.run([sys.executable, os.path.join(ICI, "preparer.py"), "--vraies"], check=False)
    return 0


if __name__ == "__main__":
    sys.exit(main())
