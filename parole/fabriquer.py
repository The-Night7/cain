#!/usr/bin/env python3
"""Fabrique parole/dialogues.txt : les conversations en français sur lesquelles Cain apprend à parler.

    python3 parole/fabriquer.py      (télécharge ~240 Mo la première fois, dans parole/sources/)

Sources libres (Hugging Face) :
  - angeluriot/french_instruct (licence MIT) : ~175 000 conversations en français (sans les exercices de logique traduits) ;
  - OpenAssistant/oasst2 (licence Apache 2.0) : conversations écrites par des bénévoles, gardées en français ;
  - wikimedia/wikipedia, français (CC BY-SA) : 60 000 débuts d'articles, sciences d'abord, en questions-réponses
    qui citent leur source (« D'après Wikipédia (« titre ») : ... »), et en exercices de lecture : la source est donnée
    avant la question (« Source : [titre] texte »), Cain répond en la reprenant et la cite.
Plus les échanges de conversations.tsv (qui est Cain) et tes corrections (parole/apprises.tsv), répétés pour qu'il les retienne.
Format appris par Cain : « Utilisateur : ...\\nCain : ...\\n », une ligne vide entre deux conversations.
Les réponses qui parlent d'un autre assistant (ChatGPT, OpenAI...) sont écartées : Cain dit qui il est, lui.
"""
import gzip, json, os, random, re, sys, urllib.request

ICI = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ICI, "sources")
HF = "https://huggingface.co/datasets/"
FICHIERS = {
    "french_instruct.parquet": HF + "angeluriot/french_instruct/resolve/main/dataset.parquet",
    "oasst2.jsonl.gz": HF + "OpenAssistant/oasst2/resolve/main/2023-11-05_oasst2_ready.trees.jsonl.gz",
    "wikipedia_fr.parquet": HF + "wikimedia/wikipedia/resolve/main/20231101.fr/train-00003-of-00017.parquet",
}
# Wikipédia : les débuts d'articles deviennent des questions-réponses qui citent leur source.
# Les articles de sciences (maths, physique, informatique...) passent en premier.
NB_WIKI = 60000
SCIENCES = re.compile(r"(?i)\b(math[ée]mati|th[ée]or[èe]me|fonction|alg[èe]bre|analyse|g[ée]om[ée]tri|probabilit|statisti|"
                      r"physique|chimi|informatique|algorithme|[ée]quation|nombre|matrice|vecteur|int[ée]grale|d[ée]riv[ée]e|suite|"
                      r"ensemble|topolog|logique|programm|biologi|[ée]conomi|m[ée]canique|[ée]lectri|th[ée]orie)")
QUESTIONS = ["Qu'est-ce que {t} ?", "C'est quoi {t} ?", "Parle-moi de {t}.", "Cherche {t} sur internet et cite ta source.",
             "Que sais-tu sur {t} ?", "Explique-moi {t}."]
INTERDIT = re.compile(r"OpenAI|ChatGPT|GPT-?[34]|Open ?Assistant|LAION|en tant qu.(IA|intelligence artificielle|assistant|modèle)"
                      r"|modèle de langage|Anthropic|Claude|Bard|Google AI", re.I)


ECARTES = {"Logic Inference OA (translated)"}     # exercices de logique traduits mot à mot : du bruit pour parler


def net(t): return re.sub(r"[ \t]+", " ", re.sub(r"\s*\n\s*", " ", t)).strip()


def telecharger():
    os.makedirs(SRC, exist_ok=True)
    for nom, url in FICHIERS.items():
        dest = os.path.join(SRC, nom)
        if not os.path.exists(dest):
            print(f"Téléchargement de {nom}..."); urllib.request.urlretrieve(url, dest + ".part"); os.rename(dest + ".part", dest)


def french_instruct():
    import pyarrow.parquet as pq
    t = pq.read_table(os.path.join(SRC, "french_instruct.parquet"), columns=["conversation", "code", "source"])
    for row in t.to_pylist():
        c = row["conversation"]
        if row["source"] in ECARTES or row["code"] or len(c) < 2 or any(m["role"] not in ("user", "assistant") for m in c): continue
        if any(INTERDIT.search(m["text"]) for m in c): continue
        txt = "".join(("Utilisateur : " if m["role"] == "user" else "Cain : ") + net(m["text"]) + "\n" for m in c)
        if len(txt) <= 2400: yield txt + "\n"


def oasst():
    def chemins(msg, hist):
        if msg["role"] != "prompter": return
        asst = sorted((k for k in msg.get("replies") or [] if k["role"] == "assistant"), key=lambda k: k.get("rank") if k.get("rank") is not None else 99)
        for a in asst[:2]:
            h = hist + [(net(msg["text"]), net(a["text"]))]
            suite = [k for k in a.get("replies") or [] if k["role"] == "prompter"]
            if not suite: yield h
            for s in suite[:2]: yield from chemins(s, h)
    for l in gzip.open(os.path.join(SRC, "oasst2.jsonl.gz"), "rt", encoding="utf-8"):
        t = json.loads(l)
        if t["prompt"].get("lang") != "fr": continue
        for h in chemins(t["prompt"], []):
            if not any(INTERDIT.search(q + r) for q, r in h):
                yield "".join(f"Utilisateur : {q}\nCain : {r}\n" for q, r in h) + "\n"


def identite():
    for l in open(os.path.join(os.path.dirname(ICI), "conversations.tsv"), encoding="utf-8"):
        if l.startswith("#") or "\t" not in l: continue
        p = l.rstrip("\n").split("\t")
        yield f"Utilisateur : {p[-2]}\nCain : {p[-1]}\n\n"


def wikipedia():
    import pyarrow.parquet as pq
    rng = random.Random(3)
    sciences, autres = [], []
    for lot in pq.ParquetFile(os.path.join(SRC, "wikipedia_fr.parquet")).iter_batches(batch_size=5000, columns=["title", "text"]):
        for titre, texte in zip(lot.column("title").to_pylist(), lot.column("text").to_pylist()):
            intro = " ".join((texte or "").split("\n\n", 1)[0].split())
            if len(intro) < 120 or "(homonymie)" in titre or titre.startswith(("Liste ", "Liste d")): continue
            if len(intro) > 700:
                coupe = intro.rfind(". ", 0, 700)
                intro = intro[:coupe + 1] if coupe > 200 else intro[:700] + "…"
            (sciences if SCIENCES.search(intro[:300]) else autres).append((titre, intro))
    rng.shuffle(autres)
    choisis = (sciences + autres)[:NB_WIKI]
    for k, (titre, intro) in enumerate(choisis):
        q = rng.choice(QUESTIONS).format(t=titre)
        yield f"Utilisateur : {q}\nCain : D'après Wikipédia (« {titre} ») : {intro}\n\n"
        # lecture : la source est donnée avant la question, Cain répond en la reprenant (c'est ce que fait le bot avec
        # tes fiches, ou avec Wikipédia quand tu demandes une recherche). Une fois sur trois, une autre source est mêlée.
        court = intro[:450]
        rep = court if len(court) < 260 else court[:court.rfind(". ", 0, 260) + 1] if court.rfind(". ", 0, 260) > 60 else court[:260] + "…"
        src = f"[{titre}] {court}"
        if rng.random() < 0.33:
            t2, i2 = choisis[rng.randrange(len(choisis))]
            autre = f"[{t2}] {i2[:300]}"
            src = f"{src}\n{autre}" if rng.random() < 0.5 else f"{autre}\n{src}"
        q = rng.choice(QUESTIONS[:3] + QUESTIONS[4:]).format(t=titre)
        yield f"Source : {src}\nUtilisateur : {q}\nCain : {rep} (Source : {titre}.)\n\n"


def apprises():
    """Les réponses que tu as corrigées dans le bot (parole/conversations_bot.py)."""
    f = os.path.join(ICI, "apprises.tsv")
    if not os.path.exists(f): return
    for l in open(f, encoding="utf-8"):
        if "\t" in l:
            q, r = l.rstrip("\n").split("\t", 1)
            yield f"Utilisateur : {q}\n{'Action' if r.startswith('⟦') else 'Cain'} : {r}\n\n"     # une action comprise dans le bot : format « Action : »


def main():
    telecharger()
    random.seed(1)
    tout = list(french_instruct()) + list(oasst()) * 3 + list(identite()) * 30 + list(wikipedia()) + list(apprises()) * 50
    sys.path.insert(0, ICI); import actions                    # tes demandes sur le programme -> l'action à faire
    tout += list(actions.dialogues()) * 15
    random.shuffle(tout)
    with open(os.path.join(ICI, "dialogues.txt"), "w", encoding="utf-8") as f: f.write("".join(tout))
    print(f"parole/dialogues.txt : {len(tout)} conversations, {sum(map(len, tout)) / 1e6:.0f} Mo.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
