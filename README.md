# cain
une intelligenge artificielle hopefully

## Cain v6 : ton IA à toi

Aucun modèle pré-entraîné, aucune bibliothèque d'IA, aucune API : le cerveau
de Cain est un réseau de neurones de type **GPT** (un « transformer », la même
famille que les grands modèles de langage) écrit entièrement en C, qui
apprend **tout seul, sur ton PC, en lisant tes livres**.

| Fichier          | Rôle                                                              |
|------------------|-------------------------------------------------------------------|
| `jetons.c`       | Cain apprend son propre vocabulaire de jetons (algorithme BPE)    |
| `reseau.c`       | le réseau GPT : attention, perceptrons, rétropropagation, AdamW   |
| `bibliotheque.c` | lit tes livres (txt, md, pdf, epub, sous-dossiers)                |
| `cain.c`         | le programme : préparer, entraîner, parler                        |

### Installation (Arch Linux)

```bash
sudo pacman -S --needed git base-devel poppler unzip
make
```

### Faire naître Cain

1. Mets tes livres dans `livres/` (sous-dossiers acceptés). Pour les PDF
   scannés : `make ocr` (voir plus bas).
2. Il lit tes livres et apprend son vocabulaire :
   ```bash
   ./cain preparer
   ```
3. Il apprend. C'est long : laisse tourner (la nuit par exemple). Ctrl+C
   l'arrête proprement ; relancer la même commande reprend où il en était.
   ```bash
   systemd-inhibit --what=sleep:idle ./cain entrainer --heures 8
   ```
   Toutes les 15 minutes, il montre ce qu'il sait écrire : du charabia au
   début, puis des mots, puis des phrases.
4. Tu lui parles : tu commences une phrase, il la continue.
   ```bash
   ./cain
   ```

`./cain verifier` contrôle que la rétropropagation calcule juste (elle compare
chaque gradient à une mesure directe).

### Tailles de cerveau

`./cain entrainer --taille X` (seulement à la naissance ; pour changer, supprime
`cerveau/cain.bin`) :

| Taille  | Paramètres | Pour quoi                                      |
|---------|------------|------------------------------------------------|
| `mini`  | ~1 M       | tester en quelques minutes                     |
| `petit` | ~7 M       | défaut : une nuit donne déjà des phrases       |
| `moyen` | ~17 M      | plusieurs nuits                                |
| `grand` | ~29 M      | plusieurs jours                                |

### Ce qu'il faut savoir

- Cain apprend uniquement de tes livres : il écrira dans leur style, avec
  leurs personnages, mais il ne « comprend » pas comme un grand modèle
  entraîné sur des milliers de GPU. Plus il s'entraîne, mieux il écrit.
- Tout reste dans `cerveau/` (jetons, livres découpés, cerveau) : ce dossier
  et `livres/` ne sont jamais envoyés sur GitHub.

### PDF scannés : `make ocr`

`make ocr-estimer` compte les PDF scannés ; `make ocr` les passe à la
reconnaissance de texte (texte rangé dans `livres/.texte/`, originaux non
modifiés, reprise possible).

```bash
sudo pacman -S --needed tesseract tesseract-data-fra tesseract-data-eng ghostscript python-pipx
pipx install ocrmypdf
```

### Les anciennes versions

- `ia_xor.c` : réseau de neurones qui apprend la porte XOR
- `ia_conv.c` + `cain_train.c` : chatbot à mots-clés (`make anciens`)
- `ancien/` : la version qui utilisait un modèle pré-entraîné (abandonnée)
