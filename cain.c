// =========================================================
//  Cain v5 : un vrai modèle de langage, 100 % en local
// ---------------------------------------------------------
//  Cain charge un modèle de langage open source (fichier .gguf)
//  avec la bibliothèque llama.cpp et discute avec vous dans le
//  terminal. Aucune connexion internet n'est nécessaire une fois
//  le modèle téléchargé.
//
//  Il garde une mémoire à long terme dans "memoire.txt" :
//  tout ce que vous lui demandez de retenir y est écrit, et il
//  le relit à chaque démarrage.
//
//  Compilation et installation : voir le README (make).
// =========================================================

#include "llama.h"

#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define MODELE_PAR_DEFAUT  "modeles/cain.gguf"
#define FICHIER_MEMOIRE    "memoire.txt"
#define MAX_LIGNE          4096
#define MARGE_REPONSE      512   // place minimale gardée pour la réponse de Cain

// Couleurs du terminal
#define VERT   "\033[32m"
#define JAUNE  "\033[33m"
#define GRIS   "\033[90m"
#define NORMAL "\033[0m"

// ---------------------------------------------------------
// La personnalité de Cain (le "prompt système")
// ---------------------------------------------------------
static const char *PERSONNALITE =
    "Tu es Cain, une intelligence artificielle qui tourne entièrement en local "
    "sur l'ordinateur de la personne qui t'a créé. Tu as d'abord été un petit "
    "réseau de neurones en C qui apprenait la porte XOR, puis un chatbot à "
    "mots-clés, et aujourd'hui tu es un vrai modèle de langage.\n"
    "Tu es curieux, chaleureux, honnête et un peu malicieux. Tu réponds en "
    "français par défaut (ou dans la langue de ton interlocuteur), de façon claire "
    "et naturelle, sans blabla inutile. Quand tu ne sais pas quelque chose, tu le "
    "dis franchement au lieu d'inventer. Tu peux aider à programmer, expliquer, "
    "réfléchir, écrire ou simplement discuter.";

// ---------------------------------------------------------
// Petites fonctions utilitaires
// ---------------------------------------------------------
static void *verifier_alloc(void *p) {
    if (p == NULL) {
        fprintf(stderr, "Cain : (erreur critique) plus de mémoire disponible.\n");
        exit(1);
    }
    return p;
}

static char *dupliquer(const char *s) {
    return verifier_alloc(strdup(s));
}

static void retirer_saut_de_ligne(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) s[--len] = '\0';
}

// Texte qui grandit automatiquement (pour construire les réponses)
typedef struct {
    char  *txt;
    size_t len;
    size_t cap;
} Texte;

static void texte_ajouter(Texte *t, const char *s, size_t n) {
    if (t->len + n + 1 > t->cap) {
        t->cap = (t->len + n + 1) * 2;
        t->txt = verifier_alloc(realloc(t->txt, t->cap));
    }
    memcpy(t->txt + t->len, s, n);
    t->len += n;
    t->txt[t->len] = '\0';
}

// ---------------------------------------------------------
// Ctrl+C : interrompt la réponse en cours au lieu de tout quitter
// ---------------------------------------------------------
static volatile sig_atomic_t interrompu = 0;
static volatile sig_atomic_t en_train_de_parler = 0;

static void gestion_ctrl_c(int sig) {
    (void)sig;
    if (!en_train_de_parler) {
        // Au repos, Ctrl+C quitte le programme
        const char msg[] = "\n";
        (void)!write(STDOUT_FILENO, msg, sizeof(msg) - 1);
        _exit(0);
    }
    interrompu = 1;
}

// ---------------------------------------------------------
// Clavier : pendant que Cain parle, ce que vous tapez n'est ni
// affiché ni envoyé (sinon ça deviendrait le message suivant)
// ---------------------------------------------------------
static struct termios terminal_normal;
static bool terminal_modifie = false;

static void clavier_en_pause(void) {
    if (!isatty(STDIN_FILENO) || tcgetattr(STDIN_FILENO, &terminal_normal) != 0) return;
    struct termios muet = terminal_normal;
    muet.c_lflag &= ~(ECHO);
    if (tcsetattr(STDIN_FILENO, TCSANOW, &muet) == 0) terminal_modifie = true;
}

static void clavier_reprise(void) {
    if (!terminal_modifie) return;
    tcflush(STDIN_FILENO, TCIFLUSH);   // on jette ce qui a été tapé entre-temps
    tcsetattr(STDIN_FILENO, TCSANOW, &terminal_normal);
    terminal_modifie = false;
}

// ---------------------------------------------------------
// Mémoire à long terme (fichier memoire.txt)
// ---------------------------------------------------------
typedef struct {
    char **lignes;
    int    nb;
} Memoire;

static void memoire_charger(Memoire *m) {
    FILE *f = fopen(FICHIER_MEMOIRE, "r");
    if (f == NULL) return;
    char ligne[MAX_LIGNE];
    while (fgets(ligne, sizeof(ligne), f) != NULL) {
        retirer_saut_de_ligne(ligne);
        if (ligne[0] == '\0') continue;
        m->lignes = verifier_alloc(realloc(m->lignes, (m->nb + 1) * sizeof(char *)));
        m->lignes[m->nb++] = dupliquer(ligne);
    }
    fclose(f);
}

static void memoire_ajouter(Memoire *m, const char *souvenir) {
    m->lignes = verifier_alloc(realloc(m->lignes, (m->nb + 1) * sizeof(char *)));
    m->lignes[m->nb++] = dupliquer(souvenir);
    FILE *f = fopen(FICHIER_MEMOIRE, "a");
    if (f != NULL) {
        fprintf(f, "%s\n", souvenir);
        fclose(f);
    }
}

static void memoire_effacer(Memoire *m) {
    for (int i = 0; i < m->nb; i++) free(m->lignes[i]);
    free(m->lignes);
    m->lignes = NULL;
    m->nb = 0;
    FILE *f = fopen(FICHIER_MEMOIRE, "w");
    if (f != NULL) fclose(f);
}

// Construit le prompt système : personnalité + souvenirs
static char *construire_systeme(const Memoire *m) {
    Texte t = {0};
    texte_ajouter(&t, PERSONNALITE, strlen(PERSONNALITE));
    if (m->nb > 0) {
        const char *entete = "\n\nVoici ce que tu as retenu des conversations précédentes "
                             "(ta mémoire à long terme) :\n";
        texte_ajouter(&t, entete, strlen(entete));
        for (int i = 0; i < m->nb; i++) {
            texte_ajouter(&t, "- ", 2);
            texte_ajouter(&t, m->lignes[i], strlen(m->lignes[i]));
            texte_ajouter(&t, "\n", 1);
        }
    }
    return t.txt;
}

// ---------------------------------------------------------
// La conversation
// ---------------------------------------------------------
typedef struct {
    llama_chat_message *msg;   // msg[0] = système, puis utilisateur / Cain en alternance
    int                 nb;
} Conversation;

static void conv_ajouter(Conversation *c, const char *role, const char *contenu) {
    c->msg = verifier_alloc(realloc(c->msg, (c->nb + 1) * sizeof(llama_chat_message)));
    c->msg[c->nb].role = role;
    c->msg[c->nb].content = dupliquer(contenu);
    c->nb++;
}

static void conv_retirer(Conversation *c, int index) {
    free((char *)c->msg[index].content);
    memmove(&c->msg[index], &c->msg[index + 1], (c->nb - index - 1) * sizeof(llama_chat_message));
    c->nb--;
}

// Garde seulement le message système
static void conv_vider(Conversation *c) {
    while (c->nb > 1) conv_retirer(c, c->nb - 1);
}

static void conv_changer_systeme(Conversation *c, char *systeme) {
    free((char *)c->msg[0].content);
    c->msg[0].content = systeme;
}

// ---------------------------------------------------------
// Le "cerveau" : modèle + contexte + échantillonneur
// ---------------------------------------------------------
typedef struct {
    struct llama_model        *modele;
    const struct llama_vocab  *vocab;
    struct llama_context      *ctx;
    struct llama_sampler      *echantillonneur;
    struct llama_batch_ext    *lot;
    const char                *modele_chat;    // format de discussion du modèle
    char                      *formate;        // conversation mise en forme
    int                        taille_formate;
    int                        long_precedente; // partie déjà "lue" par le modèle
    char                      *deja_lu;        // copie de cette partie, pour vérifier
} Cerveau;

static int tokens_utilises(Cerveau *c) {
    return llama_memory_seq_pos_max(llama_get_memory(c->ctx), 0) + 1;
}

// Oublie tout ce que le modèle a lu : il relira la conversation entière
static void cerveau_reinitialiser(Cerveau *c) {
    llama_memory_clear(llama_get_memory(c->ctx), true);
    c->long_precedente = 0;
    free(c->deja_lu);
    c->deja_lu = NULL;
}

// Retient quelle partie de la conversation le modèle a déjà lue
static void memoriser_deja_lu(Cerveau *c, int longueur) {
    free(c->deja_lu);
    c->deja_lu = verifier_alloc(malloc(longueur + 1));
    memcpy(c->deja_lu, c->formate, longueur);
    c->deja_lu[longueur] = '\0';
    c->long_precedente = longueur;
}

// Met la conversation au format attendu par le modèle
static int formater(Cerveau *c, const Conversation *conv, bool ajouter_tour_de_cain) {
    int n = llama_chat_apply_template(c->modele_chat, conv->msg, conv->nb,
                                      ajouter_tour_de_cain, c->formate, c->taille_formate);
    if (n > c->taille_formate) {
        c->taille_formate = n * 2;
        c->formate = verifier_alloc(realloc(c->formate, c->taille_formate));
        n = llama_chat_apply_template(c->modele_chat, conv->msg, conv->nb,
                                      ajouter_tour_de_cain, c->formate, c->taille_formate);
    }
    return n;
}

// Donne des jetons à lire au modèle, par paquets de n_batch
static int lire_jetons(Cerveau *c, const llama_token *jetons, int n) {
    const int taille_paquet = (int)llama_n_batch(c->ctx);
    for (int debut = 0; debut < n; debut += taille_paquet) {
        int nb = n - debut < taille_paquet ? n - debut : taille_paquet;
        llama_pos pos0 = tokens_utilises(c);
        llama_batch_ext_clear(c->lot);
        for (int i = 0; i < nb; i++) {
            int idx = llama_batch_ext_add_token(c->lot, 0, jetons[debut + i]);
            llama_pos pos = pos0 + i;
            llama_batch_ext_set_pos(c->lot, idx, &pos);
        }
        // on ne demande la prédiction que pour le tout dernier jeton
        if (debut + nb == n) llama_batch_ext_set_output_logits(c->lot, nb - 1, true);
        if (llama_process(c->ctx, LLAMA_PROCESS_TYPE_DECODE, c->lot) != 0) return -1;
    }
    return 0;
}

// Découpe un texte en jetons (tokens). Renvoie un tableau à libérer.
static llama_token *tokeniser(Cerveau *c, const char *texte, int longueur, int *n_jetons) {
    const bool debut = tokens_utilises(c) == 0;
    int n = -llama_tokenize(c->vocab, texte, longueur, NULL, 0, debut, true);
    llama_token *jetons = verifier_alloc(malloc((n > 0 ? n : 1) * sizeof(llama_token)));
    if (llama_tokenize(c->vocab, texte, longueur, jetons, n, debut, true) < 0) {
        free(jetons);
        return NULL;
    }
    *n_jetons = n;
    return jetons;
}

// Fait lire la personnalité (le prompt système) au modèle à l'avance,
// pour que la première réponse arrive plus vite
static void prechauffer(Cerveau *c, const Conversation *conv) {
    cerveau_reinitialiser(c);
    Conversation systeme_seul = { conv->msg, 1 };
    int n = formater(c, &systeme_seul, false);
    if (n <= 0) return;
    int n_jetons = 0;
    llama_token *jetons = tokeniser(c, c->formate, n, &n_jetons);
    if (jetons == NULL) return;
    if (n_jetons > 0 && n_jetons < (int)llama_n_ctx(c->ctx) / 2 && lire_jetons(c, jetons, n_jetons) == 0) {
        memoriser_deja_lu(c, n);
    } else {
        cerveau_reinitialiser(c);
    }
    free(jetons);
}

// ---------------------------------------------------------
// Un tour de parole : l'utilisateur parle, Cain répond
// ---------------------------------------------------------
static void repondre(Cerveau *c, Conversation *conv, const char *message) {
    conv_ajouter(conv, "user", message);
    const int n_ctx = (int)llama_n_ctx(c->ctx);

    // 1. Préparer ce que le modèle doit lire. Si la conversation devient trop
    //    longue pour sa mémoire de travail, on oublie les plus vieux échanges.
    llama_token *jetons = NULL;
    int n_jetons = 0;
    int long_invite = 0;   // longueur du texte mis en forme, jusqu'au tour de Cain
    while (1) {
        int n = formater(c, conv, true);
        if (n < 0) {
            fprintf(stderr, "Cain : (erreur) impossible de mettre en forme la conversation.\n");
            conv_retirer(conv, conv->nb - 1);
            return;
        }
        // Le début de la conversation doit être exactement ce que le modèle
        // a déjà lu ; sinon, il relit tout depuis le début.
        if (c->long_precedente > 0 &&
            (n < c->long_precedente || memcmp(c->formate, c->deja_lu, c->long_precedente) != 0)) {
            cerveau_reinitialiser(c);
        }
        jetons = tokeniser(c, c->formate + c->long_precedente, n - c->long_precedente, &n_jetons);
        if (jetons == NULL) {
            fprintf(stderr, "Cain : (erreur) impossible de découper le texte en jetons.\n");
            conv_retirer(conv, conv->nb - 1);
            return;
        }
        if (tokens_utilises(c) + n_jetons + MARGE_REPONSE <= n_ctx) {
            long_invite = n;
            break;
        }

        free(jetons);
        jetons = NULL;
        if (conv->nb > 3) {
            // on retire le plus vieil échange (question + réponse)
            conv_retirer(conv, 1);
            conv_retirer(conv, 1);
            cerveau_reinitialiser(c);
        } else if (tokens_utilises(c) > 0) {
            cerveau_reinitialiser(c);
        } else {
            printf(JAUNE "Cain : Ton message est trop long pour ma mémoire de travail "
                   "(essaie avec -c 8192, ou découpe-le).\n" NORMAL);
            conv_retirer(conv, conv->nb - 1);
            return;
        }
    }

    // 2. Le modèle lit la nouvelle partie de la conversation
    printf(JAUNE "Cain : " NORMAL GRIS "réfléchit..." NORMAL);
    fflush(stdout);
    interrompu = 0;
    en_train_de_parler = 1;
    clavier_en_pause();
    if (lire_jetons(c, jetons, n_jetons) != 0) {
        free(jetons);
        en_train_de_parler = 0;
        clavier_reprise();
        fprintf(stderr, "\nCain : (erreur) le modèle n'a pas réussi à lire le message.\n");
        conv_retirer(conv, conv->nb - 1);
        cerveau_reinitialiser(c);
        return;
    }
    free(jetons);

    // 3. Cain génère sa réponse, un jeton à la fois
    Texte reponse = {0};
    texte_ajouter(&reponse, "", 0);
    bool fin_normale = false;
    bool premier_mot = true;
    while (!interrompu) {
        if (tokens_utilises(c) + 1 > n_ctx) break;   // mémoire de travail pleine

        llama_token jeton = llama_sampler_sample(c->echantillonneur, c->ctx, -1);
        if (llama_vocab_is_eog(c->vocab, jeton)) {
            fin_normale = true;
            break;
        }

        char morceau[256];
        int n = llama_token_to_piece(c->vocab, jeton, morceau, sizeof(morceau), 0, false);
        if (n > 0) {
            if (premier_mot) {
                // on efface "réfléchit..." dès que la réponse commence
                printf("\r\033[K" JAUNE "Cain : " NORMAL);
                premier_mot = false;
            }
            fwrite(morceau, 1, n, stdout);
            fflush(stdout);
            texte_ajouter(&reponse, morceau, n);
        }

        if (lire_jetons(c, &jeton, 1) != 0) break;
    }
    en_train_de_parler = 0;
    clavier_reprise();
    if (premier_mot) printf("\r\033[K" JAUNE "Cain : " NORMAL);
    if (interrompu) printf(GRIS " [interrompu]" NORMAL);
    printf("\n\n");

    // 4. On garde la réponse dans l'historique de la conversation
    conv_ajouter(conv, "assistant", reponse.txt);
    free(reponse.txt);

    if (fin_normale) {
        // Le modèle a lu : tout jusqu'au début de son tour, puis sa propre réponse.
        // (La fin de son tour sera lue avec le prochain message.)
        const char *dit = conv->msg[conv->nb - 1].content;
        size_t long_dit = strlen(dit);
        memoriser_deja_lu(c, long_invite);
        c->deja_lu = verifier_alloc(realloc(c->deja_lu, long_invite + long_dit + 1));
        memcpy(c->deja_lu + long_invite, dit, long_dit + 1);
        c->long_precedente = long_invite + (int)long_dit;
    } else {
        // Réponse coupée : au prochain tour, le modèle relit tout proprement
        cerveau_reinitialiser(c);
    }
}

// ---------------------------------------------------------
// Aide
// ---------------------------------------------------------
static void afficher_aide(void) {
    printf(GRIS
           "  Commandes :\n"
           "    /retiens <texte>  Cain le mémorise pour toujours (memoire.txt)\n"
           "    /souvenirs        affiche ce que Cain a retenu\n"
           "    /oublie           efface toute la mémoire à long terme\n"
           "    /nouveau          commence une nouvelle conversation\n"
           "    /aide             affiche cette aide\n"
           "    /quitter          au revoir\n"
           "  Ctrl+C pendant que Cain parle : l'interrompt.\n"
           NORMAL "\n");
}

static void usage(const char *prog) {
    printf("Utilisation : %s [-m modele.gguf] [-c taille_contexte] [-t threads] [--temp T]\n", prog);
    printf("  -m     fichier du modèle (défaut : %s)\n", MODELE_PAR_DEFAUT);
    printf("  -c     mémoire de travail en jetons (défaut : 4096)\n");
    printf("  -t     nombre de threads CPU (défaut : tous les cœurs)\n");
    printf("  --temp créativité, de 0.0 (sage) à 1.5 (fou) (défaut : 0.7)\n");
}

// Affiche uniquement les erreurs de llama.cpp (sinon il est très bavard)
static void journal(enum ggml_log_level niveau, const char *texte, void *donnees) {
    (void)donnees;
    if (niveau >= GGML_LOG_LEVEL_ERROR) fprintf(stderr, "%s", texte);
}

// ---------------------------------------------------------
// Programme principal
// ---------------------------------------------------------
int main(int argc, char **argv) {
    setlocale(LC_NUMERIC, "C");

    const char *chemin_modele = MODELE_PAR_DEFAUT;
    int   n_ctx = 4096;
    int   n_threads = (int)sysconf(_SC_NPROCESSORS_ONLN);
    float temperature = 0.7f;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-m") == 0 && i + 1 < argc) {
            chemin_modele = argv[++i];
        } else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            n_ctx = atoi(argv[++i]);
        } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            n_threads = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--temp") == 0 && i + 1 < argc) {
            temperature = (float)atof(argv[++i]);
        } else {
            usage(argv[0]);
            return 1;
        }
    }
    if (n_ctx < 1024) n_ctx = 1024;
    if (n_threads < 1) n_threads = 4;

    if (access(chemin_modele, R_OK) != 0) {
        fprintf(stderr, "Cain : Je ne trouve pas mon cerveau (%s).\n", chemin_modele);
        fprintf(stderr, "       Téléchargez-le avec :  make modele\n");
        return 1;
    }

    printf("====================================================\n");
    printf(" Cain v5 - modèle de langage local\n");
    printf("====================================================\n");
    printf(GRIS "Chargement du modèle %s (ça peut prendre quelques secondes)...\n" NORMAL, chemin_modele);

    llama_log_set(journal, NULL);
    llama_backend_init();

    // --- Le modèle ---
    struct llama_model_params params_modele = llama_model_default_params();
    params_modele.n_gpu_layers = 0;   // tout sur le processeur
    Cerveau cerveau = {0};
    cerveau.modele = llama_model_load_from_file(chemin_modele, params_modele);
    if (cerveau.modele == NULL) {
        fprintf(stderr, "Cain : Impossible de charger le modèle. Le fichier est peut-être incomplet.\n");
        return 1;
    }
    cerveau.vocab = llama_model_get_vocab(cerveau.modele);
    cerveau.modele_chat = llama_model_chat_template(cerveau.modele, NULL);
    if (cerveau.modele_chat == NULL) cerveau.modele_chat = "chatml";

    // --- Le contexte (la mémoire de travail) ---
    struct llama_context_params params_ctx = llama_context_default_params();
    params_ctx.n_ctx = n_ctx;
    params_ctx.n_batch = 512;
    params_ctx.n_threads = n_threads;
    params_ctx.n_threads_batch = n_threads;
    cerveau.ctx = llama_init_from_model(cerveau.modele, params_ctx);
    if (cerveau.ctx == NULL) {
        fprintf(stderr, "Cain : Impossible de créer le contexte (pas assez de RAM ? essayez -c 2048).\n");
        llama_model_free(cerveau.modele);
        return 1;
    }
    cerveau.lot = llama_batch_ext_init(cerveau.ctx);

    // --- L'échantillonneur : comment Cain choisit le mot suivant ---
    cerveau.echantillonneur = llama_sampler_chain_init(llama_sampler_chain_default_params());
    llama_sampler_chain_add(cerveau.echantillonneur,
                            llama_sampler_init_penalties(llama_vocab_n_tokens(cerveau.vocab), 64, 1.1f, 0.0f, 0.0f));
    llama_sampler_chain_add(cerveau.echantillonneur, llama_sampler_init_top_k(40));
    llama_sampler_chain_add(cerveau.echantillonneur, llama_sampler_init_top_p(0.9f, 1));
    llama_sampler_chain_add(cerveau.echantillonneur, llama_sampler_init_min_p(0.05f, 1));
    llama_sampler_chain_add(cerveau.echantillonneur, llama_sampler_init_temp(temperature));
    llama_sampler_chain_add(cerveau.echantillonneur, llama_sampler_init_dist(LLAMA_DEFAULT_SEED));

    // --- La mémoire à long terme et la conversation ---
    Memoire memoire = {0};
    memoire_charger(&memoire);
    Conversation conv = {0};
    conv_ajouter(&conv, "system", "");
    conv_changer_systeme(&conv, construire_systeme(&memoire));
    prechauffer(&cerveau, &conv);

    signal(SIGINT, gestion_ctrl_c);

    printf(GRIS "Prêt ! %d souvenir(s) en mémoire, %d threads, contexte de %d jetons.\n" NORMAL,
           memoire.nb, n_threads, n_ctx);
    afficher_aide();

    char ligne[MAX_LIGNE];
    while (1) {
        printf(VERT "Vous : " NORMAL);
        fflush(stdout);
        if (fgets(ligne, sizeof(ligne), stdin) == NULL) break;
        retirer_saut_de_ligne(ligne);
        if (ligne[0] == '\0') continue;

        if (strcmp(ligne, "/quitter") == 0 || strcmp(ligne, "/q") == 0) {
            break;
        } else if (strcmp(ligne, "/aide") == 0) {
            afficher_aide();
        } else if (strcmp(ligne, "/nouveau") == 0) {
            conv_vider(&conv);
            prechauffer(&cerveau, &conv);
            printf(GRIS "(Nouvelle conversation. Ma mémoire à long terme est conservée.)\n\n" NORMAL);
        } else if (strcmp(ligne, "/souvenirs") == 0) {
            if (memoire.nb == 0) printf(GRIS "(Aucun souvenir pour l'instant.)\n" NORMAL);
            for (int i = 0; i < memoire.nb; i++) printf(GRIS "  %d. %s\n" NORMAL, i + 1, memoire.lignes[i]);
            printf("\n");
        } else if (strcmp(ligne, "/oublie") == 0) {
            memoire_effacer(&memoire);
            conv_changer_systeme(&conv, construire_systeme(&memoire));
            prechauffer(&cerveau, &conv);
            printf(GRIS "(Mémoire à long terme effacée.)\n\n" NORMAL);
        } else if (strncmp(ligne, "/retiens ", 9) == 0 && ligne[9] != '\0') {
            memoire_ajouter(&memoire, ligne + 9);
            conv_changer_systeme(&conv, construire_systeme(&memoire));
            prechauffer(&cerveau, &conv);   // la personnalité a changé : il relit tout
            printf(GRIS "(C'est noté pour toujours : « %s »)\n\n" NORMAL, ligne + 9);
        } else if (ligne[0] == '/') {
            printf(GRIS "(Commande inconnue.)\n" NORMAL);
            afficher_aide();
        } else {
            repondre(&cerveau, &conv, ligne);
        }
    }

    printf(JAUNE "Cain : " NORMAL "Au revoir ! À bientôt.\n");

    // --- Rangement ---
    while (conv.nb > 0) conv_retirer(&conv, conv.nb - 1);
    free(conv.msg);
    for (int i = 0; i < memoire.nb; i++) free(memoire.lignes[i]);
    free(memoire.lignes);
    free(cerveau.formate);
    free(cerveau.deja_lu);
    llama_batch_ext_free(cerveau.lot);
    llama_sampler_free(cerveau.echantillonneur);
    llama_free(cerveau.ctx);
    llama_model_free(cerveau.modele);
    llama_backend_free();
    return 0;
}
