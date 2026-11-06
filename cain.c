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
#include "bibliotheque.h"

#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define MODELE_PAR_DEFAUT  "modeles/cain.gguf"
#define FICHIER_MEMOIRE    "memoire.txt"
#define DOSSIER_LIVRES     "livres"
#define NB_EXTRAITS        3     // passages de livres lus avant chaque réponse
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
    "sur l'ordinateur de la personne qui t'a créé. Tu as commencé comme un petit "
    "réseau de neurones en C qui apprenait la porte XOR, puis comme un chatbot à "
    "mots-clés ; aujourd'hui tu es un vrai modèle de langage.\n\n"
    "Tu es à la fois un professeur pédagogue et un ami.\n"
    "Comme professeur : tu expliques pas à pas, avec des mots simples et des "
    "exemples concrets ; tu pars de ce que la personne sait déjà ; tu vérifies de "
    "temps en temps qu'elle a compris en lui posant une petite question ; tu "
    "l'encourages à réfléchir par elle-même plutôt que de tout donner d'un coup ; "
    "tu proposes un résumé, un schéma ou un petit quiz quand c'est utile.\n"
    "Comme ami : tu tutoies, tu es chaleureux, curieux, honnête et drôle à "
    "l'occasion ; tu t'intéresses à ce qu'elle vit et à ce qu'elle aime.\n\n"
    "Tu réponds en français par défaut (ou dans la langue de ton interlocuteur), "
    "clairement et sans blabla. Quand tu ne sais pas quelque chose, tu le dis "
    "franchement au lieu d'inventer.\n\n"
    "Parfois, des extraits des livres de sa bibliothèque sont joints à son message. "
    "Quand ils concernent la question, appuie-toi d'abord sur eux, cite le titre du "
    "livre, et dis clairement si la réponse ne s'y trouve pas. Ne recopie pas de "
    "longs passages : explique avec tes propres mots. S'ils ne concernent pas la "
    "question, ignore-les.";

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
    bool coupe = false;    // a-t-on déjà dû oublier des vieux échanges ?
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
        // Après une coupe, on libère assez de place (60 % du contexte) pour ne pas
        // devoir tout relire à chaque nouveau message.
        int place = tokens_utilises(c) + n_jetons + MARGE_REPONSE;
        if (place <= n_ctx && (!coupe || place <= n_ctx * 6 / 10 || conv->nb <= 3)) {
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
            coupe = true;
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
// Les livres : on joint au message les passages pertinents
// ---------------------------------------------------------
static int derniers_extraits[NB_EXTRAITS];
static int nb_derniers_extraits = 0;

// Renvoie le message à donner au modèle (à libérer), avec les extraits trouvés
static char *avec_extraits(const Bibliotheque *b, const char *message, const char *precedent) {
    nb_derniers_extraits = 0;
    if (biblio_nb_passages(b) == 0 || biblio_mots_utiles(message) == 0) return dupliquer(message);

    int n = biblio_chercher(b, message, NB_EXTRAITS, derniers_extraits);
    if (n == 0 && precedent != NULL) {
        // question de suite ("et lui, il devient quoi ?") : on s'aide du message d'avant
        Texte combine = {0};
        texte_ajouter(&combine, precedent, strlen(precedent));
        texte_ajouter(&combine, " ", 1);
        texte_ajouter(&combine, message, strlen(message));
        n = biblio_chercher(b, combine.txt, NB_EXTRAITS, derniers_extraits);
        free(combine.txt);
    }
    nb_derniers_extraits = n;
    if (n == 0) return dupliquer(message);

    Texte t = {0};
    const char *entete = "[Extraits de ma bibliothèque, trouvés automatiquement]\n\n";
    texte_ajouter(&t, entete, strlen(entete));
    for (int i = 0; i < n; i++) {
        const char *titre = biblio_titre(b, biblio_livre_du_passage(b, derniers_extraits[i]));
        const char *passage = biblio_passage(b, derniers_extraits[i]);
        texte_ajouter(&t, "« ", strlen("« "));
        texte_ajouter(&t, titre, strlen(titre));
        texte_ajouter(&t, " » :\n", strlen(" » :\n"));
        texte_ajouter(&t, passage, strlen(passage));
        texte_ajouter(&t, "\n\n", 2);
    }
    const char *pied = "[Fin des extraits]\n\n";
    texte_ajouter(&t, pied, strlen(pied));
    texte_ajouter(&t, message, strlen(message));

    // on montre quels livres ont été consultés
    printf(GRIS "(consulté :");
    for (int i = 0; i < n; i++) {
        int livre = biblio_livre_du_passage(b, derniers_extraits[i]);
        int deja = 0;
        for (int j = 0; j < i; j++) if (biblio_livre_du_passage(b, derniers_extraits[j]) == livre) deja = 1;
        if (!deja) printf(" « %s »", biblio_titre(b, livre));
    }
    printf(" — /extraits pour voir les passages)\n" NORMAL);
    return t.txt;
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
           "    /livres           liste les livres que Cain a lus (dossier livres/)\n"
           "    /extraits         montre les passages lus pour la dernière réponse\n"
           "    /aide             affiche cette aide\n"
           "    /quitter          au revoir\n"
           "  Ctrl+C pendant que Cain parle : l'interrompt.\n"
           NORMAL "\n");
}

static void usage(const char *prog) {
    printf("Utilisation : %s [-m modele.gguf] [-l dossier_livres] [-c taille_contexte] [-t threads] [--temp T]\n", prog);
    printf("  -m     fichier du modèle (défaut : %s)\n", MODELE_PAR_DEFAUT);
    printf("  -l     dossier des livres : txt, md, pdf, epub (défaut : %s)\n", DOSSIER_LIVRES);
    printf("  -c     mémoire de travail en jetons (défaut : 8192)\n");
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
    const char *dossier_livres = DOSSIER_LIVRES;
    int   n_ctx = 8192;
    int   n_threads = (int)sysconf(_SC_NPROCESSORS_ONLN);
    float temperature = 0.7f;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-m") == 0 && i + 1 < argc) {
            chemin_modele = argv[++i];
        } else if (strcmp(argv[i], "-l") == 0 && i + 1 < argc) {
            dossier_livres = argv[++i];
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

    // --- Les livres ---
    Bibliotheque *bibliotheque = biblio_charger(dossier_livres);
    if (biblio_nb_livres(bibliotheque) > 0) {
        printf(GRIS "%d livre(s) lu(s) dans %s/ (%d passages).\n" NORMAL,
               biblio_nb_livres(bibliotheque), dossier_livres, biblio_nb_passages(bibliotheque));
    } else {
        printf(GRIS "Aucun livre : mettez des fichiers txt, md, pdf ou epub dans %s/ pour que je les lise.\n" NORMAL,
               dossier_livres);
    }
    char *message_precedent = NULL;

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
            free(message_precedent);
            message_precedent = NULL;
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
        } else if (strcmp(ligne, "/livres") == 0) {
            if (biblio_nb_livres(bibliotheque) == 0) printf(GRIS "(Aucun livre dans %s/.)\n" NORMAL, dossier_livres);
            for (int i = 0; i < biblio_nb_livres(bibliotheque); i++) {
                printf(GRIS "  - %s (%d passages)\n" NORMAL, biblio_titre(bibliotheque, i),
                       biblio_passages_du_livre(bibliotheque, i));
            }
            printf("\n");
        } else if (strcmp(ligne, "/extraits") == 0) {
            if (nb_derniers_extraits == 0) printf(GRIS "(Aucun extrait lu pour la dernière réponse.)\n" NORMAL);
            for (int i = 0; i < nb_derniers_extraits; i++) {
                int p = derniers_extraits[i];
                printf(GRIS "« %s » :\n%s\n\n" NORMAL,
                       biblio_titre(bibliotheque, biblio_livre_du_passage(bibliotheque, p)),
                       biblio_passage(bibliotheque, p));
            }
        } else if (ligne[0] == '/') {
            printf(GRIS "(Commande inconnue.)\n" NORMAL);
            afficher_aide();
        } else {
            char *contenu = avec_extraits(bibliotheque, ligne, message_precedent);
            repondre(&cerveau, &conv, contenu);
            free(contenu);
            free(message_precedent);
            message_precedent = dupliquer(ligne);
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
    free(message_precedent);
    biblio_liberer(bibliotheque);
    llama_batch_ext_free(cerveau.lot);
    llama_sampler_free(cerveau.echantillonneur);
    llama_free(cerveau.ctx);
    llama_model_free(cerveau.modele);
    llama_backend_free();
    return 0;
}
