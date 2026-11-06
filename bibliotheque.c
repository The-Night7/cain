// =========================================================
//  Bibliothèque de Cain : découpage des livres en passages
//  et recherche BM25. Voir bibliotheque.h.
// =========================================================

#include "bibliotheque.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TAILLE_VISEE   700    // longueur visée d'un passage (en octets)
#define TAILLE_MAX     1000   // longueur maximale d'un passage
#define MOT_MAX        64

// BM25 : réglages standard
#define BM25_K1 1.2
#define BM25_B  0.75

typedef struct {
    uint64_t mot;      // empreinte (hash) du mot normalisé
    int      nb;       // nombre d'apparitions dans le passage
} Terme;

typedef struct {
    char  *texte;
    int    livre;
    Terme *termes;     // triés par empreinte
    int    nb_termes;
    int    longueur;   // nombre total de mots utiles
} Passage;

struct Bibliotheque {
    char   **titres;
    int     *passages_par_livre;
    int      nb_livres;
    Passage *passages;
    int      nb_passages;
    int      cap_passages;
    double   longueur_moyenne;
};

static void *alloc_ok(void *p) {
    if (p == NULL) {
        fprintf(stderr, "Cain : (erreur critique) plus de mémoire disponible.\n");
        exit(1);
    }
    return p;
}

// ---------------------------------------------------------
// Mots : minuscules, sans accents, sans mots vides
// ---------------------------------------------------------

// Lettre accentuée UTF-8 (2 octets commençant par 0xC3) -> lettre simple
static const char *sans_accent_c3(unsigned char c) {
    switch (c) {
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85:
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: return "a";
        case 0x86: case 0xA6: return "ae";
        case 0x87: case 0xA7: return "c";
        case 0x88: case 0x89: case 0x8A: case 0x8B:
        case 0xA8: case 0xA9: case 0xAA: case 0xAB: return "e";
        case 0x8C: case 0x8D: case 0x8E: case 0x8F:
        case 0xAC: case 0xAD: case 0xAE: case 0xAF: return "i";
        case 0x91: case 0xB1: return "n";
        case 0x92: case 0x93: case 0x94: case 0x95: case 0x96:
        case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: return "o";
        case 0x99: case 0x9A: case 0x9B: case 0x9C:
        case 0xB9: case 0xBA: case 0xBB: case 0xBC: return "u";
        case 0x9D: case 0xBD: case 0xBF: return "y";
        default: return NULL;
    }
}

// Longueur du séparateur à la position p (0 si ce n'est pas un séparateur)
static int separateur(const unsigned char *p) {
    if (p[0] < 0x80) return isalnum(p[0]) ? 0 : 1;
    if (p[0] == 0xC2 && (p[1] == 0xA0 || p[1] == 0xAB || p[1] == 0xBB)) return 2;   // espace insécable, « »
    if (p[0] == 0xE2 && p[1] == 0x80) return 3;                                     // ’ “ ” — … etc.
    return 0;
}

static const char *MOTS_VIDES[] = {
    // français
    "le", "la", "les", "un", "une", "des", "de", "du", "et", "au", "aux", "en", "est", "sont",
    "il", "elle", "ils", "elles", "on", "je", "tu", "nous", "vous", "ce", "cet", "cette", "ces",
    "se", "sa", "son", "ses", "mon", "ma", "mes", "ton", "ta", "tes", "leur", "leurs", "qui",
    "que", "quoi", "dont", "ou", "mais", "donc", "ni", "car", "pas", "ne", "plus", "tres", "pour",
    "par", "sur", "dans", "avec", "sans", "sous", "comme", "tout", "tous", "toute", "toutes",
    "lui", "moi", "toi", "eux", "etre", "avoir", "fait", "faire", "ete", "ai", "as", "avait",
    "etait", "quel", "quelle", "quels", "quelles", "comment", "pourquoi", "quand", "combien",
    "parle", "parlons", "parler", "dis", "dit", "peux", "peut", "veux", "veut", "explique",
    "expliquer", "moi", "salut", "bonjour", "bonsoir", "merci", "coucou", "oui", "non", "ok",
    "ca", "cela", "ceci", "va", "vas", "bien", "aussi", "alors", "si", "chose", "choses", "sais",
    "savoir", "connais", "penses", "pense", "crois", "estce", "qu", "avez", "ont", "suis", "es",
    "etes", "sommes", "mais", "encore", "deja", "ici", "la", "y", "deux", "trois", "livre",
    "livres", "histoire", "raconte", "resume", "personnage", "personnages",
    "compris", "comprend", "comprendre", "rien", "exemple", "exemples", "simple", "simplement",
    "cherche", "recherche", "trouve", "internet", "web", "wikipedia", "info", "infos",
    "avais", "etais", "fais", "faut", "dois", "doit", "peut-etre", "vraiment", "stp", "svp",
    // anglais
    "the", "of", "and", "to", "in", "is", "it", "that", "was", "he", "she", "for", "on", "with",
    "his", "her", "at", "by", "an", "be", "this", "which", "from", "you", "are", "not", "but",
    "have", "had", "they", "their", "what", "who", "all", "were", "when", "there", "can", "said",
    "him", "me", "my", "your", "we", "our", "do", "did", "does", "so", "if", "about", "hello", "hi",
    "thanks", "yes", "no", "how", "why", "tell",
    NULL
};

static uint64_t empreinte(const char *mot) {
    uint64_t h = 1469598103934665603ULL;   // FNV-1a
    for (const unsigned char *p = (const unsigned char *)mot; *p; p++) {
        h ^= *p;
        h *= 1099511628211ULL;
    }
    return h;
}

static int comparer_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

// Les mots vides sont rangés par empreinte, pour les reconnaître très vite
// (on teste des millions de mots au chargement des livres)
static int est_mot_vide(const char *mot) {
    static uint64_t *vides = NULL;
    static int nb_vides = 0;
    if (vides == NULL) {
        while (MOTS_VIDES[nb_vides] != NULL) nb_vides++;
        vides = alloc_ok(malloc(nb_vides * sizeof(uint64_t)));
        for (int i = 0; i < nb_vides; i++) vides[i] = empreinte(MOTS_VIDES[i]);
        qsort(vides, nb_vides, sizeof(uint64_t), comparer_u64);
    }
    uint64_t h = empreinte(mot);
    return bsearch(&h, vides, nb_vides, sizeof(uint64_t), comparer_u64) != NULL;
}

// Lit le mot suivant à partir de *pos. Écrit sa forme normalisée dans `mot`.
// Renvoie 1 si un mot utile a été trouvé, 0 si fin du texte. *pos avance.
static int mot_suivant(const char **pos, char *mot) {
    const unsigned char *p = (const unsigned char *)*pos;
    while (1) {
        // sauter les séparateurs
        while (*p) {
            int s = separateur(p);
            if (s == 0) break;
            p += s;
        }
        if (*p == '\0') {
            *pos = (const char *)p;
            return 0;
        }
        // lire le mot
        int n = 0;
        while (*p && separateur(p) == 0) {
            const char *remplacement = NULL;
            char un[2] = {0, 0};
            int avance = 1;
            if (*p < 0x80) {
                un[0] = (char)tolower(*p);
                remplacement = un;
            } else if (*p == 0xC3 && p[1] != 0) {
                remplacement = sans_accent_c3(p[1]);
                avance = 2;
            } else if (*p == 0xC5 && (p[1] == 0x92 || p[1] == 0x93)) {
                remplacement = "oe";
                avance = 2;
            }
            if (remplacement != NULL) {
                for (const char *r = remplacement; *r && n < MOT_MAX - 1; r++) mot[n++] = *r;
            } else if (n < MOT_MAX - 1) {
                mot[n++] = (char)*p;   // autre caractère non latin : gardé tel quel
            }
            p += avance;
        }
        mot[n] = '\0';
        if (n < 2 || est_mot_vide(mot)) continue;
        if (n > 3 && mot[n - 1] == 's') mot[n - 1] = '\0';   // pluriel simple : "dieux" reste, "dieus" -> "dieu"
        *pos = (const char *)p;
        return 1;
    }
}

// Copie dans dest les mots de `texte` qui ne sont pas des mots vides, tels quels
// (avec leurs accents), séparés par des espaces. Sert à interroger le web.
void biblio_mots_cles(const char *texte, char *dest, size_t taille) {
    const unsigned char *p = (const unsigned char *)texte;
    size_t n = 0;
    dest[0] = '\0';
    while (*p) {
        int s;
        while (*p && (s = separateur(p)) > 0) p += s;
        if (*p == '\0') break;
        const unsigned char *debut = p;
        while (*p && separateur(p) == 0) p++;
        size_t longueur = (size_t)(p - debut);
        // forme normalisée, pour reconnaître les mots vides
        char copie[MOT_MAX * 2], mot[MOT_MAX];
        size_t l = longueur < sizeof(copie) - 1 ? longueur : sizeof(copie) - 1;
        memcpy(copie, debut, l);
        copie[l] = '\0';
        const char *q = copie;
        if (!mot_suivant(&q, mot)) continue;   // mot vide ou trop court
        if (n + longueur + 2 >= taille) break;
        if (n > 0) dest[n++] = ' ';
        memcpy(dest + n, debut, longueur);
        n += longueur;
        dest[n] = '\0';
    }
}

int biblio_mots_utiles(const char *texte) {
    const char *pos = texte;
    char mot[MOT_MAX];
    int n = 0;
    while (mot_suivant(&pos, mot)) n++;
    return n;
}

// ---------------------------------------------------------
// Lecture des fichiers
// ---------------------------------------------------------
static char *lire_fichier(const char *chemin, size_t *taille) {
    FILE *f = fopen(chemin, "rb");
    if (f == NULL) return NULL;
    size_t cap = 1 << 16, n = 0;
    char *buf = alloc_ok(malloc(cap));
    size_t lu;
    while ((lu = fread(buf + n, 1, cap - n - 1, f)) > 0) {
        n += lu;
        if (cap - n - 1 == 0) {
            cap *= 2;
            buf = alloc_ok(realloc(buf, cap));
        }
    }
    fclose(f);
    buf[n] = '\0';
    if (taille) *taille = n;
    return buf;
}

// Met un chemin entre apostrophes pour le shell
static void citer_shell(const char *s, char *dest, size_t taille) {
    size_t n = 0;
    if (n < taille - 1) dest[n++] = '\'';
    for (; *s && n + 5 < taille; s++) {
        if (*s == '\'') {
            memcpy(dest + n, "'\\''", 4);
            n += 4;
        } else {
            dest[n++] = *s;
        }
    }
    if (n < taille - 1) dest[n++] = '\'';
    dest[n] = '\0';
}

static int plus_recent(const char *a, const char *b) {
    struct stat sa, sb;
    if (stat(a, &sa) != 0) return 0;
    if (stat(b, &sb) != 0) return 1;
    return sa.st_mtime > sb.st_mtime;
}

static void ajouter_utf8(char *dest, size_t *n, unsigned code) {
    if (code < 0x80) {
        dest[(*n)++] = (char)code;
    } else if (code < 0x800) {
        dest[(*n)++] = (char)(0xC0 | (code >> 6));
        dest[(*n)++] = (char)(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        dest[(*n)++] = (char)(0xE0 | (code >> 12));
        dest[(*n)++] = (char)(0x80 | ((code >> 6) & 0x3F));
        dest[(*n)++] = (char)(0x80 | (code & 0x3F));
    }
}

// HTML (contenu d'un epub) -> texte brut. Le résultat tient dans la même place.
static void html_vers_texte(char *html) {
    static const struct { const char *nom; unsigned code; } entites[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", ' '},
        {"rsquo", 0x2019}, {"lsquo", 0x2018}, {"laquo", 0xAB}, {"raquo", 0xBB}, {"hellip", 0x2026},
        {"mdash", 0x2014}, {"ndash", 0x2013}, {"eacute", 0xE9}, {"egrave", 0xE8}, {"agrave", 0xE0},
        {"ccedil", 0xE7}, {"ecirc", 0xEA}, {"ocirc", 0xF4}, {"ucirc", 0xFB}, {"icirc", 0xEE},
        {NULL, 0}
    };
    size_t n = 0;
    char *p = html;
    while (*p) {
        if (*p == '<') {
            char *fin = strchr(p, '>');
            if (fin == NULL) break;
            // on saute entièrement <head>...</head>, <style> et <script>
            const char *a_sauter[] = {"<head", "<style", "<script", NULL};
            const char *fermetures[] = {"</head>", "</style>", "</script>", NULL};
            int saute = 0;
            for (int i = 0; a_sauter[i]; i++) {
                if (strncmp(p, a_sauter[i], strlen(a_sauter[i])) == 0) {
                    char *f = strstr(p, fermetures[i]);
                    p = f ? f + strlen(fermetures[i]) : p + strlen(p);
                    saute = 1;
                    break;
                }
            }
            if (saute) continue;
            // fin de bloc -> nouveau paragraphe
            if (strncmp(p, "</p", 3) == 0 || strncmp(p, "<br", 3) == 0 || strncmp(p, "</div", 5) == 0 ||
                (strncmp(p, "</h", 3) == 0 && isdigit((unsigned char)p[3]))) {
                html[n++] = '\n';
                html[n++] = '\n';
            }
            p = fin + 1;
        } else if (*p == '&') {
            char *fin = strchr(p, ';');
            int traite = 0;
            if (fin != NULL && fin - p < 10) {
                if (p[1] == '#') {
                    unsigned code = (p[2] == 'x' || p[2] == 'X') ? (unsigned)strtoul(p + 3, NULL, 16)
                                                                 : (unsigned)strtoul(p + 2, NULL, 10);
                    if (code == 0xA0) code = ' ';
                    if (code > 0 && (size_t)(fin - p + 1) >= 3) {
                        ajouter_utf8(html, &n, code);
                        traite = 1;
                    }
                } else {
                    for (int i = 0; entites[i].nom; i++) {
                        size_t l = strlen(entites[i].nom);
                        if ((size_t)(fin - p - 1) == l && strncmp(p + 1, entites[i].nom, l) == 0) {
                            ajouter_utf8(html, &n, entites[i].code);
                            traite = 1;
                            break;
                        }
                    }
                }
            }
            if (traite) {
                p = fin + 1;
            } else {
                html[n++] = *p++;
            }
        } else {
            html[n++] = *p++;
        }
    }
    html[n] = '\0';
}

// Convertit un pdf ou un epub en texte, avec un cache dans dossier/.texte/
static char *convertir(const char *dossier, const char *nom, const char *chemin, int est_pdf) {
    char cache[4096];
    snprintf(cache, sizeof(cache), "%s/.texte", dossier);
    mkdir(cache, 0755);
    // "Série/Tome 1.epub" -> ".texte/Série__Tome 1.epub.txt"
    char nom_cache[2048];
    size_t k = 0;
    for (const char *c = nom; *c && k + 3 < sizeof(nom_cache); c++) {
        if (*c == '/') { nom_cache[k++] = '_'; nom_cache[k++] = '_'; }
        else nom_cache[k++] = *c;
    }
    nom_cache[k] = '\0';
    snprintf(cache, sizeof(cache), "%s/.texte/%s.txt", dossier, nom_cache);

    if (!plus_recent(chemin, cache)) {
        char *texte = lire_fichier(cache, NULL);
        if (texte != NULL) return texte;
    }

    struct stat st;
    if (stat(chemin, &st) == 0 && st.st_size == 0) {
        fprintf(stderr, "  ! %s est un fichier vide (téléchargement raté ?) : ignoré\n", nom);
        return NULL;
    }

    char source_q[4200], cache_q[4200], commande[9000];
    citer_shell(chemin, source_q, sizeof(source_q));
    citer_shell(cache, cache_q, sizeof(cache_q));

    if (est_pdf) {
        printf("  (conversion de %s avec pdftotext...)\n", nom);
        snprintf(commande, sizeof(commande), "pdftotext -enc UTF-8 %s %s 2>/dev/null", source_q, cache_q);
        if (system(commande) != 0) {
            if (system("command -v pdftotext >/dev/null 2>&1") != 0) {
                fprintf(stderr, "  ! Impossible de lire %s : installez poppler (sudo pacman -S poppler)\n", nom);
            } else {
                fprintf(stderr, "  ! Impossible de lire %s : pdf abîmé ou protégé\n", nom);
            }
            return NULL;
        }
        return lire_fichier(cache, NULL);
    }

    printf("  (conversion de %s...)\n", nom);
    // un epub est une archive zip de pages (x)html ; on essaie unzip, puis bsdtar
    // (fourni avec pacman), qui sait lire certains epub qu'unzip refuse
    const char *outils[] = {
        "unzip -C -p %s '*.xhtml' '*.html' '*.htm' '*.xml' -x 'META-INF/*' 2>/dev/null",
        "bsdtar -xOf %s '*.xhtml' '*.html' '*.htm' '*.XHTML' '*.HTML' '*.HTM' 2>/dev/null",
        NULL
    };
    char *html = NULL;
    size_t n = 0;
    for (int o = 0; outils[o] != NULL && n == 0; o++) {
        snprintf(commande, sizeof(commande), outils[o], source_q);
        FILE *f = popen(commande, "r");
        if (f == NULL) continue;
        size_t cap = 1 << 16, lu;
        free(html);
        html = alloc_ok(malloc(cap));
        n = 0;
        while ((lu = fread(html + n, 1, cap - n - 1, f)) > 0) {
            n += lu;
            if (cap - n - 1 == 0) {
                cap *= 2;
                html = alloc_ok(realloc(html, cap));
            }
        }
        html[n] = '\0';
        pclose(f);
    }
    if (n == 0) {
        if (system("command -v unzip >/dev/null 2>&1") != 0) {
            fprintf(stderr, "  ! Impossible de lire %s : installez unzip (sudo pacman -S unzip)\n", nom);
        } else {
            fprintf(stderr, "  ! Impossible de lire %s : epub abîmé, protégé (DRM) ou au format inhabituel\n", nom);
        }
        free(html);
        return NULL;
    }
    html_vers_texte(html);
    FILE *sortie = fopen(cache, "w");
    if (sortie != NULL) {
        fputs(html, sortie);
        fclose(sortie);
    }
    return html;
}

// ---------------------------------------------------------
// Découpage en passages
// ---------------------------------------------------------
static int comparer_termes(const void *a, const void *b) {
    uint64_t x = ((const Terme *)a)->mot, y = ((const Terme *)b)->mot;
    return (x > y) - (x < y);
}

static void ajouter_passage(Bibliotheque *b, int livre, const char *debut, size_t longueur) {
    // texte nettoyé : espaces multiples et sauts de ligne -> une espace,
    // mots coupés en fin de ligne ("exem-\nple") recollés
    char *texte = alloc_ok(malloc(longueur + 1));
    size_t n = 0;
    for (size_t i = 0; i < longueur; i++) {
        char ch = debut[i];
        if (ch == '-' && i + 1 < longueur && debut[i + 1] == '\n' && n > 0 && isalpha((unsigned char)texte[n - 1])) {
            i++;
            continue;
        }
        if (ch == '\n' || ch == '\r' || ch == '\t' || ch == '\f') ch = ' ';
        if (ch == ' ' && (n == 0 || texte[n - 1] == ' ')) continue;
        texte[n++] = ch;
    }
    while (n > 0 && texte[n - 1] == ' ') n--;
    texte[n] = '\0';

    // termes du passage
    int cap = 64, nb = 0;
    Terme *termes = alloc_ok(malloc(cap * sizeof(Terme)));
    const char *pos = texte;
    char mot[MOT_MAX];
    while (mot_suivant(&pos, mot)) {
        if (nb == cap) {
            cap *= 2;
            termes = alloc_ok(realloc(termes, cap * sizeof(Terme)));
        }
        termes[nb].mot = empreinte(mot);
        termes[nb].nb = 1;
        nb++;
    }
    if (nb < 5) {   // passage sans contenu (numéro de page, titre isolé...)
        free(texte);
        free(termes);
        return;
    }
    qsort(termes, nb, sizeof(Terme), comparer_termes);
    int uniques = 0;
    for (int i = 0; i < nb; i++) {
        if (uniques > 0 && termes[uniques - 1].mot == termes[i].mot) termes[uniques - 1].nb++;
        else termes[uniques++] = termes[i];
    }

    if (b->nb_passages == b->cap_passages) {
        b->cap_passages = b->cap_passages ? b->cap_passages * 2 : 256;
        b->passages = alloc_ok(realloc(b->passages, b->cap_passages * sizeof(Passage)));
    }
    Passage *p = &b->passages[b->nb_passages++];
    p->texte = texte;
    p->livre = livre;
    p->termes = termes;
    p->nb_termes = uniques;
    p->longueur = nb;
    b->passages_par_livre[livre]++;
}

static int fin_de_phrase(const char *t, size_t i) {
    return (t[i] == '.' || t[i] == '!' || t[i] == '?') && (t[i + 1] == ' ' || t[i + 1] == '\n');
}

static void decouper(Bibliotheque *b, int livre, const char *texte) {
    size_t total = strlen(texte), debut = 0;
    while (debut < total) {
        while (debut < total && isspace((unsigned char)texte[debut])) debut++;
        if (debut >= total) break;
        size_t fin = debut, coupure = 0;
        while (fin < total && fin - debut < TAILLE_MAX) {
            size_t taille = fin - debut;
            if (taille >= TAILLE_VISEE) {
                if (texte[fin] == '\n' && fin + 1 < total && texte[fin + 1] == '\n') { coupure = fin; break; }
                if (fin_de_phrase(texte, fin)) { coupure = fin + 1; break; }
            }
            fin++;
        }
        if (coupure == 0) {
            coupure = fin;
            if (fin < total) {   // on évite de couper au milieu d'un mot
                size_t k = fin;
                while (k > debut + TAILLE_VISEE && !isspace((unsigned char)texte[k])) k--;
                if (k > debut + TAILLE_VISEE) coupure = k;
            }
            // ni au milieu d'un caractère UTF-8
            while (coupure < total && ((unsigned char)texte[coupure] & 0xC0) == 0x80) coupure++;
        }
        ajouter_passage(b, livre, texte + debut, coupure - debut);
        debut = coupure;
    }
}

// ---------------------------------------------------------
// Chargement
// ---------------------------------------------------------
static int comparer_noms(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

// Liste les fichiers du dossier et de ses sous-dossiers (chemins relatifs)
static void lister(const char *racine, const char *relatif, char ***noms, int *nb, int profondeur) {
    char dossier[8448];
    if (relatif[0]) snprintf(dossier, sizeof(dossier), "%s/%s", racine, relatif);
    else snprintf(dossier, sizeof(dossier), "%s", racine);
    DIR *d = opendir(dossier);
    if (d == NULL) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;   // fichiers cachés, et le cache .texte
        char rel[4096], complet[8448];
        if (strlen(relatif) + strlen(e->d_name) + 2 > sizeof(rel)) continue;   // chemin trop long
        if (relatif[0]) snprintf(rel, sizeof(rel), "%.3800s/%.255s", relatif, e->d_name);
        else snprintf(rel, sizeof(rel), "%s", e->d_name);
        snprintf(complet, sizeof(complet), "%s/%s", racine, rel);
        struct stat st;
        if (lstat(complet, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (profondeur < 8) lister(racine, rel, noms, nb, profondeur + 1);
        } else if (S_ISREG(st.st_mode) || (S_ISLNK(st.st_mode) && stat(complet, &st) == 0 && S_ISREG(st.st_mode))) {
            *noms = alloc_ok(realloc(*noms, (*nb + 1) * sizeof(char *)));
            (*noms)[(*nb)++] = alloc_ok(strdup(rel));
        }
    }
    closedir(d);
}

Bibliotheque *biblio_charger(const char *dossier) {
    Bibliotheque *b = biblio_creer();

    // liste triée des fichiers, pour un ordre stable
    char **noms = NULL;
    int nb_noms = 0;
    lister(dossier, "", &noms, &nb_noms, 0);
    if (nb_noms == 0) return b;
    qsort(noms, nb_noms, sizeof(char *), comparer_noms);

    for (int i = 0; i < nb_noms; i++) {
        char chemin[4096];
        snprintf(chemin, sizeof(chemin), "%s/%s", dossier, noms[i]);
        const char *ext = strrchr(noms[i], '.');
        if (ext == NULL || strchr(ext, '/') != NULL) continue;
        char *texte = NULL;
        if (strcasecmp(ext, ".txt") == 0 || strcasecmp(ext, ".md") == 0) {
            texte = lire_fichier(chemin, NULL);
        } else if (strcasecmp(ext, ".pdf") == 0) {
            texte = convertir(dossier, noms[i], chemin, 1);
        } else if (strcasecmp(ext, ".epub") == 0) {
            texte = convertir(dossier, noms[i], chemin, 0);
        } else {
            continue;
        }
        if (texte == NULL) continue;

        // titre = chemin sans extension : "_" -> espace, "/" -> " / "
        size_t long_nom = ext - noms[i];
        char *titre = alloc_ok(malloc(long_nom * 3 + 1));
        size_t t = 0;
        for (size_t j = 0; j < long_nom; j++) {
            char ch = noms[i][j];
            if (ch == '/') { titre[t++] = ' '; titre[t++] = '/'; titre[t++] = ' '; }
            else titre[t++] = (ch == '_') ? ' ' : ch;
        }
        titre[t] = '\0';
        biblio_ajouter_texte(b, titre, texte);
        free(titre);
        free(texte);
    }
    for (int i = 0; i < nb_noms; i++) free(noms[i]);
    free(noms);
    biblio_finaliser(b);
    return b;
}

Bibliotheque *biblio_creer(void) {
    return alloc_ok(calloc(1, sizeof(Bibliotheque)));
}

void biblio_ajouter_texte(Bibliotheque *b, const char *titre, const char *texte) {
    int livre = b->nb_livres++;
    b->titres = alloc_ok(realloc(b->titres, b->nb_livres * sizeof(char *)));
    b->passages_par_livre = alloc_ok(realloc(b->passages_par_livre, b->nb_livres * sizeof(int)));
    b->titres[livre] = alloc_ok(strdup(titre));
    b->passages_par_livre[livre] = 0;
    decouper(b, livre, texte);
}

void biblio_finaliser(Bibliotheque *b) {
    double somme = 0;
    for (int i = 0; i < b->nb_passages; i++) somme += b->passages[i].longueur;
    b->longueur_moyenne = b->nb_passages ? somme / b->nb_passages : 1;
}

void biblio_liberer(Bibliotheque *b) {
    if (b == NULL) return;
    for (int i = 0; i < b->nb_passages; i++) {
        free(b->passages[i].texte);
        free(b->passages[i].termes);
    }
    for (int i = 0; i < b->nb_livres; i++) free(b->titres[i]);
    free(b->passages);
    free(b->titres);
    free(b->passages_par_livre);
    free(b);
}

int biblio_nb_livres(const Bibliotheque *b) { return b->nb_livres; }
int biblio_nb_passages(const Bibliotheque *b) { return b->nb_passages; }
const char *biblio_titre(const Bibliotheque *b, int livre) { return b->titres[livre]; }
int biblio_passages_du_livre(const Bibliotheque *b, int livre) { return b->passages_par_livre[livre]; }
const char *biblio_passage(const Bibliotheque *b, int passage) { return b->passages[passage].texte; }
int biblio_livre_du_passage(const Bibliotheque *b, int passage) { return b->passages[passage].livre; }

// ---------------------------------------------------------
// Recherche BM25
// ---------------------------------------------------------
static int frequence(const Passage *p, uint64_t mot) {
    int bas = 0, haut = p->nb_termes - 1;
    while (bas <= haut) {
        int milieu = (bas + haut) / 2;
        if (p->termes[milieu].mot == mot) return p->termes[milieu].nb;
        if (p->termes[milieu].mot < mot) bas = milieu + 1;
        else haut = milieu - 1;
    }
    return 0;
}

// Part des mots en commun entre deux passages (1.0 = mêmes mots)
static double ressemblance(const Passage *a, const Passage *b) {
    int i = 0, j = 0, communs = 0;
    while (i < a->nb_termes && j < b->nb_termes) {
        if (a->termes[i].mot == b->termes[j].mot) { communs++; i++; j++; }
        else if (a->termes[i].mot < b->termes[j].mot) i++;
        else j++;
    }
    int plus_petit = a->nb_termes < b->nb_termes ? a->nb_termes : b->nb_termes;
    return plus_petit ? (double)communs / plus_petit : 0;
}

static const double *scores_a_trier;
static int comparer_scores(const void *a, const void *b) {
    double x = scores_a_trier[*(const int *)a], y = scores_a_trier[*(const int *)b];
    return (x < y) - (x > y);   // du plus grand au plus petit
}

int biblio_chercher(const Bibliotheque *b, const char *question, int max, int *resultats) {
    if (b->nb_passages == 0 || max <= 0) return 0;

    // mots de la question, sans doublons
    uint64_t mots[64];
    int nb_mots = 0;
    const char *pos = question;
    char mot[MOT_MAX];
    while (nb_mots < 64 && mot_suivant(&pos, mot)) {
        uint64_t h = empreinte(mot);
        int deja = 0;
        for (int i = 0; i < nb_mots; i++) if (mots[i] == h) deja = 1;
        if (!deja) mots[nb_mots++] = h;
    }
    if (nb_mots == 0) return 0;

    // rareté de chaque mot (un mot rare compte plus qu'un mot fréquent)
    double idf[64];
    for (int m = 0; m < nb_mots; m++) {
        int df = 0;
        for (int i = 0; i < b->nb_passages; i++) if (frequence(&b->passages[i], mots[m]) > 0) df++;
        idf[m] = log(1.0 + (b->nb_passages - df + 0.5) / (df + 0.5));
    }

    double *scores = alloc_ok(malloc(b->nb_passages * sizeof(double)));
    for (int i = 0; i < b->nb_passages; i++) {
        const Passage *p = &b->passages[i];
        double s = 0;
        for (int m = 0; m < nb_mots; m++) {
            int tf = frequence(p, mots[m]);
            if (tf == 0) continue;
            double norme = BM25_K1 * (1 - BM25_B + BM25_B * p->longueur / b->longueur_moyenne);
            s += idf[m] * tf * (BM25_K1 + 1) / (tf + norme);
        }
        scores[i] = s;
    }

    // En dessous de ce score, on considère que rien n'est pertinent.
    // (Il dépend de la taille de la bibliothèque : plus il y a de passages,
    // plus un mot peut être rare, donc plus les scores montent.)
    double score_minimum = fmin(3.0, 0.5 * log(1.0 + b->nb_passages));

    // candidats, du plus pertinent au moins pertinent
    int *ordre = alloc_ok(malloc(b->nb_passages * sizeof(int)));
    int nb_candidats = 0;
    for (int i = 0; i < b->nb_passages; i++) if (scores[i] >= score_minimum) ordre[nb_candidats++] = i;
    scores_a_trier = scores;
    qsort(ordre, nb_candidats, sizeof(int), comparer_scores);

    int nb = 0;
    for (int k = 0; k < nb_candidats && nb < max; k++) {
        int candidat = ordre[k];
        // on ne garde que les passages au moins à moitié aussi pertinents que le premier
        if (nb > 0 && scores[candidat] < scores[resultats[0]] * 0.5) break;
        // et pas deux fois le même passage (le même livre en plusieurs exemplaires)
        int doublon = 0;
        for (int j = 0; j < nb && !doublon; j++) {
            if (ressemblance(&b->passages[candidat], &b->passages[resultats[j]]) > 0.6) doublon = 1;
        }
        if (!doublon) resultats[nb++] = candidat;
    }
    free(ordre);
    free(scores);
    return nb;
}
