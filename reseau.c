// =========================================================
//  Le cerveau de Cain : réseau GPT en C. Voir reseau.h.
//  Chaque calcul a sa fonction "avant" (forward : on calcule la
//  prédiction) et sa fonction "arrière" (backward : on calcule
//  comment chaque poids doit bouger pour réduire l'erreur).
// =========================================================

#include "reseau.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAGIE "CAINRES1"
#define MAGIE_YEUX "CAINRES2"   // réseau avec des yeux (carreaux d'image en tête de séquence)
#define MAGIE_FILTRES "CAINRES3" // yeux avec filtres (convolutions) avant chaque carreau
#define NB_TENSEURS 22
#define F1 16                    // filtres de la 1re couche (traits)
#define F2 32                    // filtres de la 2e couche (formes)

struct Reseau {
    Config cfg;
    size_t tailles[NB_TENSEURS];
    size_t nb_parametres;
    float *parametres, *gradients, *m, *v;     // poids, gradients, mémoires d'Adam
    float *t[NB_TENSEURS];                     // poids, par tenseur
    float *g[NB_TENSEURS];                     // gradients, par tenseur
    long   etape;
    // activations (valeurs intermédiaires) et leurs gradients
    size_t cap_bt, cap_att;
    float *act, *dact;
    size_t taille_act;
    float *probs_suivant;                      // résultat de reseau_predire
    // les yeux : une image découpée en nb_carreaux carreaux de taille_carreau pixels.
    // Chaque carreau devient un vecteur (comme un jeton) et occupe les premières positions.
    int taille_carreau, nb_carreaux;
    int filtres, fh, fl;                       // filtres : 1 = convolutions avant la couche linéaire ; fh x fl = forme du carreau
    int entree;                                // taille du vecteur qui entre dans CARW (pixels ou traits détectés)
    float *traits;                             // B * carreaux_lot * entree (sortie des filtres, gardée pour l'arrière)
    size_t traits_cap, dtraits_cap;
    float *dtraits;                            // gradient des traits des carreaux (B*P*D)
    const float *images;                       // B * carreaux_lot * taille_carreau, ou NULL
    int carreaux_lot;                          // carreaux par image dans le lot courant (<= nb_carreaux)
    // alignement (CTC) : chaque carreau dit aussi quel caractère il voit (ou « rien »)
    const uint16_t *ctc_cibles;                // B * ctc_max caractères attendus
    const int *ctc_long;                       // B longueurs
    int ctc_max;
    float ctc_poids, perte_ctc;
    float *ctc_d;                              // gradient des scores des carreaux (B*T*V)
    size_t ctc_cap;
    const float *dernieres_probs;              // probabilités du dernier passage
    // lecture rapide : clés et valeurs déjà calculées de chaque couche (une séquence)
    float *cache, *tampon;
    int cache_n;
};

// ordre des tenseurs de poids
enum { WTE, WPE, LN1W, LN1B, QKVW, QKVB, PROJW, PROJB, LN2W, LN2B, FCW, FCB, FCPW, FCPB, LNFW, LNFB, CARW, CARB,
       CV1W, CV1B, CV2W, CV2B };

static void *alloc_ok(void *p) {
    if (p == NULL) {
        fprintf(stderr, "Cain : (erreur critique) plus de mémoire disponible.\n");
        exit(1);
    }
    return p;
}

// ---------------------------------------------------------
// Création
// ---------------------------------------------------------
static void calculer_tailles(Reseau *r) {
    size_t V = r->cfg.vocab, T = r->cfg.contexte, L = r->cfg.couches, C = r->cfg.largeur;
    size_t t[NB_TENSEURS] = {
        V * C, T * C,                      // plongements des jetons et des positions
        L * C, L * C,                      // normalisation 1
        L * 3 * C * C, L * 3 * C,          // attention : requêtes, clés, valeurs
        L * C * C, L * C,                  // attention : projection
        L * C, L * C,                      // normalisation 2
        L * 4 * C * C, L * 4 * C,          // perceptron : couche cachée (4 fois plus large)
        L * C * 4 * C, L * C,              // perceptron : retour
        C, C,                              // normalisation finale
        (size_t)r->entree * C,             // yeux : carreau d'image (ou ses traits) -> vecteur
        r->taille_carreau ? C : 0,
        r->filtres ? F1 * 9 : 0, r->filtres ? F1 : 0,           // filtres 3x3 sur les pixels
        r->filtres ? (size_t)F2 * F1 * 9 : 0, r->filtres ? F2 : 0  // filtres 3x3 sur les traits
    };
    r->nb_parametres = 0;
    for (int i = 0; i < NB_TENSEURS; i++) {
        r->tailles[i] = t[i];
        r->nb_parametres += t[i];
    }
}

static void repartir(Reseau *r) {
    float *p = r->parametres, *g = r->gradients;
    for (int i = 0; i < NB_TENSEURS; i++) {
        r->t[i] = p;
        r->g[i] = g;
        p += r->tailles[i];
        g += r->tailles[i];
    }
}

// forme d'un carreau de d pixels : carré (côté multiple de 4) ou bande de 48 pixels de haut
static int forme(int d, int *h, int *l) {
    int c = (int)lround(sqrt((double)d));
    if (d > 0 && c * c == d && c % 4 == 0 && c <= 32) { *h = *l = c; return 1; }
    if (d > 0 && d % 48 == 0 && (d / 48) % 4 == 0 && d / 48 <= 32) { *h = 48; *l = d / 48; return 1; }
    *h = *l = 0;
    return 0;
}

static Reseau *allouer(Config cfg, int taille_carreau, int nb_carreaux, int filtres) {
    Reseau *r = alloc_ok(calloc(1, sizeof(Reseau)));
    r->cfg = cfg;
    r->taille_carreau = taille_carreau;
    r->nb_carreaux = nb_carreaux;
    r->filtres = filtres && forme(taille_carreau, &r->fh, &r->fl);
    r->entree = r->filtres ? (r->fh / 4) * (r->fl / 4) * F2 : taille_carreau;
    calculer_tailles(r);
    r->parametres = alloc_ok(calloc(r->nb_parametres, sizeof(float)));
    r->gradients = alloc_ok(calloc(r->nb_parametres, sizeof(float)));
    r->m = alloc_ok(calloc(r->nb_parametres, sizeof(float)));
    r->v = alloc_ok(calloc(r->nb_parametres, sizeof(float)));
    r->probs_suivant = alloc_ok(calloc(cfg.vocab, sizeof(float)));
    repartir(r);
    return r;
}

// générateur aléatoire (xorshift) + loi normale (Box-Muller)
static uint64_t etat_alea;
static double alea_uniforme(void) {
    etat_alea ^= etat_alea >> 12;
    etat_alea ^= etat_alea << 25;
    etat_alea ^= etat_alea >> 27;
    return ((etat_alea * 2685821657736338717ULL) >> 11) * (1.0 / 9007199254740992.0);
}
static float alea_normal(float ecart) {
    double u1 = alea_uniforme(), u2 = alea_uniforme();
    if (u1 < 1e-12) u1 = 1e-12;
    return (float)(ecart * sqrt(-2.0 * log(u1)) * cos(6.283185307179586 * u2));
}

Reseau *reseau_creer(Config cfg, uint64_t graine) { return reseau_creer_yeux(cfg, 0, 0, graine); }

Reseau *reseau_creer_yeux(Config cfg, int taille_carreau, int nb_carreaux, uint64_t graine) {
    if (cfg.vocab <= 0 || cfg.contexte <= 0 || cfg.couches <= 0 || cfg.tetes <= 0 ||
        cfg.largeur <= 0 || cfg.largeur % cfg.tetes != 0 || taille_carreau < 0 || nb_carreaux < 0 ||
        (taille_carreau > 0) != (nb_carreaux > 0) || nb_carreaux >= cfg.contexte) return NULL;
    Reseau *r = allouer(cfg, taille_carreau, nb_carreaux, 1);
    etat_alea = graine ? graine : 0x9E3779B97F4A7C15ULL;
    // poids au hasard, petits ; les projections qui reviennent dans le "courant
    // résiduel" sont encore réduites, pour que le réseau profond reste stable
    float ecart_residuel = 0.02f / sqrtf(2.0f * cfg.couches);
    int aleatoires[] = {WTE, WPE, QKVW, PROJW, FCW, FCPW, CARW};
    for (int k = 0; k < 7; k++) {
        int i = aleatoires[k];
        float ecart = (i == PROJW || i == FCPW) ? ecart_residuel : 0.02f;
        for (size_t j = 0; j < r->tailles[i]; j++) r->t[i][j] = alea_normal(ecart);
    }
    // filtres : initialisation adaptée aux ReLU (He)
    for (size_t j = 0; j < r->tailles[CV1W]; j++) r->t[CV1W][j] = alea_normal(sqrtf(2.0f / 9));
    for (size_t j = 0; j < r->tailles[CV2W]; j++) r->t[CV2W][j] = alea_normal(sqrtf(2.0f / (9 * F1)));
    int uns[] = {LN1W, LN2W, LNFW};   // normalisations : gain de 1 au départ
    for (int k = 0; k < 3; k++)
        for (size_t j = 0; j < r->tailles[uns[k]]; j++) r->t[uns[k]][j] = 1.0f;
    return r;
}

void reseau_liberer(Reseau *r) {
    if (r == NULL) return;
    free(r->parametres);
    free(r->gradients);
    free(r->m);
    free(r->v);
    free(r->act);
    free(r->dact);
    free(r->probs_suivant);
    free(r->cache);
    free(r->tampon);
    free(r->ctc_d);
    free(r->traits);
    free(r->dtraits);
    free(r);
}

Config reseau_config(const Reseau *r) { return r->cfg; }
int    reseau_nb_carreaux(const Reseau *r) { return r->nb_carreaux; }
void   reseau_ctc(Reseau *r, const uint16_t *cibles, const int *longueurs, int max, float poids) {
    r->ctc_cibles = cibles;
    r->ctc_long = longueurs;
    r->ctc_max = max;
    r->ctc_poids = cibles ? poids : 0.0f;
}
float  reseau_perte_ctc(const Reseau *r) { return r->perte_ctc; }
const float *reseau_probs_position(const Reseau *r, int t) {
    return r->dernieres_probs ? r->dernieres_probs + (size_t)t * r->cfg.vocab : NULL;
}
int    reseau_taille_carreau(const Reseau *r) { return r->taille_carreau; }
void   reseau_images(Reseau *r, const float *images, int nb) {
    r->images = images;
    r->carreaux_lot = nb < 0 ? 0 : nb > r->nb_carreaux ? r->nb_carreaux : nb;
}
size_t reseau_nb_parametres(const Reseau *r) { return r->nb_parametres; }
long   reseau_etape(const Reseau *r) { return r->etape; }
float *reseau_parametres(Reseau *r) { return r->parametres; }
float  reseau_gradient(const Reseau *r, size_t i) { return r->gradients[i]; }

// ---------------------------------------------------------
// Sauvegarde (poids + mémoires d'Adam, pour reprendre l'apprentissage)
// ---------------------------------------------------------
int reseau_sauver(const Reseau *r, const char *chemin) {
    char tmp[4096];
    snprintf(tmp, sizeof(tmp), "%s.tmp", chemin);
    FILE *f = fopen(tmp, "wb");
    if (f == NULL) return -1;
    int32_t cfg[5] = {r->cfg.vocab, r->cfg.contexte, r->cfg.couches, r->cfg.tetes, r->cfg.largeur};
    int64_t etape = r->etape;
    size_t n = r->nb_parametres;
    int32_t yeux[2] = {r->taille_carreau, r->nb_carreaux};
    int ok = fwrite(r->filtres ? MAGIE_FILTRES : r->taille_carreau ? MAGIE_YEUX : MAGIE, 1, 8, f) == 8 && fwrite(cfg, sizeof(int32_t), 5, f) == 5 &&
             (!r->taille_carreau || fwrite(yeux, sizeof(int32_t), 2, f) == 2) &&
             fwrite(&etape, sizeof(etape), 1, f) == 1 &&
             fwrite(r->parametres, sizeof(float), n, f) == n &&
             fwrite(r->m, sizeof(float), n, f) == n && fwrite(r->v, sizeof(float), n, f) == n;
    if (fclose(f) != 0) ok = 0;
    // on remplace l'ancien fichier seulement quand le nouveau est complet
    if (!ok || rename(tmp, chemin) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

Reseau *reseau_charger(const char *chemin) {
    FILE *f = fopen(chemin, "rb");
    if (f == NULL) return NULL;
    char magie[8];
    int32_t c[5], yeux[2] = {0, 0};
    int64_t etape;
    int avec_yeux = 0, filtres = 0;
    if (fread(magie, 1, 8, f) != 8 ||
        (memcmp(magie, MAGIE, 8) != 0 && !(avec_yeux = !memcmp(magie, MAGIE_YEUX, 8)) &&
         !(avec_yeux = filtres = !memcmp(magie, MAGIE_FILTRES, 8))) ||
        fread(c, sizeof(int32_t), 5, f) != 5 || (avec_yeux && fread(yeux, sizeof(int32_t), 2, f) != 2) ||
        fread(&etape, sizeof(etape), 1, f) != 1) {
        fclose(f);
        return NULL;
    }
    Config cfg = {c[0], c[1], c[2], c[3], c[4]};
    if (cfg.vocab <= 0 || cfg.vocab > 65536 || cfg.contexte <= 0 || cfg.contexte > 8192 || cfg.couches <= 0 ||
        cfg.couches > 64 || cfg.tetes <= 0 || cfg.largeur <= 0 || cfg.largeur > 4096 || cfg.largeur % cfg.tetes ||
        yeux[0] < 0 || yeux[0] > 65536 || yeux[1] < 0 || yeux[1] >= cfg.contexte || (yeux[0] > 0) != (yeux[1] > 0)) {
        fclose(f);
        return NULL;
    }
    int fh, fl;
    if (filtres && !forme(yeux[0], &fh, &fl)) {
        fclose(f);
        return NULL;
    }
    Reseau *r = allouer(cfg, yeux[0], yeux[1], filtres);
    size_t n = r->nb_parametres;
    if (fread(r->parametres, sizeof(float), n, f) != n || fread(r->m, sizeof(float), n, f) != n ||
        fread(r->v, sizeof(float), n, f) != n) {
        fclose(f);
        reseau_liberer(r);
        return NULL;
    }
    fclose(f);
    r->etape = etape;
    return r;
}

// ---------------------------------------------------------
// Activations : toutes les valeurs intermédiaires d'un passage
// ---------------------------------------------------------
typedef struct {
    float *encode;                        // B*T*C
    float *ln1, *ln1_moy, *ln1_rstd;      // L*B*T*C, L*B*T, L*B*T
    float *qkv;                           // L*B*T*3C
    float *atty;                          // L*B*T*C
    float *preatt, *att;                  // L*B*NH*T*T
    float *attproj, *res2;                // L*B*T*C
    float *ln2, *ln2_moy, *ln2_rstd;
    float *fch, *fch_gelu;                // L*B*T*4C
    float *fcproj, *res3;                 // L*B*T*C
    float *lnf, *lnf_moy, *lnf_rstd;      // B*T*C, B*T, B*T
    float *logits, *probs;                // B*T*V
    float *pertes;                        // B*T
} Acts;

static size_t decouper_acts(Acts *a, float *base, Config c, size_t bt, size_t att) {
    size_t L = c.couches, C = c.largeur, V = c.vocab;
    size_t tailles[] = {bt * C, L * bt * C, L * bt, L * bt, L * bt * 3 * C, L * bt * C, L * att, L * att,
                        L * bt * C, L * bt * C, L * bt * C, L * bt, L * bt, L * bt * 4 * C, L * bt * 4 * C,
                        L * bt * C, L * bt * C, bt * C, bt, bt, bt * V, bt * V, bt};
    float **ptrs[] = {&a->encode, &a->ln1, &a->ln1_moy, &a->ln1_rstd, &a->qkv, &a->atty, &a->preatt, &a->att,
                      &a->attproj, &a->res2, &a->ln2, &a->ln2_moy, &a->ln2_rstd, &a->fch, &a->fch_gelu,
                      &a->fcproj, &a->res3, &a->lnf, &a->lnf_moy, &a->lnf_rstd, &a->logits, &a->probs,
                      &a->pertes};
    size_t total = 0;
    for (size_t i = 0; i < sizeof(tailles) / sizeof(tailles[0]); i++) {
        if (base) *ptrs[i] = base + total;
        total += tailles[i];
    }
    return total;
}

static void preparer_acts(Reseau *r, int B, int T, Acts *a, Acts *da) {
    size_t bt = (size_t)B * T, att = (size_t)B * r->cfg.tetes * T * T;
    if (bt > r->cap_bt || att > r->cap_att) {
        r->cap_bt = bt > r->cap_bt ? bt : r->cap_bt;
        r->cap_att = att > r->cap_att ? att : r->cap_att;
        Acts tmp;
        r->taille_act = decouper_acts(&tmp, NULL, r->cfg, r->cap_bt, r->cap_att);
        free(r->act);
        free(r->dact);
        r->act = alloc_ok(calloc(r->taille_act, sizeof(float)));
        r->dact = NULL;
    }
    decouper_acts(a, r->act, r->cfg, bt, att);
    if (da != NULL) {
        if (r->dact == NULL) r->dact = alloc_ok(calloc(r->taille_act, sizeof(float)));
        decouper_acts(da, r->dact, r->cfg, bt, att);
    }
}

// ---------------------------------------------------------
// Les briques de calcul
// ---------------------------------------------------------

// plongement : vecteur du jeton + vecteur de sa position
static void plongement_avant(float *out, const uint16_t *inp, const float *wte, const float *wpe, int B, int T, int C) {
    for (int b = 0; b < B; b++)
        for (int t = 0; t < T; t++) {
            float *o = out + ((size_t)b * T + t) * C;
            const float *we = wte + (size_t)inp[b * T + t] * C, *wp = wpe + (size_t)t * C;
            for (int i = 0; i < C; i++) o[i] = we[i] + wp[i];
        }
}
static void plongement_arriere(float *dwte, float *dwpe, const float *dout, const uint16_t *inp, int B, int T, int C) {
    for (int b = 0; b < B; b++)
        for (int t = 0; t < T; t++) {
            const float *d = dout + ((size_t)b * T + t) * C;
            float *dwe = dwte + (size_t)inp[b * T + t] * C, *dwp = dwpe + (size_t)t * C;
            for (int i = 0; i < C; i++) {
                dwe[i] += d[i];
                dwp[i] += d[i];
            }
        }
}

// les yeux : les P premières positions ne sont pas des jetons mais des carreaux
// d'image ; chaque carreau (D pixels) devient un vecteur par une couche linéaire
// Filtres sur un carreau (H x W) : 3x3 -> ReLU -> max 2x2 -> 3x3 -> ReLU -> max 2x2.
// z garde les valeurs intermédiaires pour le passage arrière.
#define MAXPIX (48 * 32)
// ---------------------------------------------------------
// Produit de matrices rapide : Cm[M][N] += Am[M][K] * Bm[K][N] (tout rangé ligne par ligne).
// Le cœur calcule un bloc de 6 lignes x 16 colonnes qui reste dans les registres du
// processeur : chaque nombre lu sert 6 ou 16 fois au lieu d'une seule.
// ---------------------------------------------------------
#define GM 6
#define GN 16
#define GK 256                                  // tranche de K (reste dans le cache)
static void gemm_coeur(int m, int K, const float *A, int lda, const float *Bm, int ldb, float *Cm, int ldc) {
    float acc[GM][GN];
    for (int q = 0; q < GM; q++)
        for (int jj = 0; jj < GN; jj++) acc[q][jj] = q < m ? Cm[(size_t)q * ldc + jj] : 0.0f;
    for (int k = 0; k < K; k++) {
        const float *b = Bm + (size_t)k * ldb;
        for (int q = 0; q < GM; q++) {
            float a = q < m ? A[(size_t)q * lda + k] : 0.0f;
#pragma omp simd
            for (int jj = 0; jj < GN; jj++) acc[q][jj] += a * b[jj];
        }
    }
    for (int q = 0; q < m; q++)
        for (int jj = 0; jj < GN; jj++) Cm[(size_t)q * ldc + jj] = acc[q][jj];
}
static void gemm_bloc(int M, int N, int K, const float *A, int lda, const float *Bm, int ldb, float *Cm, int ldc, int parallele) {
    int bm = (M + GM - 1) / GM, bn = N / GN;
#pragma omp parallel for collapse(2) schedule(static) if (parallele)
    for (int ib = 0; ib < bm; ib++)
        for (int jb = 0; jb < bn; jb++) {
            int i0 = ib * GM, m = M - i0 < GM ? M - i0 : GM, j0 = jb * GN;
            for (int k0 = 0; k0 < K; k0 += GK)
                gemm_coeur(m, K - k0 < GK ? K - k0 : GK, A + (size_t)i0 * lda + k0, lda, Bm + (size_t)k0 * ldb + j0, ldb,
                           Cm + (size_t)i0 * ldc + j0, ldc);
        }
    if (N % GN) {                                // colonnes qui restent (jamais le cas avec les tailles de Cain)
        int j0 = bn * GN;
#pragma omp parallel for schedule(static) if (parallele)
        for (int i = 0; i < M; i++)
            for (int j = j0; j < N; j++) {
                float s = Cm[(size_t)i * ldc + j];
                for (int k = 0; k < K; k++) s += A[(size_t)i * lda + k] * Bm[(size_t)k * ldb + j];
                Cm[(size_t)i * ldc + j] = s;
            }
    }
}
static void gemm(int M, int N, int K, const float *A, int lda, const float *Bm, int ldb, float *Cm, int ldc) {
    gemm_bloc(M, N, K, A, lda, Bm, ldb, Cm, ldc, 1);
}
// même chose dans un seul fil (appelé depuis du code déjà réparti sur les cœurs)
static void gemm_seul(int M, int N, int K, const float *A, int lda, const float *Bm, int ldb, float *Cm, int ldc) {
    gemm_bloc(M, N, K, A, lda, Bm, ldb, Cm, ldc, 0);
}

static float *tampon_t = NULL;                  // transposées (une par fil d'appel : appels jamais simultanés)
static size_t tampon_t_cap = 0;
static float *transposee(const float *m, int lignes, int cols) {
    size_t n = (size_t)lignes * cols;
    if (tampon_t_cap < n) {
        free(tampon_t);
        tampon_t = alloc_ok(malloc(n * sizeof(float)));
        tampon_t_cap = n;
    }
#pragma omp parallel for schedule(static)
    for (int c = 0; c < cols; c++)
        for (int l = 0; l < lignes; l++) tampon_t[(size_t)c * lignes + l] = m[(size_t)l * cols + c];
    return tampon_t;
}

typedef struct {
    float c1[F1 * MAXPIX], p1[F1 * MAXPIX / 4], c2[F2 * MAXPIX / 4];
} Filtrage;

// colonnes de pixels voisins (3x3) : col[j*9 + (dy+1)*3 + dx+1][y*W + x] = src[j][y+dy][x+dx] (0 hors de l'image)
static void voisinages(const float *src, int nj, int H, int W, float *col) {
    for (int j = 0; j < nj; j++)
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                float *o = col + (size_t)(j * 9 + (dy + 1) * 3 + dx + 1) * H * W;
                for (int y = 0; y < H; y++) {
                    int yy = y + dy;
                    float *ol = o + y * W;
                    if (yy < 0 || yy >= H) {
                        memset(ol, 0, sizeof(float) * W);
                        continue;
                    }
                    const float *sl = src + ((size_t)j * H + yy) * W;
                    for (int x = 0; x < W; x++) {
                        int xc = x + dx;
                        ol[x] = xc >= 0 && xc < W ? sl[xc] : 0.0f;
                    }
                }
            }
}

static void filtres_avant(const Reseau *r, const float *x, Filtrage *z, float *sortie) {
    // chaque couche de filtres = un produit de matrices (filtres x voisinages de pixels)
    int H = r->fh, W = r->fl, H2 = H / 2, W2 = W / 2, H4 = H / 4, W4 = W / 4;
    const float *w1 = r->t[CV1W], *b1 = r->t[CV1B], *w2 = r->t[CV2W], *b2 = r->t[CV2B];
    static _Thread_local float col[F1 * 9 * MAXPIX / 4 > 9 * MAXPIX ? F1 * 9 * MAXPIX / 4 : 9 * MAXPIX];
    voisinages(x, 1, H, W, col);
    for (int k = 0; k < F1; k++)
        for (int i = 0; i < H * W; i++) z->c1[k * H * W + i] = b1[k];
    gemm_seul(F1, H * W, 9, w1, 9, col, H * W, z->c1, H * W);
    for (int i = 0; i < F1 * H * W; i++) z->c1[i] = z->c1[i] > 0 ? z->c1[i] : 0;
    for (int k = 0; k < F1; k++)
        for (int y = 0; y < H2; y++)
            for (int xx = 0; xx < W2; xx++) {
                const float *c = z->c1 + (k * H + 2 * y) * W + 2 * xx;
                z->p1[(k * H2 + y) * W2 + xx] = fmaxf(fmaxf(c[0], c[1]), fmaxf(c[W], c[W + 1]));
            }
    voisinages(z->p1, F1, H2, W2, col);
    for (int k = 0; k < F2; k++)
        for (int i = 0; i < H2 * W2; i++) z->c2[k * H2 * W2 + i] = b2[k];
    gemm_seul(F2, H2 * W2, F1 * 9, w2, F1 * 9, col, H2 * W2, z->c2, H2 * W2);
    for (int i = 0; i < F2 * H2 * W2; i++) z->c2[i] = z->c2[i] > 0 ? z->c2[i] : 0;
    for (int k = 0; k < F2; k++)
        for (int y = 0; y < H4; y++)
            for (int xx = 0; xx < W4; xx++) {
                const float *c = z->c2 + (k * H2 + 2 * y) * W2 + 2 * xx;
                sortie[(k * H4 + y) * W4 + xx] = fmaxf(fmaxf(c[0], c[1]), fmaxf(c[W2], c[W2 + 1]));
            }
}

// d : gradient sur la sortie (F2*H4*W4) ; accumule dans g1w, g1b, g2w, g2b
static void filtres_arriere(const Reseau *r, const float *x, const Filtrage *z, const float *d, float *g1w, float *g1b,
                            float *g2w, float *g2b) {
    int H = r->fh, W = r->fl, H2 = H / 2, W2 = W / 2, H4 = H / 4, W4 = W / 4;
    const float *w2 = r->t[CV2W];
    static _Thread_local float dc2[F2 * MAXPIX / 4], dp1[F1 * MAXPIX / 4], dc1[F1 * MAXPIX];
    memset(dc2, 0, sizeof(float) * F2 * H2 * W2);
    memset(dp1, 0, sizeof(float) * F1 * H2 * W2);
    memset(dc1, 0, sizeof(float) * F1 * H * W);
    // max 2x2 (le gradient va au maximum, s'il est actif)
    for (int k = 0; k < F2; k++)
        for (int y = 0; y < H4; y++)
            for (int xx = 0; xx < W4; xx++) {
                float g = d[(k * H4 + y) * W4 + xx];
                if (g == 0) continue;
                int base = (k * H2 + 2 * y) * W2 + 2 * xx, idx[4] = {base, base + 1, base + W2, base + W2 + 1}, best = idx[0];
                for (int q = 1; q < 4; q++)
                    if (z->c2[idx[q]] > z->c2[best]) best = idx[q];
                if (z->c2[best] > 0) dc2[best] += g;
            }
    // 2e couche de filtres, en produits de matrices :
    //   g2w += dc2 . voisinages(p1)^T   et   dp1 <- (w2^T . dc2) remis à leur place
    {
        static _Thread_local float col[F1 * 9 * MAXPIX / 4], colt[F1 * 9 * MAXPIX / 4], dcol[F1 * 9 * MAXPIX / 4],
            w2t[F1 * 9 * F2];
        int np = H2 * W2, kk = F1 * 9;
        voisinages(z->p1, F1, H2, W2, col);
        for (int q = 0; q < kk; q++)
            for (int i = 0; i < np; i++) colt[i * kk + q] = col[q * np + i];
        for (int k = 0; k < F2; k++) {
            float sb = 0;
            for (int i = 0; i < np; i++) sb += dc2[k * np + i];
            g2b[k] += sb;
        }
        gemm_seul(F2, kk, np, dc2, np, colt, kk, g2w, kk);
        for (int k = 0; k < F2; k++)
            for (int q = 0; q < kk; q++) w2t[q * F2 + k] = w2[(size_t)k * kk + q];
        memset(dcol, 0, sizeof(float) * kk * np);
        gemm_seul(kk, np, F2, w2t, F2, dc2, np, dcol, np);
        for (int j = 0; j < F1; j++)
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    const float *o = dcol + (size_t)(j * 9 + (dy + 1) * 3 + dx + 1) * np;
                    for (int y = 0; y < H2; y++) {
                        int yy = y + dy;
                        if (yy < 0 || yy >= H2) continue;
                        float *dl = dp1 + ((size_t)j * H2 + yy) * W2;
                        for (int xx = 0; xx < W2; xx++) {
                            int xc = xx + dx;
                            if (xc >= 0 && xc < W2) dl[xc] += o[y * W2 + xx];
                        }
                    }
                }
    }
    for (int k = 0; k < F1; k++)
        for (int y = 0; y < H2; y++)
            for (int xx = 0; xx < W2; xx++) {
                float g = dp1[(k * H2 + y) * W2 + xx];
                if (g == 0) continue;
                int base = (k * H + 2 * y) * W + 2 * xx, idx[4] = {base, base + 1, base + W, base + W + 1}, best = idx[0];
                for (int q = 1; q < 4; q++)
                    if (z->c1[idx[q]] > z->c1[best]) best = idx[q];
                if (z->c1[best] > 0) dc1[best] += g;
            }
    {
        static _Thread_local float col1[9 * MAXPIX];
        int np = H * W;
        voisinages(x, 1, H, W, col1);
        for (int k = 0; k < F1; k++) {
            const float *g = dc1 + (size_t)k * np;
            float sb = 0;
            for (int i = 0; i < np; i++) sb += g[i];
            g1b[k] += sb;
            for (int q = 0; q < 9; q++) {
                const float *c = col1 + (size_t)q * np;
                float acc = 0;
#pragma omp simd reduction(+ : acc)
                for (int i = 0; i < np; i++) acc += g[i] * c[i];
                g1w[k * 9 + q] += acc;
            }
        }
    }
}

static void yeux_avant(Reseau *r, float *out, int B, int T) {
    int C = r->cfg.largeur, D = r->entree, P = r->carreaux_lot < T ? r->carreaux_lot : T;
    const float *entrees = r->images;
    if (r->filtres) {
        size_t n = (size_t)B * r->carreaux_lot * D;
        if (r->traits_cap < n) {
            free(r->traits);
            r->traits = alloc_ok(malloc(n * sizeof(float)));
            r->traits_cap = n;
        }
#pragma omp parallel
        {
            Filtrage *z = alloc_ok(malloc(sizeof(Filtrage)));
#pragma omp for collapse(2)
            for (int b = 0; b < B; b++)
                for (int t = 0; t < P; t++)
                    filtres_avant(r, r->images + ((size_t)b * r->carreaux_lot + t) * r->taille_carreau, z,
                                  r->traits + ((size_t)b * r->carreaux_lot + t) * D);
            free(z);
        }
        entrees = r->traits;
    }
#pragma omp parallel for collapse(2)
    for (int b = 0; b < B; b++)
        for (int t = 0; t < P; t++) {
            float *o = out + ((size_t)b * T + t) * C;
            const float *wp = r->t[WPE] + (size_t)t * C;
            for (int i = 0; i < C; i++) o[i] = r->t[CARB][i] + wp[i];
        }
    const float *wt = transposee(r->t[CARW], C, D);       // wt[k][i]
    for (int b = 0; b < B; b++)
        gemm(P, C, D, entrees + (size_t)b * r->carreaux_lot * D, D, wt, C, out + (size_t)b * T * C, C);
}
static void yeux_arriere(Reseau *r, const float *dout, const uint16_t *inp, int B, int T) {
    int C = r->cfg.largeur, D = r->entree, P = r->carreaux_lot < T ? r->carreaux_lot : T;
    const float *entrees = r->filtres ? r->traits : r->images;
    // positions des jetons : comme d'habitude
    for (int b = 0; b < B; b++)
        for (int t = 0; t < T; t++) {
            const float *d = dout + ((size_t)b * T + t) * C;
            float *dwp = r->g[WPE] + (size_t)t * C;
            for (int i = 0; i < C; i++) dwp[i] += d[i];
            if (t < P) continue;
            float *dwe = r->g[WTE] + (size_t)inp[b * T + t] * C;
            for (int i = 0; i < C; i++) dwe[i] += d[i];
        }
    // carreaux : gradient de la couche linéaire (dCARW += dout^T . entrées)
    for (int b = 0; b < B; b++) {
        const float *dt = transposee(dout + (size_t)b * T * C, P, C);     // dt[i][t]
        gemm(C, D, P, dt, P, entrees + (size_t)b * r->carreaux_lot * D, D, r->g[CARW], D);
        for (int i = 0; i < C; i++) {
            float db = 0;
            for (int t = 0; t < P; t++) db += dt[(size_t)i * P + t];
            r->g[CARB][i] += db;
        }
    }
    if (!r->filtres) return;
    // gradient des traits de chaque carreau : dtr = dout . CARW
    size_t ntr = (size_t)B * P * D;
    if (r->dtraits_cap < ntr) {
        free(r->dtraits);
        r->dtraits = alloc_ok(malloc(ntr * sizeof(float)));
        r->dtraits_cap = ntr;
    }
    memset(r->dtraits, 0, ntr * sizeof(float));
    for (int b = 0; b < B; b++)
        gemm(P, D, C, dout + (size_t)b * T * C, C, r->t[CARW], D, r->dtraits + (size_t)b * P * D, D);
    // filtres : gradient des traits (CARW transposé), puis à travers les convolutions
    size_t n1 = r->tailles[CV1W] + r->tailles[CV1B] + r->tailles[CV2W] + r->tailles[CV2B];
#pragma omp parallel
    {
        Filtrage *z = alloc_ok(malloc(sizeof(Filtrage)));
        float *loc = alloc_ok(calloc(n1, sizeof(float))), *trait_tmp = alloc_ok(malloc(sizeof(float) * D));
        float *g1w = loc, *g1b = g1w + r->tailles[CV1W], *g2w = g1b + r->tailles[CV1B], *g2b = g2w + r->tailles[CV2W];
#pragma omp for collapse(2)
        for (int b = 0; b < B; b++)
            for (int t = 0; t < P; t++) {
                const float *dtr = r->dtraits + ((size_t)b * P + t) * D;
                const float *x = r->images + ((size_t)b * r->carreaux_lot + t) * r->taille_carreau;
                filtres_avant(r, x, z, trait_tmp);   // recalcul des valeurs intermédiaires
                filtres_arriere(r, x, z, dtr, g1w, g1b, g2w, g2b);
            }
#pragma omp critical
        {
            for (size_t j = 0; j < r->tailles[CV1W]; j++) r->g[CV1W][j] += g1w[j];
            for (size_t j = 0; j < r->tailles[CV1B]; j++) r->g[CV1B][j] += g1b[j];
            for (size_t j = 0; j < r->tailles[CV2W]; j++) r->g[CV2W][j] += g2w[j];
            for (size_t j = 0; j < r->tailles[CV2B]; j++) r->g[CV2B][j] += g2b[j];
        }
        free(z);
        free(loc);
        free(trait_tmp);
    }
}

// normalisation : chaque vecteur est recentré (moyenne 0, écart 1), puis ajusté
static void norme_avant(float *out, float *moy, float *rstd, const float *inp, const float *w, const float *b,
                        int BT, int C) {
#pragma omp parallel for
    for (int i = 0; i < BT; i++) {
        const float *x = inp + (size_t)i * C;
        float m = 0, var = 0;
        for (int k = 0; k < C; k++) m += x[k];
        m /= C;
        for (int k = 0; k < C; k++) var += (x[k] - m) * (x[k] - m);
        var /= C;
        float s = 1.0f / sqrtf(var + 1e-5f);
        float *o = out + (size_t)i * C;
        for (int k = 0; k < C; k++) o[k] = (x[k] - m) * s * w[k] + b[k];
        moy[i] = m;
        rstd[i] = s;
    }
}
static void norme_arriere(float *dinp, float *dw, float *db, const float *dout, const float *inp, const float *w,
                          const float *moy, const float *rstd, int BT, int C) {
    for (int i = 0; i < BT; i++) {
        const float *d = dout + (size_t)i * C, *x = inp + (size_t)i * C;
        float *di = dinp + (size_t)i * C;
        float m = moy[i], s = rstd[i];
        float moy_dnorm = 0, moy_dnorm_norm = 0;
        for (int k = 0; k < C; k++) {
            float norm = (x[k] - m) * s, dnorm = w[k] * d[k];
            moy_dnorm += dnorm;
            moy_dnorm_norm += dnorm * norm;
        }
        moy_dnorm /= C;
        moy_dnorm_norm /= C;
        for (int k = 0; k < C; k++) {
            float norm = (x[k] - m) * s, dnorm = w[k] * d[k];
            db[k] += d[k];
            dw[k] += norm * d[k];
            di[k] += (dnorm - moy_dnorm - norm * moy_dnorm_norm) * s;
        }
    }
}

// produit matriciel : out[i][o] = biais[o] + somme_c inp[i][c] * w[o][c]
static void matmul_avant(float *out, const float *inp, const float *w, const float *biais, int BT, int C, int OC) {
#pragma omp parallel for schedule(static)
    for (int i = 0; i < BT; i++)
        for (int j = 0; j < OC; j++) out[(size_t)i * OC + j] = biais ? biais[j] : 0.0f;
    const float *wt = transposee(w, OC, C);      // wt[c][o]
    gemm(BT, OC, C, inp, C, wt, OC, out, OC);
}
static void matmul_arriere(float *dinp, float *dw, float *dbiais, const float *dout, const float *inp,
                           const float *w, int BT, int C, int OC) {
    // gradient des entrées : dinp[i][c] += somme_o dout[i][o] * w[o][c]
    gemm(BT, C, OC, dout, OC, w, C, dinp, C);
    // gradient des poids : dw[o][c] += somme_i dout[i][o] * inp[i][c] ; biais : somme des dout
    const float *dt = transposee(dout, BT, OC);  // dt[o][i]
    gemm(OC, C, BT, dt, BT, inp, C, dw, C);
    if (dbiais)
#pragma omp parallel for schedule(static)
        for (int j = 0; j < OC; j++) {
            float sb = 0;
            for (int i = 0; i < BT; i++) sb += dt[(size_t)j * BT + i];
            dbiais[j] += sb;
        }
}

// attention : chaque position regarde les positions précédentes et y puise l'information utile.
// Les « prefixe » premières positions (les carreaux d'image) se voient toutes entre elles.
static void attention_avant(float *out, float *preatt, float *att, const float *inp, int B, int T, int C, int NH, int prefixe) {
    int hs = C / NH;
    float echelle = 1.0f / sqrtf((float)hs);
#pragma omp parallel for collapse(3)
    for (int b = 0; b < B; b++)
        for (int t = 0; t < T; t++)
            for (int h = 0; h < NH; h++) {
                const float *q = inp + ((size_t)b * T + t) * 3 * C + h * hs;
                float *pre = preatt + (((size_t)b * NH + h) * T + t) * T;
                float *a = att + (((size_t)b * NH + h) * T + t) * T;
                int fin = t < prefixe ? prefixe - 1 : t;
                float maxi = -1e30f;
                for (int t2 = 0; t2 <= fin; t2++) {
                    const float *k = inp + ((size_t)b * T + t2) * 3 * C + C + h * hs;
                    float s = 0;
                    for (int i = 0; i < hs; i++) s += q[i] * k[i];
                    s *= echelle;
                    pre[t2] = s;
                    if (s > maxi) maxi = s;
                }
                float somme = 0;
                for (int t2 = 0; t2 <= fin; t2++) {
                    float e = expf(pre[t2] - maxi);
                    a[t2] = e;
                    somme += e;
                }
                float inv = 1.0f / somme;
                for (int t2 = 0; t2 < T; t2++) a[t2] = t2 <= fin ? a[t2] * inv : 0.0f;
                float *o = out + ((size_t)b * T + t) * C + h * hs;
                for (int i = 0; i < hs; i++) o[i] = 0;
                for (int t2 = 0; t2 <= fin; t2++) {
                    const float *vv = inp + ((size_t)b * T + t2) * 3 * C + 2 * C + h * hs;
                    for (int i = 0; i < hs; i++) o[i] += a[t2] * vv[i];
                }
            }
}
static void attention_arriere(float *dinp, float *dpreatt, float *datt, const float *dout, const float *inp,
                              const float *att, int B, int T, int C, int NH, int prefixe) {
    int hs = C / NH;
    float echelle = 1.0f / sqrtf((float)hs);
#pragma omp parallel for collapse(2)
    for (int b = 0; b < B; b++)
        for (int h = 0; h < NH; h++)
            for (int t = 0; t < T; t++) {
                int fin = t < prefixe ? prefixe - 1 : t;
                const float *a = att + (((size_t)b * NH + h) * T + t) * T;
                float *da = datt + (((size_t)b * NH + h) * T + t) * T;
                float *dpre = dpreatt + (((size_t)b * NH + h) * T + t) * T;
                const float *q = inp + ((size_t)b * T + t) * 3 * C + h * hs;
                float *dq = dinp + ((size_t)b * T + t) * 3 * C + h * hs;
                const float *d = dout + ((size_t)b * T + t) * C + h * hs;
                // à travers la moyenne pondérée des valeurs
                for (int t2 = 0; t2 <= fin; t2++) {
                    const float *vv = inp + ((size_t)b * T + t2) * 3 * C + 2 * C + h * hs;
                    float *dv = dinp + ((size_t)b * T + t2) * 3 * C + 2 * C + h * hs;
                    float s = 0;
                    for (int i = 0; i < hs; i++) {
                        s += vv[i] * d[i];
                        dv[i] += a[t2] * d[i];
                    }
                    da[t2] = s;
                }
                // à travers le softmax
                float somme = 0;
                for (int t2 = 0; t2 <= fin; t2++) somme += a[t2] * da[t2];
                for (int t2 = 0; t2 <= fin; t2++) dpre[t2] = a[t2] * (da[t2] - somme);
                // à travers le produit requête · clé
                for (int t2 = 0; t2 <= fin; t2++) {
                    const float *k = inp + ((size_t)b * T + t2) * 3 * C + C + h * hs;
                    float *dk = dinp + ((size_t)b * T + t2) * 3 * C + C + h * hs;
                    float g = dpre[t2] * echelle;
                    for (int i = 0; i < hs; i++) {
                        dq[i] += k[i] * g;
                        dk[i] += q[i] * g;
                    }
                }
            }
}

// GELU : la "fonction d'activation" (le rôle de ta sigmoïde dans le réseau XOR)
#define RAC_2_SUR_PI 0.7978845608028654f
static void gelu_avant(float *out, const float *inp, size_t n) {
#pragma omp parallel for
    for (size_t i = 0; i < n; i++) {
        float x = inp[i];
        out[i] = 0.5f * x * (1.0f + tanhf(RAC_2_SUR_PI * (x + 0.044715f * x * x * x)));
    }
}
static void gelu_arriere(float *dinp, const float *inp, const float *dout, size_t n) {
#pragma omp parallel for
    for (size_t i = 0; i < n; i++) {
        float x = inp[i];
        float u = RAC_2_SUR_PI * (x + 0.044715f * x * x * x);
        float th = tanhf(u);
        float sech2 = 1.0f - th * th;
        float derivee = 0.5f * (1.0f + th) + 0.5f * x * sech2 * RAC_2_SUR_PI * (1.0f + 3.0f * 0.044715f * x * x);
        dinp[i] += derivee * dout[i];
    }
}

static void addition(float *out, const float *a, const float *b, size_t n) {
    for (size_t i = 0; i < n; i++) out[i] = a[i] + b[i];
}

// softmax : transforme les scores en probabilités
static void softmax(float *probs, const float *logits, int BT, int V) {
#pragma omp parallel for
    for (int i = 0; i < BT; i++) {
        const float *l = logits + (size_t)i * V;
        float *p = probs + (size_t)i * V;
        float maxi = -1e30f;
        for (int j = 0; j < V; j++) if (l[j] > maxi) maxi = l[j];
        float somme = 0;
        for (int j = 0; j < V; j++) {
            p[j] = expf(l[j] - maxi);
            somme += p[j];
        }
        for (int j = 0; j < V; j++) p[j] /= somme;
    }
}

// ---------------------------------------------------------
// Passage complet
// ---------------------------------------------------------
#define L_(x, l, n) ((x) + (size_t)(l) * (n))

// CTC : sur les P premières positions (les carreaux), « rien » = jeton 0.
// Calcule la perte (par caractère, moyenne sur le lot) et son gradient sur les scores.
static double lse(double a, double b) {
    if (a == -INFINITY) return b;
    if (b == -INFINITY) return a;
    return a > b ? a + log1p(exp(b - a)) : b + log1p(exp(a - b));
}
static float ctc(Reseau *r, const float *probs, int B, int T) {
    int V = r->cfg.vocab, P = r->carreaux_lot < T ? r->carreaux_lot : T;
    size_t n = (size_t)B * T * V;
    if (r->ctc_cap < n) {
        free(r->ctc_d);
        r->ctc_d = alloc_ok(malloc(n * sizeof(float)));
        r->ctc_cap = n;
    }
    memset(r->ctc_d, 0, n * sizeof(float));
    double total = 0;
    int comptes = 0;
#pragma omp parallel for reduction(+ : total, comptes)
    for (int b = 0; b < B; b++) {
        int U = r->ctc_long[b], S = 2 * U + 1;
        const uint16_t *y = r->ctc_cibles + (size_t)b * r->ctc_max;
        int rep = 0;
        for (int u = 1; u < U; u++) rep += y[u] == y[u - 1];
        if (U <= 0 || U + rep > P) continue;             // ligne trop dense pour ses carreaux
        double *la = malloc(sizeof(double) * P * S), *lb = malloc(sizeof(double) * P * S);
        if (!la || !lb) { free(la); free(lb); continue; }
#define LAB(s) ((s) % 2 ? y[(s) / 2] : 0)
#define LP(t, k) log(fmax((double)probs[((size_t)b * T + (t)) * V + (k)], 1e-30))
        for (int i = 0; i < P * S; i++) la[i] = lb[i] = -INFINITY;
        la[0] = LP(0, 0);
        if (S > 1) la[1] = LP(0, LAB(1));
        for (int t = 1; t < P; t++)
            for (int s2 = 0; s2 < S; s2++) {
                double v = la[(t - 1) * S + s2];
                if (s2 > 0) v = lse(v, la[(t - 1) * S + s2 - 1]);
                if (s2 > 1 && LAB(s2) != 0 && LAB(s2) != LAB(s2 - 2)) v = lse(v, la[(t - 1) * S + s2 - 2]);
                la[t * S + s2] = v == -INFINITY ? v : v + LP(t, LAB(s2));
            }
        lb[(P - 1) * S + S - 1] = LP(P - 1, LAB(S - 1));
        if (S > 1) lb[(P - 1) * S + S - 2] = LP(P - 1, LAB(S - 2));
        for (int t = P - 2; t >= 0; t--)
            for (int s2 = S - 1; s2 >= 0; s2--) {
                double v = lb[(t + 1) * S + s2];
                if (s2 + 1 < S) v = lse(v, lb[(t + 1) * S + s2 + 1]);
                if (s2 + 2 < S && LAB(s2) != 0 && LAB(s2) != LAB(s2 + 2)) v = lse(v, lb[(t + 1) * S + s2 + 2]);
                lb[t * S + s2] = v == -INFINITY ? v : v + LP(t, LAB(s2));
            }
        double logp = lse(la[(P - 1) * S + S - 1], S > 1 ? la[(P - 1) * S + S - 2] : -INFINITY);
        if (isfinite(logp)) {
            total += -logp / U;
            comptes++;
            float echelle = r->ctc_poids / (float)(B * U);
            for (int t = 0; t < P; t++) {
                const float *p = probs + ((size_t)b * T + t) * V;
                float *d = r->ctc_d + ((size_t)b * T + t) * V;
                for (int k = 0; k < V; k++) d[k] = p[k] * echelle;
                for (int s2 = 0; s2 < S; s2++) {
                    double g = la[t * S + s2] + lb[t * S + s2] - LP(t, LAB(s2)) - logp;
                    if (g > -60) d[LAB(s2)] -= (float)exp(g) * echelle;
                }
            }
        }
#undef LAB
#undef LP
        free(la);
        free(lb);
    }
    r->perte_ctc = comptes ? (float)(total / comptes) : 0.0f;
    return (float)(total / B);
}

// Calcule tout jusqu'aux probabilités. Si cibles != NULL, calcule la perte.
static float avant(Reseau *r, Acts *a, const uint16_t *entrees, const uint16_t *cibles, int B, int T) {
    Config c = r->cfg;
    int C = c.largeur, NH = c.tetes, V = c.vocab, BT = B * T;
    size_t btc = (size_t)BT * C, att = (size_t)B * NH * T * T;

    plongement_avant(a->encode, entrees, r->t[WTE], r->t[WPE], B, T, C);
    if (r->carreaux_lot && r->images) yeux_avant(r, a->encode, B, T);
    int prefixe = r->carreaux_lot && r->images ? (r->carreaux_lot < T ? r->carreaux_lot : T) : 0;
    float *courant = a->encode;   // le "courant résiduel" qui traverse les couches
    for (int l = 0; l < c.couches; l++) {
        float *ln1 = L_(a->ln1, l, btc), *qkv = L_(a->qkv, l, btc * 3), *atty = L_(a->atty, l, btc);
        float *preatt = L_(a->preatt, l, att), *at = L_(a->att, l, att), *proj = L_(a->attproj, l, btc);
        float *res2 = L_(a->res2, l, btc), *ln2 = L_(a->ln2, l, btc), *fch = L_(a->fch, l, btc * 4);
        float *gel = L_(a->fch_gelu, l, btc * 4), *fcp = L_(a->fcproj, l, btc), *res3 = L_(a->res3, l, btc);

        norme_avant(ln1, L_(a->ln1_moy, l, BT), L_(a->ln1_rstd, l, BT), courant,
                    L_(r->t[LN1W], l, C), L_(r->t[LN1B], l, C), BT, C);
        matmul_avant(qkv, ln1, L_(r->t[QKVW], l, (size_t)3 * C * C), L_(r->t[QKVB], l, 3 * C), BT, C, 3 * C);
        attention_avant(atty, preatt, at, qkv, B, T, C, NH, prefixe);
        matmul_avant(proj, atty, L_(r->t[PROJW], l, (size_t)C * C), L_(r->t[PROJB], l, C), BT, C, C);
        addition(res2, courant, proj, btc);
        norme_avant(ln2, L_(a->ln2_moy, l, BT), L_(a->ln2_rstd, l, BT), res2,
                    L_(r->t[LN2W], l, C), L_(r->t[LN2B], l, C), BT, C);
        matmul_avant(fch, ln2, L_(r->t[FCW], l, (size_t)4 * C * C), L_(r->t[FCB], l, 4 * C), BT, C, 4 * C);
        gelu_avant(gel, fch, btc * 4);
        matmul_avant(fcp, gel, L_(r->t[FCPW], l, (size_t)C * 4 * C), L_(r->t[FCPB], l, C), BT, 4 * C, C);
        addition(res3, res2, fcp, btc);
        courant = res3;
    }
    norme_avant(a->lnf, a->lnf_moy, a->lnf_rstd, courant, r->t[LNFW], r->t[LNFB], BT, C);
    // la sortie réutilise les vecteurs des jetons ("poids liés")
    matmul_avant(a->logits, a->lnf, r->t[WTE], NULL, BT, C, V);
    softmax(a->probs, a->logits, BT, V);
    r->dernieres_probs = a->probs;
    if (cibles == NULL) return 0.0f;
    float perte_ctc = r->ctc_cibles && r->carreaux_lot && r->images ? r->ctc_poids * ctc(r, a->probs, B, T) : 0.0f;
    double somme = 0;
    int actifs = 0;
    for (int i = 0; i < BT; i++) {
        if (V < 65536 && cibles[i] == UINT16_MAX) continue;
        actifs++;
        float p = a->probs[(size_t)i * V + cibles[i]];
        a->pertes[i] = -logf(p > 1e-30f ? p : 1e-30f);
        somme += a->pertes[i];
    }
    return (actifs ? (float)(somme / actifs) : 0.0f) + perte_ctc;
}

static void arriere(Reseau *r, Acts *a, Acts *da, const uint16_t *entrees, const uint16_t *cibles, int B, int T) {
    Config c = r->cfg;
    int C = c.largeur, NH = c.tetes, V = c.vocab, BT = B * T;
    size_t btc = (size_t)BT * C, att = (size_t)B * NH * T * T;
    {   // on remet à zéro seulement la partie utilisée par ce lot (pas toute la réserve)
        Acts tmp;
        size_t n = decouper_acts(&tmp, NULL, r->cfg, (size_t)B * T, (size_t)B * c.tetes * T * T);
#pragma omp parallel for schedule(static)
        for (size_t i = 0; i < n; i += 4096) memset(r->dact + i, 0, (n - i < 4096 ? n - i : 4096) * sizeof(float));
    }

    // perte -> scores : (probabilités - 1 sur le bon jeton) / nombre de positions
    int actifs = 0;
    for (int i = 0; i < BT; i++) actifs += V == 65536 || cibles[i] != UINT16_MAX;
    float inv = actifs ? 1.0f / actifs : 0.0f;
    for (int i = 0; i < BT; i++) {
        if (V < 65536 && cibles[i] == UINT16_MAX) continue;
        const float *p = a->probs + (size_t)i * V;
        float *dl = da->logits + (size_t)i * V;
        for (int j = 0; j < V; j++) dl[j] = p[j] * inv;
        dl[cibles[i]] -= inv;
    }
    if (r->ctc_cibles && r->carreaux_lot && r->images)
        for (size_t i = 0; i < (size_t)BT * V; i++) da->logits[i] += r->ctc_d[i];
    matmul_arriere(da->lnf, r->g[WTE], NULL, da->logits, a->lnf, r->t[WTE], BT, C, V);
    float *dernier = c.couches > 0 ? L_(a->res3, c.couches - 1, btc) : a->encode;
    float *ddernier = c.couches > 0 ? L_(da->res3, c.couches - 1, btc) : da->encode;
    norme_arriere(ddernier, r->g[LNFW], r->g[LNFB], da->lnf, dernier, r->t[LNFW], a->lnf_moy, a->lnf_rstd, BT, C);

    for (int l = c.couches - 1; l >= 0; l--) {
        float *courant = l == 0 ? a->encode : L_(a->res3, l - 1, btc);
        float *dcourant = l == 0 ? da->encode : L_(da->res3, l - 1, btc);
        float *dres3 = L_(da->res3, l, btc);
        // res3 = res2 + fcproj
        float *dres2 = L_(da->res2, l, btc), *dfcp = L_(da->fcproj, l, btc);
        for (size_t i = 0; i < btc; i++) {
            dres2[i] += dres3[i];
            dfcp[i] += dres3[i];
        }
        matmul_arriere(L_(da->fch_gelu, l, btc * 4), L_(r->g[FCPW], l, (size_t)C * 4 * C), L_(r->g[FCPB], l, C),
                       dfcp, L_(a->fch_gelu, l, btc * 4), L_(r->t[FCPW], l, (size_t)C * 4 * C), BT, 4 * C, C);
        gelu_arriere(L_(da->fch, l, btc * 4), L_(a->fch, l, btc * 4), L_(da->fch_gelu, l, btc * 4), btc * 4);
        matmul_arriere(L_(da->ln2, l, btc), L_(r->g[FCW], l, (size_t)4 * C * C), L_(r->g[FCB], l, 4 * C),
                       L_(da->fch, l, btc * 4), L_(a->ln2, l, btc), L_(r->t[FCW], l, (size_t)4 * C * C), BT, C, 4 * C);
        norme_arriere(dres2, L_(r->g[LN2W], l, C), L_(r->g[LN2B], l, C), L_(da->ln2, l, btc), L_(a->res2, l, btc),
                      L_(r->t[LN2W], l, C), L_(a->ln2_moy, l, BT), L_(a->ln2_rstd, l, BT), BT, C);
        // res2 = courant + attproj
        float *dproj = L_(da->attproj, l, btc);
        for (size_t i = 0; i < btc; i++) {
            dcourant[i] += dres2[i];
            dproj[i] += dres2[i];
        }
        matmul_arriere(L_(da->atty, l, btc), L_(r->g[PROJW], l, (size_t)C * C), L_(r->g[PROJB], l, C), dproj,
                       L_(a->atty, l, btc), L_(r->t[PROJW], l, (size_t)C * C), BT, C, C);
        attention_arriere(L_(da->qkv, l, btc * 3), L_(da->preatt, l, att), L_(da->att, l, att), L_(da->atty, l, btc),
                          L_(a->qkv, l, btc * 3), L_(a->att, l, att), B, T, C, NH,
                          r->carreaux_lot && r->images ? (r->carreaux_lot < T ? r->carreaux_lot : T) : 0);
        matmul_arriere(L_(da->ln1, l, btc), L_(r->g[QKVW], l, (size_t)3 * C * C), L_(r->g[QKVB], l, 3 * C),
                       L_(da->qkv, l, btc * 3), L_(a->ln1, l, btc), L_(r->t[QKVW], l, (size_t)3 * C * C), BT, C, 3 * C);
        norme_arriere(dcourant, L_(r->g[LN1W], l, C), L_(r->g[LN1B], l, C), L_(da->ln1, l, btc), courant,
                      L_(r->t[LN1W], l, C), L_(a->ln1_moy, l, BT), L_(a->ln1_rstd, l, BT), BT, C);
    }
    if (r->carreaux_lot && r->images) yeux_arriere(r, da->encode, entrees, B, T);
    else plongement_arriere(r->g[WTE], r->g[WPE], da->encode, entrees, B, T, C);
}

float reseau_perte_et_gradients(Reseau *r, const uint16_t *entrees, const uint16_t *cibles, int B, int T) {
    Acts a, da;
    preparer_acts(r, B, T, &a, &da);
    float perte = avant(r, &a, entrees, cibles, B, T);
    memset(r->gradients, 0, r->nb_parametres * sizeof(float));
    arriere(r, &a, &da, entrees, cibles, B, T);
    return perte;
}

// ---------------------------------------------------------
// Apprentissage : AdamW (la descente de gradient de ton réseau XOR,
// avec une "inertie" par poids qui la rend bien plus efficace)
// ---------------------------------------------------------
float reseau_apprendre(Reseau *r, const uint16_t *entrees, const uint16_t *cibles, int B, int T,
                       float taux, float decroissance) {
    float perte = reseau_perte_et_gradients(r, entrees, cibles, B, T);

    // on limite la taille totale du gradient (évite les sauts brutaux)
    double norme2 = 0;
    for (size_t i = 0; i < r->nb_parametres; i++) norme2 += (double)r->gradients[i] * r->gradients[i];
    float norme = (float)sqrt(norme2);
    float facteur = norme > 1.0f ? 1.0f / norme : 1.0f;

    r->etape++;
    const float b1 = 0.9f, b2 = 0.95f, eps = 1e-8f;
    float corr1 = 1.0f - powf(b1, (float)r->etape), corr2 = 1.0f - powf(b2, (float)r->etape);
    size_t debut = 0;
    for (int ti = 0; ti < NB_TENSEURS; ti++) {
        // pas de décroissance des poids pour les biais et les normalisations
        int avec_decroissance = ti == WTE || ti == WPE || ti == QKVW || ti == PROJW || ti == FCW || ti == FCPW || ti == CARW || ti == CV2W;
        float wd = avec_decroissance ? decroissance : 0.0f;
        size_t n = r->tailles[ti];
#pragma omp parallel for
        for (size_t i = debut; i < debut + n; i++) {
            float g = r->gradients[i] * facteur;
            r->m[i] = b1 * r->m[i] + (1 - b1) * g;
            r->v[i] = b2 * r->v[i] + (1 - b2) * g * g;
            float mh = r->m[i] / corr1, vh = r->v[i] / corr2;
            r->parametres[i] -= taux * (mh / (sqrtf(vh) + eps) + wd * r->parametres[i]);
        }
        debut += n;
    }
    return perte;
}

float reseau_evaluer(Reseau *r, const uint16_t *entrees, const uint16_t *cibles, int B, int T) {
    Acts a;
    preparer_acts(r, B, T, &a, NULL);
    return avant(r, &a, entrees, cibles, B, T);
}

const float *reseau_predire(Reseau *r, const uint16_t *jetons, int n) {
    if (n <= 0) return NULL;
    if (n > r->cfg.contexte) {
        jetons += n - r->cfg.contexte;
        n = r->cfg.contexte;
    }
    Acts a;
    preparer_acts(r, 1, n, &a, NULL);
    avant(r, &a, jetons, NULL, 1, n);
    memcpy(r->probs_suivant, a.probs + (size_t)(n - 1) * r->cfg.vocab, r->cfg.vocab * sizeof(float));
    return r->probs_suivant;
}

// ---------------------------------------------------------
// Lecture rapide, jeton par jeton : chaque nouveau jeton ne refait que ses
// propres calculs et réutilise les clés et valeurs des positions précédentes.
// ---------------------------------------------------------
static void matmul_ligne(float *out, const float *x, const float *w, const float *biais, int C, int OC) {
#pragma omp parallel for if (OC >= 256)
    for (int j = 0; j < OC; j++) {
        const float *wr = w + (size_t)j * C;
        float s = biais ? biais[j] : 0.0f;
#pragma omp simd reduction(+ : s)
        for (int k = 0; k < C; k++) s += x[k] * wr[k];
        out[j] = s;
    }
}

const float *reseau_lire_debut(Reseau *r, const uint16_t *jetons, int n) {
    Config c = r->cfg;
    if (n <= 0 || n > c.contexte) return NULL;
    Acts a;
    preparer_acts(r, 1, n, &a, NULL);
    avant(r, &a, jetons, NULL, 1, n);
    size_t C = c.largeur, btc = (size_t)n * C;
    if (r->cache == NULL) {
        r->cache = alloc_ok(malloc((size_t)c.couches * c.contexte * 2 * C * sizeof(float)));
        r->tampon = alloc_ok(malloc((11 * C + (size_t)c.vocab + (size_t)c.contexte) * sizeof(float)));
    }
    for (int l = 0; l < c.couches; l++)
        for (int t = 0; t < n; t++)
            memcpy(r->cache + ((size_t)l * c.contexte + t) * 2 * C, L_(a.qkv, l, btc * 3) + (size_t)t * 3 * C + C,
                   2 * C * sizeof(float));
    r->cache_n = n;
    memcpy(r->probs_suivant, a.probs + (size_t)(n - 1) * c.vocab, c.vocab * sizeof(float));
    return r->probs_suivant;
}

const float *reseau_lire_suivant(Reseau *r, uint16_t jeton) {
    Config c = r->cfg;
    int t = r->cache_n, C = c.largeur, NH = c.tetes, hs = C / NH, V = c.vocab;
    if (r->cache == NULL || t >= c.contexte || jeton >= V) return NULL;
    float *x = r->tampon, *ln = x + C, *qkv = ln + C, *y = qkv + 3 * C, *tmp = y + C, *h4 = tmp + C;
    float *logits = h4 + 4 * C, *sc = logits + V, moy, rstd;
    const float *we = r->t[WTE] + (size_t)jeton * C, *wp = r->t[WPE] + (size_t)t * C;
    for (int i = 0; i < C; i++) x[i] = we[i] + wp[i];
    float echelle = 1.0f / sqrtf((float)hs);
    for (int l = 0; l < c.couches; l++) {
        float *cache = r->cache + (size_t)l * c.contexte * 2 * C;
        norme_avant(ln, &moy, &rstd, x, L_(r->t[LN1W], l, C), L_(r->t[LN1B], l, C), 1, C);
        matmul_ligne(qkv, ln, L_(r->t[QKVW], l, (size_t)3 * C * C), L_(r->t[QKVB], l, 3 * C), C, 3 * C);
        memcpy(cache + (size_t)t * 2 * C, qkv + C, 2 * C * sizeof(float));
        for (int h = 0; h < NH; h++) {
            const float *q = qkv + h * hs;
            float maxi = -1e30f, somme = 0;
            for (int t2 = 0; t2 <= t; t2++) {
                const float *k = cache + (size_t)t2 * 2 * C + h * hs;
                float s = 0;
                for (int i = 0; i < hs; i++) s += q[i] * k[i];
                sc[t2] = s * echelle;
                if (sc[t2] > maxi) maxi = sc[t2];
            }
            for (int t2 = 0; t2 <= t; t2++) somme += (sc[t2] = expf(sc[t2] - maxi));
            float *o = y + h * hs;
            for (int i = 0; i < hs; i++) o[i] = 0;
            for (int t2 = 0; t2 <= t; t2++) {
                const float *v = cache + (size_t)t2 * 2 * C + C + h * hs;
                float p = sc[t2] / somme;
                for (int i = 0; i < hs; i++) o[i] += p * v[i];
            }
        }
        matmul_ligne(tmp, y, L_(r->t[PROJW], l, (size_t)C * C), L_(r->t[PROJB], l, C), C, C);
        for (int i = 0; i < C; i++) x[i] += tmp[i];
        norme_avant(ln, &moy, &rstd, x, L_(r->t[LN2W], l, C), L_(r->t[LN2B], l, C), 1, C);
        matmul_ligne(h4, ln, L_(r->t[FCW], l, (size_t)4 * C * C), L_(r->t[FCB], l, 4 * C), C, 4 * C);
        for (int i = 0; i < 4 * C; i++) {
            float u = h4[i];
            h4[i] = 0.5f * u * (1.0f + tanhf(RAC_2_SUR_PI * (u + 0.044715f * u * u * u)));
        }
        matmul_ligne(tmp, h4, L_(r->t[FCPW], l, (size_t)C * 4 * C), L_(r->t[FCPB], l, C), 4 * C, C);
        for (int i = 0; i < C; i++) x[i] += tmp[i];
    }
    norme_avant(ln, &moy, &rstd, x, r->t[LNFW], r->t[LNFB], 1, C);
    matmul_ligne(logits, ln, r->t[WTE], NULL, C, V);
    softmax(r->probs_suivant, logits, 1, V);
    r->cache_n = t + 1;
    return r->probs_suivant;
}
