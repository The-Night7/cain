#ifndef CONVERSATION_H
#define CONVERSATION_H

#include "jetons.h"
#include <stdbool.h>
#include <stdio.h>

typedef struct {
    char *question, *reponse;
    uint16_t *tokens;
    size_t n;
} Tour;

typedef struct {
    Tour *tours;
    size_t n;
} Historique;

void historique_vider(Historique *h);
void historique_afficher(const Historique *h, FILE *f);
void historique_ajouter(Historique *h, Jetons *j, const char *question, const char *reponse);
// Même assemblage pour apprendre et répondre. Retire des tours entiers si nécessaire.
// NULL : la question seule ne tient pas dans le budget. La réponse reste réservée.
uint16_t *conversation_prompt(Historique *h, Jetons *j, const char *question,
                              int contexte, int reserve, size_t *n, size_t *retires);
int conversation_reserve(int contexte);

#endif
