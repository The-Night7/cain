#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define MAX_TAILLE 256
#define FICHIER_CERVEAU "cerveau.txt"

// ---------------------------------------------------------
// Structure de la mémoire de Cain
// ---------------------------------------------------------
typedef struct {
    char declencheur[MAX_TAILLE];
    char reponse[MAX_TAILLE];
} Souvenir;

// Pointeurs pour la mémoire dynamique (Finie la limite de 5000 !)
Souvenir *cerveau = NULL;
int nb_souvenirs = 0;
int capacite_memoire = 0;

// Fonction pour agrandir le cerveau automatiquement quand il est plein
void agrandir_memoire() {
    if (capacite_memoire == 0) {
        capacite_memoire = 1000; // Taille initiale
    } else {
        capacite_memoire *= 2; // On double la taille de la mémoire
    }
    
    // realloc permet de demander plus de RAM tout en gardant les anciennes données
    cerveau = realloc(cerveau, capacite_memoire * sizeof(Souvenir));
    if (cerveau == NULL) {
        printf("Cain : (Erreur système critique) Mon cerveau a manqué de RAM !\n");
        exit(1);
    }
}

// ---------------------------------------------------------
// Fonctions utilitaires
// ---------------------------------------------------------
void formater_texte(char *texte) {
    int len = strlen(texte);
    if (len > 0 && texte[len - 1] == '\n') texte[len - 1] = '\0';
    for (int i = 0; texte[i]; i++) {
        texte[i] = tolower((unsigned char)texte[i]);
    }
}

// ---------------------------------------------------------
// Gestion du fichier "Cerveau"
// ---------------------------------------------------------
void charger_cerveau() {
    FILE *fichier = fopen(FICHIER_CERVEAU, "r");
    if (fichier == NULL) {
        printf("Cain : Cerveau vierge. Je commence avec une mémoire vide.\n");
        return;
    }

    char ligne[MAX_TAILLE * 2];
    while (fgets(ligne, sizeof(ligne), fichier) != NULL) {
        
        // Si on atteint la limite actuelle, on agrandit le cerveau !
        if (nb_souvenirs >= capacite_memoire) {
            agrandir_memoire();
        }

        char *separateur = strchr(ligne, '|');
        if (separateur != NULL) {
            *separateur = '\0';
            strcpy(cerveau[nb_souvenirs].declencheur, ligne);
            
            char *reponse = separateur + 1;
            int len = strlen(reponse);
            if (len > 0 && reponse[len - 1] == '\n') reponse[len - 1] = '\0';
            strcpy(cerveau[nb_souvenirs].reponse, reponse);
            
            nb_souvenirs++;
        }
    }
    fclose(fichier);
    printf("Cain : J'ai chargé %d souvenirs depuis mon fichier cerveau (Capacité actuelle : %d).\n", nb_souvenirs, capacite_memoire);
}

void sauvegarder_souvenir(const char* mot_cle, const char* reponse) {
    FILE *fichier = fopen(FICHIER_CERVEAU, "a");
    if (fichier != NULL) {
        fprintf(fichier, "%s|%s\n", mot_cle, reponse);
        fclose(fichier);
    }
}

void apprendre(const char *phrase_inconnue) {
    // Si on a plus de place au moment d'apprendre manuellement, on agrandit !
    if (nb_souvenirs >= capacite_memoire) {
        agrandir_memoire(); 
    }

    char nouvelle_reponse[MAX_TAILLE];
    char nouveau_mot_cle[MAX_TAILLE];

    printf("\nCain : Je ne sais pas quoi répondre à cela.\n");
    printf("Cain : Que devrais-je dire la prochaine fois ?\n");
    printf("Vous (Nouvelle réponse) : ");
    if (fgets(nouvelle_reponse, MAX_TAILLE, stdin) == NULL) return;
    
    int len = strlen(nouvelle_reponse);
    if (len > 0 && nouvelle_reponse[len - 1] == '\n') nouvelle_reponse[len - 1] = '\0';

    printf("Cain : D'accord. Quel mot-clé principal de votre phrase ('%s') doit déclencher cette réponse ?\n", phrase_inconnue);
    printf("Vous (Mot-clé) : ");
    if (fgets(nouveau_mot_cle, MAX_TAILLE, stdin) == NULL) return;
    formater_texte(nouveau_mot_cle);

    strcpy(cerveau[nb_souvenirs].declencheur, nouveau_mot_cle);
    strcpy(cerveau[nb_souvenirs].reponse, nouvelle_reponse);
    nb_souvenirs++;

    sauvegarder_souvenir(nouveau_mot_cle, nouveau_mot_cle);

    printf("Cain : C'est noté ! Quand je verrai le mot '%s', je saurai quoi dire.\n\n", nouveau_mot_cle);
}

// ---------------------------------------------------------
// Fonction Principale
// ---------------------------------------------------------
int main(void) {
    char entree_utilisateur[MAX_TAILLE];
    char copie_entree[MAX_TAILLE];

    printf("====================================================\n");
    printf(" Cain (v4.0 - Mémoire Dynamique Infinie)\n");
    printf("====================================================\n");

    // On alloue une première petite quantité de mémoire avant de charger le fichier
    agrandir_memoire(); 
    
    charger_cerveau();

    if (nb_souvenirs == 0) {
        strcpy(cerveau[0].declencheur, "bonjour");
        strcpy(cerveau[0].reponse, "Bonjour ! Je suis Cain.");
        sauvegarder_souvenir("bonjour", "Bonjour ! Je suis Cain.");
        nb_souvenirs = 1;
    }

    printf("\n Tapez 'quitter' pour arrêter la discussion.\n");
    printf("====================================================\n\n");

    while (1) {
        printf("Vous : ");
        if (fgets(entree_utilisateur, MAX_TAILLE, stdin) == NULL) break;

        strcpy(copie_entree, entree_utilisateur);
        formater_texte(copie_entree);

        if (strcmp(copie_entree, "quitter") == 0 || strcmp(copie_entree, "au revoir") == 0) {
            printf("Cain : Au revoir ! C'était un plaisir de discuter avec vous.\n");
            break;
        }

        if (strlen(copie_entree) == 0) continue;

        int reponse_trouvee = 0;
        for (int i = 0; i < nb_souvenirs; i++) {
            if (strstr(copie_entree, cerveau[i].declencheur) != NULL) {
                printf("Cain : %s\n", cerveau[i].reponse);
                reponse_trouvee = 1;
                break;
            }
        }

        if (!reponse_trouvee) {
            apprendre(copie_entree);
        }
    }

    // Propreté oblige en C : on libère la mémoire allouée à la fermeture
    free(cerveau); 
    return 0;
}