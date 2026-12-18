#include "conversation.h"
#include "calcul.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static char *decoder(Jetons *j, const uint16_t *tokens, size_t n) {
    char *s = malloc(n * 64 + 1);
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        int l; const char *t = jetons_texte(j, tokens[i], &l);
        memcpy(s + o, t, l); o += l;
    }
    s[o] = 0; return s;
}

int main(void) {
    Jetons *j = jetons_apprendre("bonjour", 7, 256);
    Historique h = {0};
    historique_ajouter(&h, j, "Elle s’appelle Lina.", "D’accord.");
    historique_ajouter(&h, j, "Elle a 16 ans.", "Je le note.");
    size_t n, retires;
    uint16_t *p = conversation_prompt(&h, j, "Quel âge a-t-elle ?", 512, 128, &n, &retires);
    assert(p && !retires && h.n == 2 && n <= 384);
    char *s = decoder(j, p, n);
    assert(!strcmp(s, "Utilisateur : Elle s’appelle Lina.\nCain : D’accord.\n\nUtilisateur : Elle a 16 ans.\nCain : Je le note.\n\nUtilisateur : Quel âge a-t-elle ?\nCain :"));
    free(s); free(p);
    // La question actuelle est conservée ; on retire un échange entier, sans couper les rôles.
    size_t limite = n - h.tours[0].n + 10;
    p = conversation_prompt(&h, j, "Quel âge a-t-elle ?", (int)limite, 10, &n, &retires);
    assert(p && retires == 1 && h.n == 1);
    s = decoder(j, p, n);
    assert(!strstr(s, "Lina") && strstr(s, "16 ans") && strstr(s, "Quel âge"));
    free(s); free(p);
    p = conversation_prompt(&h, j, "Question beaucoup trop longue", 12, 4, &n, &retires);
    assert(!p && h.n == 1); // Refuser une question ne détruit pas la mémoire.
    historique_vider(&h);
    assert(!h.n && !h.tours);
    p = conversation_prompt(&h, j, "Salut", 512, 128, &n, &retires);
    s = decoder(j, p, n);
    assert(!strcmp(s, "Utilisateur : Salut\nCain :"));
    free(s); free(p); jetons_liberer(j);
    char out[3072];
    assert(calculer("(12 + 3) * 4", out, sizeof(out)) && strstr(out, "Résultat : 60."));
    assert(calculer("-2 + 3 * 4", out, sizeof(out)) && strstr(out, "Résultat : 10."));
    assert(calculer("2 * -(3 + 4)", out, sizeof(out)) && strstr(out, "Résultat : -14."));
    assert(calculer("1e2 / 4", out, sizeof(out)) && strstr(out, "Résultat : 25."));
    assert(!calculer("1 / 0", out, sizeof(out)) && strstr(out, "zéro"));
    assert(!calculer("2 +", out, sizeof(out)));
    assert(!calculer("(2 + 3", out, sizeof(out)));
    assert(!calculer("2 + 3 texte", out, sizeof(out)));
    assert(!calculer("1e9999", out, sizeof(out)));
    char profond[201];
    memset(profond, '(', 100); memset(profond + 100, ')', 100); profond[200] = 0;
    assert(!calculer(profond, out, sizeof(out)));
    puts("Historique transmis, limite du contexte, remise à zéro et calculs : OK");
}
