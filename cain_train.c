#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define FICHIER_CERVEAU "cerveau.txt"
#define FICHIER_LIVRE "livre.txt"
#define MAX_PHRASE 1024

// Met le mot-clé en minuscules pour que Cain le reconnaisse facilement
void nettoyer_mot(char *mot) {
    for(int i = 0; mot[i]; i++){
        mot[i] = tolower((unsigned char)mot[i]);
    }
}

int main() {
    FILE *livre = fopen(FICHIER_LIVRE, "r");
    if (!livre) {
        printf("Erreur : Impossible de trouver le fichier '%s'.\n", FICHIER_LIVRE);
        printf("Veuillez créer un fichier texte nommé '%s', copiez-y un chapitre de livre, et relancez ce programme.\n", FICHIER_LIVRE);
        return 1;
    }

    FILE *cerveau = fopen(FICHIER_CERVEAU, "a");
    if (!cerveau) {
        printf("Erreur : Impossible d'ouvrir ou de créer le fichier cerveau.txt.\n");
        fclose(livre);
        return 1;
    }

    char phrase[MAX_PHRASE] = "";
    int index_phrase = 0;
    int char_lu;
    int phrases_apprises = 0;

    printf("Lecture du livre '%s' en cours...\n", FICHIER_LIVRE);
    printf("Extraction des concepts et écriture dans le cerveau de Cain...\n\n");

    while ((char_lu = fgetc(livre)) != EOF) {
        // On remplace les sauts de ligne par des espaces pour garder la phrase intacte
        if (char_lu == '\n') char_lu = ' ';
        
        // On évite d'enregistrer des espaces en double
        if (char_lu == ' ' && index_phrase > 0 && phrase[index_phrase - 1] == ' ') continue;

        if (index_phrase < MAX_PHRASE - 2) {
            phrase[index_phrase++] = char_lu;
        }

        // Si on détecte une fin de phrase
        if (char_lu == '.' || char_lu == '!' || char_lu == '?') {
            phrase[index_phrase] = '\0'; // On termine la chaîne
            
            // On ignore les phrases trop courtes (probablement des abréviations ou des dialogues vides)
            if (index_phrase > 15) {
                
                // --- ALGORITHME D'EXTRACTION DE CONCEPT ---
                // On cherche le mot le plus long de la phrase pour s'en servir de "mot-clé"
                char copie_phrase[MAX_PHRASE];
                strcpy(copie_phrase, phrase);
                
                char *mot = strtok(copie_phrase, " ,.-!?'\"");
                char declencheur[256] = "";
                int max_len = 0;

                while (mot != NULL) {
                    int len = strlen(mot);
                    // On retient le mot si c'est le plus long et qu'il fait plus de 4 lettres
                    if (len > max_len && len > 4) { 
                        strcpy(declencheur, mot);
                        max_len = len;
                    }
                    mot = strtok(NULL, " ,.-!?'\"");
                }

                // Si on a trouvé un mot pertinent
                if (max_len > 0) {
                    nettoyer_mot(declencheur);
                    
                    // On enlève les espaces en début de phrase s'il y en a
                    int start = 0;
                    while(phrase[start] == ' ') start++;

                    // On sauvegarde au format de Cain : declencheur|phrase
                    fprintf(cerveau, "%s|%s\n", declencheur, phrase + start);
                    phrases_apprises++;
                }
            }
            
            // On vide le buffer pour lire la phrase suivante du livre
            index_phrase = 0;
            phrase[0] = '\0';
        }
    }

    fclose(livre);
    fclose(cerveau);

    printf("Succès ! L'entraînement est terminé.\n");
    printf("Cain a digéré le livre et a ajouté %d nouvelles connaissances à son cerveau.\n", phrases_apprises);
    
    return 0;
}