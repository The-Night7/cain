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
#include "web.h"

#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

// Modèles cherchés par défaut, du meilleur au plus léger (voir le Makefile)
static const char *MODELES_PAR_DEFAUT[] = {
    "modeles/qwen3.5-9b.gguf",    // make modele
    "modeles/cain.gguf",          // ancien modèle (Qwen 2.5 7B)
    "modeles/qwen3.5-4b.gguf",    // make modele-leger
    "modeles/cain-leger.gguf",
    NULL
};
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
    "question, ignore-les. Quand les extraits viennent de Wikipédia, donne "
    "l'adresse de l'article comme source.";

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
    bool                       modele_pensant; // modèle capable de réfléchir avant de répondre (Qwen 3/3.5)
    bool                       reflexion;      // mode réflexion activé (/reflexion)
    float                      temperature;    // choisie avec --temp
} Cerveau;

// Comment Cain choisit le mot suivant. Réglages recommandés par Qwen pour ses
// modèles 3.x (avec ou sans réflexion), réglages classiques sinon.
static struct llama_sampler *creer_echantillonneur(const Cerveau *c) {
    struct llama_sampler *e = llama_sampler_chain_init(llama_sampler_chain_default_params());
    int n_vocab = llama_vocab_n_tokens(c->vocab);
    if (c->modele_pensant) {
        llama_sampler_chain_add(e, llama_sampler_init_penalties(n_vocab, 256, 1.0f, 0.0f, 1.5f));
        llama_sampler_chain_add(e, llama_sampler_init_top_k(20));
        llama_sampler_chain_add(e, llama_sampler_init_top_p(c->reflexion ? 0.95f : 0.8f, 1));
        llama_sampler_chain_add(e, llama_sampler_init_temp(c->reflexion ? 1.0f : c->temperature));
    } else {
        llama_sampler_chain_add(e, llama_sampler_init_penalties(n_vocab, 64, 1.1f, 0.0f, 0.0f));
        llama_sampler_chain_add(e, llama_sampler_init_top_k(40));
        llama_sampler_chain_add(e, llama_sampler_init_top_p(0.9f, 1));
        llama_sampler_chain_add(e, llama_sampler_init_min_p(0.05f, 1));
        llama_sampler_chain_add(e, llama_sampler_init_temp(c->temperature));
    }
    llama_sampler_chain_add(e, llama_sampler_init_dist(LLAMA_DEFAULT_SEED));
    return e;
}

// Début imposé de la réponse : pour les modèles Qwen 3.x, "<think>" ouvre la
// réflexion ; une réflexion vide "<think></think>" la désactive (réponse directe).
static const char *amorce_reponse(const Cerveau *c) {
    if (!c->modele_pensant) return "";
    return c->reflexion ? "<think>\n" : "<think>\n\n</think>\n\n";
}

// Ajoute l'amorce à la fin de la conversation mise en forme
static int ajouter_amorce(Cerveau *c, int n, const char *amorce) {
    int l = (int)strlen(amorce);
    if (l == 0) return n;
    if (n + l + 1 > c->taille_formate) {
        c->taille_formate = (n + l + 1) * 2;
        c->formate = verifier_alloc(realloc(c->formate, c->taille_formate));
    }
    memcpy(c->formate + n, amorce, l + 1);
    return n + l;
}

// ---------------------------------------------------------
// Affichage de la réponse : ce qui est entre <think> et </think> est la
// réflexion du modèle, affichée en gris ; le reste est la réponse.
// ---------------------------------------------------------
typedef struct {
    bool  dans_reflexion;
    bool  etiquette;       // afficher "(réflexion)" avant le prochain texte gris
    bool  gris_affiche;    // du texte de réflexion a été affiché
    bool  premier;         // rien n'a encore été affiché
    bool  sauter_blancs;   // sauts de ligne juste après la réflexion : ignorés
    Texte attente;         // texte pas encore affiché (une balise peut arriver en morceaux)
} Affichage;

static void affichage_debut(Affichage *a) {
    if (a->premier) {
        printf("\r\033[K" JAUNE "Cain : " NORMAL);   // efface "réfléchit..."
        a->premier = false;
    }
}

static void affichage_texte(Affichage *a, const char *s, size_t n) {
    if (n == 0) return;
    if (a->dans_reflexion) {
        if (a->etiquette) {   // une réflexion vide ou faite d'espaces n'est pas affichée
            while (n > 0 && (*s == '\n' || *s == ' ' || *s == '\r')) { s++; n--; }
            if (n == 0) return;
        }
        affichage_debut(a);
        a->gris_affiche = true;
        if (a->etiquette) {
            printf(GRIS "(réflexion) " NORMAL);
            a->etiquette = false;
        }
        printf(GRIS);
        fwrite(s, 1, n, stdout);
        printf(NORMAL);
    } else {
        if (a->sauter_blancs) {
            while (n > 0 && (*s == '\n' || *s == ' ' || *s == '\r')) { s++; n--; }
            if (n == 0) return;
            a->sauter_blancs = false;
        }
        affichage_debut(a);
        fwrite(s, 1, n, stdout);
    }
    fflush(stdout);
}

static void affichage_ajouter(Affichage *a, const char *s, size_t n, bool fin) {
    texte_ajouter(&a->attente, s, n);
    while (1) {
        const char *balise = a->dans_reflexion ? "</think>" : "<think>";
        size_t lb = strlen(balise);
        char *trouve = strstr(a->attente.txt, balise);
        size_t pret;
        if (trouve != NULL) pret = (size_t)(trouve - a->attente.txt);
        else if (fin) pret = a->attente.len;
        else pret = a->attente.len > lb - 1 ? a->attente.len - (lb - 1) : 0;   // la fin peut être un début de balise
        affichage_texte(a, a->attente.txt, pret);
        size_t retire = pret + (trouve ? lb : 0);
        memmove(a->attente.txt, a->attente.txt + retire, a->attente.len - retire + 1);
        a->attente.len -= retire;
        if (trouve == NULL) break;
        if (a->dans_reflexion) {
            a->dans_reflexion = false;
            a->sauter_blancs = true;
            if (a->gris_affiche) printf("\n\n");
            a->gris_affiche = false;
        } else {
            a->dans_reflexion = true;
            a->etiquette = true;
        }
    }
}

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
    const char *amorce = amorce_reponse(c);
    int long_invite = 0;   // longueur du texte mis en forme, jusqu'au tour de Cain
    bool coupe = false;    // a-t-on déjà dû oublier des vieux échanges ?
    while (1) {
        int n = formater(c, conv, true);
        if (n < 0) {
            fprintf(stderr, "Cain : (erreur) impossible de mettre en forme la conversation.\n");
            conv_retirer(conv, conv->nb - 1);
            return;
        }
        n = ajouter_amorce(c, n, amorce);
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
    texte_ajouter(&reponse, amorce, strlen(amorce));   // l'historique garde l'amorce
    bool fin_normale = false;
    Affichage aff = {0};
    aff.premier = true;
    aff.dans_reflexion = (strstr(amorce, "<think>") != NULL && strstr(amorce, "</think>") == NULL);
    aff.etiquette = aff.dans_reflexion;
    while (!interrompu) {
        if (tokens_utilises(c) + 1 > n_ctx) break;   // mémoire de travail pleine

        llama_token jeton = llama_sampler_sample(c->echantillonneur, c->ctx, -1);
        if (llama_vocab_is_eog(c->vocab, jeton)) {
            fin_normale = true;
            break;
        }

        char morceau[256];
        // (special = true : on voit les balises <think> pour séparer la réflexion)
        int n = llama_token_to_piece(c->vocab, jeton, morceau, sizeof(morceau), 0, true);
        if (n > 0) {
            affichage_ajouter(&aff, morceau, n, false);
            texte_ajouter(&reponse, morceau, n);
        }

        if (lire_jetons(c, &jeton, 1) != 0) break;
    }
    en_train_de_parler = 0;
    affichage_ajouter(&aff, "", 0, true);
    free(aff.attente.txt);
    clavier_reprise();
    if (aff.premier) printf("\r\033[K" JAUNE "Cain : " NORMAL);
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
static Texte derniers_extraits = {0};   // pour /extraits

// Renvoie le message à donner au modèle (à libérer), avec les extraits trouvés
// dans `b`. `source` : "ma bibliothèque", "Wikipédia"... Si `forcer`, et que rien
// n'est assez pertinent, on prend quand même le début du premier texte.
static char *avec_extraits(const Bibliotheque *b, const char *message, const char *precedent,
                           const char *source, bool forcer) {
    derniers_extraits.len = 0;
    if (derniers_extraits.txt) derniers_extraits.txt[0] = '\0';
    if (biblio_nb_passages(b) == 0) return dupliquer(message);

    int trouves[NB_EXTRAITS];
    int n = 0;
    if (biblio_mots_utiles(message) > 0) {
        n = biblio_chercher(b, message, NB_EXTRAITS, trouves);
        if (n == 0 && precedent != NULL) {
            // question de suite ("et lui, il devient quoi ?") : on s'aide du message d'avant
            Texte combine = {0};
            texte_ajouter(&combine, precedent, strlen(precedent));
            texte_ajouter(&combine, " ", 1);
            texte_ajouter(&combine, message, strlen(message));
            n = biblio_chercher(b, combine.txt, NB_EXTRAITS, trouves);
            free(combine.txt);
        }
    }
    if (n == 0 && forcer) {
        for (int i = 0; i < biblio_nb_passages(b) && i < NB_EXTRAITS; i++) trouves[n++] = i;
    }
    if (n == 0) return dupliquer(message);

    Texte t = {0};
    char entete[256];
    snprintf(entete, sizeof(entete), "[Extraits de %s, trouvés automatiquement]\n\n", source);
    texte_ajouter(&t, entete, strlen(entete));
    for (int i = 0; i < n; i++) {
        const char *titre = biblio_titre(b, biblio_livre_du_passage(b, trouves[i]));
        const char *passage = biblio_passage(b, trouves[i]);
        Texte *cibles[2] = {&t, &derniers_extraits};
        for (int k = 0; k < 2; k++) {
            texte_ajouter(cibles[k], "« ", strlen("« "));
            texte_ajouter(cibles[k], titre, strlen(titre));
            texte_ajouter(cibles[k], " » :\n", strlen(" » :\n"));
            texte_ajouter(cibles[k], passage, strlen(passage));
            texte_ajouter(cibles[k], "\n\n", 2);
        }
    }
    const char *pied = "[Fin des extraits]\n\n";
    texte_ajouter(&t, pied, strlen(pied));
    texte_ajouter(&t, message, strlen(message));

    // on montre quels textes ont été consultés
    printf(GRIS "(consulté :");
    for (int i = 0; i < n; i++) {
        int livre = biblio_livre_du_passage(b, trouves[i]);
        int deja = 0;
        for (int j = 0; j < i; j++) if (biblio_livre_du_passage(b, trouves[j]) == livre) deja = 1;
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
           "    /web <question>   cherche la réponse sur Wikipédia (internet)\n"
           "    /reflexion        Cain réfléchit avant de répondre (plus lent, plus juste)\n"
           "    /aide             affiche cette aide\n"
           "    /quitter          au revoir\n"
           "  Ctrl+C pendant que Cain parle : l'interrompt.\n"
           NORMAL "\n");
}

static void usage(const char *prog) {
    printf("Utilisation : %s [-m modele.gguf] [-l dossier_livres] [-c taille_contexte] [-t threads] [--temp T]\n", prog);
    printf("  -m     fichier du modèle (défaut : le premier trouvé parmi");
    for (int i = 0; MODELES_PAR_DEFAUT[i]; i++) printf(" %s", MODELES_PAR_DEFAUT[i]);
    printf(")\n");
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

    const char *chemin_modele = NULL;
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

    for (int i = 0; chemin_modele == NULL && MODELES_PAR_DEFAUT[i]; i++) {
        if (access(MODELES_PAR_DEFAUT[i], R_OK) == 0) chemin_modele = MODELES_PAR_DEFAUT[i];
    }
    if (chemin_modele == NULL) chemin_modele = MODELES_PAR_DEFAUT[0];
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
    char architecture[64] = "";
    llama_model_meta_val_str(cerveau.modele, "general.architecture", architecture, sizeof(architecture));
    cerveau.modele_pensant = strcmp(architecture, "qwen35") == 0 || strcmp(architecture, "qwen35moe") == 0 ||
                             strcmp(architecture, "qwen3") == 0 || strcmp(architecture, "qwen3moe") == 0;
    cerveau.temperature = temperature;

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
    cerveau.echantillonneur = creer_echantillonneur(&cerveau);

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
            if (derniers_extraits.len == 0) printf(GRIS "(Aucun extrait lu pour la dernière réponse.)\n" NORMAL);
            else printf(GRIS "%s" NORMAL, derniers_extraits.txt);
        } else if (strcmp(ligne, "/reflexion") == 0) {
            if (!cerveau.modele_pensant) {
                printf(GRIS "(Ce modèle n'a pas de mode réflexion : il faut Qwen 3 ou 3.5, voir make modele.)\n\n" NORMAL);
            } else {
                cerveau.reflexion = !cerveau.reflexion;
                llama_sampler_free(cerveau.echantillonneur);
                cerveau.echantillonneur = creer_echantillonneur(&cerveau);
                printf(GRIS "%s\n\n" NORMAL, cerveau.reflexion
                       ? "(Mode réflexion activé : je réfléchis avant de répondre. Plus lent, mais plus juste.)"
                       : "(Mode réflexion désactivé : réponses directes.)");
            }
        } else if (strncmp(ligne, "/web ", 5) == 0 && ligne[5] != '\0') {
            const char *question = ligne + 5;
            printf(GRIS "(recherche sur Wikipédia...)\n" NORMAL);
            fflush(stdout);
            Bibliotheque *web = biblio_creer();
            int n = web_wikipedia(question, web);
            if (n < 0) {
                printf(GRIS "(Internet injoignable : vérifie ta connexion.)\n\n" NORMAL);
            } else if (n == 0) {
                printf(GRIS "(Rien trouvé sur Wikipédia. Essaie avec d'autres mots-clés.)\n\n" NORMAL);
            } else {
                char *contenu = avec_extraits(web, question, NULL, "Wikipédia", true);
                repondre(&cerveau, &conv, contenu);
                free(contenu);
                free(message_precedent);
                message_precedent = dupliquer(question);
            }
            biblio_liberer(web);
        } else if (ligne[0] == '/') {
            printf(GRIS "(Commande inconnue.)\n" NORMAL);
            afficher_aide();
        } else {
            char *contenu = avec_extraits(bibliotheque, ligne, message_precedent, "ma bibliothèque", false);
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
    free(derniers_extraits.txt);
    biblio_liberer(bibliotheque);
    llama_batch_ext_free(cerveau.lot);
    llama_sampler_free(cerveau.echantillonneur);
    llama_free(cerveau.ctx);
    llama_model_free(cerveau.modele);
    llama_backend_free();
    return 0;
}
