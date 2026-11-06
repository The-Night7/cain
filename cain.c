// =========================================================
//  Cain v6 : ton IA à toi
// ---------------------------------------------------------
//  Aucun modèle pré-entraîné, aucune bibliothèque d'IA : le
//  cerveau de Cain est un réseau GPT écrit en C (reseau.c), qui
//  apprend tout seul, sur ton PC, en lisant tes livres.
//
//    ./cain preparer    lit tes livres, apprend ses jetons
//    ./cain entrainer   il apprend (des heures : laisse tourner)
//    ./cain             tu lui parles
//    ./cain verifier    vérifie les calculs du réseau
// =========================================================

#include "bibliotheque.h"
#include "jetons.h"
#include "reseau.h"

#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DOSSIER_LIVRES   "livres"
#define DOSSIER_CERVEAU  "cerveau"
#define FICHIER_JETONS   "cerveau/jetons.bin"
#define FICHIER_CORPUS   "cerveau/corpus.bin"
#define FICHIER_RESEAU   "cerveau/cain.bin"
#define MAGIE_CORPUS     "CAINCOR1"
#define ECHANTILLON_BPE  (40u << 20)   // les jetons sont appris sur 40 Mo de texte au plus

#define VERT   "\033[32m"
#define JAUNE  "\033[33m"
#define GRIS   "\033[90m"
#define NORMAL "\033[0m"

static void *alloc_ok(void *p) {
    if (p == NULL) {
        fprintf(stderr, "Cain : (erreur critique) plus de mémoire disponible.\n");
        exit(1);
    }
    return p;
}

static double maintenant(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static volatile sig_atomic_t arret = 0;
static void sur_ctrl_c(int sig) {
    (void)sig;
    if (arret) _exit(1);   // deuxième Ctrl+C : on quitte tout de suite
    arret = 1;
}

// ---------------------------------------------------------
// Le corpus : tous tes livres, découpés en jetons
// ---------------------------------------------------------
static int sauver_corpus(const uint16_t *jetons, size_t n) {
    FILE *f = fopen(FICHIER_CORPUS, "wb");
    if (f == NULL) return -1;
    uint64_t nb = n;
    int ok = fwrite(MAGIE_CORPUS, 1, 8, f) == 8 && fwrite(&nb, sizeof(nb), 1, f) == 1 &&
             fwrite(jetons, sizeof(uint16_t), n, f) == n;
    return (fclose(f) == 0 && ok) ? 0 : -1;
}

static uint16_t *charger_corpus(size_t *n) {
    FILE *f = fopen(FICHIER_CORPUS, "rb");
    if (f == NULL) return NULL;
    char magie[8];
    uint64_t nb = 0;
    if (fread(magie, 1, 8, f) != 8 || memcmp(magie, MAGIE_CORPUS, 8) != 0 || fread(&nb, sizeof(nb), 1, f) != 1) {
        fclose(f);
        return NULL;
    }
    uint16_t *jetons = alloc_ok(malloc(nb * sizeof(uint16_t) + 1));
    if (fread(jetons, sizeof(uint16_t), nb, f) != nb) {
        fclose(f);
        free(jetons);
        return NULL;
    }
    fclose(f);
    *n = nb;
    return jetons;
}

// ---------------------------------------------------------
// ./cain preparer
// ---------------------------------------------------------
static int preparer(const char *dossier, int vocab) {
    mkdir(DOSSIER_CERVEAU, 0755);
    printf("1. Lecture des livres de %s/...\n", dossier);
    Bibliotheque *b = biblio_charger(dossier);
    int nb = biblio_nb_passages(b);
    if (nb == 0) {
        printf("Aucun livre trouvé dans %s/ (txt, md, pdf, epub).\n", dossier);
        biblio_liberer(b);
        return 1;
    }

    // tout le texte, passage après passage, livre après livre
    size_t total = 0;
    for (int i = 0; i < nb; i++) total += strlen(biblio_passage(b, i)) + 2;
    char *texte = alloc_ok(malloc(total + 1));
    size_t n = 0;
    for (int i = 0; i < nb; i++) {
        const char *p = biblio_passage(b, i);
        size_t l = strlen(p);
        memcpy(texte + n, p, l);
        n += l;
        // nouveau livre : saut de paragraphe ; sinon, le passage continue
        bool nouveau_livre = i + 1 < nb && biblio_livre_du_passage(b, i + 1) != biblio_livre_du_passage(b, i);
        if (nouveau_livre) {
            texte[n++] = '\n';
            texte[n++] = '\n';
        } else {
            texte[n++] = ' ';
        }
    }
    texte[n] = '\0';
    printf("   %d livres, %.1f Mo de texte.\n", biblio_nb_livres(b), n / 1048576.0);

    // échantillon régulier pour apprendre les jetons (plus rapide, aussi bon)
    char *echantillon = texte;
    size_t long_ech = n;
    if (n > ECHANTILLON_BPE) {
        echantillon = alloc_ok(malloc(ECHANTILLON_BPE + 1));
        long_ech = 0;
        int pas = (int)(n / ECHANTILLON_BPE) + 1;
        for (int i = 0; i < nb; i += pas) {
            const char *p = biblio_passage(b, i);
            size_t l = strlen(p);
            if (long_ech + l + 1 > ECHANTILLON_BPE) break;
            memcpy(echantillon + long_ech, p, l);
            long_ech += l;
            echantillon[long_ech++] = ' ';
        }
    }
    biblio_liberer(b);

    printf("2. Cain apprend son vocabulaire (%d jetons)...\n", vocab);
    Jetons *j = jetons_apprendre(echantillon, long_ech, vocab);
    if (echantillon != texte) free(echantillon);
    if (jetons_sauver(j, FICHIER_JETONS) != 0) {
        fprintf(stderr, "Impossible d'écrire %s\n", FICHIER_JETONS);
        return 1;
    }
    printf("   Quelques jetons appris :");
    for (int k = jetons_taille(j) - 1, vus = 0; k >= 256 && vus < 12; k -= (jetons_taille(j) - 256) / 12 + 1, vus++) {
        int l;
        const char *s = jetons_texte(j, k, &l);
        printf(" [%.*s]", l, s);
    }
    printf("\n");

    printf("3. Découpage de tous les livres en jetons...\n");
    uint16_t *jetons;
    size_t nb_jetons = jetons_encoder(j, texte, n, &jetons);
    free(texte);
    if (sauver_corpus(jetons, nb_jetons) != 0) {
        fprintf(stderr, "Impossible d'écrire %s\n", FICHIER_CORPUS);
        return 1;
    }
    printf("   %zu jetons (%.1f octets par jeton).\n", nb_jetons, (double)n / nb_jetons);

    // un ancien cerveau ne parle plus la même "langue" de jetons
    if (access(FICHIER_RESEAU, F_OK) == 0) {
        rename(FICHIER_RESEAU, DOSSIER_CERVEAU "/cain.ancien.bin");
        printf("   (L'ancien cerveau ne correspond plus à ces jetons : gardé sous cerveau/cain.ancien.bin.)\n");
    }
    free(jetons);
    jetons_liberer(j);
    printf("\nPrêt. Lance maintenant l'apprentissage :  ./cain entrainer --heures 8\n");
    return 0;
}

// ---------------------------------------------------------
// Écrire : choisir le jeton suivant, encore et encore
// ---------------------------------------------------------
static int tirer(const float *probs, int V, float temperature, int top_k) {
    // on garde les top_k jetons les plus probables, "chauffés" par la température
    static int *meilleurs = NULL;
    static float *poids = NULL;
    static int cap = 0;
    if (cap < top_k) {
        cap = top_k;
        meilleurs = alloc_ok(realloc(meilleurs, cap * sizeof(int)));
        poids = alloc_ok(realloc(poids, cap * sizeof(float)));
    }
    int k = 0;
    for (int v = 0; v < V; v++) {
        if (k < top_k) {
            meilleurs[k++] = v;
        } else {
            int pire = 0;
            for (int i = 1; i < k; i++) if (probs[meilleurs[i]] < probs[meilleurs[pire]]) pire = i;
            if (probs[v] > probs[meilleurs[pire]]) meilleurs[pire] = v;
        }
    }
    float somme = 0;
    for (int i = 0; i < k; i++) {
        float p = probs[meilleurs[i]];
        poids[i] = p > 0 ? powf(p, 1.0f / temperature) : 0;
        somme += poids[i];
    }
    float u = (float)rand() / ((float)RAND_MAX + 1.0f) * somme, cumul = 0;
    for (int i = 0; i < k; i++) {
        cumul += poids[i];
        if (u < cumul) return meilleurs[i];
    }
    return meilleurs[k - 1];
}

// Continue le texte `debut` ; affiche au fur et à mesure. S'arrête sur un saut de paragraphe.
static void ecrire(Reseau *r, Jetons *j, const char *debut, int max_jetons, float temperature, bool arret_paragraphe) {
    Config c = reseau_config(r);
    uint16_t *ctx;
    size_t n = jetons_encoder(j, debut, strlen(debut), &ctx);
    if (n == 0) {
        free(ctx);
        ctx = alloc_ok(malloc(sizeof(uint16_t)));
        ctx[0] = (uint16_t)' ';
        n = 1;
    }
    ctx = alloc_ok(realloc(ctx, (n + max_jetons + 1) * sizeof(uint16_t)));
    int sauts = 0;
    for (int i = 0; i < max_jetons && !arret; i++) {
        size_t fenetre = n > (size_t)c.contexte ? (size_t)c.contexte : n;
        const float *p = reseau_predire(r, ctx + n - fenetre, (int)fenetre);
        int jeton = tirer(p, c.vocab, temperature, 40);
        ctx[n++] = (uint16_t)jeton;
        int l;
        const char *s = jetons_texte(j, jeton, &l);
        for (int k = 0; k < l; k++) sauts = s[k] == '\n' ? sauts + 1 : 0;
        if (arret_paragraphe && sauts >= 2) break;
        fwrite(s, 1, l, stdout);
        fflush(stdout);
    }
    free(ctx);
}

// ---------------------------------------------------------
// ./cain entrainer
// ---------------------------------------------------------
typedef struct {
    const char *nom;
    Config      cfg;
    float       taux;   // vitesse d'apprentissage
} Taille;

static const Taille TAILLES[] = {
    {"mini",   {0, 128, 4, 4, 128}, 2e-3f},
    {"petit",  {0, 256, 6, 8, 256}, 1e-3f},
    {"moyen",  {0, 256, 8, 8, 384}, 6e-4f},
    {"grand",  {0, 256, 8, 8, 512}, 5e-4f},
};

static void lot(const uint16_t *corpus, size_t debut, size_t fin, int B, int T, uint16_t *entrees, uint16_t *cibles) {
    for (int b = 0; b < B; b++) {
        size_t o = debut + (size_t)(((double)rand() / ((double)RAND_MAX + 1.0)) * (fin - debut - T - 1));
        memcpy(entrees + (size_t)b * T, corpus + o, T * sizeof(uint16_t));
        memcpy(cibles + (size_t)b * T, corpus + o + 1, T * sizeof(uint16_t));
    }
}

static int entrainer(double heures, const char *nom_taille) {
    Jetons *j = jetons_charger(FICHIER_JETONS);
    size_t nb_jetons = 0;
    uint16_t *corpus = charger_corpus(&nb_jetons);
    if (j == NULL || corpus == NULL) {
        printf("Il faut d'abord préparer les livres :  ./cain preparer\n");
        return 1;
    }

    Reseau *r = reseau_charger(FICHIER_RESEAU);
    const Taille *taille = &TAILLES[1];
    if (r != NULL) {
        Config c = reseau_config(r);
        if (c.vocab != jetons_taille(j)) {
            printf("Le cerveau existant ne correspond pas aux jetons actuels. Supprime %s pour recommencer.\n",
                   FICHIER_RESEAU);
            return 1;
        }
        for (size_t i = 0; i < sizeof(TAILLES) / sizeof(TAILLES[0]); i++)
            if (TAILLES[i].cfg.largeur == c.largeur && TAILLES[i].cfg.couches == c.couches) taille = &TAILLES[i];
        printf("Reprise de l'apprentissage (étape %ld, %.1f millions de paramètres).\n", reseau_etape(r),
               reseau_nb_parametres(r) / 1e6);
        if (nom_taille && strcmp(nom_taille, taille->nom) != 0)
            printf("(Cerveau existant de taille « %s » : --taille ignoré. Supprime %s pour en changer.)\n",
                   taille->nom, FICHIER_RESEAU);
    } else {
        if (nom_taille) {
            taille = NULL;
            for (size_t i = 0; i < sizeof(TAILLES) / sizeof(TAILLES[0]); i++)
                if (strcmp(TAILLES[i].nom, nom_taille) == 0) taille = &TAILLES[i];
            if (taille == NULL) {
                printf("Taille inconnue : %s (mini, petit, moyen ou grand)\n", nom_taille);
                return 1;
            }
        }
        Config c = taille->cfg;
        c.vocab = jetons_taille(j);
        r = reseau_creer(c, (uint64_t)time(NULL));
        printf("Nouveau cerveau « %s » : %.1f millions de paramètres, %d couches. Il ne sait encore rien.\n",
               taille->nom, reseau_nb_parametres(r) / 1e6, c.couches);
    }

    Config c = reseau_config(r);
    int T = c.contexte, B = 16;
    // 1 % du corpus est mis de côté : Cain ne s'entraîne jamais dessus, il sert à
    // vérifier qu'il comprend vraiment au lieu d'apprendre par cœur
    size_t fin_train = nb_jetons - nb_jetons / 100;
    if (nb_jetons < (size_t)(T + 2) * 200) {
        printf("Pas assez de texte (%zu jetons) : ajoute des livres.\n", nb_jetons);
        return 1;
    }
    uint16_t *entrees = alloc_ok(malloc((size_t)B * T * sizeof(uint16_t)));
    uint16_t *cibles = alloc_ok(malloc((size_t)B * T * sizeof(uint16_t)));

    printf("Corpus : %.1f millions de jetons. Durée : %.1f h. Ctrl+C pour arrêter (il sauvegarde avant).\n\n",
           nb_jetons / 1e6, heures);
    signal(SIGINT, sur_ctrl_c);
    srand((unsigned)time(NULL));

    const long echauffement = 300, etapes_ref = 30000;
    double debut = maintenant(), fin = debut + heures * 3600, derniere_sauvegarde = debut, dernier_bilan = debut;
    double perte_lissee = -1;
    long etapes_session = 0;
    while (!arret && maintenant() < fin) {
        long e = reseau_etape(r);
        // vitesse d'apprentissage : montée douce, puis lente décroissance
        float taux = taille->taux;
        if (e < echauffement) {
            taux *= (float)(e + 1) / echauffement;
        } else {
            double x = fmin(1.0, (double)(e - echauffement) / etapes_ref);
            taux *= (float)(0.1 + 0.9 * 0.5 * (1 + cos(M_PI * x)));
        }
        lot(corpus, 0, fin_train, B, T, entrees, cibles);
        float perte = reseau_apprendre(r, entrees, cibles, B, T, taux, 0.1f);
        perte_lissee = perte_lissee < 0 ? perte : 0.98 * perte_lissee + 0.02 * perte;
        etapes_session++;

        double t = maintenant();
        if (etapes_session % 5 == 0) {
            double vitesse = etapes_session * B * T / (t - debut);
            double reste = fin - t;
            printf("\rÉtape %ld | erreur %.3f | %.0f jetons/s | reste %dh%02d   ", reseau_etape(r), perte_lissee,
                   vitesse, (int)(reste / 3600), (int)(fmod(reste, 3600) / 60));
            fflush(stdout);
        }
        // bilan régulier : erreur sur des textes jamais vus, un exemple, une sauvegarde
        bool premier_bilan = etapes_session == 50;
        if (premier_bilan || t - dernier_bilan > 15 * 60) {
            float val = 0;
            for (int k = 0; k < 8; k++) {
                lot(corpus, fin_train, nb_jetons, B, T, entrees, cibles);
                val += reseau_evaluer(r, entrees, cibles, B, T) / 8;
            }
            printf("\n" GRIS "  Erreur sur des pages jamais lues : %.3f. Ce qu'il écrit maintenant :\n  " NORMAL, val);
            ecrire(r, j, "Il", 40, 0.8f, false);
            printf("\n\n");
            dernier_bilan = t;
        }
        if (t - derniere_sauvegarde > 10 * 60) {
            reseau_sauver(r, FICHIER_RESEAU);
            derniere_sauvegarde = t;
        }
    }
    arret = 0;
    printf("\n\nSauvegarde du cerveau...\n");
    if (reseau_sauver(r, FICHIER_RESEAU) != 0) {
        fprintf(stderr, "Impossible d'écrire %s\n", FICHIER_RESEAU);
        return 1;
    }
    printf("Fait : %ld étapes au total. Relance ./cain entrainer pour continuer, ou ./cain pour lui parler.\n",
           reseau_etape(r));
    free(entrees);
    free(cibles);
    free(corpus);
    reseau_liberer(r);
    jetons_liberer(j);
    return 0;
}

// ---------------------------------------------------------
// ./cain verifier : la rétropropagation calcule-t-elle juste ?
// ---------------------------------------------------------
static int verifier(void) {
    Config c = {50, 8, 2, 2, 16};
    Reseau *r = reseau_creer(c, 42);
    size_t n = reseau_nb_parametres(r);
    float *p = reseau_parametres(r);
    srand(1);
    for (size_t i = 0; i < n; i++) p[i] += ((float)rand() / RAND_MAX - 0.5f) * 0.2f;
    uint16_t in[16], cib[16];
    for (int i = 0; i < 16; i++) {
        in[i] = (uint16_t)(rand() % 50);
        cib[i] = (uint16_t)(rand() % 50);
    }
    reseau_perte_et_gradients(r, in, cib, 2, 8);
    float *analytique = alloc_ok(malloc(n * sizeof(float)));
    for (size_t i = 0; i < n; i++) analytique[i] = reseau_gradient(r, i);
    int testes = 0, mauvais = 0;
    for (size_t i = 0; i < n; i += 3) {
        float s = p[i];
        double eps = 1e-2;
        p[i] = s + (float)eps;
        float lp = reseau_evaluer(r, in, cib, 2, 8);
        p[i] = s - (float)eps;
        float lm = reseau_evaluer(r, in, cib, 2, 8);
        p[i] = s;
        double num = (lp - lm) / (2 * eps), a = analytique[i];
        if (fabs(num - a) / fmax(fabs(num) + fabs(a), 1e-3) > 0.05) mauvais++;
        testes++;
    }
    printf("%d gradients vérifiés : %s\n", testes, mauvais == 0 ? "tous justes" : "ERREURS !");
    free(analytique);
    reseau_liberer(r);
    return mauvais != 0;
}

// ---------------------------------------------------------
// ./cain : lui parler
// ---------------------------------------------------------
static int parler(void) {
    Jetons *j = jetons_charger(FICHIER_JETONS);
    Reseau *r = reseau_charger(FICHIER_RESEAU);
    if (j == NULL || r == NULL) {
        printf("Cain n'a pas encore de cerveau. Pour le faire naître :\n"
               "  1. ./cain preparer              (il lit tes livres)\n"
               "  2. ./cain entrainer --heures 8  (il apprend ; laisse tourner)\n"
               "  3. ./cain                       (tu lui parles)\n");
        return 1;
    }
    if (reseau_config(r).vocab != jetons_taille(j)) {
        printf("Le cerveau ne correspond pas aux jetons : relance ./cain entrainer.\n");
        return 1;
    }
    srand((unsigned)time(NULL));
    float temperature = 0.8f;
    printf("====================================================\n");
    printf(" Cain v6 - ton IA, née sur ton PC\n");
    printf("====================================================\n");
    printf(GRIS "Cerveau : %.1f millions de paramètres, %ld étapes d'apprentissage.\n"
                "Commence une phrase, Cain la continue avec ce qu'il a appris de tes livres.\n"
                "/temp 0.5 (sage) à 1.2 (fou), /quitter. Ctrl+C l'interrompt.\n\n" NORMAL,
           reseau_nb_parametres(r) / 1e6, reseau_etape(r));
    signal(SIGINT, sur_ctrl_c);
    char ligne[4096];
    while (1) {
        arret = 0;
        printf(VERT "Vous : " NORMAL);
        fflush(stdout);
        if (fgets(ligne, sizeof(ligne), stdin) == NULL) break;
        ligne[strcspn(ligne, "\r\n")] = '\0';
        if (ligne[0] == '\0') continue;
        if (strcmp(ligne, "/quitter") == 0 || strcmp(ligne, "/q") == 0) break;
        if (strncmp(ligne, "/temp ", 6) == 0) {
            float t = (float)atof(ligne + 6);
            if (t > 0.05f && t < 3.0f) temperature = t;
            printf(GRIS "(température : %.2f)\n\n" NORMAL, temperature);
            continue;
        }
        printf(JAUNE "Cain : " NORMAL GRIS "%s" NORMAL, ligne);
        ecrire(r, j, ligne, 200, temperature, true);
        printf("\n\n");
    }
    printf("Au revoir !\n");
    reseau_liberer(r);
    jetons_liberer(j);
    return 0;
}

static void aide(void) {
    printf("Utilisation :\n"
           "  ./cain preparer [--livres dossier] [--vocab 4096]   lit tes livres et apprend ses jetons\n"
           "  ./cain entrainer [--heures 8] [--taille petit]      apprend (mini, petit, moyen, grand)\n"
           "  ./cain                                              lui parler\n"
           "  ./cain verifier                                     vérifie les calculs du réseau\n");
}

int main(int argc, char **argv) {
    if (argc < 2) return parler();
    const char *cmd = argv[1];
    const char *livres = DOSSIER_LIVRES, *taille = NULL;
    int vocab = 4096;
    double heures = 8;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--livres") == 0 && i + 1 < argc) livres = argv[++i];
        else if (strcmp(argv[i], "--vocab") == 0 && i + 1 < argc) vocab = atoi(argv[++i]);
        else if (strcmp(argv[i], "--heures") == 0 && i + 1 < argc) heures = atof(argv[++i]);
        else if (strcmp(argv[i], "--taille") == 0 && i + 1 < argc) taille = argv[++i];
        else {
            aide();
            return 1;
        }
    }
    if (strcmp(cmd, "preparer") == 0) return preparer(livres, vocab);
    if (strcmp(cmd, "entrainer") == 0) return entrainer(heures > 0 ? heures : 8, taille);
    if (strcmp(cmd, "verifier") == 0) return verifier();
    aide();
    return 1;
}
