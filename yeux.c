// =========================================================
//  Les yeux de Cain : lire une ligne d'écriture manuscrite
// ---------------------------------------------------------
//  Une ligne (48 x 1024 pixels au plus, voir ecriture/commun.py)
//  est découpée en 192 carreaux de 16x16. Chaque carreau entre
//  dans le réseau comme un jeton (reseau_creer_yeux), puis le
//  réseau écrit le texte en LaTeX, caractère par caractère.
//
//    ./cain entrainer-ecriture [--heures 8] [--taille petit]
//    ./cain lire copie.pdf ligne.png ...
//    ./cain lire --controle      mesure sur tes 230 lignes de contrôle
// =========================================================
#include "yeux.h"
#include "reseau.h"

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define HAUT 48
#define LARG 1024
#define CAR 8                               // une bande tous les 8 pixels
#define BANDE 16                            // chaque bande fait 16 pixels de large (elles se chevauchent)
#define RANGS 1                             // la bande couvre toute la hauteur : elle voit la lettre entière
#define NB_CAR (LARG / CAR)                 // 128 bandes au plus
#define TAILLE_CAR (HAUT * BANDE)           // 768 pixels
#define VOCAB 160
#define MAX_TEXTE 160
#define CONTEXTE (NB_CAR + 2 + MAX_TEXTE)
#define RIEN 0
#define DEBUT 1
#define FIN 2
#define MASQUE UINT16_MAX

#define FICHIER_YEUX     "cerveau/yeux.bin"
#define FICHIER_CONTROLE "ecriture/donnees/controle.bin"
#define FICHIER_VRAIES   "ecriture/donnees/vraies.bin"
#define FICHIER_ALPHABET "ecriture/alphabet.txt"

typedef struct {
    int w, n;
    uint8_t img[HAUT * LARG];
    uint16_t jetons[MAX_TEXTE];
} Ligne;

static void *alloue(size_t n) {
    void *p = calloc(1, n);
    if (!p) {
        fprintf(stderr, "Cain : plus de mémoire disponible.\n");
        exit(1);
    }
    return p;
}

static double horloge(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

// lit un échantillon du flux (format de ecriture/commun.py) ; 0 à la fin
static int lire_ligne(FILE *f, Ligne *l) {
    uint16_t t[2];
    if (fread(t, 2, 2, f) != 2) return 0;
    l->w = t[0];
    l->n = t[1];
    if (l->w < 1 || l->w > LARG || l->n > 4096) return 0;
    uint8_t *tmp = alloue((size_t)HAUT * l->w);
    int ok = fread(tmp, 1, (size_t)HAUT * l->w, f) == (size_t)HAUT * l->w;
    for (int y = 0; ok && y < HAUT; y++) memcpy(l->img + y * LARG, tmp + y * l->w, l->w);
    free(tmp);
    if (!ok) return 0;
    uint16_t j;
    int garde = 0;
    for (int k = 0; k < l->n; k++) {
        if (fread(&j, 2, 1, f) != 1) return 0;
        if (garde < MAX_TEXTE && j < VOCAB) l->jetons[garde++] = j;
    }
    l->n = garde;
    return 1;
}

// ---------------------------------------------------------
// Déformations de tes lignes pendant l'apprentissage : chaque fois qu'une de tes lignes
// revient, elle est un peu différente (penchée, plus large ou plus serrée, trait plus gras
// ou plus fin, décalée, plus pâle). Le texte ne change pas : Cain apprend ton écriture,
// pas les images exactes qu'il a déjà vues.
// ---------------------------------------------------------
static float hasard(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }

static void deformer(Ligne *l) {
    static _Thread_local uint8_t src[HAUT * LARG];
    int w = l->w;
    if (w < 4) return;
    memcpy(src, l->img, sizeof src);
    float penche = hasard(-0.35f, 0.35f);                 // inclinaison (décalage horizontal par pixel de hauteur)
    float sx = hasard(0.82f, 1.18f);                      // plus large / plus serrée
    float sy = hasard(0.85f, 1.08f);                      // un peu plus petite ou plus grande
    float ty = hasard(-2.5f, 2.5f);                       // décalage vertical
    float contraste = hasard(0.65f, 1.0f);
    float marge = fabsf(penche) * HAUT / 2;
    int nw = (int)(w * sx + 2 * marge + 0.5f);
    if (nw > LARG) nw = LARG;
    if (nw < 1) nw = 1;
    float cy = HAUT / 2.0f;
    for (int y = 0; y < HAUT; y++)
        for (int x = 0; x < nw; x++) {
            float ys = (y - cy - ty) / sy + cy;
            float xs = (x - marge + penche * (y - cy)) / sx;
            int x0 = (int)floorf(xs), y0 = (int)floorf(ys);
            float fx = xs - x0, fy = ys - y0, v = 0;
            for (int q = 0; q < 4; q++) {
                int xx = x0 + (q & 1), yy = y0 + (q >> 1);
                if (xx < 0 || xx >= w || yy < 0 || yy >= HAUT) continue;
                v += src[yy * LARG + xx] * ((q & 1) ? fx : 1 - fx) * ((q >> 1) ? fy : 1 - fy);
            }
            l->img[y * LARG + x] = (uint8_t)(v * contraste + 0.5f);
        }
    int trait = rand() % 4;                               // 0 : gras, 1 : fin, 2-3 : tel quel
    if (trait == 0) {
        memcpy(src, l->img, sizeof src);
        for (int y = 0; y < HAUT; y++)
            for (int x = 0; x < nw; x++) {
                int m = src[y * LARG + x];
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int yy = y + dy, xx = x + dx;
                        if (yy < 0 || yy >= HAUT || xx < 0 || xx >= nw || (dy && dx)) continue;
                        int v = src[yy * LARG + xx] * 3 / 4;
                        if (v > m) m = v;
                    }
                l->img[y * LARG + x] = (uint8_t)m;
            }
    } else if (trait == 1) {
        for (int y = 0; y < HAUT; y++)
            for (int x = 0; x < nw; x++) {
                float v = l->img[y * LARG + x] / 255.0f;
                l->img[y * LARG + x] = (uint8_t)(255.0f * v * v + 0.5f);
            }
    }
    l->w = nw;
}

// colonnes de carreaux utiles : le papier vide à droite d'une ligne courte est sauté
static int colonnes(const Ligne *l) { return l->w < CAR ? 1 : (l->w + CAR - 1) / CAR; }

// image -> bandes verticales (toute la hauteur, 16 pixels de large, une tous les 8 pixels), valeurs 0..1
static void carreaux(const Ligne *l, float *out, int ncol) {
    for (int cx = 0; cx < ncol; cx++) {
        float *o = out + (size_t)cx * TAILLE_CAR;
        for (int y = 0; y < HAUT; y++)
            for (int dx = 0; dx < BANDE; dx++) {
                int x = cx * CAR - (BANDE - CAR) / 2 + dx;
                o[y * BANDE + dx] = x >= 0 && x < l->w ? l->img[y * LARG + x] / 255.0f : 0.0f;
            }
    }
}

// ---------------------------------------------------------
// Alphabet (ecriture/alphabet.txt : un symbole UTF-8 par ligne)
// ---------------------------------------------------------
static char alphabet[VOCAB][8];
static int nb_symboles = 0;
static char visible[VOCAB];          // le symbole laisse-t-il de l'encre ?
static char marque[VOCAB];           // « ↑ » / « ↓ » / « ⌋ » : exposant, indice, retour à la ligne

static int charger_alphabet(void) {
    FILE *f = fopen(FICHIER_ALPHABET, "r");
    if (!f) {
        fprintf(stderr, "Fichier %s absent : lance Cain depuis le dossier du dépôt.\n", FICHIER_ALPHABET);
        return -1;
    }
    char tampon[64];
    nb_symboles = 0;
    while (nb_symboles < VOCAB - 3 && fgets(tampon, sizeof tampon, f)) {
        size_t n = strlen(tampon);
        if (n && tampon[n - 1] == '\n') tampon[--n] = 0;
        snprintf(alphabet[nb_symboles++], sizeof alphabet[0], "%.7s", tampon);
    }
    fclose(f);
    for (int k = 0; k < VOCAB; k++) {
        visible[k] = k >= 3 && k - 3 < nb_symboles;
        marque[k] = visible[k] && (!strcmp(alphabet[k - 3], "↑") || !strcmp(alphabet[k - 3], "↓") || !strcmp(alphabet[k - 3], "⌋"));
    }
    return 0;
}

static void texte(const uint16_t *j, int n, char *out, size_t cap) {
    size_t k = 0;
    out[0] = 0;
    for (int i = 0; i < n; i++) {
        if (j[i] < 3 || j[i] - 3 >= nb_symboles) continue;
        const char *s = alphabet[j[i] - 3];
        size_t l = strlen(s);
        if (k + l + 1 >= cap) break;
        memcpy(out + k, s, l);
        k += l;
        out[k] = 0;
    }
}

// ---------------------------------------------------------
// Lecture d'une ligne : le réseau écrit caractère par caractère
// ---------------------------------------------------------
static int lire_une_ctc(Reseau *r, const Ligne *l, float *img, uint16_t *sortie, uint16_t *ctc_sortie, int *n_ctc) {
    int nc = colonnes(l), P = nc * RANGS;
    carreaux(l, img, nc);
    reseau_images(r, img, P);
    uint16_t debut[NB_CAR + 1] = {0};
    debut[P] = DEBUT;
    const float *p = reseau_lire_debut(r, debut, P + 1);
    if (ctc_sortie) {                    // lecture par alignement : meilleur jeton de chaque carreau, sans répétitions ni « rien »
        int m = 0, prec = -1;
        for (int t = 0; t < P; t++) {
            const float *q = reseau_probs_position(r, t);
            int k = 0;
            for (int v = 1; v < VOCAB; v++)
                if (q[v] > q[k]) k = v;
            if (k != prec && k >= 3 && m < MAX_TEXTE) ctc_sortie[m++] = (uint16_t)k;
            prec = k;
        }
        *n_ctc = m;
        if (sortie) memcpy(sortie, ctc_sortie, sizeof(uint16_t) * m);   // la lecture, c'est l'alignement
        reseau_images(r, NULL, 0);
        return m;
    }
    int n = 0;
    while (p && n < MAX_TEXTE) {
        int meilleur = 0;
        for (int v = 1; v < VOCAB; v++)
            if (p[v] > p[meilleur]) meilleur = v;
        if (meilleur == FIN || meilleur <= DEBUT) break;
        sortie[n++] = (uint16_t)meilleur;
        p = reseau_lire_suivant(r, (uint16_t)meilleur);
    }
    reseau_images(r, NULL, 0);
    return n;
}

static int lire_une(Reseau *r, const Ligne *l, float *img, uint16_t *sortie) {
    return lire_une_ctc(r, l, img, sortie, NULL, NULL);
}

static int distance(const uint16_t *a, int na, const uint16_t *b, int nb) {
    int prec[MAX_TEXTE + 1], cour[MAX_TEXTE + 1];
    for (int j = 0; j <= nb; j++) prec[j] = j;
    for (int i = 1; i <= na; i++) {
        cour[0] = i;
        for (int j = 1; j <= nb; j++) {
            int c = prec[j - 1] + (a[i - 1] != b[j - 1]);
            if (prec[j] + 1 < c) c = prec[j] + 1;
            if (cour[j - 1] + 1 < c) c = cour[j - 1] + 1;
            cour[j] = c;
        }
        memcpy(prec, cour, sizeof(int) * (nb + 1));
    }
    return prec[nb];
}

// ---------------------------------------------------------
// Lignes de contrôle : ce que Cain lit vraiment de TON écriture
// ---------------------------------------------------------
static Ligne *controle = NULL;
static int nb_controle = 0;

static void charger_controle(void) {
    struct stat st;
    if (stat(FICHIER_CONTROLE, &st) != 0 && system("python3 ecriture/preparer.py --controle") != 0) return;
    FILE *f = fopen(FICHIER_CONTROLE, "rb");
    if (!f) return;
    int cap = 256;
    controle = alloue(sizeof(Ligne) * cap);
    while (nb_controle < cap && lire_ligne(f, &controle[nb_controle])) nb_controle++;
    fclose(f);
}

// Moitié des lignes transcrites (une sur deux) pour apprendre ton écriture avec le bon texte ;
// l'autre moitié reste pour mesurer (jamais apprise).
static Ligne *transcrites = NULL;
static int nb_transcrites = 0;
static void partager_controle(void) {
    if (nb_controle < 2) return;
    transcrites = alloue(sizeof(Ligne) * (nb_controle / 2 + 1));
    int garde = 0;
    for (int i = 0; i < nb_controle; i++) {
        if (i % 2 == 0) transcrites[nb_transcrites++] = controle[i];
        else controle[garde++] = controle[i];
    }
    nb_controle = garde;
}

// Tes autres lignes transcrites (ecriture/transcrites.tsv -> donnees/transcrites.bin) : apprises avec le bon texte
#define FICHIER_TRANSCRITES "ecriture/donnees/transcrites.bin"
static void charger_transcrites(void) {
    struct stat st, sb;
    if (stat("ecriture/transcrites.tsv", &st) == 0 && stat("ecriture/lignes", &sb) == 0 &&
        (stat(FICHIER_TRANSCRITES, &sb) != 0 || sb.st_mtime < st.st_mtime))
        if (system("python3 ecriture/preparer.py --transcrites") != 0) { /* on garde l'ancien fichier */ }
    FILE *f = fopen(FICHIER_TRANSCRITES, "rb");
    if (!f) return;
    int cap = nb_transcrites + 1024;
    Ligne *t = realloc(transcrites, sizeof(Ligne) * cap);
    if (!t) { fclose(f); return; }
    transcrites = t;
    for (;;) {
        if (nb_transcrites == cap) {
            cap *= 2;
            if (!(t = realloc(transcrites, sizeof(Ligne) * cap))) break;
            transcrites = t;
        }
        if (!lire_ligne(f, &transcrites[nb_transcrites])) break;
        nb_transcrites++;
    }
    fclose(f);
}

// Tes lettres et tes mots, découpés dans tes lignes transcrites (ecriture/morceaux.py) :
// Cain apprend d'abord à reconnaître chacune de tes lettres, pas seulement des lignes entières.
#define FICHIER_MORCEAUX "ecriture/donnees/morceaux.bin"
static Ligne *morceaux = NULL;
static int nb_morceaux = 0;
static void charger_morceaux(void) {
    FILE *f = fopen(FICHIER_MORCEAUX, "rb");
    if (!f) return;
    int cap = 4096;
    morceaux = alloue(sizeof(Ligne) * cap);
    for (;;) {
        if (nb_morceaux == cap) {
            Ligne *t = realloc(morceaux, sizeof(Ligne) * cap * 2);
            if (!t) break;
            morceaux = t;
            cap *= 2;
        }
        if (!lire_ligne(f, &morceaux[nb_morceaux])) break;
        nb_morceaux++;
    }
    fclose(f);
}

static Ligne *fabriquees = NULL;      // lignes fabriquées mises de côté (jamais apprises)
static int nb_fabriquees = 0;

// Mesure : erreurs par caractère sur les `combien` premières lignes d'un jeu
static double mesurer_jeu(Reseau *r, const Ligne *jeu, int nb_jeu, const char *nom, int combien, int exemples) {
    if (combien > nb_jeu) combien = nb_jeu;
    if (combien <= 0) return -1;
    (void)nom;
    float *img = alloue(sizeof(float) * NB_CAR * TAILLE_CAR);
    uint16_t lu[MAX_TEXTE], lc[MAX_TEXTE];
    long erreurs = 0, total = 0, erreurs_ctc = 0, erreurs_pos = 0, total_pos = 0;
    int parfaites = 0, parfaites_ctc = 0, nc = 0;
    uint16_t sa[MAX_TEXTE], sb[MAX_TEXTE];
    char a[1024], b[1024];
    for (int i = 0; i < combien; i++) {
        int n = lire_une_ctc(r, &jeu[i], img, lu, lc, &nc);
        // le score compte les signes dessinés (sans les marques de hauteur, comme avant) ;
        // les marques sont comptées à part : « avec les positions »
        int na = 0, nb = 0, nl = 0;
        for (int k = 0; k < jeu[i].n; k++) if (!marque[jeu[i].jetons[k]]) sa[na++] = jeu[i].jetons[k];
        for (int k = 0; k < nc; k++) if (!marque[lc[k]]) sb[nb++] = lc[k];
        for (int k = 0; k < n; k++) if (!marque[lu[k]]) lu[nl++] = lu[k];
        int d = distance(sa, na, lu, nl), dc = distance(sa, na, sb, nb), dp = distance(jeu[i].jetons, jeu[i].n, lc, nc);
        erreurs_ctc += dc > na ? na : dc;
        parfaites_ctc += dc == 0;
        erreurs += d > na ? na : d;
        total += na;
        erreurs_pos += dp > jeu[i].n ? jeu[i].n : dp;
        total_pos += jeu[i].n;
        parfaites += d == 0;
        if (i < exemples) {
            texte(jeu[i].jetons, jeu[i].n, a, sizeof a);
            texte(lc, nc, b, sizeof b);
            printf("   attendu : %s\n   lu      : %s\n", a, b);
        }
    }
    free(img);
    double taux = total ? (double)erreurs / total : 1.0;
    double tc = total ? (double)erreurs_ctc / total : 1.0;
    (void)parfaites;
    double tp = total_pos ? (double)erreurs_pos / total_pos : 1.0;
    printf("   %s : %d lignes, %.1f %% de caractères justes, %d lignes parfaites (avec exposants et indices : %.1f %%)\n",
           nom, combien, 100.0 * (1.0 - (tc > 1 ? 1 : tc)), parfaites_ctc, 100.0 * (1.0 - (tp > 1 ? 1 : tp)));
    fflush(stdout);
    return taux;
}
// Apport de l'image : perte avec la bonne image moins perte avec l'image d'une autre ligne.
// Proche de 0 = il devine sans lire ; plus c'est grand, plus il lit vraiment.
static void apport_image(Reseau *r) {
    if (nb_fabriquees < 2) return;
    float *img = alloue(sizeof(float) * NB_CAR * TAILLE_CAR);
    uint16_t in[CONTEXTE], cib[CONTEXTE];
    double vraie = 0, fausse = 0;
    for (int i = 0; i < nb_fabriquees; i++)
        for (int f = 0; f < 2; f++) {
            const Ligne *l = &fabriquees[i], *im = f ? &fabriquees[(i + 1) % nb_fabriquees] : l;
            int nc = colonnes(l) > colonnes(im) ? colonnes(l) : colonnes(im), P = nc * RANGS, T = P + 1 + l->n;
            memset(img, 0, sizeof(float) * NB_CAR * TAILLE_CAR);
            carreaux(im, img, colonnes(im) < nc ? colonnes(im) : nc);
            for (int t = 0; t < T; t++) in[t] = RIEN, cib[t] = MASQUE;
            in[P] = DEBUT;
            for (int k = 0; k < l->n; k++) in[P + 1 + k] = l->jetons[k], cib[P + k] = l->jetons[k];
            cib[P + l->n] = FIN;
            reseau_images(r, img, P);
            float perte = reseau_evaluer(r, in, cib, 1, T);
            reseau_images(r, NULL, 0);
            if (f) fausse += perte; else vraie += perte;
        }
    printf("   apport de l'image : perte %.3f avec la bonne image, %.3f avec une autre (écart %.3f)\n",
           vraie / nb_fabriquees, fausse / nb_fabriquees, (fausse - vraie) / nb_fabriquees);
    free(img);
}

// ---------------------------------------------------------
// Auto-apprentissage : Cain lit tes vraies lignes (non transcrites) et réapprend sur
// celles dont il est sûr. « Sûr » = ses deux lectures (mot à mot et alignée) sont d'accord.
// ---------------------------------------------------------
static volatile sig_atomic_t arret = 0;
typedef struct {
    uint16_t w, n;
    uint8_t *img;                     // HAUT * w
    uint16_t jetons[MAX_TEXTE];       // ce que Cain y a lu (si sure)
    char sure;
} Vraie;
static Vraie *vraies = NULL;
static int nb_vraies = 0, nb_sures = 0;

static void charger_vraies(void) {
    struct stat st;
    fflush(stdout);
    if (system("python3 ecriture/copies_bot.py") != 0) { /* jamais bloquant */ }   // copies envoyées au bot -> vraies lignes
    if (stat(FICHIER_VRAIES, &st) != 0 && system("python3 ecriture/preparer.py --vraies") != 0) return;
    FILE *f = fopen(FICHIER_VRAIES, "rb");
    if (!f) return;
    Ligne *l = alloue(sizeof(Ligne));
    int cap = 1024;
    vraies = alloue(sizeof(Vraie) * cap);
    while (lire_ligne(f, l)) {
        if (nb_vraies == cap) {
            cap *= 2;
            Vraie *v = realloc(vraies, sizeof(Vraie) * cap);
            if (!v) break;
            vraies = v;
        }
        Vraie *v = &vraies[nb_vraies++];
        v->w = (uint16_t)l->w;
        v->n = 0;
        v->sure = 0;
        v->img = alloue((size_t)HAUT * l->w);
        for (int y = 0; y < HAUT; y++) memcpy(v->img + (size_t)y * l->w, l->img + y * LARG, l->w);
    }
    free(l);
    fclose(f);
}

static void vraie_vers_ligne(const Vraie *v, Ligne *l) {
    l->w = v->w;
    l->n = v->n;
    for (int y = 0; y < HAUT; y++) memcpy(l->img + y * LARG, v->img + (size_t)y * v->w, v->w);
    memcpy(l->jetons, v->jetons, sizeof(uint16_t) * v->n);
}

// Lecture jugée sûre ? (texte non vide, pas tronqué, et les deux lectures d'accord à 90 %)
static int lecture_sure(const uint16_t *lu, int n, const uint16_t *lc, int nc) {
    if (n < 3 || n >= MAX_TEXTE - 1 || nc < 3) return 0;
    uint16_t vis[MAX_TEXTE];
    int m = 0;
    for (int k = 0; k < n; k++)
        if (visible[lu[k]]) vis[m++] = lu[k];
    if (m < 3) return 0;
    int d = distance(vis, m, lc, nc);
    return d * 10 <= (m > nc ? m : nc);
}

// Relit toutes les vraies lignes. Sur les lignes de contrôle (dont on connaît le texte),
// vérifie aussi que les lectures jugées sûres sont vraiment justes.
static void etiqueter(Reseau *r) {
    // En pause : il faut d'abord qu'il lise juste tes lignes de contrôle, sinon il apprendrait ses propres fautes.
    nb_sures = 0;
    if (nb_vraies >= 0) return;
    double t0 = horloge();
    float *img = alloue(sizeof(float) * NB_CAR * TAILLE_CAR);
    Ligne *l = alloue(sizeof(Ligne));
    uint16_t lu[MAX_TEXTE], lc[MAX_TEXTE];
    int nc = 0;
    nb_sures = 0;
    for (int i = 0; i < nb_vraies && !arret; i++) {
        Vraie *v = &vraies[i];
        v->n = 0;
        vraie_vers_ligne(v, l);
        int n = lire_une_ctc(r, l, img, lu, lc, &nc);
        v->sure = (char)lecture_sure(lu, n, lc, nc);
        if (v->sure) {
            v->n = (uint16_t)n;
            memcpy(v->jetons, lu, sizeof(uint16_t) * n);
            nb_sures++;
        }
    }
    long err = 0, tot = 0;
    int ctl = 0;
    for (int i = 0; i < nb_controle; i++) {
        int n = lire_une_ctc(r, &controle[i], img, lu, lc, &nc);
        if (!lecture_sure(lu, n, lc, nc)) continue;
        ctl++;
        int d = distance(controle[i].jetons, controle[i].n, lu, n);
        err += d > controle[i].n ? controle[i].n : d;
        tot += controle[i].n;
    }
    printf("   auto-apprentissage : %d de tes %d lignes lues avec assurance (%.0f s)\n", nb_sures, nb_vraies, horloge() - t0);
    if (ctl)
        printf("   contrôle de cette assurance : %d lignes de contrôle jugées sûres, %.1f %% de caractères justes\n", ctl,
               100.0 * (1.0 - (double)err / tot));
    else
        printf("   contrôle de cette assurance : aucune ligne de contrôle jugée sûre pour l'instant\n");
    fflush(stdout);
    free(img);
    free(l);
}

static double mesurer(Reseau *r, int combien, int exemples) {
    apport_image(r);
    if (nb_fabriquees) mesurer_jeu(r, fabriquees, nb_fabriquees, "lignes fabriquées (jamais vues)", nb_fabriquees, 0);
    return mesurer_jeu(r, controle, nb_controle, "TON écriture (contrôle)", combien, exemples);
}

// ---------------------------------------------------------
// ./cain entrainer-ecriture
// ---------------------------------------------------------
static void sur_ctrl_c(int s) {
    (void)s;
    arret = 1;
}

static Reseau *ouvrir(const char *taille) {
    Reseau *r = reseau_charger(FICHIER_YEUX);
    if (r && reseau_nb_carreaux(r) == NB_CAR && reseau_taille_carreau(r) == TAILLE_CAR) {
        printf("Cain reprend ses yeux : %s (%zu paramètres, %ld étapes déjà faites)\n", FICHIER_YEUX,
               reseau_nb_parametres(r), reseau_etape(r));
        return r;
    }
    if (r) {   // yeux d'une version précédente (découpage différent) : mis de côté, on repart de zéro
        reseau_liberer(r);
        if (rename(FICHIER_YEUX, "cerveau/yeux_ancien.bin") != 0) {
            fprintf(stderr, "%s vient d'une ancienne version et je n'arrive pas à le mettre de côté.\n", FICHIER_YEUX);
            return NULL;
        }
        printf("Anciens yeux mis de côté dans cerveau/yeux_ancien.bin (découpage de l'image différent).\n");
    }
    Config c = {VOCAB, CONTEXTE, 6, 8, 256};
    if (taille && !strcmp(taille, "mini")) c = (Config){VOCAB, CONTEXTE, 4, 6, 192};
    else if (taille && !strcmp(taille, "moyen")) c = (Config){VOCAB, CONTEXTE, 8, 8, 384};
    else if (taille && strcmp(taille, "petit")) {
        fprintf(stderr, "Taille inconnue : mini, petit ou moyen.\n");
        return NULL;
    }
    r = reseau_creer_yeux(c, TAILLE_CAR, NB_CAR, (uint64_t)time(NULL));
    if (r) printf("Nouveaux yeux : %d couches, largeur %d, %zu paramètres\n", c.couches, c.largeur,
                  reseau_nb_parametres(r));
    return r;
}

int entrainer_ecriture(double heures, const char *taille, int lot) {
    setvbuf(stdout, NULL, _IOLBF, 0);   // chaque ligne affichée tout de suite, même redirigée vers un fichier
    if (charger_alphabet()) return 1;
    mkdir("cerveau", 0755);
    if (system("python3 ecriture/envoyer.py --recuperer") != 0) { /* jamais bloquant */ }   // cerveau le plus avancé (PC ou serveur)
    Reseau *r = ouvrir(taille);
    if (!r) return 1;
    charger_controle();
    partager_controle();
    charger_transcrites();
    if (nb_transcrites) printf("%d de tes lignes transcrites pour apprendre ton écriture\n", nb_transcrites);
    charger_morceaux();
    if (nb_morceaux) printf("%d de tes lettres et mots découpés dans tes copies (35 %% de chaque lot)\n", nb_morceaux);
    if (nb_controle) printf("%d lignes de contrôle (jamais apprises, seulement pour mesurer)\n", nb_controle);
    else printf("Pas de lignes de contrôle : pas de mesure sur ton écriture (voir ecriture/preparer.py).\n");
    charger_vraies();
    if (nb_vraies) printf("%d de tes vraies lignes pour l'auto-apprentissage (relues toutes les 30 minutes)\n", nb_vraies);
    else printf("Pas de vraies lignes : pas d'auto-apprentissage (lance ecriture/decouper.py sur tes copies).\n");

    long nproc = sysconf(_SC_NPROCESSORS_ONLN);
    char cmd[256];
    snprintf(cmd, sizeof cmd, "python3 ecriture/synthese.py --flux --processus %ld --graine %ld 2>/dev/null", nproc > 8 ? 3L : nproc > 3 ? 2L : 1L,
             (long)time(NULL));
    FILE *flux = popen(cmd, "r");
    if (!flux) {
        perror("python3");
        return 1;
    }
    signal(SIGINT, sur_ctrl_c);
    if (lot < 1) lot = 16;
    // on lit 8 lots d'avance et on les range par largeur : moins de papier vide calculé
    int reserve = 8 * lot, pris = reserve;
    char *vient_de_toi = alloue((size_t)reserve);
    if (getenv("CAIN_APERCU") && nb_transcrites) {        // aperçu des déformations : apercu_deformations.pgm
        FILE *f = fopen("ecriture/apercu_deformations.pgm", "wb");
        Ligne *d = alloue(sizeof(Ligne));
        if (f) {
            fprintf(f, "P5 %d %d 255\n", LARG, HAUT * 12);
            for (int i = 0; i < 12; i++) {
                *d = transcrites[(i / 4) * 97 % nb_transcrites];
                if (i % 4) deformer(d);
                for (int y = 0; y < HAUT; y++) {
                    uint8_t rangee[LARG];
                    for (int x = 0; x < LARG; x++) rangee[x] = x < d->w ? 255 - d->img[y * LARG + x] : 200;
                    fwrite(rangee, 1, LARG, f);
                }
            }
            fclose(f);
        }
        free(d);
        printf("Aperçu écrit dans ecriture/apercu_deformations.pgm\n");
        return 0;
    }
    Ligne *l = alloue(sizeof(Ligne) * reserve);
    Ligne **ordre = alloue(sizeof(Ligne *) * reserve);
    float *img = alloue(sizeof(float) * (size_t)lot * NB_CAR * TAILLE_CAR);
    uint16_t *in = alloue(sizeof(uint16_t) * (size_t)lot * CONTEXTE), *cib = alloue(sizeof(uint16_t) * (size_t)lot * CONTEXTE);
    uint16_t *cib_ctc = alloue(sizeof(uint16_t) * (size_t)lot * MAX_TEXTE);
    int *long_ctc = alloue(sizeof(int) * lot);
    double somme_ctc = 0;

    srand((unsigned)time(NULL));
    printf("Apprentissage pendant %.1f h (Ctrl+C pour arrêter proprement ; il reprendra où il en était).\n", heures);
    double t0 = horloge(), dernier_save = t0, derniere_mesure = t0, somme = 0;
    long lignes = 0, depart = reseau_etape(r);
    int nb = 0, ok = 1;
    fabriquees = alloue(sizeof(Ligne) * 40);
    while (nb_fabriquees < 40 && lire_ligne(flux, &fabriquees[nb_fabriquees])) nb_fabriquees++;
    if (reseau_etape(r) > 0) {
        mesurer(r, 30, 0);
        etiqueter(r);
    }
    double dernier_etiquetage = horloge();
    while (!arret && ok && horloge() - t0 < heures * 3600) {
        if (pris >= reserve) {
            for (int b = 0; b < reserve && ok; b++) ok = lire_ligne(flux, &l[b]);
            if (!ok) {
                if (!arret) fprintf(stderr, "Le générateur de lignes s'est arrêté (python3, numpy, pillow et matplotlib sont-ils installés ?)\n");
                break;
            }
            // ton écriture avec le bon texte : 15 % des lignes
            memset(vient_de_toi, 0, (size_t)reserve);
            if (nb_transcrites)
                for (int b = 0; b < reserve; b++)
                    if (rand() % 100 < (nb_transcrites > 1000 ? 40 : nb_transcrites > 300 ? 25 : 15))
                        l[b] = transcrites[rand() % nb_transcrites], vient_de_toi[b] = 1;
            // tes lettres et tes mots seuls : 35 % des exemples
            if (nb_morceaux)
                for (int b = 0; b < reserve; b++)
                    if (rand() % 100 < 35) l[b] = morceaux[rand() % nb_morceaux], vient_de_toi[b] = 1;
            // tes lignes et tes morceaux : déformés 8 fois sur 10 (les lignes fabriquées le sont déjà)
            for (int b = 0; b < reserve; b++)
                if (vient_de_toi[b] && rand() % 10 < 8) deformer(&l[b]);
            // auto-apprentissage : jusqu'à 30 % de vraies lignes, lues avec assurance
            if (nb_sures >= 20)
                for (int b = 0; b < reserve; b++) {
                    if (rand() % 10 >= 3) continue;
                    int k = rand() % nb_vraies;
                    for (int essai = 0; essai < nb_vraies && !vraies[k].sure; essai++) k = (k + 1) % nb_vraies;
                    if (vraies[k].sure) vraie_vers_ligne(&vraies[k], &l[b]);
                }
            for (int b = 0; b < reserve; b++) ordre[b] = &l[b];
            for (int a = 1; a < reserve; a++)           // tri par largeur
                for (int b = a; b > 0 && ordre[b]->w < ordre[b - 1]->w; b--) {
                    Ligne *x = ordre[b];
                    ordre[b] = ordre[b - 1];
                    ordre[b - 1] = x;
                }
            pris = 0;
        }
        Ligne **lt = ordre + pris;
        pris += lot;
        int maxn = 0, nc = 1;
        for (int b = 0; b < lot; b++) {
            if (lt[b]->n > maxn) maxn = lt[b]->n;
            if (colonnes(lt[b]) > nc) nc = colonnes(lt[b]);
        }
        // Cain lit par alignement seulement : chaque bande de l'image voit toute la ligne et dit quel
        // signe elle porte. Plus de texte écrit à la suite (il apprenait à deviner au lieu de lire,
        // et coûtait la moitié du calcul) : T = P.
        (void)maxn;
        int P = nc * RANGS, T = P;
        for (int b = 0; b < lot; b++) {
            carreaux(lt[b], img + (size_t)b * P * TAILLE_CAR, nc);
            uint16_t *e = in + (size_t)b * T, *c = cib + (size_t)b * T;
            for (int t = 0; t < T; t++) e[t] = RIEN, c[t] = MASQUE;
            uint16_t *y = cib_ctc + (size_t)b * MAX_TEXTE;
            int m = 0, rep = 0, place = colonnes(lt[b]) * RANGS;
            for (int k = 0; k < lt[b]->n; k++)
                if (visible[lt[b]->jetons[k]]) y[m++] = lt[b]->jetons[k];
            for (int k = 1; k < m; k++) rep += y[k] == y[k - 1];
            if (m + rep > place) {           // trop serré avec les marques de hauteur : cette ligne s'apprend sans
                int m2 = 0;
                for (int k = 0; k < m; k++) if (!marque[y[k]]) y[m2++] = y[k];
                m = m2;
            }
            long_ctc[b] = m;
        }
        // taux : montée douce sur 500 étapes, puis descente en cosinus sur la durée prévue
        long e = reseau_etape(r);
        double avance = (horloge() - t0) / (heures * 3600);
        // décroissance sur les étapes de tout l'entraînement, pas sur la durée du run : avec des runs enchaînés,
        // repartir à 6e-4 à chaque run faisait remonter la perte (dents de scie) et défaisait une partie du travail
        double x = e / 800000.0; (void)avance;
        double taux = 6e-4 * (e < 500 ? (e + 1) / 500.0 : 1.0) * (0.1 + 0.9 * 0.5 * (1 + cos(M_PI * (x > 1 ? 1 : x))));
        reseau_images(r, img, P);
        reseau_ctc(r, cib_ctc, long_ctc, MAX_TEXTE, 1.0f);   // la lecture par alignement est la lecture principale
        somme += reseau_apprendre(r, in, cib, lot, T, (float)taux, 0.01f);
        somme_ctc += reseau_perte_ctc(r);
        reseau_ctc(r, NULL, NULL, 0, 0);
        reseau_images(r, NULL, 0);
        nb++;
        lignes += lot;
        if (nb % 20 == 0) {
            double dt = horloge() - t0;
            printf("étape %ld  perte %.3f  (alignement %.3f)  %.1f lignes/s  %.0f min\n", reseau_etape(r), somme / 20, somme_ctc / 20,
                   lignes / dt, dt / 60);
            fflush(stdout);
            somme = somme_ctc = 0;
        }
        if (horloge() - dernier_save > 600) {
            reseau_sauver(r, FICHIER_YEUX);
            dernier_save = horloge();
        }
        if (horloge() - derniere_mesure > 900) {
            mesurer(r, 30, 2);
            derniere_mesure = horloge();
        }
        if (horloge() - dernier_etiquetage > 1800) {
            etiqueter(r);
            dernier_etiquetage = horloge();
        }
    }
    pclose(flux);
    int res = reseau_sauver(r, FICHIER_YEUX);
    printf("%ld étapes de plus, enregistré dans %s%s\n", reseau_etape(r) - depart, FICHIER_YEUX, res ? " (ÉCHEC !)" : "");
    mesurer(r, nb_controle, 5);
    if (!res) {                          // tout seul : cerveau sur GitHub et dans le bot (Vercel)
        fflush(stdout);
        if (system("python3 ecriture/envoyer.py") != 0) printf("(l'envoi a raté : ./cain envoyer pour réessayer)\n");
    }
    free(fabriquees);
    free(vient_de_toi);
    free(l);
    free(ordre);
    free(cib_ctc);
    free(long_ctc);
    free(img);
    free(in);
    free(cib);
    reseau_liberer(r);
    return res != 0;
}

// ---------------------------------------------------------
// ./cain lire FICHIERS...   et   ./cain lire --controle
// ---------------------------------------------------------
int lire_ecriture(int n, char **fichiers) {
    if (charger_alphabet()) return 1;
    Reseau *r = reseau_charger(FICHIER_YEUX);
    if (!r || reseau_nb_carreaux(r) != NB_CAR) {
        fprintf(stderr, "Cain n'a pas encore d'yeux : lance d'abord ./cain entrainer-ecriture\n");
        reseau_liberer(r);
        return 1;
    }
    if (n == 1 && !strcmp(fichiers[0], "--controle")) {
        charger_controle();
        partager_controle();             // seulement la moitié jamais apprise
        double t = mesurer(r, nb_controle, 5);
        reseau_liberer(r);
        return t < 0;
    }
    size_t cap = 64;
    for (int i = 0; i < n; i++) cap += strlen(fichiers[i]) * 4 + 4;
    char *cmd = alloue(cap);
    strcpy(cmd, "python3 ecriture/preparer.py --flux");
    for (int i = 0; i < n; i++) {
        strcat(cmd, " '");
        for (const char *c = fichiers[i]; *c; c++) {
            if (*c == '\'') strcat(cmd, "'\\''");
            else strncat(cmd, c, 1);
        }
        strcat(cmd, "'");
    }
    FILE *flux = popen(cmd, "r");
    free(cmd);
    if (!flux) return 1;
    Ligne *l = alloue(sizeof(Ligne));
    float *img = alloue(sizeof(float) * NB_CAR * TAILLE_CAR);
    uint16_t lu[MAX_TEXTE];
    char s[1024];
    while (lire_ligne(flux, l)) {
        texte(lu, lire_une(r, l, img, lu), s, sizeof s);
        printf("%s\n", s);
        fflush(stdout);
    }
    int res = pclose(flux);
    free(l);
    free(img);
    reseau_liberer(r);
    return res != 0;
}

// ---------------------------------------------------------
// ./cain verifier : les yeux calculent-ils juste ?
// ---------------------------------------------------------
int verifier_yeux(void) {
    Config c = {20, 12, 2, 2, 8};
    int D = 16, P = 4, B = 2, T = 10;   // carreaux 4x4 : les filtres sont vérifiés aussi
    Reseau *r = reseau_creer_yeux(c, D, P, 7);
    size_t n = reseau_nb_parametres(r);
    float *p = reseau_parametres(r);
    srand(3);
    for (size_t i = 0; i < n; i++) p[i] += ((float)rand() / RAND_MAX - 0.5f) * 0.2f;
    float img[2 * 4 * 16];
    for (int i = 0; i < B * P * D; i++) img[i] = (float)rand() / RAND_MAX;
    uint16_t in[20], cib[20];
    for (int i = 0; i < B * T; i++) {
        in[i] = (uint16_t)(rand() % 20);
        cib[i] = i % T < P - 1 ? MASQUE : (uint16_t)(rand() % 20);
    }
    uint16_t yc[2 * 2] = {5, 7, 9, 9};
    int lc[2] = {2, 1};
    reseau_images(r, img, P);
    reseau_ctc(r, yc, lc, 2, 0.7f);
    reseau_perte_et_gradients(r, in, cib, B, T);
    float *ana = alloue(n * sizeof(float));
    for (size_t i = 0; i < n; i++) ana[i] = reseau_gradient(r, i);
    int testes = 0, mauvais = 0, coudes = 0;
    for (size_t i = 0; i < n; i++) {
        float s = p[i];
        double eps = 4e-3;
        p[i] = s + (float)eps;
        float lp = reseau_evaluer(r, in, cib, B, T);
        p[i] = s - (float)eps;
        float lm = reseau_evaluer(r, in, cib, B, T);
        p[i] = s;
        double num = (lp - lm) / (2 * eps);
        if (fabs(num - ana[i]) > 2e-4 + 0.02 * (fabs(num) + fabs(ana[i]))) {
            // un filtre ReLU / maximum peut changer de côté entre +eps et -eps (« coude ») :
            // on refait la mesure avec un pas deux fois plus petit ; si elle bouge, c'est un coude, pas une erreur
            p[i] = s + (float)(eps / 2);
            float lp2 = reseau_evaluer(r, in, cib, B, T);
            p[i] = s - (float)(eps / 2);
            float lm2 = reseau_evaluer(r, in, cib, B, T);
            p[i] = s;
            double num2 = (lp2 - lm2) / eps;
            if (fabs(num2 - num) > 2e-4 + 0.02 * (fabs(num) + fabs(num2)) || fabs(num2 - ana[i]) < 0.75 * fabs(num - ana[i]))
                coudes++;   // la mesure bouge, ou se rapproche du calcul quand le pas diminue
            else
                mauvais++;
        }
        testes++;
    }
    reseau_ctc(r, NULL, NULL, 0, 0);
    // lecture rapide = lecture complète ?
    double ecart = 0;
    reseau_images(r, img, P);
    const float *q = reseau_lire_debut(r, in, P + 1);
    float garde[20];
    for (int k = P + 1; k < T && q; k++) {
        memcpy(garde, q, sizeof garde);
        (void)garde;
        q = reseau_lire_suivant(r, in[k]);
        float rapide[20];
        memcpy(rapide, q, sizeof rapide);
        const float *complet = reseau_predire(r, in, k + 1);
        for (int v = 0; v < 20; v++) ecart = fmax(ecart, fabs(rapide[v] - complet[v]));
    }
    reseau_images(r, NULL, 0);
    printf("yeux : %d gradients vérifiés (%d sur un coude des filtres, ignorés) : %s ; lecture rapide : écart %.1e %s\n", testes, coudes,
           mauvais ? "ERREURS !" : "tous justes", ecart, ecart < 1e-4 ? "(juste)" : "(FAUX !)");
    free(ana);
    reseau_liberer(r);
    return mauvais != 0 || ecart >= 1e-4;
}
