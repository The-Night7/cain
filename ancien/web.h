// =========================================================
//  Web de Cain : recherche sur Wikipédia (commande /web)
// ---------------------------------------------------------
//  Utilise l'interface publique de Wikipédia (sans clé, sans
//  compte) via curl. Rien ne part sur internet tant que
//  l'utilisateur ne tape pas /web.
// =========================================================
#ifndef WEB_H
#define WEB_H

#include "bibliotheque.h"

// Cherche la question sur Wikipédia (français, puis anglais si rien) et ajoute
// les articles trouvés à `dest` (titre = "Titre (adresse)").
// Renvoie le nombre d'articles ajoutés, ou -1 si internet est injoignable.
int web_wikipedia(const char *question, Bibliotheque *dest);

#endif
