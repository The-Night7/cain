# Cain — ton réseau, avec accès Internet

`./cain` utilise **le réseau écrit en C dans ce projet**, entraîné de zéro.
Il n'appelle ni Ollama, ni Qwen, ni une API d'intelligence artificielle.
Python sert à rechercher et extraire des documents publics ; les mises à
jour des poids sont calculées dans `reseau.c`.

## Installation

```bash
make
make installer-web
./cain
```

Il faut un compilateur C avec OpenMP et Python 3. La recherche utilise DDGS,
sans clé API. La lecture PDF utilise `pdftotext` (paquet `poppler`). Les
cerveaux et les livres existants sont conservés.

## L'interface de discussion

Une page dans ton navigateur pour parler à Cain et lui apprendre ce qu'il doit
répondre. Tout tourne sur ton PC : le serveur n'écoute que sur `127.0.0.1`.
Il faut Node.js 20 ou plus.

```bash
make interface
./cain interface
```

Puis ouvre http://127.0.0.1:4747 (autre port : `./cain interface --port 4848`).

- **Discussion** : Cain écrit 1 à 4 propositions et affiche celle qu'il juge la
  meilleure. Sous chaque réponse : *Bonne réponse* la retient, *Corriger* te
  laisse écrire la bonne, *Autres propositions* te laisse en choisir une autre.
  Les conversations restent dans le navigateur. `/calcul (12 + 3) * 4` marche aussi.
- **Corrections** : tout ce que tu as retenu, dans `parole/apprises.tsv`, le
  fichier que l'entraînement de nuit apprend déjà (répété 50 fois).
  *Envoyer mes corrections* le réunit avec celui de GitHub, puis le commit et le pousse.
- **Apprendre** : `./cain apprendre-corrections --etapes 30`, sans attendre la
  nuit. Cain part de son cerveau le plus récent, révise tes corrections avec une
  moitié de `conversations.tsv`, et se contrôle sur l'autre moitié. Le résultat
  va dans `cerveau/cain-corrige.bin` (ignoré par Git) seulement si l'erreur sur tes
  corrections baisse et si le contrôle ne se dégrade pas de plus de 0,05.
  `cain.bin` ne change pas : la nuit reprend comme avant, et le nouveau `cain.bin`
  redevient le plus récent.
- **Web** : chercher un sujet ou lire une page, puis apprendre les textes
  collectés (voir plus bas).

L'interface et `apprendre-web` utilisent le cerveau de parole **le plus récent**
parmi `cain.bin`, `cain-corrige.bin` et `cain-web.bin`. Une correction apprise
tout de suite fait mieux prédire ta réponse, mais un petit réseau ne la redira
pas forcément mot pour mot, ni ne généralisera à une question différente : la
répétition de la nuit reste ce qui l'ancre le mieux.

## Lire et apprendre depuis Internet

Pour rechercher un sujet, lire des pages puis entraîner Cain sur les textes :

```bash
./cain apprendre-web "la photosynthèse" --pages 3 --etapes 20
```

Pour apprendre une page précise :

```bash
./cain apprendre-web https://www.python.org/doc/essays/blurb/ --pages 1 --etapes 20
```

Pour lire, stocker et explorer sans encore modifier ses poids :

```bash
./cain web chercher "la photosynthèse" --pages 3
./cain web lire https://www.python.org/doc/essays/blurb/
./cain web explorer https://www.python.org/doc/ --pages 5 --profondeur 1
./cain web sources
```

Puis entraîner sur les documents déjà enregistrés :

```bash
./cain entrainer-web --etapes 20
./cain
```

Depuis une conversation :

| Commande | Effet |
|----------|-------|
| `/web sujet` | Recherche et collecte des pages sur le sujet |
| `/lire URL` | Lit et stocke un document public |
| `/explorer URL` | Suit les liens du même site, dans les limites de collecte |
| `/sources` | Affiche les URL, dates de collecte et empreintes des textes |
| `/apprendre-web 20` | Entraîne ton réseau, puis charge le cerveau retenu |
| `/historique` | Affiche l'historique récent de la session |
| `/nouveau` | Efface cet historique |
| `/calcul (12 + 3) * 4` | Effectue un calcul numérique vérifiable |
| `/quitter` | Termine la conversation |

Les extraits affichés par la collecte viennent réellement des documents ;
ils ne constituent pas une réponse rédigée par le réseau. La recherche ne
se lance pas toute seule à partir d'une phrase ordinaire : utilise `/web`
ou les commandes ci-dessus. L'apprentissage modifie les poids ; lire et
stocker un texte n'est pas à lui seul un apprentissage.

## Ce qui est lu et conservé

Formats : HTML, texte, PDF textuels (100 premières pages au maximum), EPUB,
DOCX, JSON, XML et flux lisibles. Les PDF scannés nécessitent un OCR. Les
sites nécessitant JavaScript, un compte, un abonnement ou un CAPTCHA ne
sont pas toujours lisibles. Cain ne contourne pas ces restrictions.

La collecte respecte `robots.txt`, vérifie les adresses publiques, refuse
les réseaux locaux et suit les liens du même domaine. Elle est bornée à
20 documents par commande, une profondeur de 2 et 8 Mo par téléchargement.
Le texte nettoyé est limité à 180 000 octets par document. Les archives
EPUB/DOCX sont lues sans extraire de fichiers sur le disque, avec des
limites sur les tailles décompressées. Les menus sont écartés quand un
corps éditorial identifiable est disponible.

Le dossier `cerveau/web/` contient :

- `documents/` : les textes nettoyés ; les contenus identiques ne comptent qu'une fois ;
- `sources.json` : URL, date de collecte, format, empreinte SHA-256 et taille ;
- `index.txt` : les textes actifs utilisés pour entraîner le réseau.

Le corpus actif est limité à 1000 textes et 20 Mo. Il reste sur ton PC et
est ignoré par Git. Une page actualisée remplace sa référence dans l'index ;
les anciens fichiers de texte peuvent rester sur le disque. Les requêtes
partent vers les moteurs et les sites consultés, pas vers un modèle d'IA.

## Comment il apprend

Le vocabulaire existant est réutilisé : aucun appel à `preparer` n'est
nécessaire pour les pages web. L'apprentissage part de `cain-web.bin` s'il
existe, sinon de `dialogue.bin`, sinon de `cain.bin`, tous dans `cerveau/`.
Il entraîne la prédiction du jeton suivant avec un taux faible, sur les
textes collectés. Les lots ne traversent pas les frontières de documents.

À partir de trois textes, des documents entiers sont réservés à une mesure
séparée pour cette exécution. Si le corpus des livres existe, quatre
extraits servent au rappel : un pas sur quatre les réutilise et leur
perte est contrôlée avant/après. Une mise à jour est écartée si l'erreur
sur les textes d'entraînement augmente, si la mesure séparée se dégrade,
ou si le contrôle des livres se dégrade de plus de 0,05. Ce sont des
contrôles limités, pas une garantie de conservation de toutes ses capacités.

Les mises à jour retenues sont enregistrées dans `cerveau/cain-web.bin`,
chargé en priorité par `./cain`. `cain.bin` et `dialogue.bin` restent intacts
pendant l'apprentissage web. Une erreur ou une mise à jour rejetée laisse
la sauvegarde précédente intacte. L'entraînement de dialogue ultérieur
reprend le cerveau web lorsqu'il existe.

**Ce mécanisme ne lui donne pas la compréhension de tout Internet.** Une
baisse de perte signifie qu'il prédit mieux les textes mesurés ; elle ne
prouve pas qu'il saura répondre juste à une question nouvelle. Ce réseau
reste petit, et les pages peuvent contenir des erreurs, du bruit ou des
contradictions. Quelques étapes web ne suffisent pas à former un assistant
généraliste ni à garantir la mémorisation d'un fait précis.

## Livres et dialogues

```bash
./cain preparer
./cain entrainer --taille petit --heures 8
./cain entrainer --dialogues conversations.tsv --epoques 5 --heures 1
./cain continuer
```

`preparer` reconstruit le vocabulaire depuis `livres/` et archive les
cerveaux incompatibles, y compris celui du web : ne l'utilise pas pour
ajouter de simples pages. Les formats locaux txt, md, PDF et EPUB sont
acceptés. Les tailles disponibles sont `mini`, `petit`, `moyen` et `grand`.

Les fichiers TSV acceptent `question<TAB>réponse`, ou
`id<TAB>question<TAB>réponse` pour les tours contigus d'une conversation.
`conversations.tsv` contient 137 tours pédagogiques. L'entraînement de
dialogue conserve le meilleur état mesuré et limite le surapprentissage ;
ces exemples restent insuffisants pour un assistant généraliste.
L'historique du réseau C est limité au contexte et reste en RAM pendant la
session. `/candidats 1` à `4` règle le nombre de propositions comparées ;
ce classement ne vérifie pas les faits.

## Lire ton écriture (les yeux de Cain)

Cain apprend à lire tes copies manuscrites et à les écrire en LaTeX. Il n'appelle aucun modèle extérieur : c'est le même réseau C, avec en plus des « yeux » (`yeux.c`). Chaque ligne d'écriture est découpée en bandes verticales de toute la hauteur (16 pixels de large, une tous les 8 pixels). De petits filtres y repèrent les traits, puis chaque bande entre dans le réseau comme un jeton. Le réseau écrit ensuite le texte caractère par caractère. Pendant l'apprentissage, chaque bande apprend aussi à dire quelle lettre elle voit (alignement) : c'est ce qui oblige Cain à vraiment regarder l'image.

Il faut Python avec numpy, pillow, matplotlib et pymupdf :

```
sudo pacman -S --needed python-numpy python-pillow python-matplotlib python-pymupdf   # Arch
python3 -m pip install --user numpy pillow matplotlib pymupdf                       # ailleurs
```

```
./cain entrainer-ecriture --heures 8 --taille petit   # mini, petit ou moyen ; Ctrl+C arrête proprement
./cain lire copie.pdf                                  # lit chaque ligne et l'écrit en LaTeX
./cain lire --controle                                 # mesure sur tes 230 lignes de contrôle
```

- **D'où viennent les lignes d'entraînement.** `ecriture/synthese.py` les fabrique sans fin, avec un texte connu d'avance. Les textes viennent de tes fiches de cours (`ecriture/corpus/`) et d'une grammaire de phrases et de formules du programme. Ils sont écrits avec 25 polices manuscrites libres (`ecriture/polices/`, licence OFL), puis déformés : inclinaison, épaisseur, ligne de base qui ondule, papier à carreaux, bouts des lignes voisines. Pour en voir des exemples : `python3 ecriture/synthese.py --apercu 24`.
- **Comment on mesure.** 300 lignes tirées au hasard dans tes documents ont été transcrites à la main (`ecriture/controle.tsv`, 230 utilisables). Elles ne servent jamais à l'entraînement, seulement à mesurer : toutes les 15 minutes, puis à la fin, Cain affiche le pourcentage de caractères justes sur TON écriture, ainsi que l'« apport de l'image » (proche de 0 : il devine ; plus c'est grand, plus il lit).
- **Sur tes vraies copies.** `ecriture/decouper.py` découpe tes copies en lignes (`python3 ecriture/decouper.py ecriture/copies/*.pdf`). Ces lignes serviront à l'auto-apprentissage : Cain lit tes lignes non transcrites, garde ce dont il est sûr, et réapprend dessus. Tes copies et les lignes découpées restent hors de git.
- `cerveau/yeux.bin` contient les poids appris. L'entraînement reprend où il en était.

## Vérification

```bash
make test
```

Les tests vérifient les gradients, les questions masquées, les échanges
multiples, les limites de collecte, la déduplication et la provenance,
ainsi qu'une **vraie modification des poids du réseau C** à partir d'un
corpus web de test. Ils n'utilisent ni Internet ni modèle externe.

`make ocr-estimer` compte les PDF scannés ; `make ocr` lance l'OCR via
Tesseract, Ghostscript et OCRmyPDF. Les anciens programmes restent dans
`ancien/`, `ia_xor.c`, `ia_conv.c`, `cain_train.c` ; `make anciens` les compile.
Les fichiers de l'ancien assistant Ollama restent archivés dans le dépôt,
mais `./cain` ne les lance plus.
