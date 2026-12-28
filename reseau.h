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

// Réseau avec des yeux : les nb_carreaux premières positions de chaque séquence
// reçoivent des carreaux d'image (taille_carreau pixels, valeurs 0..1) au lieu de
// jetons. Les images sont données par reseau_images avant chaque appel
// (B * nb * taille_carreau flottants, nb <= nb_carreaux : une ligne étroite
// prend moins de carreaux), NULL pour lire du texte seul.
Reseau *reseau_creer_yeux(Config cfg, int taille_carreau, int nb_carreaux, uint64_t graine);
void    reseau_images(Reseau *r, const float *images, int nb_carreaux_par_image);
int     reseau_nb_carreaux(const Reseau *r);
int     reseau_taille_carreau(const Reseau *r);

// Alignement (CTC) : en plus de la suite du texte, chaque carreau apprend à dire
// quel caractère il voit (jeton 0 = rien). cibles : B * max caractères, longueurs : B.
// poids 0 ou cibles NULL : désactivé. La perte d'apprentissage inclut poids * CTC.
void    reseau_ctc(Reseau *r, const uint16_t *cibles, const int *longueurs, int max, float poids);
float   reseau_perte_ctc(const Reseau *r);                   // CTC moyenne par caractère (dernier lot)
const float *reseau_probs_position(const Reseau *r, int t);  // probabilités à la position t (dernier passage, B = 1)

// Lecture rapide d'une seule séquence : reseau_lire_debut lit les n premiers jetons
// (et l'image donnée par reseau_images) et renvoie les probabilités du suivant ;
// reseau_lire_suivant ajoute un jeton en réutilisant les calculs précédents.
const float *reseau_lire_debut(Reseau *r, const uint16_t *jetons, int n);
const float *reseau_lire_suivant(Reseau *r, uint16_t jeton);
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
