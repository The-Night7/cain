#!/usr/bin/env python3
"""Demandes sur le programme -> l'action que Cain doit choisir (le bot l'exécute).

Cain apprend ici à comprendre ce que tu lui demandes pour ton programme, écrit de mille façons :
« déplace mes séances de l'après-midi dans la soirée », « bouge mes trucs vers le soir », « je ferai l'aprem ce soir »...
Il répond par une action entre ⟦ ⟧, que le bot exécute (et qu'il te montre). Les phrases qui ne demandent rien
(questions, salutations, récit de ta journée) lui apprennent à répondre ⟦parler⟧ : là, il converse.
Tes vraies demandes, une fois l'action confirmée, s'ajoutent à ces exemples (parole/actions_bot.tsv).

    python3 parole/actions.py      écrit 10 exemples au hasard, pour voir
"""
import os, random, sys

ICI = os.path.dirname(os.path.abspath(__file__))

# périodes : comment tu les dis -> leur nom dans l'action
PERIODES = {
    "matin": ["le matin", "ce matin", "la matinée", "du matin", "de ce matin", "de la matinée", "matin"],
    "apres-midi": ["l'après-midi", "cet après-midi", "l'aprem", "cet aprem", "de l'après-midi", "de cet après-midi", "de l'aprem",
                   "d'après-midi", "l'après midi", "cette après-midi", "l'aprèm", "aprem", "après-midi", "après le déjeuner"],
    "soir": ["le soir", "ce soir", "la soirée", "en soirée", "dans la soirée", "vers le soir", "au soir", "à la nuit", "en fin de journée",
             "tard", "après le dîner", "ce soir plutôt", "dans la soirées", "le soir tard"],
}
VERBES = ["déplace", "décale", "bouge", "mets", "passe", "repousse", "glisse", "envoie", "fais passer", "fous", "transfère",
          "recule", "bascule", "change", "peux-tu déplacer", "tu peux décaler", "tu peux mettre", "je veux déplacer", "je voudrais décaler",
          "il faut déplacer", "faudrait bouger", "déplacer", "décaler", "bouger", "met", "deplace", "decale", "mais"]
OBJETS = ["mes séances", "mes trucs", "mes révisions", "ce que j'ai", "tout", "le programme", "mon programme", "les séances",
          "mes cours", "ce qu'il me reste", "le reste", "mes sessions", "ce qui est prévu", "mon planning", "les révisions",
          "mes exercices", "ça", "tout ça", "les maths", "mes séries", "l'analyse"]
AVANT = ["", "", "", "Cain, ", "cain ", "stp ", "bon ", "euh ", "écoute, ", "dis, ", "allez ", "ok ", "hey "]
APRES = ["", "", "", " stp", " s'il te plaît", " steuplé", " merci", " !", " svp", " je suis crevée", " j'ai pas le temps là",
         " je peux pas maintenant", " j'ai un empêchement", " je sors", " c'est mort pour moi", ".", " ?", " stp merci", " vite"]
FAIRE = ["je ferai", "je vais faire", "je préfère faire", "je bosserai", "je réviserai", "je travaillerai", "je veux faire", "on fait",
         "fais-moi faire", "je bosse", "je préfère bosser", "je ferais"]
HEURES = ["15h", "15h15", "14h", "16h", "13h30", "17h", "maintenant", "là"]


def periode(p): return random.choice(PERIODES[p])


def deplacer(src, dst):
    v, o = random.choice(VERBES), random.choice(OBJETS)
    s, d = periode(src), periode(dst)
    de = s if s.startswith(("de ", "du ", "d'")) else random.choice(["de ", "du ", ""]) + s if not s.startswith(("le ", "la ", "ce ", "cet ", "cette ")) else random.choice(["de ", ""]) + s
    vers = random.choice(["", "à ", "vers ", "dans ", "pour ", "en "]) if not d.startswith(("en ", "dans ", "vers ", "au ", "à ")) else ""
    formes = [f"{v} {o} {de} {vers}{d}", f"{v} {o} {de} à {d}", f"{random.choice(FAIRE)} {s} {d}",
              f"{random.choice(FAIRE)} {d} plutôt que {s}", f"{random.choice(FAIRE)} {d} au lieu de {s}",
              f"{o} {de}, {random.choice(FAIRE).replace('je ', 'je les ')} {d}", f"{v} {s} {vers}{d}",
              f"je peux pas {s}, {v} {o} {vers}{d}", f"pas {s}, {d}", f"{v} {o} {vers}{d}, {s} c'est mort"]
    return random.choice(formes)


def reste_soir():
    v, o, h = random.choice(VERBES), random.choice(OBJETS), random.choice(HEURES)
    d = periode("soir")
    return random.choice([f"{v} {o} depuis {h} vers {d}", f"{v} {o} à partir de {h} {d}", f"{v} tout ce qui reste {d}",
                          f"{v} ce qui reste aujourd'hui {d}", f"{v} {o} d'après {h} {d}", f"tout ce qui vient après {h}, {d}",
                          f"{random.choice(FAIRE)} le reste {d}", f"{v} la suite {d}"])


def reporter():
    v, o = random.choice(VERBES + ["reporte", "remets", "garde"]), random.choice(OBJETS)
    return random.choice([f"{v} {o} à demain", f"{v} {o} demain", f"reporte {o}", f"j'ai rien pu faire, {v} à demain",
                          f"{random.choice(FAIRE)} {o} demain", f"aujourd'hui c'est mort, demain", f"{v} ce que j'ai pas fait à demain",
                          f"je ferai ça demain", f"pousse {o} à demain"])


def ajuster():
    return random.choice(["ajuste mon programme", "adapte mon planning", "fais des ajustements", "réorganise mes révisions",
                          "propose-moi des ajustements", "change mon programme selon mes copies", "revois mon planning",
                          "ajuste le programme selon mes notes", "il faut adapter le programme", "optimise mes révisions",
                          "mets des reprises là où j'ai été nulle", "adapte la suite à mes erreurs", "fais un ajustement",
                          "ajuste ce qui reste à faire", "fais-moi un programme qui tient compte de mes copies"])


def programme(j):
    q = {"aujourdhui": ["c'est quoi le programme", "j'ai quoi aujourd'hui", "qu'est-ce que je fais aujourd'hui", "programme du jour",
                        "montre mon programme", "je dois faire quoi", "c'est quoi la suite", "qu'est-ce qui reste aujourd'hui"],
         "demain": ["j'ai quoi demain", "programme de demain", "c'est quoi demain", "qu'est-ce que je fais demain", "montre demain"],
         "semaine": ["programme de la semaine", "j'ai quoi cette semaine", "montre la semaine", "c'est quoi la semaine", "les 7 jours"]}[j]
    return random.choice(q)


def annuler():
    return random.choice(["annule l'ajustement", "remets comme avant", "non annule ça", "je veux pas de cet ajustement",
                          "défais ce que tu as fait", "reviens en arrière", "annule le dernier changement", "remets le programme d'avant"])


PARLER = ["coucou", "salut", "bonjour", "ça va ?", "merci", "c'est quoi une série entière ?", "explique la règle de la chaîne",
          "c'est quoi le rayon de convergence", "qu'est-ce qu'une fonction de classe C1", "j'ai bossé le matin et l'après-midi",
          "j'en ai marre", "tu es qui ?", "je suis fatiguée", "le soir je suis plus efficace", "ce matin j'ai mal dormi",
          "cet après-midi j'ai fini TD7", "la nuit porte conseil", "bonne nuit", "à demain", "cherche la météo à Casablanca",
          "définition de la continuité", "comment on montre qu'une série converge", "tu sais faire quoi ?", "lol", "ok",
          "c'est bien", "pourquoi tu dis ça ?", "je comprends pas l'exercice 2", "ça marche", "génial", "j'ai fait TD7 Ex1 plein de fois",
          "l'après-midi est passée vite", "il fait beau ce soir", "le matin c'est dur", "qui t'a créé ?", "tu apprends comment ?"]


def exemples(n=6000, graine=7):
    """[(demande, action)] : environ n paires, toutes les actions représentées."""
    random.seed(graine)
    gen = [(lambda a=a, b=b: (deplacer(a, b), f"⟦deplacer {a} {b}⟧")) for a in PERIODES for b in PERIODES if a != b]
    gen += [lambda: (reste_soir(), "⟦deplacer reste soir⟧")] * 2 + [lambda: (reporter(), "⟦reporter demain⟧")] * 3
    gen += [lambda: (ajuster(), "⟦ajuster programme⟧")] * 3 + [lambda: (annuler(), "⟦annuler ajustement⟧")] * 2
    gen += [(lambda j=j: (programme(j), f"⟦programme {j}⟧")) for j in ("aujourdhui", "demain", "semaine")]
    gen += [lambda: (random.choice(PARLER), "⟦parler⟧")] * 4
    out = []
    for _ in range(n):
        q, a = random.choice(gen)()
        q = (random.choice(AVANT) + q + random.choice(APRES)).strip()
        if random.random() < 0.25: q = q.lower()
        if random.random() < 0.15: q = q.replace("é", "e").replace("è", "e").replace("à", "a").replace("ê", "e")
        out.append((q[0].upper() + q[1:] if random.random() < 0.5 else q, a))
    f = os.path.join(ICI, "actions_bot.tsv")                 # tes vraies demandes, action confirmée : apprises en priorité
    if os.path.exists(f):
        for l in open(f, encoding="utf-8"):
            if "\t" in l: out += [tuple(l.rstrip("\n").split("\t", 1))] * 20
    return out


def dialogues():
    for q, a in exemples(): yield f"Utilisateur : {q}\nAction : {a}\n\n"     # « Action : », pas « Cain : » : sa façon de parler reste intacte


ACTIONS = sorted({a for _, a in exemples(800)})

if __name__ == "__main__":
    for q, a in random.sample(exemples(), 10): print(f"{q}  ->  {a}")
    print(len(ACTIONS), "actions :", " ".join(ACTIONS))
    sys.exit(0)
