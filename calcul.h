#ifndef CALCUL_H
#define CALCUL_H
#include <stddef.h>
#include <stdbool.h>
// Arithmétique déterministe, indépendante des probabilités du réseau.
bool calculer(const char *expression, char *sortie, size_t capacite);
#endif
