#ifndef CORRECTIONS_H
#define CORRECTIONS_H

// Le cerveau de parole le plus récent parmi cain.bin, cain-corrige.bin et cain-web.bin
// (date de modification). NULL si aucun n'existe.
const char *cerveau_le_plus_recent(void);

// Court apprentissage sur parole/apprises.tsv (tes corrections), à partir du cerveau
// le plus récent. Le résultat va dans cerveau/cain-corrige.bin, seulement si l'erreur
// sur les corrections baisse et si le contrôle (conversations.tsv) ne se dégrade pas.
int apprendre_corrections(int etapes);

#endif
