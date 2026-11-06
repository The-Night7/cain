// =========================================================
//  Jetons de Cain : découper le texte en morceaux (BPE)
// ---------------------------------------------------------
//  Un réseau de neurones ne lit pas des lettres mais des
//  "jetons" : des morceaux de mots fréquents ("le", "ment",
//  " Harry"...). Cain apprend lui-même ses jetons sur tes livres
//  avec l'algorithme BPE (Byte Pair Encoding) : on part des 256
//  octets possibles, puis on fusionne encore et encore la paire
//  de jetons voisins la plus fréquente.
// =========================================================
#ifndef JETONS_H
#define JETONS_H

#include <stddef.h>
#include <stdint.h>

typedef struct Jetons Jetons;

// Apprend `taille_vocab` jetons (>= 256) sur le texte
Jetons     *jetons_apprendre(const char *texte, size_t longueur, int taille_vocab);
int         jetons_sauver(const Jetons *j, const char *chemin);
Jetons     *jetons_charger(const char *chemin);
void        jetons_liberer(Jetons *j);

int         jetons_taille(const Jetons *j);

// Découpe un texte en jetons. Renvoie leur nombre ; *sortie est à libérer.
size_t      jetons_encoder(Jetons *j, const char *texte, size_t longueur, uint16_t **sortie);

// Texte d'un jeton (pas forcément terminé par '\0' : utiliser *longueur)
const char *jetons_texte(const Jetons *j, int jeton, int *longueur);

#endif
