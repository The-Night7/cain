# cain
une intelligenge artificielle hopefully

## Cain v5 : un vrai modèle de langage, en local

Cain fait maintenant tourner un vrai modèle de langage open source
(Qwen 3.5 9B) entièrement sur ton PC, sans aucune API, grâce à
[llama.cpp](https://github.com/ggml-org/llama.cpp). Le programme `cain.c`
est en C et garde la personnalité de Cain, plus une mémoire à long terme
(`memoire.txt`).

### Installation (Linux)

Il faut `git`, `cmake`, `gcc`/`g++`, `make` et `curl` (Arch Linux) :

```bash
sudo pacman -S --needed git cmake base-devel curl
```

Puis, dans le dossier du projet :

```bash
make          # télécharge et compile llama.cpp (quelques minutes), puis Cain
make modele   # télécharge le cerveau de Cain (Qwen 3.5 9B, ~5,7 Go)
./cain
```

### Utilisation

```
Vous : salut, tu es qui ?
Cain : ...
```

| Commande            | Effet                                              |
|---------------------|----------------------------------------------------|
| `/retiens <texte>`  | Cain le mémorise pour toujours (`memoire.txt`)     |
| `/souvenirs`        | affiche ce qu'il a retenu                          |
| `/oublie`           | efface la mémoire à long terme                     |
| `/nouveau`          | nouvelle conversation                              |
| `/quitter`          | au revoir                                          |
| `/livres`           | liste les livres que Cain a lus                    |
| `/extraits`         | montre les passages lus pour la dernière réponse   |
| `/web <question>`   | cherche sur Wikipédia (fr, puis en) et répond      |
| `/reflexion`        | réfléchit avant de répondre (plus lent, plus juste)|
| `Ctrl+C`            | interrompt Cain pendant qu'il parle                |

Options : `./cain -m fichier.gguf -l dossier_livres -c 8192 -t 8 --temp 0.7`

### Lui faire lire tes livres

Mets tes livres dans le dossier `livres/`, rangés en sous-dossiers si tu veux (formats `.txt`, `.md`, `.pdf`,
`.epub`) et relance `./cain`. Le nom du fichier sert de titre :
`Percy_Jackson/Le_Voleur_de_foudre.epub` devient « Percy Jackson / Le Voleur de foudre ».

Cain ne « réapprend » pas le livre (ce serait des jours de calcul) : il le
découpe en passages, et à chaque question il retrouve les plus pertinents
(algorithme BM25, celui des moteurs de recherche) et les lit avant de
répondre. Il indique quels livres il a consultés ; `/extraits` montre les
passages exacts.

- Les PDF ont besoin de `pdftotext` (`sudo pacman -S poppler`), les epub de
  `unzip`. Le texte converti est gardé dans `livres/.texte/`.
- Les PDF scannés (images sans texte) : lance `make ocr` (il faut
  `ocrmypdf`, voir plus bas). Le script repère les PDF sans texte, les passe à
  la reconnaissance de texte et range le résultat dans `livres/.texte/`. Les PDF
  d'origine ne sont pas modifiés ; on peut l'interrompre et le relancer.

  ```bash
  sudo pacman -S --needed tesseract tesseract-data-fra tesseract-data-eng ghostscript python-pipx
  pipx install ocrmypdf
  ```
- Le dossier `livres/` n'est jamais envoyé sur GitHub (`.gitignore`).

### Performances avec 16 Go de RAM, sans carte graphique

- **Qwen 3.5 9B** (`make modele`, fichier `modeles/qwen3.5-9b.gguf`) : le
  meilleur choix. Environ 7 Go de RAM.
- **Qwen 3.5 4B** (`make modele-leger`) : deux fois plus rapide, moins malin.
- **Qwen 2.5 7B** (`make modele-ancien`) : l'ancien cerveau.

Cain prend automatiquement le premier modèle présent dans cet ordre :
`qwen3.5-9b`, `cain` (ancien), `qwen3.5-4b`. N'importe quel autre modèle
`.gguf` marche aussi avec `-m`.

`/reflexion` (modèles Qwen 3 et 3.5) : Cain écrit d'abord son raisonnement (en
gris), puis sa réponse. Bien meilleur pour les maths et la logique, mais
beaucoup plus long sur un processeur.

### Internet : `/web`

`/web ta question` cherche sur Wikipédia (en français, puis en anglais si rien
n'est trouvé) via son interface publique, sans clé ni compte, avec `curl`. Cain
lit les articles, en retient les passages utiles et cite l'adresse de l'article.
Rien ne part sur internet tant que tu n'utilises pas `/web`.

### Les anciennes versions

- `ia_xor.c` : réseau de neurones qui apprend la porte XOR
- `ia_conv.c` + `cain_train.c` : chatbot à mots-clés

`make anciens` pour les compiler.
