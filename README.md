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
| `Ctrl+C`            | interrompt Cain pendant qu'il parle                |

Options : `./cain -m fichier.gguf -c 4096 -t 8 --temp 0.7`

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
