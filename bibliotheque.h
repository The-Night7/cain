// =========================================================
//  Bibliothèque de Cain : il "lit" vos livres
// ---------------------------------------------------------
//  Les livres du dossier (txt, md, pdf, epub) sont découpés en
//  passages. Pour chaque question, on retrouve les passages les
//  plus pertinents (algorithme BM25, celui des moteurs de
//  recherche classiques) et Cain les lit avant de répondre.
// =========================================================
#ifndef BIBLIOTHEQUE_H
#define BIBLIOTHEQUE_H

typedef struct Bibliotheque Bibliotheque;

// Charge tous les livres du dossier (renvoie une bibliothèque vide s'il n'existe pas)
Bibliotheque *biblio_charger(const char *dossier);
void          biblio_liberer(Bibliotheque *b);

int           biblio_nb_livres(const Bibliotheque *b);
int           biblio_nb_passages(const Bibliotheque *b);
const char   *biblio_titre(const Bibliotheque *b, int livre);
int           biblio_passages_du_livre(const Bibliotheque *b, int livre);

// Nombre de mots "utiles" d'une question (hors mots vides comme "le", "est"...)
int           biblio_mots_utiles(const char *texte);

// Cherche les passages les plus pertinents pour la question.
// Remplit `resultats` (indices de passages) et renvoie leur nombre (0 si rien de pertinent).
int           biblio_chercher(const Bibliotheque *b, const char *question, int max, int *resultats);

const char   *biblio_passage(const Bibliotheque *b, int passage);
int           biblio_livre_du_passage(const Bibliotheque *b, int passage);

#endif
