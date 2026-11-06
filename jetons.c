// =========================================================
//  Jetons de Cain : BPE (Byte Pair Encoding). Voir jetons.h.
// =========================================================

#include "jetons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOT_MAX 48          // un "mot" (avant découpage en jetons) fait au plus 48 octets
#define MAGIE   "CAINJET1"

struct Jetons {
    int        nb_fusions;
    int32_t   *fusions;      // paires (a, b) : la fusion k crée le jeton 256 + k
    char     **octets;       // texte de chaque jeton
    int       *longueurs;
    // table "paire -> rang de la fusion", pour découper vite
    uint32_t  *rang_cles;
    int32_t   *rang_valeurs;
    int        rang_taille;
    // cache "mot -> jetons" (les mêmes mots reviennent sans arrêt)
    struct EntreeCache *cache;
    size_t     cache_taille, cache_nb;
};

typedef struct EntreeCache {
    char     *mot;           // NULL = case vide
    int       longueur;
    uint16_t *jetons;
    int       nb;
} EntreeCache;

static void *alloc_ok(void *p) {
    if (p == NULL) {
        fprintf(stderr, "Cain : (erreur critique) plus de mémoire disponible.\n");
        exit(1);
    }
    return p;
}

static uint64_t empreinte(const char *s, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

// ---------------------------------------------------------
// Pré-découpage : le texte est d'abord coupé en "mots"
// (lettres avec leur espace de devant, chiffres, ponctuation, sauts de ligne).
// Les jetons ne débordent jamais d'un mot.
// ---------------------------------------------------------
static int classe(unsigned char c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80) return 1;   // lettre (accents compris)
    if (c >= '0' && c <= '9') return 2;
    return 0;
}

// Renvoie la fin du mot qui commence à `pos`
static size_t fin_du_mot(const unsigned char *t, size_t n, size_t pos) {
    size_t i = pos;
    if (t[i] == ' ' && i + 1 < n && classe(t[i + 1]) != 0) i++;   // l'espace colle au mot qui suit
    int k = classe(t[i]);
    if (k == 0) return i + 1;                                     // ponctuation, saut de ligne : seul
    size_t debut = i;
    while (i < n && classe(t[i]) == k && i - pos < MOT_MAX) {
        if (k == 2 && i - debut >= 3) break;                      // nombres : 3 chiffres max par mot
        i++;
    }
    // ne pas couper au milieu d'un caractère UTF-8
    while (i > debut + 1 && i < n && (t[i] & 0xC0) == 0x80) i--;
    return i;
}

// ---------------------------------------------------------
// Table des mots (pour l'apprentissage)
// ---------------------------------------------------------
typedef struct {
    char     *mot;
    int       longueur;
    uint64_t  nb;           // nombre d'apparitions
    int32_t  *symboles;     // découpage actuel en jetons
    int       nb_symboles;
} Mot;

typedef struct {
    Mot    *mots;
    size_t  nb, taille;     // table de hachage à adressage ouvert
} TableMots;

static void table_ajouter(TableMots *t, const char *mot, int longueur) {
    if (t->nb * 2 >= t->taille) {
        size_t ancienne = t->taille;
        Mot *anciens = t->mots;
        t->taille = ancienne ? ancienne * 2 : 1 << 16;
        t->mots = alloc_ok(calloc(t->taille, sizeof(Mot)));
        for (size_t i = 0; i < ancienne; i++) {
            if (anciens[i].mot == NULL) continue;
            size_t h = empreinte(anciens[i].mot, anciens[i].longueur) & (t->taille - 1);
            while (t->mots[h].mot != NULL) h = (h + 1) & (t->taille - 1);
            t->mots[h] = anciens[i];
        }
        free(anciens);
    }
    size_t h = empreinte(mot, longueur) & (t->taille - 1);
    while (t->mots[h].mot != NULL) {
        if (t->mots[h].longueur == longueur && memcmp(t->mots[h].mot, mot, longueur) == 0) {
            t->mots[h].nb++;
            return;
        }
        h = (h + 1) & (t->taille - 1);
    }
    t->mots[h].mot = alloc_ok(malloc(longueur));
    memcpy(t->mots[h].mot, mot, longueur);
    t->mots[h].longueur = longueur;
    t->mots[h].nb = 1;
    t->nb++;
}

// ---------------------------------------------------------
// Table "paire -> rang"
// ---------------------------------------------------------
static void construire_rangs(Jetons *j) {
    j->rang_taille = 1;
    while (j->rang_taille < j->nb_fusions * 4 + 16) j->rang_taille <<= 1;
    j->rang_cles = alloc_ok(malloc(j->rang_taille * sizeof(uint32_t)));
    j->rang_valeurs = alloc_ok(malloc(j->rang_taille * sizeof(int32_t)));
    for (int i = 0; i < j->rang_taille; i++) j->rang_cles[i] = 0xFFFFFFFFu;
    for (int k = 0; k < j->nb_fusions; k++) {
        uint32_t cle = ((uint32_t)j->fusions[2 * k] << 16) | (uint32_t)j->fusions[2 * k + 1];
        uint32_t h = (cle * 2654435761u) & (uint32_t)(j->rang_taille - 1);
        while (j->rang_cles[h] != 0xFFFFFFFFu) h = (h + 1) & (uint32_t)(j->rang_taille - 1);
        j->rang_cles[h] = cle;
        j->rang_valeurs[h] = k;
    }
}

static int rang_de(const Jetons *j, int a, int b) {
    uint32_t cle = ((uint32_t)a << 16) | (uint32_t)b;
    uint32_t h = (cle * 2654435761u) & (uint32_t)(j->rang_taille - 1);
    while (j->rang_cles[h] != 0xFFFFFFFFu) {
        if (j->rang_cles[h] == cle) return j->rang_valeurs[h];
        h = (h + 1) & (uint32_t)(j->rang_taille - 1);
    }
    return -1;
}

// Calcule le texte de chaque jeton à partir des fusions
static void construire_octets(Jetons *j) {
    int v = 256 + j->nb_fusions;
    j->octets = alloc_ok(malloc(v * sizeof(char *)));
    j->longueurs = alloc_ok(malloc(v * sizeof(int)));
    for (int i = 0; i < 256; i++) {
        j->octets[i] = alloc_ok(malloc(1));
        j->octets[i][0] = (char)i;
        j->longueurs[i] = 1;
    }
    for (int k = 0; k < j->nb_fusions; k++) {
        int a = j->fusions[2 * k], b = j->fusions[2 * k + 1], id = 256 + k;
        j->longueurs[id] = j->longueurs[a] + j->longueurs[b];
        j->octets[id] = alloc_ok(malloc(j->longueurs[id]));
        memcpy(j->octets[id], j->octets[a], j->longueurs[a]);
        memcpy(j->octets[id] + j->longueurs[a], j->octets[b], j->longueurs[b]);
    }
}

// ---------------------------------------------------------
// Apprentissage
// ---------------------------------------------------------
Jetons *jetons_apprendre(const char *texte, size_t longueur, int taille_vocab) {
    if (taille_vocab < 256) taille_vocab = 256;
    if (taille_vocab > 65535) taille_vocab = 65535;
    const unsigned char *t = (const unsigned char *)texte;

    // 1. compter les mots
    TableMots table = {0};
    for (size_t pos = 0; pos < longueur;) {
        size_t fin = fin_du_mot(t, longueur, pos);
        table_ajouter(&table, texte + pos, (int)(fin - pos));
        pos = fin;
    }
    // on garde la liste compacte des mots
    Mot *mots = alloc_ok(malloc(table.nb * sizeof(Mot)));
    size_t nb_mots = 0;
    for (size_t i = 0; i < table.taille; i++) {
        if (table.mots[i].mot == NULL) continue;
        Mot m = table.mots[i];
        m.symboles = alloc_ok(malloc(m.longueur * sizeof(int32_t)));
        for (int c = 0; c < m.longueur; c++) m.symboles[c] = (unsigned char)m.mot[c];
        m.nb_symboles = m.longueur;
        mots[nb_mots++] = m;
    }
    free(table.mots);
    printf("  %zu mots différents trouvés.\n", nb_mots);

    // 2. fusionner la paire la plus fréquente, encore et encore
    Jetons *j = alloc_ok(calloc(1, sizeof(Jetons)));
    int nb_fusions_max = taille_vocab - 256;
    j->fusions = alloc_ok(malloc(2 * (size_t)nb_fusions_max * sizeof(int32_t)));
    uint64_t *compte = alloc_ok(calloc((size_t)taille_vocab * taille_vocab, sizeof(uint64_t)));
    // cases du tableau utilisées à cette étape (on ne remet à zéro que celles-là)
    size_t total_symboles = 0;
    for (size_t i = 0; i < nb_mots; i++) total_symboles += mots[i].nb_symboles;
    size_t *touchees = alloc_ok(malloc((total_symboles + 1) * sizeof(size_t)));
    size_t nb_touchees = 0;

    for (int k = 0; k < nb_fusions_max; k++) {
        int v = 256 + k;   // jetons existants
        for (size_t i = 0; i < nb_touchees; i++) compte[touchees[i]] = 0;
        nb_touchees = 0;
        uint64_t meilleur = 0;
        int ma = -1, mb = -1;
        for (size_t i = 0; i < nb_mots; i++) {
            Mot *m = &mots[i];
            for (int s = 0; s + 1 < m->nb_symboles; s++) {
                size_t indice = (size_t)m->symboles[s] * taille_vocab + m->symboles[s + 1];
                uint64_t *c = &compte[indice];
                if (*c == 0) touchees[nb_touchees++] = indice;
                *c += m->nb;
                if (*c > meilleur) {
                    meilleur = *c;
                    ma = m->symboles[s];
                    mb = m->symboles[s + 1];
                }
            }
        }
        if (meilleur < 2) break;   // plus rien d'intéressant à fusionner
        j->fusions[2 * k] = ma;
        j->fusions[2 * k + 1] = mb;
        j->nb_fusions = k + 1;
        for (size_t i = 0; i < nb_mots; i++) {
            Mot *m = &mots[i];
            int w = 0;
            for (int s = 0; s < m->nb_symboles; s++) {
                if (s + 1 < m->nb_symboles && m->symboles[s] == ma && m->symboles[s + 1] == mb) {
                    m->symboles[w++] = v;
                    s++;
                } else {
                    m->symboles[w++] = m->symboles[s];
                }
            }
            m->nb_symboles = w;
        }
        if ((k + 1) % 256 == 0 || k + 1 == nb_fusions_max) {
            printf("\r  %d / %d jetons appris", 256 + k + 1, taille_vocab);
            fflush(stdout);
        }
    }
    printf("\n");
    free(compte);
    free(touchees);
    for (size_t i = 0; i < nb_mots; i++) {
        free(mots[i].mot);
        free(mots[i].symboles);
    }
    free(mots);

    construire_octets(j);
    construire_rangs(j);
    return j;
}

// ---------------------------------------------------------
// Sauvegarde / chargement
// ---------------------------------------------------------
int jetons_sauver(const Jetons *j, const char *chemin) {
    FILE *f = fopen(chemin, "wb");
    if (f == NULL) return -1;
    int32_t n = j->nb_fusions;
    int ok = fwrite(MAGIE, 1, 8, f) == 8 && fwrite(&n, sizeof(n), 1, f) == 1 &&
             fwrite(j->fusions, sizeof(int32_t), 2 * (size_t)n, f) == 2 * (size_t)n;
    return (fclose(f) == 0 && ok) ? 0 : -1;
}

Jetons *jetons_charger(const char *chemin) {
    FILE *f = fopen(chemin, "rb");
    if (f == NULL) return NULL;
    char magie[8];
    int32_t n = 0;
    if (fread(magie, 1, 8, f) != 8 || memcmp(magie, MAGIE, 8) != 0 || fread(&n, sizeof(n), 1, f) != 1 ||
        n < 0 || n > 65535 - 256) {
        fclose(f);
        return NULL;
    }
    Jetons *j = alloc_ok(calloc(1, sizeof(Jetons)));
    j->nb_fusions = n;
    j->fusions = alloc_ok(malloc(2 * (size_t)n * sizeof(int32_t) + 1));
    if (fread(j->fusions, sizeof(int32_t), 2 * (size_t)n, f) != 2 * (size_t)n) {
        fclose(f);
        free(j->fusions);
        free(j);
        return NULL;
    }
    fclose(f);
    for (int k = 0; k < n; k++) {   // fichier abîmé ?
        if (j->fusions[2 * k] < 0 || j->fusions[2 * k] >= 256 + k ||
            j->fusions[2 * k + 1] < 0 || j->fusions[2 * k + 1] >= 256 + k) {
            free(j->fusions);
            free(j);
            return NULL;
        }
    }
    construire_octets(j);
    construire_rangs(j);
    return j;
}

void jetons_liberer(Jetons *j) {
    if (j == NULL) return;
    for (int i = 0; i < 256 + j->nb_fusions; i++) free(j->octets[i]);
    for (size_t i = 0; i < j->cache_taille; i++) {
        free(j->cache[i].mot);
        free(j->cache[i].jetons);
    }
    free(j->cache);
    free(j->octets);
    free(j->longueurs);
    free(j->fusions);
    free(j->rang_cles);
    free(j->rang_valeurs);
    free(j);
}

int jetons_taille(const Jetons *j) { return 256 + j->nb_fusions; }

const char *jetons_texte(const Jetons *j, int jeton, int *longueur) {
    if (jeton < 0 || jeton >= 256 + j->nb_fusions) {
        *longueur = 0;
        return "";
    }
    *longueur = j->longueurs[jeton];
    return j->octets[jeton];
}

// ---------------------------------------------------------
// Découpage d'un texte
// ---------------------------------------------------------

// Découpe un mot en jetons (on applique les fusions dans l'ordre où elles ont été apprises)
static int encoder_mot(const Jetons *j, const char *mot, int longueur, uint16_t *sortie) {
    int32_t sym[MOT_MAX + 2];
    int n = longueur;
    for (int i = 0; i < n; i++) sym[i] = (unsigned char)mot[i];
    while (n >= 2) {
        int meilleur_rang = -1, position = -1;
        for (int i = 0; i + 1 < n; i++) {
            int r = rang_de(j, sym[i], sym[i + 1]);
            if (r >= 0 && (meilleur_rang < 0 || r < meilleur_rang)) {
                meilleur_rang = r;
                position = i;
            }
        }
        if (position < 0) break;
        sym[position] = 256 + meilleur_rang;
        memmove(&sym[position + 1], &sym[position + 2], (n - position - 2) * sizeof(int32_t));
        n--;
    }
    for (int i = 0; i < n; i++) sortie[i] = (uint16_t)sym[i];
    return n;
}

static EntreeCache *cache_chercher(Jetons *j, const char *mot, int longueur) {
    if (j->cache_nb * 2 >= j->cache_taille) {
        size_t ancienne = j->cache_taille;
        EntreeCache *anciens = j->cache;
        j->cache_taille = ancienne ? ancienne * 2 : 1 << 16;
        j->cache = alloc_ok(calloc(j->cache_taille, sizeof(EntreeCache)));
        for (size_t i = 0; i < ancienne; i++) {
            if (anciens[i].mot == NULL) continue;
            size_t h = empreinte(anciens[i].mot, anciens[i].longueur) & (j->cache_taille - 1);
            while (j->cache[h].mot != NULL) h = (h + 1) & (j->cache_taille - 1);
            j->cache[h] = anciens[i];
        }
        free(anciens);
    }
    size_t h = empreinte(mot, longueur) & (j->cache_taille - 1);
    while (j->cache[h].mot != NULL) {
        if (j->cache[h].longueur == longueur && memcmp(j->cache[h].mot, mot, longueur) == 0) return &j->cache[h];
        h = (h + 1) & (j->cache_taille - 1);
    }
    EntreeCache *e = &j->cache[h];
    e->mot = alloc_ok(malloc(longueur));
    memcpy(e->mot, mot, longueur);
    e->longueur = longueur;
    uint16_t tmp[MOT_MAX + 2];
    e->nb = encoder_mot(j, mot, longueur, tmp);
    e->jetons = alloc_ok(malloc(e->nb * sizeof(uint16_t)));
    memcpy(e->jetons, tmp, e->nb * sizeof(uint16_t));
    j->cache_nb++;
    return e;
}

size_t jetons_encoder(Jetons *j, const char *texte, size_t longueur, uint16_t **sortie) {
    const unsigned char *t = (const unsigned char *)texte;
    size_t cap = longueur / 3 + 16, n = 0;
    uint16_t *res = alloc_ok(malloc(cap * sizeof(uint16_t)));
    for (size_t pos = 0; pos < longueur;) {
        size_t fin = fin_du_mot(t, longueur, pos);
        EntreeCache *e = cache_chercher(j, texte + pos, (int)(fin - pos));
        if (n + e->nb > cap) {
            cap = cap * 2 + e->nb;
            res = alloc_ok(realloc(res, cap * sizeof(uint16_t)));
        }
        memcpy(res + n, e->jetons, e->nb * sizeof(uint16_t));
        n += e->nb;
        pos = fin;
    }
    *sortie = res;
    return n;
}
