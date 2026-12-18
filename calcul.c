#include "calcul.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *p, *erreur;
    int profondeur, operations;
    char etapes[2048];
    size_t n;
} Calcul;

static void espaces(Calcul *c) { while (isspace((unsigned char)*c->p)) c->p++; }
static double somme(Calcul *c);

static double operation(Calcul *c, double a, char op, double b) {
    if (++c->operations > 128) { c->erreur = "expression trop complexe"; return 0; }
    if (op == '/' && b == 0) { c->erreur = "division par zéro"; return 0; }
    double r = op == '+' ? a + b : op == '-' ? a - b : op == '*' ? a * b : a / b;
    if (!isfinite(r)) { c->erreur = "résultat hors limites"; return 0; }
    if (c->n < sizeof(c->etapes) - 1) {
        int ecrit = snprintf(c->etapes + c->n, sizeof(c->etapes) - c->n,
                             "%.12g %c %.12g = %.12g; ", a, op, b, r);
        if (ecrit > 0) {
            size_t place = sizeof(c->etapes) - c->n - 1;
            c->n += (size_t)ecrit < place ? (size_t)ecrit : place;
        }
    }
    return r;
}

static double nombre(Calcul *c) {
    espaces(c);
    if (++c->profondeur > 32) { c->erreur = "parenthèses ou signes trop imbriqués"; c->profondeur--; return 0; }
    double r = 0;
    if (*c->p == '+' || *c->p == '-') {
        char signe = *c->p++;
        r = nombre(c);
        if (signe == '-') r = -r;
    } else if (*c->p == '(') {
        c->p++; r = somme(c); espaces(c);
        if (*c->p != ')') c->erreur = "parenthèse fermante manquante";
        else c->p++;
    } else {
        char *fin;
        errno = 0;
        if (!isdigit((unsigned char)*c->p) && *c->p != '.') c->erreur = "nombre attendu";
        else {
            r = strtod(c->p, &fin);
            if (fin == c->p || errno || !isfinite(r)) c->erreur = "nombre invalide ou hors limites";
            else c->p = fin;
        }
    }
    c->profondeur--;
    return r;
}

static double produit(Calcul *c) {
    double a = nombre(c); espaces(c);
    while (!c->erreur && (*c->p == '*' || *c->p == '/')) {
        char op = *c->p++;
        double b = nombre(c);
        if (!c->erreur) a = operation(c, a, op, b);
        espaces(c);
    }
    return a;
}

static double somme(Calcul *c) {
    double a = produit(c); espaces(c);
    while (!c->erreur && (*c->p == '+' || *c->p == '-')) {
        char op = *c->p++;
        double b = produit(c);
        if (!c->erreur) a = operation(c, a, op, b);
        espaces(c);
    }
    return a;
}

bool calculer(const char *expression, char *sortie, size_t capacite) {
    if (strlen(expression) > 1024) { snprintf(sortie, capacite, "Calcul impossible : expression trop longue."); return false; }
    Calcul c = {.p = expression};
    double r = somme(&c);
    espaces(&c);
    if (!c.erreur && *c.p) c.erreur = "syntaxe non reconnue (utilise +, -, *, / et des parenthèses)";
    if (c.erreur) { snprintf(sortie, capacite, "Calcul impossible : %s.", c.erreur); return false; }
    snprintf(sortie, capacite, "%sRésultat : %.12g. (Calcul numérique, précision limitée.)", c.etapes, r);
    return true;
}
