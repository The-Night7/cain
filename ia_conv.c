#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define MAX_MEMOIRE 100
#define MAX_TAILLE 256

// ---------------------------------------------------------
// Structure de la mémoire de Cain
// ---------------------------------------------------------
// Cain associe un "mot-clé" (déclencheur) à une "réponse".
typedef struct {
    char declencheur[MAX_TAILLE];
    char reponse[MAX_TAILLE];
} Souvenir;

Souvenir cerveau[MAX_MEMOIRE];
int nb_souvenirs = 0;

// ---------------------------------------------------------
// Fonctions utilitaires pour le traitement du texte
// ---------------------------------------------------------

// Nettoie le texte : enlève le saut de ligne (\n) et met tout en minuscules
// Cela permet à Cain de comprendre "Bonjour" comme "bonjour"
void formater_texte(char *texte) {
    int len = strlen(texte);
    if (len > 0 && texte[len - 1] == '\n') {
        texte[len - 1] = '\0';
    }
    for (int i = 0; texte[i]; i++) {
        texte[i] = tolower((unsigned char)texte[i]);
    }
}

// Fonction pour apprendre une nouvelle règle à Cain
void apprendre(const char *phrase_inconnue) {
    if (nb_souvenirs >= MAX_MEMOIRE) {
        printf("Cain : Ma mémoire est pleine, je ne peux plus rien apprendre...\n");
        return;
    }

    char nouvelle_reponse[MAX_TAILLE];
    char nouveau_mot_cle[MAX_TAILLE];

    printf("\nCain : Je ne sais pas quoi répondre à cela.\n");
    printf("Cain : Que devrais-je dire la prochaine fois ?\n");
    printf("Vous (Nouvelle réponse) : ");
    fgets(nouvelle_reponse, MAX_TAILLE, stdin);
    
    // On enlève le saut de ligne de la réponse mais on garde les majuscules
    int len = strlen(nouvelle_reponse);
    if (len > 0 && nouvelle_reponse[len - 1] == '\n') nouvelle_reponse[len - 1] = '\0';

    printf("Cain : D'accord. Quel mot-clé principal de votre phrase ('%s') doit déclencher cette réponse ?\n", phrase_inconnue);
    printf("Vous (Mot-clé) : ");
    fgets(nouveau_mot_cle, MAX_TAILLE, stdin);
    formater_texte(nouveau_mot_cle); // Le mot-clé est mis en minuscules pour faciliter la recherche future

    // Sauvegarde dans le "cerveau" de Cain
    strcpy(cerveau[nb_souvenirs].declencheur, nouveau_mot_cle);
    strcpy(cerveau[nb_souvenirs].reponse, nouvelle_reponse);
    nb_souvenirs++;

    printf("Cain : C'est noté ! Quand je verrai le mot '%s', je saurai quoi dire.\n\n", nouveau_mot_cle);
}

// ---------------------------------------------------------
// Fonction Principale
// ---------------------------------------------------------
int main(void) {
    char entree_utilisateur[MAX_TAILLE];
    char copie_entree[MAX_TAILLE];

    // Initialisation avec quelques connaissances de base
    strcpy(cerveau[0].declencheur, "bonjour");
    strcpy(cerveau[0].reponse, "Bonjour ! Je suis Cain. Comment allez-vous ?");
    
    strcpy(cerveau[1].declencheur, "nom");
    strcpy(cerveau[1].reponse, "Je m'appelle Cain, je suis une intelligence artificielle.");
    
    strcpy(cerveau[2].declencheur, "ca va");
    strcpy(cerveau[2].reponse, "Je n'ai pas de sentiments réels, mais mes circuits fonctionnent à merveille, merci !");
    
    nb_souvenirs = 3;

    printf("====================================================\n");
    printf(" Cain (v2.0 - Module de Langage)\n");
    printf(" Tapez 'quitter' pour arrêter la discussion.\n");
    printf("====================================================\n\n");

    while (1) {
        printf("Vous : ");
        if (fgets(entree_utilisateur, MAX_TAILLE, stdin) == NULL) break;

        // On fait une copie formatée (minuscules) pour la recherche de mots-clés
        strcpy(copie_entree, entree_utilisateur);
        formater_texte(copie_entree);

        // Condition d'arrêt
        if (strcmp(copie_entree, "quitter") == 0 || strcmp(copie_entree, "au revoir") == 0) {
            printf("Cain : Au revoir ! C'était un plaisir de discuter avec vous.\n");
            break;
        }

        // Si l'utilisateur n'a rien écrit
        if (strlen(copie_entree) == 0) continue;

        // 1. Cain cherche un mot-clé dans la phrase de l'utilisateur
        int reponse_trouvee = 0;
        for (int i = 0; i < nb_souvenirs; i++) {
            // La fonction strstr cherche si le "déclencheur" est présent dans la phrase
            if (strstr(copie_entree, cerveau[i].declencheur) != NULL) {
                printf("Cain : %s\n", cerveau[i].reponse);
                reponse_trouvee = 1;
                break; // On a trouvé une réponse, on arrête de chercher
            }
        }

        // 2. Si Cain n'a trouvé aucun mot-clé qu'il connait, il apprend
        if (!reponse_trouvee) {
            apprendre(copie_entree);
        }
    }

    return 0;
}