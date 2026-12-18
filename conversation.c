#include "conversation.h"
#include <stdlib.h>
#include <string.h>

static void *allouer(void *p) {
    if (!p) { fprintf(stderr, "Cain : plus de mémoire disponible.\n"); exit(1); }
    return p;
}

static void retirer(Historique *h) {
    if (!h->n) return;
    free(h->tours[0].question); free(h->tours[0].reponse); free(h->tours[0].tokens);
    h->n--;
    memmove(h->tours, h->tours + 1, h->n * sizeof(*h->tours));
}

void historique_vider(Historique *h) {
    while (h->n) retirer(h);
    free(h->tours); h->tours = NULL;
}

void historique_afficher(const Historique *h, FILE *f) {
    if (!h->n) fprintf(f, "Historique vide.\n");
    for (size_t i = 0; i < h->n; i++)
        fprintf(f, "Vous : %s\nCain : %s\n\n", h->tours[i].question, h->tours[i].reponse);
}

static uint16_t *encoder_question(Jetons *j, const char *q, size_t *n) {
    size_t cap = strlen(q) + 32;
    char *s = allouer(malloc(cap));
    snprintf(s, cap, "Utilisateur : %s\nCain :", q);
    uint16_t *tokens;
    *n = jetons_encoder(j, s, strlen(s), &tokens);
    free(s);
    return tokens;
}

void historique_ajouter(Historique *h, Jetons *j, const char *q, const char *r) {
    // Borne aussi la mémoire lorsque le contexte du modèle est très grand.
    if (h->n == 64) retirer(h);
    h->tours = allouer(realloc(h->tours, (h->n + 1) * sizeof(*h->tours)));
    Tour *t = &h->tours[h->n++];
    t->question = allouer(strdup(q)); t->reponse = allouer(strdup(r));
    size_t nq, nr;
    uint16_t *question = encoder_question(j, q, &nq), *rep;
    size_t cap = strlen(r) + 4;
    char *texte = allouer(malloc(cap));
    snprintf(texte, cap, " %s\n\n", r);
    nr = jetons_encoder(j, texte, strlen(texte), &rep);
    free(texte);
    t->n = nq + nr;
    t->tokens = allouer(malloc(t->n * sizeof(*t->tokens)));
    memcpy(t->tokens, question, nq * sizeof(*question));
    memcpy(t->tokens + nq, rep, nr * sizeof(*rep));
    free(question); free(rep);
}

int conversation_reserve(int contexte) {
    int n = contexte / 3;
    return n > 128 ? 128 : (n < 1 ? 1 : n);
}

uint16_t *conversation_prompt(Historique *h, Jetons *j, const char *q,
                              int contexte, int reserve, size_t *n, size_t *retires) {
    *n = 0; *retires = 0;
    size_t nq;
    uint16_t *question = encoder_question(j, q, &nq);
    if (reserve < 1 || reserve >= contexte || nq > (size_t)(contexte - reserve)) {
        free(question); return NULL;
    }
    size_t total = nq;
    for (size_t i = 0; i < h->n; i++) total += h->tours[i].n;
    while (total > (size_t)(contexte - reserve) && h->n) {
        total -= h->tours[0].n;
        retirer(h); (*retires)++;
    }
    uint16_t *tokens = allouer(malloc(total * sizeof(*tokens)));
    size_t o = 0;
    for (size_t i = 0; i < h->n; i++) {
        memcpy(tokens + o, h->tours[i].tokens, h->tours[i].n * sizeof(*tokens));
        o += h->tours[i].n;
    }
    memcpy(tokens + o, question, nq * sizeof(*tokens));
    free(question); *n = total;
    return tokens;
}
