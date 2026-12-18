// =========================================================
//  Le cerveau de Cain : un réseau de neurones de type GPT
// ---------------------------------------------------------
//  Même famille que les grands modèles de langage (un
//  "transformer"), en petit, écrit entièrement en C :
//
//   jetons -> plongement (chaque jeton devient un vecteur)
//          -> N couches de :  attention   (chaque mot regarde
//                                          les mots d'avant)
//                             perceptron  (le "réseau XOR",
//                                          en beaucoup plus gros)
//          -> prédiction du jeton suivant
//
//  Il apprend par rétropropagation, exactement comme ton réseau
//  XOR : on compare sa prédiction au vrai jeton suivant, et on
//  corrige tous les poids un tout petit peu.
// =========================================================
#ifndef RESEAU_H
#define RESEAU_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int vocab;      // nombre de jetons différents
    int contexte;   // nombre maximal de jetons lus d'un coup
    int couches;    // nombre de couches
    int tetes;      // têtes d'attention par couche
    int largeur;    // taille des vecteurs (doit être divisible par tetes)
} Config;

typedef struct Reseau Reseau;

Reseau *reseau_creer(Config cfg, uint64_t graine);      // poids aléatoires
Reseau *reseau_charger(const char *chemin);              // NULL si absent ou abîmé
int     reseau_sauver(const Reseau *r, const char *chemin);
void    reseau_liberer(Reseau *r);

Config  reseau_config(const Reseau *r);
size_t  reseau_nb_parametres(const Reseau *r);
long    reseau_etape(const Reseau *r);                   // nombre d'étapes d'apprentissage déjà faites

// Une étape d'apprentissage sur un lot de B séquences de T jetons.
// entrees[B*T], cibles[B*T] (= les jetons suivants). UINT16_MAX masque une cible.
// Renvoie la perte moyenne sur les cibles non masquées (vocab < 65536).
float   reseau_apprendre(Reseau *r, const uint16_t *entrees, const uint16_t *cibles, int B, int T,
                         float taux, float decroissance);

// Perte moyenne sans apprendre (pour mesurer les progrès)
float   reseau_evaluer(Reseau *r, const uint16_t *entrees, const uint16_t *cibles, int B, int T);

// Probabilités du jeton suivant après la séquence `jetons` (n <= contexte).
// Renvoie un tableau interne de `vocab` probabilités.
const float *reseau_predire(Reseau *r, const uint16_t *jetons, int n);

// Pour vérifier les calculs : perte et gradients d'un lot (le gradient du
// paramètre i est renvoyé par reseau_gradient(r, i) après l'appel)
float   reseau_perte_et_gradients(Reseau *r, const uint16_t *entrees, const uint16_t *cibles, int B, int T);
float  *reseau_parametres(Reseau *r);
float   reseau_gradient(const Reseau *r, size_t i);

#endif
