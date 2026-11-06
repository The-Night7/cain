# cain
une intelligenge artificielle hopefully

## Cain v5 : un vrai modèle de langage, en local

Cain fait maintenant tourner un vrai modèle de langage open source
(Qwen2.5 7B Instruct) entièrement sur ton PC, sans internet, grâce à
[llama.cpp](https://github.com/ggml-org/llama.cpp). Le programme `cain.c`
est en C et garde la personnalité de Cain, plus une mémoire à long terme
(`memoire.txt`).

### Installation (Linux)

Il faut `git`, `cmake`, `gcc`/`g++`, `make` et `curl` :

```bash
sudo apt install git cmake build-essential curl
```

Puis, dans le dossier du projet :

```bash
make          # télécharge et compile llama.cpp (quelques minutes), puis Cain
make modele   # télécharge le cerveau de Cain (~4,7 Go)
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

- **7B** (`make modele`) : le meilleur choix, environ 3 à 8 mots par seconde
  selon le processeur. Utilise environ 6 Go de RAM.
- **3B** (`make modele-leger`, puis `./cain -m modeles/cain-leger.gguf`) :
  deux fois plus rapide, mais moins intelligent.

N'importe quel autre modèle au format `.gguf` marche aussi avec `-m`.

### Les anciennes versions

- `ia_xor.c` : réseau de neurones qui apprend la porte XOR
- `ia_conv.c` + `cain_train.c` : chatbot à mots-clés

`make anciens` pour les compiler.
