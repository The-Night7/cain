// =========================================================
//  Web de Cain : recherche sur Wikipédia. Voir web.h.
// =========================================================

#include "web.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARTICLES_PAR_LANGUE 3
// Wikipédia demande que les programmes s'identifient (nom + adresse du projet)
#define IDENTITE "Cain/5 (https://github.com/The-Night7/cain; assistant personnel local)"

static void *alloc_ok(void *p) {
    if (p == NULL) {
        fprintf(stderr, "Cain : (erreur critique) plus de mémoire disponible.\n");
        exit(1);
    }
    return p;
}

// Encode un texte pour une adresse web (é -> %C3%A9, espace -> %20...)
static void encoder_url(const char *src, char *dest, size_t taille) {
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p && n + 4 < taille; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') ||
            *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            dest[n++] = (char)*p;
        } else {
            dest[n++] = '%';
            dest[n++] = hex[*p >> 4];
            dest[n++] = hex[*p & 15];
        }
    }
    dest[n] = '\0';
}

// Télécharge une adresse avec curl. Renvoie le contenu (à libérer) ou NULL.
static char *telecharger(const char *url) {
    char commande[16384];
    // l'adresse est entièrement encodée (aucune apostrophe possible)
    snprintf(commande, sizeof(commande),
             "curl -sS --fail --max-time 20 -A '%s' '%s' 2>/dev/null", IDENTITE, url);
    FILE *f = popen(commande, "r");
    if (f == NULL) return NULL;
    size_t cap = 1 << 16, n = 0, lu;
    char *buf = alloc_ok(malloc(cap));
    while ((lu = fread(buf + n, 1, cap - n - 1, f)) > 0) {
        n += lu;
        if (cap - n - 1 == 0) {
            cap *= 2;
            buf = alloc_ok(realloc(buf, cap));
        }
    }
    buf[n] = '\0';
    int statut = pclose(f);
    if (statut != 0 || n == 0) {
        free(buf);
        return NULL;
    }
    return buf;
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
    } else {
        dest[(*n)++] = (char)(0xF0 | (code >> 18));
        dest[(*n)++] = (char)(0x80 | ((code >> 12) & 0x3F));
        dest[(*n)++] = (char)(0x80 | ((code >> 6) & 0x3F));
        dest[(*n)++] = (char)(0x80 | (code & 0x3F));
    }
}

static unsigned lire_hex4(const char *p) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return 0xFFFFFFFF;
    }
    return v;
}

// Cherche "cle":"..." à partir de *pos et renvoie la chaîne décodée (à libérer).
// *pos avance après la valeur. NULL si la clé n'est plus trouvée.
static char *json_chaine(const char **pos, const char *cle) {
    char motif[64];
    snprintf(motif, sizeof(motif), "\"%s\":\"", cle);
    const char *p = strstr(*pos, motif);
    if (p == NULL) return NULL;
    p += strlen(motif);
    // le résultat est au plus aussi long que la source
    const char *fin = p;
    while (*fin && *fin != '"') fin += (*fin == '\\' && fin[1]) ? 2 : 1;
    char *res = alloc_ok(malloc((size_t)(fin - p) + 1));
    size_t n = 0;
    while (p < fin) {
        if (*p != '\\') {
            res[n++] = *p++;
            continue;
        }
        p++;
        switch (*p) {
            case 'n': res[n++] = '\n'; p++; break;
            case 't': res[n++] = '\t'; p++; break;
            case 'r': p++; break;
            case 'b': case 'f': p++; break;
            case 'u': {
                unsigned code = (fin - p > 4) ? lire_hex4(p + 1) : 0xFFFFFFFF;
                p += 5;
                if (code == 0xFFFFFFFF) break;
                // paire de substitution (emoji, etc.)
                if (code >= 0xD800 && code < 0xDC00 && fin - p > 5 && p[0] == '\\' && p[1] == 'u') {
                    unsigned bas = lire_hex4(p + 2);
                    if (bas >= 0xDC00 && bas < 0xE000) {
                        code = 0x10000 + ((code - 0xD800) << 10) + (bas - 0xDC00);
                        p += 6;
                    }
                }
                if (code >= 0xD800 && code < 0xE000) break;   // demi-paire isolée : ignorée
                ajouter_utf8(res, &n, code);
                break;
            }
            default: res[n++] = *p++; break;   // \" \\ \/
        }
    }
    res[n] = '\0';
    *pos = fin + 1;
    return res;
}

// Cherche dans une langue ; renvoie le nombre d'articles ajoutés, -1 si injoignable
static int chercher_langue(const char *langue, const char *requete_encodee, Bibliotheque *dest) {
    char url[8192];
    snprintf(url, sizeof(url),
             "https://%s.wikipedia.org/w/api.php?action=query&format=json&formatversion=2"
             "&list=search&srlimit=%d&srprop=&srsearch=%s",
             langue, ARTICLES_PAR_LANGUE, requete_encodee);
    char *reponse = telecharger(url);
    if (reponse == NULL) return -1;

    char *titres[ARTICLES_PAR_LANGUE];
    int nb_titres = 0;
    const char *pos = reponse;
    char *titre;
    while (nb_titres < ARTICLES_PAR_LANGUE && (titre = json_chaine(&pos, "title")) != NULL) {
        titres[nb_titres++] = titre;
    }
    free(reponse);

    int ajoutes = 0;
    for (int i = 0; i < nb_titres; i++) {
        char titre_encode[1024];
        encoder_url(titres[i], titre_encode, sizeof(titre_encode));
        snprintf(url, sizeof(url),
                 "https://%s.wikipedia.org/w/api.php?action=query&format=json&formatversion=2"
                 "&prop=extracts&explaintext=1&exsectionformat=plain&redirects=1&titles=%s",
                 langue, titre_encode);
        char *page = telecharger(url);
        if (page != NULL) {
            const char *p = page;
            char *texte = json_chaine(&p, "extract");
            if (texte != NULL && strlen(texte) > 200) {
                // titre affiché : "Théorème de Bézout (fr.wikipedia.org/wiki/Théorème_de_Bézout)"
                char nom[2048], chemin[1024];
                snprintf(chemin, sizeof(chemin), "%s", titres[i]);
                for (char *c = chemin; *c; c++) if (*c == ' ') *c = '_';
                snprintf(nom, sizeof(nom), "%s (%s.wikipedia.org/wiki/%s)", titres[i], langue, chemin);
                biblio_ajouter_texte(dest, nom, texte);
                ajoutes++;
            }
            free(texte);
            free(page);
        }
        free(titres[i]);
    }
    return ajoutes;
}

int web_wikipedia(const char *question, Bibliotheque *dest) {
    char mots[2048], encodee[6144];
    biblio_mots_cles(question, mots, sizeof(mots));
    if (mots[0] == '\0') snprintf(mots, sizeof(mots), "%s", question);
    encoder_url(mots, encodee, sizeof(encodee));

    int total = 0, joignable = 0;
    const char *langues[] = {"fr", "en"};
    for (int l = 0; l < 2 && total == 0; l++) {
        int n = chercher_langue(langues[l], encodee, dest);
        if (n >= 0) {
            joignable = 1;
            total += n;
        }
    }
    biblio_finaliser(dest);
    return joignable ? total : -1;
}
