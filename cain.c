// =========================================================
//  Cain : ton réseau C, avec lecture et apprentissage du web
// ---------------------------------------------------------
//  Le réseau reste celui entraîné de zéro dans reseau.c.
//  Python assure uniquement le transport et l'extraction des
//  documents publics. Aucun modèle externe n'est appelé.
//
//    ./cain preparer    lit tes livres, apprend ses jetons
//    ./cain entrainer   il apprend (des heures : laisse tourner)
//    ./cain labo        parler au réseau expérimental
//    ./cain             ton réseau avec ses commandes web
//    ./cain verifier    vérifie les calculs du réseau
// =========================================================

#include "bibliotheque.h"
#include "jetons.h"
#include "reseau.h"
#include "conversation.h"
#include "calcul.h"
#include "web_apprendre.h"
#include "yeux.h"
#include "corrections.h"

#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>

#define DOSSIER_LIVRES   "livres"
#define DOSSIER_CERVEAU  "cerveau"
#define FICHIER_JETONS   "cerveau/jetons.bin"
#define FICHIER_CORPUS   "cerveau/corpus.bin"
#define FICHIER_RESEAU   "cerveau/cain.bin"
#define FICHIER_DIALOGUE "cerveau/dialogue.bin"
#define FICHIER_WEB "cerveau/cain-web.bin"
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

// ./cain preparer --livres conversations.txt : un seul fichier texte, gardé tel quel (sauts de ligne compris).
// Sert aux conversations « Utilisateur : ...\nCain : ...\n\n » : Cain apprend à parler dans ce format.
// Si cerveau/jetons.bin existe déjà, il est gardé (le cerveau reste compatible) ; sinon il est appris.
static int preparer_texte(const char *chemin, int vocab) {
    FILE *f = fopen(chemin, "rb");
    if (!f) { perror(chemin); return 1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *texte = alloc_ok(malloc((size_t)n + 1));
    if (fread(texte, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(texte); perror(chemin); return 1; }
    fclose(f);
    texte[n] = 0;
    printf("1. %s : %.1f Mo de texte.\n", chemin, n / 1048576.0);
    Jetons *j = jetons_charger(FICHIER_JETONS);
    if (j) printf("2. Vocabulaire existant gardé (%d jetons).\n", jetons_taille(j));
    else {
        size_t l = (size_t)n < ECHANTILLON_BPE ? (size_t)n : ECHANTILLON_BPE;
        printf("2. Cain apprend son vocabulaire (%d jetons) sur %.0f Mo...\n", vocab, l / 1048576.0);
        j = jetons_apprendre(texte, l, vocab);
        if (jetons_sauver(j, FICHIER_JETONS) != 0) { fprintf(stderr, "Impossible d'écrire %s\n", FICHIER_JETONS); return 1; }
    }
    printf("3. Découpage en jetons...\n");
    uint16_t *jetons;
    size_t nb = jetons_encoder(j, texte, (size_t)n, &jetons);
    free(texte);
    if (sauver_corpus(jetons, nb) != 0) { fprintf(stderr, "Impossible d'écrire %s\n", FICHIER_CORPUS); return 1; }
    printf("   %zu jetons (%.1f octets par jeton). Lance :  ./cain entrainer --heures 1 --taille moyen\n", nb, (double)n / nb);
    free(jetons);
    jetons_liberer(j);
    return 0;
}

// ---------------------------------------------------------
// ./cain preparer
// ---------------------------------------------------------
static int preparer(const char *dossier, int vocab) {
    mkdir(DOSSIER_CERVEAU, 0755);
    struct stat st;
    if (stat(dossier, &st) == 0 && S_ISREG(st.st_mode)) return preparer_texte(dossier, vocab);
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
    if (access(FICHIER_DIALOGUE, F_OK) == 0) {
        if (rename(FICHIER_DIALOGUE, DOSSIER_CERVEAU "/dialogue.ancien.bin")) {
            perror(FICHIER_DIALOGUE); return 1;
        }
        printf("   (Ancien cerveau de dialogue conservé sous dialogue.ancien.bin.)\n");
    }
    if (access(FICHIER_WEB, F_OK) == 0 && rename(FICHIER_WEB, DOSSIER_CERVEAU "/cain-web.ancien.bin")) {
        perror(FICHIER_WEB); return 1;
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
            ecrire(r, j, "Utilisateur : Bonjour, tu peux m\u2019expliquer ce qu\u2019est une dérivée ?\nCain :", 60, 0.7f, false);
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
    printf("Fait : %ld étapes au total. Relance ./cain entrainer pour continuer, ou ./cain continuer pour compléter un texte.\n",
           reseau_etape(r));
    free(entrees);
    free(cibles);
    free(corpus);
    reseau_liberer(r);
    jetons_liberer(j);
    return 0;
}

// Un échange par ligne : question<TAB>réponse. Les livres et les jetons restent intacts.
typedef struct {
    uint16_t *entrees, *cibles;
    int n;
    size_t groupe;
} Dialogue;

static void liberer_dialogues(Dialogue *d, size_t n) {
    for (size_t i = 0; i < n; i++) { free(d[i].entrees); free(d[i].cibles); }
    free(d);
}

static int entrainer_dialogue(const char *chemin, double heures, int epoques) {
    const char *cible = access(FICHIER_WEB, F_OK) == 0 ? FICHIER_WEB : FICHIER_DIALOGUE;
    Jetons *j = jetons_charger(FICHIER_JETONS);
    Reseau *r = reseau_charger(cible);
    if (!r && access(cible, F_OK) == 0) {
        fprintf(stderr, "Le cerveau de dialogue est illisible.\n");
        jetons_liberer(j);
        return 1;
    }
    if (!r) r = reseau_charger(FICHIER_RESEAU);
    if (!j || !r) {
        fprintf(stderr, "Prépare et entraîne d'abord le cerveau sur tes livres.\n");
        jetons_liberer(j); reseau_liberer(r); return 1;
    }
    Config c = reseau_config(r);
    if (c.vocab != jetons_taille(j) || c.vocab >= 65536) {
        fprintf(stderr, "Vocabulaire incompatible avec l'entraînement au dialogue.\n");
        jetons_liberer(j); reseau_liberer(r); return 1;
    }
    FILE *f = fopen(chemin, "r");
    if (!f) { perror(chemin); jetons_liberer(j); reseau_liberer(r); return 1; }
    Dialogue *d = NULL;
    size_t nb = 0, cap = 0, ligne_no = 0;
    char *ligne = NULL;
    bool invalide = false;
    Historique historique = {0};
    char **groupes = NULL;
    size_t nb_groupes = 0, groupe = 0;
    char *dernier_id = NULL;
    while (getline(&ligne, &cap, f) >= 0) {
        ligne_no++;
        ligne[strcspn(ligne, "\r\n")] = 0;
        if (!ligne[0] || ligne[0] == '#') continue;
        char *question = ligne, *rep = strchr(ligne, '\t');
        if (!rep) {
            fprintf(stderr, "%s:%zu : attendu question<TAB>réponse ou id<TAB>question<TAB>réponse.\n", chemin, ligne_no);
            invalide = true; break;
        }
        *rep++ = 0;
        char *troisieme = strchr(rep, '\t'), *id = NULL;
        if (troisieme) {
            *troisieme++ = 0;
            id = ligne; question = rep; rep = troisieme;
        }
        if (!*question || !*rep || (id && !*id) || strchr(rep, '\t')) {
            fprintf(stderr, "%s:%zu : champs vides ou tabulation supplémentaire.\n", chemin, ligne_no);
            invalide = true; break;
        }
        if (!id || !dernier_id || strcmp(id, dernier_id)) {
            // Les conversations restent contiguës et ne traversent jamais la validation.
            if (id) for (size_t k = 0; k < nb_groupes; k++) {
                if (groupes[k] && !strcmp(id, groupes[k])) {
                    fprintf(stderr, "%s:%zu : conversation %s non contiguë.\n", chemin, ligne_no, id);
                    invalide = true; break;
                }
            }
            if (invalide) break;
            historique_vider(&historique);
            groupes = alloc_ok(realloc(groupes, (nb_groupes + 1) * sizeof(*groupes)));
            groupes[nb_groupes] = id ? alloc_ok(strdup(id)) : NULL;
            groupe = nb_groupes++;
            dernier_id = groupes[groupe];
        }
        size_t longueur = strlen(rep) + 4;
        char *texte = alloc_ok(malloc(longueur));
        snprintf(texte, longueur, " %s\n\n", rep);
        uint16_t *tokens, *prompt;
        size_t nr = jetons_encoder(j, texte, strlen(texte), &tokens), np, retires;
        free(texte);
        int reserve = conversation_reserve(c.contexte);
        if (nr > (size_t)reserve) reserve = (int)nr;
        prompt = conversation_prompt(&historique, j, question, c.contexte, reserve, &np, &retires);
        if (!prompt) {
            fprintf(stderr, "%s:%zu : échange trop long pour le contexte (%d jetons).\n", chemin, ligne_no, c.contexte);
            free(tokens); invalide = true; break;
        }
        if (np + nr < 2 || np + nr - 1 > (size_t)c.contexte) {
            fprintf(stderr, "%s:%zu : échange trop long (%zu jetons, maximum %d).\n",
                    chemin, ligne_no, np + nr - 1, c.contexte);
            free(prompt); free(tokens); invalide = true; break;
        }
        d = alloc_ok(realloc(d, (nb + 1) * sizeof(*d)));
        Dialogue *ex = &d[nb++];
        ex->n = (int)(np + nr - 1);
        ex->groupe = groupe;
        uint16_t *tous = alloc_ok(malloc((np + nr) * sizeof(*tous)));
        memcpy(tous, prompt, np * sizeof(*tous));
        memcpy(tous + np, tokens, nr * sizeof(*tous));
        ex->entrees = tous;
        ex->cibles = alloc_ok(malloc(ex->n * sizeof(uint16_t)));
        for (int k = 0; k < ex->n; k++)
            ex->cibles[k] = (size_t)(k + 1) < np ? UINT16_MAX : tous[k + 1];
        historique_ajouter(&historique, j, question, rep);
        free(prompt); free(tokens);
    }
    historique_vider(&historique);
    for (size_t k = 0; k < nb_groupes; k++) free(groupes[k]);
    free(groupes);
    if (ferror(f)) { perror(chemin); invalide = true; }
    free(ligne); fclose(f);
    if (invalide || !nb) {
        if (!nb) fprintf(stderr, "Aucun dialogue utilisable.\n");
        liberer_dialogues(d, nb); jetons_liberer(j); reseau_liberer(r); return 1;
    }
    printf("%zu échanges. Apprentissage des réponses uniquement ; sauvegarde : %s.\n"
           "Le cerveau des livres est conservé. Ctrl+C pour sauvegarder et arrêter.\n", nb, cible);
    size_t *indices = alloc_ok(malloc(nb * sizeof(*indices)));
    size_t nb_train = 0, nb_val = 0;
    for (size_t k = 0; k < nb; k++) {
        if (nb_groupes >= 10 && d[k].groupe % 10 == 9) nb_val++;
        else indices[nb_train++] = k;
    }
    if (nb_val) printf("%zu échanges réservés à la validation, par conversations entières.\n", nb_val);
    else printf("Pas de validation séparée (moins de 10 conversations).\n");
    signal(SIGINT, sur_ctrl_c);
    srand((unsigned)time(NULL));
    double debut = maintenant(), fin = debut + heures * 3600;
    long etapes = 0;
    bool erreur = false;
    double meilleure = INFINITY;
    // Le fichier conserve toujours le meilleur état complet (poids ET optimiseur).
    if (nb_val) {
        meilleure = 0;
        for (size_t k = 0; k < nb; k++) if (d[k].groupe % 10 == 9)
            meilleure += reseau_evaluer(r, d[k].entrees, d[k].cibles, 1, d[k].n) / nb_val;
        printf("Erreur de validation initiale : %.3f.\n", meilleure);
    }
    if (reseau_sauver(r, cible)) { perror(cible); erreur = true; }
    int sans_progres = 0;
    for (int ep = 0; ep < epoques && !erreur && !arret && maintenant() < fin; ep++) {
        for (size_t k = nb_train; k > 1; k--) {
            size_t a = (size_t)rand() % k, tmp = indices[k - 1];
            indices[k - 1] = indices[a]; indices[a] = tmp;
        }
        double perte_ep = 0;
        size_t vus = 0;
        for (size_t k = 0; k < nb_train && !arret && maintenant() < fin; k++) {
            Dialogue *ex = &d[indices[k]];
            float taux = 5e-5f * fminf(1.0f, (etapes + 1) / 20.0f);
            float perte = reseau_apprendre(r, ex->entrees, ex->cibles, 1, ex->n, taux, 0.01f);
            if (!isfinite(perte)) {
                fprintf(stderr, "Perte non finie : arrêt, dernière sauvegarde conservée.\n");
                erreur = true; break;
            }
            etapes++; vus++; perte_ep += perte;
            if (etapes == 1 || etapes % 20 == 0) {
                printf("\rDialogue : époque %d/%d | étape %ld | erreur %.3f   ", ep + 1, epoques, etapes, perte);
                fflush(stdout);
            }
        }
        if (erreur || !vus) break;
        double val = 0;
        if (nb_val) {
            for (size_t k = 0; k < nb; k++) if (d[k].groupe % 10 == 9)
                val += reseau_evaluer(r, d[k].entrees, d[k].cibles, 1, d[k].n) / nb_val;
        }
        printf("\nÉpoque %d : erreur apprentissage %.3f", ep + 1, perte_ep / vus);
        if (nb_val) printf(" | validation %.3f", val);
        printf("\n");
        if (!nb_val || val < meilleure - 1e-4) {
            meilleure = val; sans_progres = 0;
            if (reseau_sauver(r, cible)) { perror(cible); erreur = true; }
        } else {
            sans_progres++;
            printf("Validation sans progrès : meilleure sauvegarde conservée.\n");
            if (sans_progres >= 2) { printf("Arrêt anticipé pour limiter le surapprentissage.\n"); break; }
        }
    }
    free(indices);
    printf("\n%ld étapes effectuées. %s : %s\n", etapes,
           erreur ? "Arrêt sur erreur" : "Meilleure sauvegarde", cible);
    arret = 0;
    liberer_dialogues(d, nb); jetons_liberer(j); reseau_liberer(r);
    return erreur;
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
        double eps = 1e-3;
        p[i] = s + (float)eps;
        float lp = reseau_evaluer(r, in, cib, 2, 8);
        p[i] = s - (float)eps;
        float lm = reseau_evaluer(r, in, cib, 2, 8);
        p[i] = s;
        double num = (lp - lm) / (2 * eps), a = analytique[i];
        // Tolérance absolue pour le bruit float, relative pour les grands gradients.
        if (fabs(num - a) > 2e-4 + 0.02 * (fabs(num) + fabs(a))) mauvais++;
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
// La comparaison de plusieurs propositions est une heuristique de pertinence,
// pas une preuve de raisonnement ni de vérité.
static float score_reponse(Reseau *r, Jetons *j, const uint16_t *prompt, size_t np, const char *reponse) {
    Config c = reseau_config(r);
    size_t cap = strlen(reponse) + 4;
    char *texte = alloc_ok(malloc(cap));
    snprintf(texte, cap, " %s\n\n", reponse);
    uint16_t *rep;
    size_t nr = jetons_encoder(j, texte, strlen(texte), &rep);
    free(texte);
    if (!nr || np + nr - 1 > (size_t)c.contexte) { free(rep); return -INFINITY; }
    size_t n = np + nr - 1;
    uint16_t *in = alloc_ok(malloc((n + 1) * sizeof(*in)));
    uint16_t *cibles = alloc_ok(malloc(n * sizeof(*cibles)));
    memcpy(in, prompt, np * sizeof(*in)); memcpy(in + np, rep, nr * sizeof(*in));
    for (size_t k = 0; k < n; k++) cibles[k] = k + 1 < np ? UINT16_MAX : in[k + 1];
    float conditionnelle = reseau_evaluer(r, in, cibles, 1, (int)n);
    free(in); free(cibles);
    uint16_t *neutre;
    const char *role = "Utilisateur :\nCain :";
    size_t nn = jetons_encoder(j, role, strlen(role), &neutre);
    float sans_contexte = conditionnelle;
    if (nn + nr - 1 <= (size_t)c.contexte) {
        n = nn + nr - 1;
        in = alloc_ok(malloc((n + 1) * sizeof(*in)));
        cibles = alloc_ok(malloc(n * sizeof(*cibles)));
        memcpy(in, neutre, nn * sizeof(*in)); memcpy(in + nn, rep, nr * sizeof(*in));
        for (size_t k = 0; k < n; k++) cibles[k] = k + 1 < nn ? UINT16_MAX : in[k + 1];
        sans_contexte = reseau_evaluer(r, in, cibles, 1, (int)n);
        free(in); free(cibles);
    }
    free(neutre); free(rep);
    // Favorise une réponse plus probable avec la question qu'en son absence.
    return sans_contexte - 1.2f * conditionnelle;
}

static char *generer_reponse(Reseau *r, Jetons *j, const uint16_t *prompt, size_t np,
                            int reserve, float temperature) {
    Config c = reseau_config(r);
    uint16_t *ctx = alloc_ok(malloc((np + reserve) * sizeof(*ctx)));
    memcpy(ctx, prompt, np * sizeof(*ctx));
    float *probs = alloc_ok(malloc(c.vocab * sizeof(*probs)));
    char *sortie = alloc_ok(calloc(1, 1));
    size_t taille = 0, n = np;
    for (int i = 0; i < reserve && !arret; i++) {
        const float *p = reseau_predire(r, ctx, (int)n);
        memcpy(probs, p, c.vocab * sizeof(*probs));
        // Décourage les boucles sur les jetons récemment produits.
        for (size_t k = n > np + 32 ? n - 32 : np; k < n; k++) probs[ctx[k]] *= 0.9f;
        int token = tirer(probs, c.vocab, temperature, 40);
        ctx[n++] = (uint16_t)token;
        int l;
        const char *texte = jetons_texte(j, token, &l);
        sortie = alloc_ok(realloc(sortie, taille + l + 1));
        memcpy(sortie + taille, texte, l); taille += l; sortie[taille] = 0;
        char *fin = strstr(sortie, "\n\n");
        const char *roles[] = {"\nUtilisateur :", "\nCain :"};
        for (size_t k = 0; k < 2; k++) {
            char *role = strstr(sortie, roles[k]);
            if (role && (!fin || role < fin)) fin = role;
        }
        if (fin) { *fin = 0; break; }
        if (n >= np + 16 && !memcmp(ctx + n - 8, ctx + n - 16, 8 * sizeof(*ctx))) break;
    }
    char *debut = sortie;
    while (*debut == ' ' || *debut == '\n' || *debut == '\r') debut++;
    memmove(sortie, debut, strlen(debut) + 1);
    taille = strlen(sortie);
    while (taille && (sortie[taille - 1] == ' ' || sortie[taille - 1] == '\n' || sortie[taille - 1] == '\r'))
        sortie[--taille] = 0;
    free(probs); free(ctx);
    return sortie;
}

static void repondre(Reseau *r, Jetons *j, Historique *h, const char *question,
                     float temperature, int candidats) {
    Config c = reseau_config(r);
    int reserve = conversation_reserve(c.contexte);
    size_t np, retires;
    uint16_t *prompt = conversation_prompt(h, j, question, c.contexte, reserve, &np, &retires);
    if (!prompt) { printf("Ta question dépasse mon contexte disponible. Raccourcis-la."); return; }
    if (retires) printf(GRIS "(%zu ancien(s) échange(s) retiré(s) du contexte.)\n" NORMAL, retires);
    char *meilleure = NULL;
    float meilleur_score = -INFINITY;
    for (int k = 0; k < candidats && !arret; k++) {
        char *rep = generer_reponse(r, j, prompt, np, reserve, temperature);
        if (arret) { free(rep); break; }
        float score = *rep ? score_reponse(r, j, prompt, np, rep) : -INFINITY;
        for (size_t t = 0; t < h->n; t++) if (!strcmp(rep, h->tours[t].reponse)) score -= 2;
        if (isfinite(score) && (!meilleure || score > meilleur_score)) {
            free(meilleure); meilleure = rep; meilleur_score = score;
        } else free(rep);
    }
    if (arret) printf("(Réponse interrompue ; échange non ajouté.)");
    else if (meilleure) {
        printf("%s", meilleure);
        historique_ajouter(h, j, question, meilleure);
    } else printf("Je n’ai pas réussi à produire une réponse exploitable. Essaie de reformuler.");
    free(meilleure); free(prompt);
}

// ---------------------------------------------------------
// ./cain serveur : le même réseau, piloté par l'interface
// ---------------------------------------------------------
// Une requête par ligne, une réponse par ligne. Les champs sont séparés par des
// tabulations ; dans un champ, \\ \t \n \r sont échappés. L'historique est envoyé
// à chaque question : l'interface garde la conversation, le réseau reste sans état.
//   INFO                                   -> OK chemin paramètres étape contexte
//   RECHARGER                              -> (prend le cerveau le plus récent) OK ...
//   REPONDRE temp k q1 r1 ... qn rn question -> CANDIDAT score texte (k fois au plus), FIN retirés
//   CALCUL expression                      -> OK 0|1 résultat
// En cas de problème : ERREUR message.
static void ecrire_echappe(const char *s) {
    for (; *s; s++) {
        if (*s == '\\') fputs("\\\\", stdout);
        else if (*s == '\t') fputs("\\t", stdout);
        else if (*s == '\n') fputs("\\n", stdout);
        else if (*s == '\r') fputs("\\r", stdout);
        else putchar(*s);
    }
}

static void desechapper(char *s) {
    char *o = s;
    for (; *s; s++) {
        if (*s != '\\' || !s[1]) { *o++ = *s; continue; }
        s++;
        *o++ = *s == 't' ? '\t' : *s == 'n' ? '\n' : *s == 'r' ? '\r' : *s;
    }
    *o = 0;
}

static void serveur_info(Reseau *r, const char *chemin) {
    printf("OK\t%s\t%zu\t%ld\t%d\n", chemin, reseau_nb_parametres(r), reseau_etape(r), reseau_config(r).contexte);
}

static Reseau *serveur_charger(Jetons *j, const char **chemin) {
    const char *c = cerveau_le_plus_recent();
    Reseau *r = c ? reseau_charger(c) : NULL;
    if (r && reseau_config(r).vocab != jetons_taille(j)) { reseau_liberer(r); r = NULL; }
    if (r) *chemin = c;
    return r;
}

typedef struct { char *texte; float score; } Candidat;
static int par_score(const void *a, const void *b) {
    float x = ((const Candidat *)a)->score, y = ((const Candidat *)b)->score;
    return (x < y) - (x > y);
}

static void serveur_repondre(Reseau *r, Jetons *j, char **champs, int nb) {
    if (nb < 4 || nb % 2) { printf("ERREUR\tRequête REPONDRE mal formée.\n"); return; }
    float temperature = (float)atof(champs[1]);
    int k = atoi(champs[2]);
    if (!(temperature > 0.05f && temperature < 3.0f)) temperature = 0.6f;
    if (k < 1 || k > 4) k = 2;
    Historique h = {0};
    for (int i = 3; i + 1 < nb - 1; i += 2) historique_ajouter(&h, j, champs[i], champs[i + 1]);
    const char *question = champs[nb - 1];
    Config c = reseau_config(r);
    int reserve = conversation_reserve(c.contexte);
    size_t np, retires;
    uint16_t *prompt = conversation_prompt(&h, j, question, c.contexte, reserve, &np, &retires);
    if (!prompt) { historique_vider(&h); printf("ERREUR\tTa question dépasse mon contexte disponible. Raccourcis-la.\n"); return; }
    Candidat cand[4];
    int n = 0;
    for (int t = 0; t < k; t++) {
        char *rep = generer_reponse(r, j, prompt, np, reserve, temperature);
        float score = *rep ? score_reponse(r, j, prompt, np, rep) : -INFINITY;
        for (size_t u = 0; u < h.n; u++) if (!strcmp(rep, h.tours[u].reponse)) score -= 2;
        int double_ = 0;
        for (int u = 0; u < n; u++) if (!strcmp(rep, cand[u].texte)) double_ = 1;
        if (!isfinite(score) || double_) { free(rep); continue; }
        cand[n++] = (Candidat){rep, score};
    }
    qsort(cand, (size_t)n, sizeof(*cand), par_score);
    for (int u = 0; u < n; u++) {
        printf("CANDIDAT\t%.4f\t", cand[u].score);
        ecrire_echappe(cand[u].texte);
        putchar('\n');
        free(cand[u].texte);
    }
    printf("FIN\t%zu\n", retires);
    free(prompt); historique_vider(&h);
}

static int serveur(void) {
    Jetons *j = jetons_charger(FICHIER_JETONS);
    const char *chemin = NULL;
    Reseau *r = j ? serveur_charger(j, &chemin) : NULL;
    if (!j || !r) {
        printf("ERREUR\tCerveau de parole absent ou incompatible avec cerveau/jetons.bin.\n");
        jetons_liberer(j); return 1;
    }
    srand((unsigned)time(NULL));
    printf("PRET\n");
    serveur_info(r, chemin);
    fflush(stdout);
    char *ligne = NULL;
    size_t cap = 0;
    while (getline(&ligne, &cap, stdin) >= 0) {
        ligne[strcspn(ligne, "\r\n")] = 0;
        char **champs = NULL;
        int nb = 0;
        for (char *debut = ligne;;) {
            char *tab = strchr(debut, '\t');
            if (tab) *tab = 0;
            champs = alloc_ok(realloc(champs, (size_t)(nb + 1) * sizeof(*champs)));
            desechapper(debut);
            champs[nb++] = debut;
            if (!tab) break;
            debut = tab + 1;
        }
        if (!strcmp(champs[0], "INFO")) serveur_info(r, chemin);
        else if (!strcmp(champs[0], "RECHARGER")) {
            const char *nouveau_chemin = NULL;
            Reseau *nouveau = serveur_charger(j, &nouveau_chemin);
            if (nouveau) { reseau_liberer(r); r = nouveau; chemin = nouveau_chemin; serveur_info(r, chemin); }
            else printf("ERREUR\tNouveau cerveau illisible : l'ancien reste chargé.\n");
        } else if (!strcmp(champs[0], "REPONDRE")) serveur_repondre(r, j, champs, nb);
        else if (!strcmp(champs[0], "CALCUL") && nb == 2) {
            char resultat[3072];
            bool ok = calculer(champs[1], resultat, sizeof(resultat));
            printf("OK\t%d\t", ok);
            ecrire_echappe(resultat);
            putchar('\n');
        } else printf("ERREUR\tCommande inconnue.\n");
        fflush(stdout);
        free(champs);
    }
    free(ligne);
    reseau_liberer(r); jetons_liberer(j);
    return 0;
}

// ./cain interface : lance le serveur de l'interface (interface/, en TypeScript).
static int lancer_interface(int argc, char **argv) {
    char executable[4096], script[8192];
    ssize_t n = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    if (n < 0) return 1;
    executable[n] = 0;
    char *slash = strrchr(executable, '/');
    if (!slash) return 1;
    *slash = 0;
    snprintf(script, sizeof(script), "%s/interface/dist/serveur/serveur.js", executable);
    if (access(script, R_OK)) {
        fprintf(stderr, "L'interface n'est pas encore construite : lance make interface.\n");
        return 1;
    }
    char **args = alloc_ok(calloc((size_t)argc + 3, sizeof(*args)));
    args[0] = "node"; args[1] = script;
    for (int i = 0; i < argc; i++) args[i + 2] = argv[i];
    if (chdir(executable)) { perror(executable); return 1; }
    execvp("node", args);
    perror("node (installe Node.js 20 ou plus)");
    free(args);
    return 1;
}

static int outil_web(int argc, char **argv) {
    char executable[4096], script[8192], python[8192];
    ssize_t n = readlink("/proc/self/exe", executable, sizeof(executable) - 1);
    if (n < 0) return 1;
    executable[n] = 0;
    char *slash = strrchr(executable, '/');
    if (!slash) return 1;
    *slash = 0;
    snprintf(script, sizeof(script), "%s/cain_collecte.py", executable);
    snprintf(python, sizeof(python), "%s/.venv/bin/python", executable);
    char **args = alloc_ok(calloc((size_t)argc + 3, sizeof(*args)));
    args[0] = access(python, X_OK) == 0 ? python : "python3";
    args[1] = script;
    for (int i = 0; i < argc; i++) args[i + 2] = argv[i];
    fflush(NULL);
    pid_t pid = fork();
    if (pid == 0) { execvp(args[0], args); perror("Outil web"); _exit(1); }
    free(args);
    if (pid < 0) { perror("fork"); return 1; }
    int statut;
    while (waitpid(pid, &statut, 0) < 0) if (errno != EINTR) return 1;
    return WIFEXITED(statut) ? WEXITSTATUS(statut) : 1;
}

static int parler(bool continuation) {
    Jetons *j = jetons_charger(FICHIER_JETONS);
    const char *chemin = continuation ? FICHIER_RESEAU :
        (access(FICHIER_WEB, F_OK) == 0 ? FICHIER_WEB : FICHIER_DIALOGUE);
    Reseau *r = reseau_charger(chemin);
    if (!continuation && !r) {
        printf("Le dialogue doit encore être entraîné :\n"
               "  ./cain entrainer --dialogues conversations.tsv --epoques 5 --heures 1\n"
               "Pour continuer un texte avec le cerveau des livres : ./cain continuer\n");
        jetons_liberer(j); return 1;
    }
    if (j == NULL || r == NULL) {
        printf("Cain n'a pas encore de cerveau. Pour le faire naître :\n"
               "  1. ./cain preparer              (il lit tes livres)\n"
               "  2. ./cain entrainer --heures 8  (il apprend ; laisse tourner)\n"
               "  3. ./cain entrainer --dialogues dialogues.tsv --heures 1\n"
               "  4. ./cain                       (tu lui parles)\n");
        return 1;
    }
    if (reseau_config(r).vocab != jetons_taille(j)) {
        printf("Le cerveau ne correspond pas aux jetons : relance ./cain entrainer.\n");
        return 1;
    }
    srand((unsigned)time(NULL));
    float temperature = continuation ? 0.8f : 0.6f;
    Historique historique = {0};
    int candidats = 2;
    printf("====================================================\n");
    printf(" Cain - ton réseau C, avec accès documentaire au web\n");
    printf("====================================================\n");
    printf(GRIS "Cerveau : %.1f millions de paramètres, %ld étapes d'apprentissage.\n"
                "%s\n"
                "/temp 0.5 à 1.2, /candidats 1 à 4, /historique, /nouveau, /quitter.\n"
                "Web : /web sujet, /lire URL, /explorer URL, /sources, /apprendre-web [étapes]\n"
                "Calcul vérifié : /calcul (12 + 3) * 4\n"
                "Ctrl+C interrompt une réponse.\n\n" NORMAL,
           reseau_nb_parametres(r) / 1e6, reseau_etape(r),
           continuation ? "Commence une phrase, Cain la continue." : "Conversation avec historique récent (limité par le contexte du modèle).");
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
        if (!strcmp(ligne, "/sources")) {
            char *args[] = {"sources"}; outil_web(1, args); continue;
        }
        if (!strncmp(ligne, "/web ", 5) || !strncmp(ligne, "/lire ", 6) || !strncmp(ligne, "/explorer ", 10)) {
            const char *action = !strncmp(ligne, "/web ", 5) ? "chercher" :
                                 !strncmp(ligne, "/lire ", 6) ? "lire" : "explorer";
            char *cible = strchr(ligne, ' ') + 1;
            char *args[] = {(char *)action, cible};
            outil_web(2, args); continue;
        }
        if (!strncmp(ligne, "/apprendre-web", 13) && (!ligne[13] || ligne[13] == ' ')) {
            int etapes = ligne[13] ? atoi(ligne + 14) : 20;
            if (!apprendre_web(etapes) && access(FICHIER_WEB, F_OK) == 0) {
                Reseau *nouveau = reseau_charger(FICHIER_WEB);
                if (nouveau) { reseau_liberer(r); r = nouveau; historique_vider(&historique);
                    printf("Cerveau web chargé, nouvelle conversation.\n"); }
            }
            continue;
        }
        if (!strncmp(ligne, "/calcul ", 8)) {
            char resultat[3072];
            bool ok = calculer(ligne + 8, resultat, sizeof(resultat));
            printf(JAUNE "Cain : " NORMAL "%s\n\n", resultat);
            if (!continuation && ok) historique_ajouter(&historique, j, ligne, resultat);
            continue;
        }
        if (!strcmp(ligne, "/historique")) {
            historique_afficher(&historique, stdout); continue;
        }
        if (!strcmp(ligne, "/nouveau")) {
            historique_vider(&historique); printf("Nouvelle conversation.\n"); continue;
        }
        if (!strncmp(ligne, "/candidats ", 11)) {
            int k = atoi(ligne + 11);
            if (k >= 1 && k <= 4) candidats = k;
            printf("Propositions comparées : %d.\n", candidats); continue;
        }
        if (strncmp(ligne, "/temp ", 6) == 0) {
            float t = (float)atof(ligne + 6);
            if (t > 0.05f && t < 3.0f) temperature = t;
            printf(GRIS "(température : %.2f)\n\n" NORMAL, temperature);
            continue;
        }
        printf(JAUNE "Cain : " NORMAL);
        fflush(stdout);
        if (continuation) {
            printf(GRIS "%s" NORMAL, ligne);
            ecrire(r, j, ligne, 200, temperature, true);
        } else repondre(r, j, &historique, ligne, temperature, candidats);
        printf("\n\n");
    }
    historique_vider(&historique);
    printf("Au revoir !\n");
    reseau_liberer(r);
    jetons_liberer(j);
    return 0;
}

static void aide(void) {
    printf("Utilisation :\n"
           "  ./cain                                              ton réseau C et ses outils web\n"
           "  ./cain web chercher SUJET [--pages 3]                recherche et stocke les pages\n"
           "  ./cain web lire URL                                  lit et stocke un document\n"
           "  ./cain web explorer URL [--pages 5]                   suit les liens publics\n"
           "  ./cain apprendre-web CIBLE [--etapes 20]              collecte puis entraîne ton réseau\n"
           "  ./cain entrainer-web [--etapes 20]                    apprend les textes déjà collectés\n"
           "  ./cain preparer [--livres dossier] [--vocab 4096]   lit tes livres et apprend ses jetons\n"
           "  ./cain entrainer [--heures 8] [--taille petit]      apprend (mini, petit, moyen, grand)\n"
           "  ./cain entrainer --dialogues conversations.tsv [--heures 1] [--epoques 5] apprend à répondre\n"
           "  ./cain                                              lui parler\n"
           "  ./cain continuer                                    compléter un texte\n"
           "  ./cain verifier                                     vérifie les calculs du réseau\n"
           "  ./cain interface [--port 4747]                      interface de discussion (navigateur)\n"
           "  ./cain apprendre-corrections [--etapes 30]          apprend tout de suite parole/apprises.tsv\n"
           "  ./cain serveur                                      réseau piloté ligne par ligne (pour l'interface)\n"
           "  ./cain entrainer-ecriture [--heures 8] [--taille petit] [--lot 16]\n"
           "                                                      apprend à lire ton écriture (mini, petit, moyen)\n"
           "  ./cain lire copie.pdf ligne.png ...                 lit ton écriture et l'écrit en LaTeX\n"
           "  ./cain lire --controle                              mesure sa lecture sur tes lignes de contrôle\n");
}

int main(int argc, char **argv) {
    if (argc < 2) return parler(false);
    if (!strcmp(argv[1], "web")) return outil_web(argc - 2, argv + 2);
    if (!strcmp(argv[1], "apprendre-web")) {
        char **args = alloc_ok(calloc((size_t)argc, sizeof(*args)));
        args[0] = "apprendre";
        for (int i = 2; i < argc; i++) args[i - 1] = argv[i];
        int resultat = outil_web(argc - 1, args); free(args); return resultat;
    }
    if (!strcmp(argv[1], "entrainer-web")) {
        int etapes = 20;
        if (argc == 4 && !strcmp(argv[2], "--etapes")) etapes = atoi(argv[3]);
        else if (argc != 2) { fprintf(stderr, "./cain entrainer-web [--etapes 20]\n"); return 1; }
        return apprendre_web(etapes);
    }
    if (!strcmp(argv[1], "serveur")) return serveur();
    if (!strcmp(argv[1], "interface")) return lancer_interface(argc - 2, argv + 2);
    if (!strcmp(argv[1], "apprendre-corrections")) {
        int etapes = 30;
        if (argc == 4 && !strcmp(argv[2], "--etapes")) etapes = atoi(argv[3]);
        else if (argc != 2) { fprintf(stderr, "./cain apprendre-corrections [--etapes 30]\n"); return 1; }
        return apprendre_corrections(etapes);
    }
    if (!strcmp(argv[1], "labo")) return parler(false);
    if (!strcmp(argv[1], "lire")) {
        if (argc < 3) { aide(); return 1; }
        return lire_ecriture(argc - 2, argv + 2);
    }
    if (!strcmp(argv[1], "envoyer")) return system("python3 ecriture/envoyer.py") != 0;
    if (!strcmp(argv[1], "entrainer-ecriture")) {
        double h = 8;
        const char *t = NULL;
        int lot = 16;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--heures") && i + 1 < argc) h = atof(argv[++i]);
            else if (!strcmp(argv[i], "--taille") && i + 1 < argc) t = argv[++i];
            else if (!strcmp(argv[i], "--lot") && i + 1 < argc) lot = atoi(argv[++i]);
            else { aide(); return 1; }
        }
        if (!isfinite(h) || h <= 0 || lot < 1 || lot > 256) { fprintf(stderr, "Durée ou lot invalide.\n"); return 1; }
        return entrainer_ecriture(h, t, lot);
    }
    const char *cmd = argv[1];
    const char *livres = DOSSIER_LIVRES, *taille = NULL, *dialogues = NULL;
    int epoques = 5;
    int vocab = 4096;
    double heures = 8;
    bool duree_donnee = false;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--livres") == 0 && i + 1 < argc) livres = argv[++i];
        else if (strcmp(argv[i], "--vocab") == 0 && i + 1 < argc) vocab = atoi(argv[++i]);
        else if (strcmp(argv[i], "--heures") == 0 && i + 1 < argc) { heures = atof(argv[++i]); duree_donnee = true; }
        else if (strcmp(argv[i], "--epoques") == 0 && i + 1 < argc) epoques = atoi(argv[++i]);
        else if (strcmp(argv[i], "--dialogues") == 0 && i + 1 < argc) dialogues = argv[++i];
        else if (strcmp(argv[i], "--taille") == 0 && i + 1 < argc) taille = argv[++i];
        else {
            aide();
            return 1;
        }
    }
    if (strcmp(cmd, "preparer") == 0) return preparer(livres, vocab);
    if (strcmp(cmd, "entrainer") == 0) {
        if (dialogues && !duree_donnee) heures = 1;
        if (!isfinite(heures) || heures <= 0) { fprintf(stderr, "Durée invalide.\n"); return 1; }
        if (epoques < 1 || epoques > 10000) { fprintf(stderr, "Nombre d’époques invalide.\n"); return 1; }
        return dialogues ? entrainer_dialogue(dialogues, heures, epoques) : entrainer(heures, taille);
    }
    if (strcmp(cmd, "continuer") == 0) return parler(true);
    if (strcmp(cmd, "verifier") == 0) return verifier() | verifier_yeux();
    aide();
    return 1;
}
