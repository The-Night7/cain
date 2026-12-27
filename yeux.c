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
#define CAR 16
#define RANGS (HAUT / CAR)
#define NB_CAR (RANGS * (LARG / CAR))       // 192 carreaux
#define TAILLE_CAR (CAR * CAR)              // 256 pixels
#define VOCAB 160
#define MAX_TEXTE 160
#define CONTEXTE (NB_CAR + 2 + MAX_TEXTE)
#define RIEN 0
#define DEBUT 1
#define FIN 2
#define MASQUE UINT16_MAX

#define FICHIER_YEUX     "cerveau/yeux.bin"
#define FICHIER_CONTROLE "ecriture/donnees/controle.bin"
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

// colonnes de carreaux utiles : le papier vide à droite d'une ligne courte est sauté
static int colonnes(const Ligne *l) { return l->w < CAR ? 1 : (l->w + CAR - 1) / CAR; }

// image -> carreaux (colonne par colonne, de haut en bas), valeurs 0..1
static void carreaux(const Ligne *l, float *out, int ncol) {
    for (int cx = 0; cx < ncol; cx++)
        for (int ry = 0; ry < RANGS; ry++) {
            float *o = out + (size_t)(cx * RANGS + ry) * TAILLE_CAR;
            for (int dy = 0; dy < CAR; dy++)
                for (int dx = 0; dx < CAR; dx++) {
                    int x = cx * CAR + dx, y = ry * CAR + dy;
                    o[dy * CAR + dx] = x < l->w ? l->img[y * LARG + x] / 255.0f : 0.0f;
                }
        }
}

// ---------------------------------------------------------
// Alphabet (ecriture/alphabet.txt : un symbole UTF-8 par ligne)
// ---------------------------------------------------------
static char alphabet[VOCAB][8];
static int nb_symboles = 0;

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
static int lire_une(Reseau *r, const Ligne *l, float *img, uint16_t *sortie) {
    int nc = colonnes(l), P = nc * RANGS;
    carreaux(l, img, nc);
    reseau_images(r, img, P);
    uint16_t debut[NB_CAR + 1] = {0};
    debut[P] = DEBUT;
    const float *p = reseau_lire_debut(r, debut, P + 1);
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

static Ligne *fabriquees = NULL;      // lignes fabriquées mises de côté (jamais apprises)
static int nb_fabriquees = 0;

// Mesure : erreurs par caractère sur les `combien` premières lignes d'un jeu
static double mesurer_jeu(Reseau *r, const Ligne *jeu, int nb_jeu, const char *nom, int combien, int exemples) {
    if (combien > nb_jeu) combien = nb_jeu;
    if (combien <= 0) return -1;
    (void)nom;
    float *img = alloue(sizeof(float) * NB_CAR * TAILLE_CAR);
    uint16_t lu[MAX_TEXTE];
    long erreurs = 0, total = 0;
    int parfaites = 0;
    char a[1024], b[1024];
    for (int i = 0; i < combien; i++) {
        int n = lire_une(r, &jeu[i], img, lu);
        int d = distance(jeu[i].jetons, jeu[i].n, lu, n);
        erreurs += d > jeu[i].n ? jeu[i].n : d;
        total += jeu[i].n;
        parfaites += d == 0;
        if (i < exemples) {
            texte(jeu[i].jetons, jeu[i].n, a, sizeof a);
            texte(lu, n, b, sizeof b);
            printf("   attendu : %s\n   lu      : %s\n", a, b);
        }
    }
    free(img);
    double taux = total ? (double)erreurs / total : 1.0;
    printf("   %s : %d lignes, %.1f %% de caractères justes, %d lignes parfaites\n", nom, combien,
           100.0 * (1.0 - (taux > 1 ? 1 : taux)), parfaites);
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

static double mesurer(Reseau *r, int combien, int exemples) {
    apport_image(r);
    if (nb_fabriquees) mesurer_jeu(r, fabriquees, nb_fabriquees, "lignes fabriquées (jamais vues)", nb_fabriquees, 0);
    return mesurer_jeu(r, controle, nb_controle, "TON écriture (contrôle)", combien, exemples);
}

// ---------------------------------------------------------
// ./cain entrainer-ecriture
// ---------------------------------------------------------
static volatile sig_atomic_t arret = 0;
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
    if (r) {
        reseau_liberer(r);
        fprintf(stderr, "%s n'est pas un réseau de lecture : je n'y touche pas.\n", FICHIER_YEUX);
        return NULL;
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
    if (charger_alphabet()) return 1;
    mkdir("cerveau", 0755);
    Reseau *r = ouvrir(taille);
    if (!r) return 1;
    charger_controle();
    if (nb_controle) printf("%d lignes de contrôle (jamais apprises, seulement pour mesurer)\n", nb_controle);
    else printf("Pas de lignes de contrôle : pas de mesure sur ton écriture (voir ecriture/preparer.py).\n");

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
    Ligne *l = alloue(sizeof(Ligne) * reserve);
    Ligne **ordre = alloue(sizeof(Ligne *) * reserve);
    float *img = alloue(sizeof(float) * (size_t)lot * NB_CAR * TAILLE_CAR);
    uint16_t *in = alloue(sizeof(uint16_t) * (size_t)lot * CONTEXTE), *cib = alloue(sizeof(uint16_t) * (size_t)lot * CONTEXTE);

    srand((unsigned)time(NULL));
    printf("Apprentissage pendant %.1f h (Ctrl+C pour arrêter proprement ; il reprendra où il en était).\n", heures);
    double t0 = horloge(), dernier_save = t0, derniere_mesure = t0, somme = 0;
    long lignes = 0, depart = reseau_etape(r);
    int nb = 0, ok = 1;
    fabriquees = alloue(sizeof(Ligne) * 40);
    while (nb_fabriquees < 40 && lire_ligne(flux, &fabriquees[nb_fabriquees])) nb_fabriquees++;
    if (reseau_etape(r) > 0) mesurer(r, 30, 0);
    while (!arret && ok && horloge() - t0 < heures * 3600) {
        if (pris >= reserve) {
            for (int b = 0; b < reserve && ok; b++) ok = lire_ligne(flux, &l[b]);
            if (!ok) {
                fprintf(stderr, "Le générateur de lignes s'est arrêté (python3, numpy, pillow et matplotlib sont-ils installés ?)\n");
                break;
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
        int P = nc * RANGS, T = P + 1 + maxn;
        for (int b = 0; b < lot; b++) {
            carreaux(lt[b], img + (size_t)b * P * TAILLE_CAR, nc);
            uint16_t *e = in + (size_t)b * T, *c = cib + (size_t)b * T;
            for (int t = 0; t < T; t++) e[t] = RIEN, c[t] = MASQUE;
            e[P] = DEBUT;
            for (int k = 0; k < lt[b]->n; k++) {
                // un caractère précédent sur 4 est caché : impossible de deviner la suite, il faut lire l'image
                e[P + 1 + k] = rand() % 4 ? lt[b]->jetons[k] : RIEN;
                c[P + k] = lt[b]->jetons[k];
            }
            c[P + lt[b]->n] = FIN;
        }
        // taux : montée douce sur 500 étapes, puis descente en cosinus sur la durée prévue
        long e = reseau_etape(r);
        double avance = (horloge() - t0) / (heures * 3600);
        double taux = 6e-4 * (e < 500 ? (e + 1) / 500.0 : 1.0) * (0.1 + 0.9 * 0.5 * (1 + cos(M_PI * (avance > 1 ? 1 : avance))));
        reseau_images(r, img, P);
        somme += reseau_apprendre(r, in, cib, lot, T, (float)taux, 0.01f);
        reseau_images(r, NULL, 0);
        nb++;
        lignes += lot;
        if (nb % 50 == 0) {
            double dt = horloge() - t0;
            printf("étape %ld  perte %.3f  %.1f lignes/s  %.0f min\n", reseau_etape(r), somme / 50, lignes / dt, dt / 60);
            fflush(stdout);
            somme = 0;
        }
        if (horloge() - dernier_save > 600) {
            reseau_sauver(r, FICHIER_YEUX);
            dernier_save = horloge();
        }
        if (horloge() - derniere_mesure > 900) {
            mesurer(r, 30, 2);
            derniere_mesure = horloge();
        }
    }
    pclose(flux);
    int res = reseau_sauver(r, FICHIER_YEUX);
    printf("%ld étapes de plus, enregistré dans %s%s\n", reseau_etape(r) - depart, FICHIER_YEUX, res ? " (ÉCHEC !)" : "");
    mesurer(r, nb_controle, 5);
    free(fabriquees);
    free(l);
    free(ordre);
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
        double t = mesurer(r, nb_controle, nb_controle);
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
    int D = 6, P = 4, B = 2, T = 10;
    Reseau *r = reseau_creer_yeux(c, D, P, 7);
    size_t n = reseau_nb_parametres(r);
    float *p = reseau_parametres(r);
    srand(3);
    for (size_t i = 0; i < n; i++) p[i] += ((float)rand() / RAND_MAX - 0.5f) * 0.2f;
    float img[2 * 4 * 6];
    for (int i = 0; i < B * P * D; i++) img[i] = (float)rand() / RAND_MAX;
    uint16_t in[20], cib[20];
    for (int i = 0; i < B * T; i++) {
        in[i] = (uint16_t)(rand() % 20);
        cib[i] = i % T < P - 1 ? MASQUE : (uint16_t)(rand() % 20);
    }
    reseau_images(r, img, P);
    reseau_perte_et_gradients(r, in, cib, B, T);
    float *ana = alloue(n * sizeof(float));
    for (size_t i = 0; i < n; i++) ana[i] = reseau_gradient(r, i);
    int testes = 0, mauvais = 0;
    for (size_t i = 0; i < n; i++) {
        float s = p[i];
        double eps = 1e-3;
        p[i] = s + (float)eps;
        float lp = reseau_evaluer(r, in, cib, B, T);
        p[i] = s - (float)eps;
        float lm = reseau_evaluer(r, in, cib, B, T);
        p[i] = s;
        double num = (lp - lm) / (2 * eps);
        if (fabs(num - ana[i]) > 2e-4 + 0.02 * (fabs(num) + fabs(ana[i]))) mauvais++;
        testes++;
    }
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
    printf("yeux : %d gradients vérifiés : %s ; lecture rapide : écart %.1e %s\n", testes,
           mauvais ? "ERREURS !" : "tous justes", ecart, ecart < 1e-4 ? "(juste)" : "(FAUX !)");
    free(ana);
    reseau_liberer(r);
    return mauvais != 0 || ecart >= 1e-4;
}
