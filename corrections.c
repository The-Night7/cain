// =========================================================
//  Apprendre tes corrections tout de suite
// ---------------------------------------------------------
//  Les réponses que tu corriges (interface, bot) sont dans
//  parole/apprises.tsv. L'entraînement de nuit les apprend
//  déjà ; ici, quelques étapes les apprennent sans attendre.
//
//  Garde-fous : seules les réponses comptent dans l'erreur
//  (la question est masquée) ; une moitié de conversations.tsv
//  est révisée en même temps, l'autre moitié sert de contrôle.
//  Le résultat n'est gardé que si l'erreur sur tes corrections
//  baisse et si le contrôle ne se dégrade pas de plus de 0,05.
//  cain.bin n'est jamais modifié : l'entraînement de nuit le
//  reprend comme avant.
// =========================================================
#include "corrections.h"
#include "conversation.h"
#include "jetons.h"
#include "reseau.h"

#include <math.h>
#include <omp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define FICHIER_CORRECTIONS "parole/apprises.tsv"
#define FICHIER_CONTROLE    "conversations.tsv"
#define SORTIE              "cerveau/cain-corrige.bin"
#define MAX_CONTROLE        128

typedef struct { uint16_t *entrees, *cibles; int n; } Exemple;
typedef struct { Exemple *ex; size_t n; } Exemples;

static volatile sig_atomic_t interrompu;
static void interrompre(int sig) { (void)sig; interrompu = 1; }

const char *cerveau_le_plus_recent(void) {
    static const char *chemins[] = {"cerveau/cain.bin", SORTIE, "cerveau/cain-web.bin"};
    const char *meilleur = NULL;
    struct timespec date = {0, 0};
    for (size_t i = 0; i < sizeof(chemins) / sizeof(*chemins); i++) {
        struct stat s;
        if (stat(chemins[i], &s)) continue;
        if (!meilleur || s.st_mtim.tv_sec > date.tv_sec ||
            (s.st_mtim.tv_sec == date.tv_sec && s.st_mtim.tv_nsec > date.tv_nsec)) {
            meilleur = chemins[i]; date = s.st_mtim;
        }
    }
    return meilleur;
}

static void liberer(Exemples *e) {
    for (size_t i = 0; i < e->n; i++) { free(e->ex[i].entrees); free(e->ex[i].cibles); }
    free(e->ex); e->ex = NULL; e->n = 0;
}

// Un échange seul, au format appris par Cain : « Utilisateur : q\nCain : r\n\n ».
static int ajouter(Exemples *e, Jetons *j, int contexte, const char *q, const char *r) {
    size_t cap = strlen(r) + 4;
    char *texte = malloc(cap);
    if (!texte) return -1;
    snprintf(texte, cap, " %s\n\n", r);
    uint16_t *rep, *prompt;
    size_t nr = jetons_encoder(j, texte, strlen(texte), &rep), np, retires;
    free(texte);
    int reserve = conversation_reserve(contexte);
    if (nr > (size_t)reserve) reserve = (int)nr;
    Historique vide = {0};
    prompt = reserve < contexte ? conversation_prompt(&vide, j, q, contexte, reserve, &np, &retires) : NULL;
    if (!prompt || np + nr < 2 || np + nr - 1 > (size_t)contexte) { free(prompt); free(rep); return 1; }
    Exemple x = {malloc((np + nr) * sizeof(uint16_t)), malloc((np + nr) * sizeof(uint16_t)), (int)(np + nr - 1)};
    Exemple *nouveau = realloc(e->ex, (e->n + 1) * sizeof(*e->ex));
    if (!x.entrees || !x.cibles || !nouveau) {
        free(x.entrees); free(x.cibles); free(prompt); free(rep);
        if (nouveau) e->ex = nouveau;
        return -1;
    }
    e->ex = nouveau;
    memcpy(x.entrees, prompt, np * sizeof(uint16_t));
    memcpy(x.entrees + np, rep, nr * sizeof(uint16_t));
    for (int k = 0; k < x.n; k++) x.cibles[k] = (size_t)(k + 1) < np ? UINT16_MAX : x.entrees[k + 1];
    e->ex[e->n++] = x;
    free(prompt); free(rep);
    return 0;
}

// question<TAB>réponse, ou id<TAB>question<TAB>réponse (on garde les deux derniers champs).
static int lire_tsv(const char *chemin, Exemples *e, Jetons *j, int contexte, size_t max, size_t *trop_longs) {
    FILE *f = fopen(chemin, "r");
    if (!f) return -1;
    char *ligne = NULL; size_t cap = 0; int erreur = 0;
    while (e->n < max && getline(&ligne, &cap, f) >= 0) {
        ligne[strcspn(ligne, "\r\n")] = 0;
        if (!ligne[0] || ligne[0] == '#') continue;
        char *r = strrchr(ligne, '\t');
        if (!r) continue;
        *r++ = 0;
        char *q = strrchr(ligne, '\t');
        q = q ? q + 1 : ligne;
        if (!*q || !*r) continue;
        int res = ajouter(e, j, contexte, q, r);
        if (res < 0) { erreur = 1; break; }
        if (res > 0 && trop_longs) (*trop_longs)++;
    }
    free(ligne); fclose(f);
    return erreur ? -1 : 0;
}

static float mesurer(Reseau *r, const Exemples *e, size_t debut, size_t pas) {
    double total = 0; size_t nb = 0;
    for (size_t i = debut; i < e->n; i += pas) {
        total += reseau_evaluer(r, e->ex[i].entrees, e->ex[i].cibles, 1, e->ex[i].n); nb++;
    }
    return nb ? (float)(total / nb) : 0;
}

int apprendre_corrections(int etapes) {
    if (etapes < 1 || etapes > 2000) { fprintf(stderr, "--etapes : de 1 à 2000.\n"); return 1; }
    const char *source = cerveau_le_plus_recent();
    Jetons *j = jetons_charger("cerveau/jetons.bin");
    Reseau *r = source ? reseau_charger(source) : NULL;
    if (!j || !r || reseau_config(r).vocab != jetons_taille(j) || reseau_config(r).vocab >= 65536) {
        fprintf(stderr, "Cerveau de parole absent, illisible ou incompatible avec les jetons.\n");
        jetons_liberer(j); reseau_liberer(r); return 1;
    }
    int contexte = reseau_config(r).contexte;
    Exemples corr = {0}, controle = {0};
    size_t trop_longs = 0;
    int erreur = 0;
    if (lire_tsv(FICHIER_CORRECTIONS, &corr, j, contexte, 100000, &trop_longs) || !corr.n) {
        fprintf(stderr, "Aucune correction à apprendre dans %s.\n", FICHIER_CORRECTIONS);
        erreur = 1; goto fini;
    }
    lire_tsv(FICHIER_CONTROLE, &controle, j, contexte, MAX_CONTROLE, NULL);

    int threads = omp_get_max_threads();
    if (!getenv("OMP_NUM_THREADS") && threads > 4) omp_set_num_threads(4);
    // Moitié paire de conversations.tsv : révisée. Moitié impaire : jamais apprise ici, sert de contrôle.
    int revision = controle.n >= 4;
    float avant = mesurer(r, &corr, 0, 1);
    float ctrl_avant = revision ? mesurer(r, &controle, 1, 2) : 0;
    printf("Cerveau de départ : %s (étape %ld)\n", source, reseau_etape(r));
    printf("%zu correction(s) à apprendre", corr.n);
    if (trop_longs) printf(", %zu trop longue(s) pour le contexte, ignorée(s)", trop_longs);
    printf(".\nErreur sur tes corrections : %.3f", avant);
    if (revision) printf(" | contrôle : %.3f", ctrl_avant);
    printf("\n"); fflush(stdout);

    void (*ancien)(int) = signal(SIGINT, interrompre);
    void (*ancien_term)(int) = signal(SIGTERM, interrompre);
    interrompu = 0;
    srand((unsigned)time(NULL));
    int faits = 0;
    for (; faits < etapes && !interrompu; faits++) {
        Exemple *x;
        if (revision && faits % 4 == 3) x = &controle.ex[2 * ((size_t)rand() % ((controle.n + 1) / 2))];
        else x = &corr.ex[(size_t)rand() % corr.n];
        float taux = 5e-5f * fminf(1.0f, (faits + 1) / 5.0f);
        float perte = reseau_apprendre(r, x->entrees, x->cibles, 1, x->n, taux, 0.01f);
        if (!isfinite(perte)) { erreur = 1; break; }
        if (!faits || (faits + 1) % 5 == 0 || faits + 1 == etapes) {
            printf("Étape %d/%d | erreur %.3f\n", faits + 1, etapes, perte); fflush(stdout);
        }
    }
    signal(SIGINT, ancien); signal(SIGTERM, ancien_term);
    if (erreur) { fprintf(stderr, "Erreur numérique : rien n'est gardé.\n"); goto fin_threads; }
    float apres = mesurer(r, &corr, 0, 1);
    float ctrl_apres = revision ? mesurer(r, &controle, 1, 2) : 0;
    printf("%d étape(s). Erreur sur tes corrections : %.3f -> %.3f", faits, avant, apres);
    if (revision) printf(" | contrôle : %.3f -> %.3f", ctrl_avant, ctrl_apres);
    printf("\n");
    if (faits && isfinite(apres) && apres < avant && (!revision || (isfinite(ctrl_apres) && ctrl_apres <= ctrl_avant + 0.05f))) {
        const char *tmp = SORTIE ".tmp";
        if (reseau_sauver(r, tmp) || rename(tmp, SORTIE)) { perror(SORTIE); remove(tmp); erreur = 1; }
        else printf("RETENU : poids mis à jour dans %s. cain.bin n'a pas changé.\n", SORTIE);
    } else printf("ÉCARTÉ : les mesures ne se sont pas améliorées. Le cerveau précédent est conservé.\n");
fin_threads:
    omp_set_num_threads(threads);
fini:
    liberer(&corr); liberer(&controle);
    jetons_liberer(j); reseau_liberer(r);
    return erreur;
}
