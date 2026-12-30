#include "web_apprendre.h"
#include "reseau.h"
#include "jetons.h"
#include "corrections.h"
#include <ctype.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <omp.h>

#define SORTIE "cerveau/cain-web.bin"
typedef struct { uint16_t *tokens; size_t n; } Document;
static volatile sig_atomic_t interrompu;
static void interrompre(int sig) { (void)sig; interrompu = 1; }
static int fichier_valide(const char *s) {
    if (strlen(s) != 68 || strcmp(s + 64, ".txt")) return 0;
    for (int i = 0; i < 64; i++) if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}
static float evaluer_docs(Reseau *r, Document *d, size_t debut, size_t fin) {
    double perte = 0; int nb = 0;
    Config c = reseau_config(r);
    for (size_t i = debut; i < fin; i++) {
        int t = (int)(d[i].n - 1);
        if (t > c.contexte) t = c.contexte;
        if (t > 128) t = 128;
        perte += reseau_evaluer(r, d[i].tokens, d[i].tokens + 1, 1, t); nb++;
    }
    return nb ? (float)(perte / nb) : 0;
}

int apprendre_web(int etapes) {
    if (etapes < 1 || etapes > 10000) { fprintf(stderr, "--etapes : de 1 à 10000.\n"); return 1; }
    Jetons *j = jetons_charger("cerveau/jetons.bin");
    Reseau *r = NULL;
    // Le cerveau de parole le plus récent (cain.bin de la nuit, corrections ou web), sinon dialogue.bin.
    const char *source = cerveau_le_plus_recent();
    if (!source && !access("cerveau/dialogue.bin", F_OK)) source = "cerveau/dialogue.bin";
    if (source) r = reseau_charger(source);
    if (!j || !r || reseau_config(r).vocab != jetons_taille(j)) {
        fprintf(stderr, "Cerveau absent, illisible ou incompatible : prépare et entraîne d'abord Cain.\n");
        jetons_liberer(j); reseau_liberer(r); return 1;
    }
    FILE *index = fopen("cerveau/web/index.txt", "r");
    if (!index) { fprintf(stderr, "Aucun texte web : utilise ./cain web lire URL ou chercher SUJET.\n"); jetons_liberer(j); reseau_liberer(r); return 1; }
    Document *docs = NULL; size_t nb = 0, total = 0;
    char nom[256]; int erreur = 0;
    while (fgets(nom, sizeof(nom), index)) {
        nom[strcspn(nom, "\r\n")] = 0;
        if (!fichier_valide(nom) || nb >= 1000) { erreur = 1; break; }
        char chemin[512]; snprintf(chemin, sizeof(chemin), "cerveau/web/documents/%s", nom);
        FILE *f = fopen(chemin, "rb");
        if (!f) { erreur = 1; break; }
        char *texte = malloc(200001);
        if (!texte) { fclose(f); erreur = 1; break; }
        size_t n = fread(texte, 1, 200000, f);
        int invalide = ferror(f) || fgetc(f) != EOF || memchr(texte, 0, n) != NULL;
        fclose(f);
        if (invalide || total + n > 20u * 1024 * 1024) { free(texte); erreur = 1; break; }
        uint16_t *tokens; size_t nt = jetons_encoder(j, texte, n, &tokens);
        free(texte); total += n;
        if (nt < 16) { free(tokens); continue; }
        Document *nouveau = realloc(docs, (nb + 1) * sizeof(*docs));
        if (!nouveau) { free(tokens); erreur = 1; break; }
        docs = nouveau; docs[nb++] = (Document){tokens, nt};
    }
    if (ferror(index)) erreur = 1;
    fclose(index);
    if (erreur || !nb) { fprintf(stderr, "Corpus web absent, trop court, invalide ou trop volumineux (20 Mo maximum).\n"); erreur = 1; goto fini; }
    // Pages complètes séparées, pas deux fenêtres du même texte.
    size_t train = nb >= 3 ? nb - (nb / 5 ? nb / 5 : 1) : nb;
    int threads = omp_get_max_threads();
    if (!getenv("OMP_NUM_THREADS") && threads > 4) omp_set_num_threads(4);
    uint16_t references[4][129]; int nb_refs = 0;
    int ref_t = reseau_config(r).contexte < 128 ? reseau_config(r).contexte : 128;
    FILE *livres = fopen("cerveau/corpus.bin", "rb");
    if (livres) {
        char magie[8]; uint64_t nt = 0;
        if (fread(magie, 1, 8, livres) == 8 && !memcmp(magie, "CAINCOR1", 8) &&
            fread(&nt, sizeof(nt), 1, livres) == 1 && nt > (uint64_t)ref_t && nt < (1ULL << 32)) {
            for (int k = 0; k < 4; k++) {
                long offset = 16 + (long)(((nt - ref_t - 1) * k / 3) * 2);
                if (!fseek(livres, offset, SEEK_SET) && fread(references[nb_refs], sizeof(uint16_t), ref_t + 1, livres) == (size_t)ref_t + 1) {
                    int valide = 1;
                    for (int v = 0; v <= ref_t; v++) if (references[nb_refs][v] >= reseau_config(r).vocab) valide = 0;
                    if (valide) nb_refs++;
                }
            }
        }
        fclose(livres);
    }
    float livres_avant = 0;
    for (int k = 0; k < nb_refs; k++) livres_avant += reseau_evaluer(r, references[k], references[k] + 1, 1, ref_t) / nb_refs;
    float avant = evaluer_docs(r, docs, 0, train);
    float val_avant = train < nb ? evaluer_docs(r, docs, train, nb) : 0;
    printf("Réseau C : %s -> %s\n%zu documents, %.1f Ko. %zu page(s) réservée(s) à la mesure.\n",
           source, SORTIE, nb, total / 1024.0, nb - train);
    printf("Erreur initiale sur les textes web : %.3f", avant);
    if (train < nb) printf(" | validation %.3f", val_avant);
    else printf(" | pas de mesure sur des pages séparées");
    if (nb_refs) printf(" | rappel livres %.3f", livres_avant);
    printf("\n"); fflush(stdout);
    // Une mise à jour est retenue seulement si les mesures ne se dégradent pas.
    // Le fichier précédent et les cerveaux d'origine restent intacts en cas de rejet.
    void (*ancien_signal)(int) = signal(SIGINT, interrompre);
    interrompu = 0;
    srand(42); int faits = 0;
    for (; faits < etapes && !interrompu; faits++) {
        Document *d = &docs[(size_t)rand() % train];
        int t = reseau_config(r).contexte;
        if (t > 128) t = 128;
        if ((size_t)t >= d->n) t = (int)d->n - 1;
        size_t plage = d->n - (size_t)t;
        size_t o = (size_t)rand() % plage;
        float perte;
        if (nb_refs && faits % 4 == 3) {
            int k = (faits / 4) % nb_refs;
            perte = reseau_apprendre(r, references[k], references[k] + 1, 1, ref_t, 1e-5f, 0.01f);
        } else perte = reseau_apprendre(r, d->tokens + o, d->tokens + o + 1, 1, t, 1e-5f, 0.01f);
        if (!isfinite(perte)) { erreur = 1; break; }
        if (!faits || (faits + 1) % 10 == 0) { printf("Étape web %d/%d | erreur %.3f\n", faits + 1, etapes, perte); fflush(stdout); }
    }
    signal(SIGINT, ancien_signal);
    if (!erreur) {
        float apres = evaluer_docs(r, docs, 0, train);
        float val_apres = train < nb ? evaluer_docs(r, docs, train, nb) : 0;
        float livres_apres = 0;
        for (int k = 0; k < nb_refs; k++) livres_apres += reseau_evaluer(r, references[k], references[k] + 1, 1, ref_t) / nb_refs;
        printf("%d étapes calculées. Erreur textes : %.3f -> %.3f", faits, avant, apres);
        if (train < nb) printf(" | validation %.3f -> %.3f", val_avant, val_apres);
        if (nb_refs) printf(" | rappel livres %.3f -> %.3f", livres_avant, livres_apres);
        printf("\n");
        if (faits && (!nb_refs || (isfinite(livres_apres) && livres_apres <= livres_avant + 0.05f)) && isfinite(apres) && apres <= avant && (train == nb || (isfinite(val_apres) && val_apres <= val_avant))) {
            erreur = reseau_sauver(r, SORTIE) != 0;
            if (!erreur) printf("Poids de Cain réellement mis à jour : %s.\n", SORTIE);
        } else printf("Mise à jour écartée : mesures sans amélioration ou dégradées. Ancien cerveau conservé.\n");
    } else fprintf(stderr, "Erreur numérique : ancien cerveau conservé.\n");
    omp_set_num_threads(threads);
fini:
    for (size_t i = 0; i < nb; i++) free(docs[i].tokens);
    free(docs); jetons_liberer(j); reseau_liberer(r);
    return erreur;
}
