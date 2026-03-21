#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>

// ---------------------------------------------------------
// Architecture du réseau de neurones
// ---------------------------------------------------------
#define NUM_ENTREES 2
#define NUM_CACHES 2
#define NUM_SORTIES 1
#define NUM_DONNEES_ENTRAINEMENT 4

// ---------------------------------------------------------
// Fonctions d'activation et mathématiques
// ---------------------------------------------------------

// Fonction Sigmoïde (écrase les valeurs entre 0 et 1)
double sigmoide(double x) {
    return 1.0 / (1.0 + exp(-x));
}

// Dérivée de la fonction Sigmoïde (utilisée pour l'apprentissage)
// Note : x est déjà la sortie de la fonction sigmoide
double derivee_sigmoide(double x) {
    return x * (1.0 - x);
}

// Fonction pour générer un nombre aléatoire entre 0 et 1
double generer_poids_aleatoire() {
    return ((double)rand()) / ((double)RAND_MAX);
}

int main(void) {
    // Initialisation du générateur de nombres aléatoires
    srand(time(NULL));

    // ---------------------------------------------------------
    // 1. Définition des données d'entraînement (Porte XOR)
    // ---------------------------------------------------------
    // Entrées : {0,0}, {0,1}, {1,0}, {1,1}
    double entrees_entrainement[NUM_DONNEES_ENTRAINEMENT][NUM_ENTREES] = {
        {0.0f, 0.0f},
        {0.0f, 1.0f},
        {1.0f, 0.0f},
        {1.0f, 1.0f}
    };
    
    // Sorties attendues pour le XOR : 0, 1, 1, 0
    double sorties_attendues[NUM_DONNEES_ENTRAINEMENT][NUM_SORTIES] = {
        {0.0f},
        {1.0f},
        {1.0f},
        {0.0f}
    };

    // ---------------------------------------------------------
    // 2. Initialisation des Poids et Biais
    // ---------------------------------------------------------
    double noeuds_caches[NUM_CACHES];
    double noeuds_sorties[NUM_SORTIES];

    double biais_caches[NUM_CACHES];
    double biais_sorties[NUM_SORTIES];

    double poids_entrees_caches[NUM_ENTREES][NUM_CACHES];
    double poids_caches_sorties[NUM_CACHES][NUM_SORTIES];

    // Initialisation aléatoire des poids et des biais
    for (int i = 0; i < NUM_ENTREES; i++) {
        for (int j = 0; j < NUM_CACHES; j++) {
            poids_entrees_caches[i][j] = generer_poids_aleatoire();
        }
    }
    for (int i = 0; i < NUM_CACHES; i++) {
        biais_caches[i] = generer_poids_aleatoire();
        for (int j = 0; j < NUM_SORTIES; j++) {
            poids_caches_sorties[i][j] = generer_poids_aleatoire();
        }
    }
    for (int i = 0; i < NUM_SORTIES; i++) {
        biais_sorties[i] = generer_poids_aleatoire();
    }

    // Paramètres d'apprentissage
    double taux_apprentissage = 0.5f;
    int epochs = 10000; // Nombre de cycles d'entraînement

    // ---------------------------------------------------------
    // 3. Boucle d'entraînement (Propagation et Rétropropagation)
    // ---------------------------------------------------------
    printf("Début de l'entraînement de l'IA...\n\n");
    
    for (int epoch = 0; epoch < epochs; epoch++) {
        
        // Mélanger les données d'entraînement (optionnel mais recommandé en vrai ML)
        // Pour simplifier, nous parcourons dans l'ordre ici
        for (int i = 0; i < NUM_DONNEES_ENTRAINEMENT; i++) {
            
            // --- ETAPE A : PROPAGATION AVANT (Forward Propagation) ---
            
            // Calcul des activations de la couche cachée
            for (int j = 0; j < NUM_CACHES; j++) {
                double activation = biais_caches[j];
                for (int k = 0; k < NUM_ENTREES; k++) {
                    activation += entrees_entrainement[i][k] * poids_entrees_caches[k][j];
                }
                noeuds_caches[j] = sigmoide(activation);
            }

            // Calcul des activations de la couche de sortie
            for (int j = 0; j < NUM_SORTIES; j++) {
                double activation = biais_sorties[j];
                for (int k = 0; k < NUM_CACHES; k++) {
                    activation += noeuds_caches[k] * poids_caches_sorties[k][j];
                }
                noeuds_sorties[j] = sigmoide(activation);
            }

            // --- ETAPE B : RETROPROPAGATION (Backpropagation - L'apprentissage) ---
            
            // Calcul de l'erreur sur la sortie
            double delta_sortie[NUM_SORTIES];
            for (int j = 0; j < NUM_SORTIES; j++) {
                double erreur = sorties_attendues[i][j] - noeuds_sorties[j];
                delta_sortie[j] = erreur * derivee_sigmoide(noeuds_sorties[j]);
            }

            // Calcul de l'erreur sur la couche cachée
            double delta_cache[NUM_CACHES];
            for (int j = 0; j < NUM_CACHES; j++) {
                double erreur = 0.0f;
                for (int k = 0; k < NUM_SORTIES; k++) {
                    erreur += delta_sortie[k] * poids_caches_sorties[j][k];
                }
                delta_cache[j] = erreur * derivee_sigmoide(noeuds_caches[j]);
            }

            // --- ETAPE C : MISE A JOUR DES POIDS ET BIAIS ---
            
            // Mise à jour des poids et biais de la couche de sortie
            for (int j = 0; j < NUM_SORTIES; j++) {
                biais_sorties[j] += delta_sortie[j] * taux_apprentissage;
                for (int k = 0; k < NUM_CACHES; k++) {
                    poids_caches_sorties[k][j] += noeuds_caches[k] * delta_sortie[j] * taux_apprentissage;
                }
            }

            // Mise à jour des poids et biais de la couche cachée
            for (int j = 0; j < NUM_CACHES; j++) {
                biais_caches[j] += delta_cache[j] * taux_apprentissage;
                for (int k = 0; k < NUM_ENTREES; k++) {
                    poids_entrees_caches[k][j] += entrees_entrainement[i][k] * delta_cache[j] * taux_apprentissage;
                }
            }
        }
    }

    // ---------------------------------------------------------
    // 4. Test de l'IA après entraînement
    // ---------------------------------------------------------
    printf("Entraînement terminé (%d epochs).\n", epochs);
    printf("Test du réseau de neurones sur la porte XOR :\n\n");
    
    for (int i = 0; i < NUM_DONNEES_ENTRAINEMENT; i++) {
        // Répéter la propagation avant pour voir le résultat final
        for (int j = 0; j < NUM_CACHES; j++) {
            double activation = biais_caches[j];
            for (int k = 0; k < NUM_ENTREES; k++) {
                activation += entrees_entrainement[i][k] * poids_entrees_caches[k][j];
            }
            noeuds_caches[j] = sigmoide(activation);
        }

        for (int j = 0; j < NUM_SORTIES; j++) {
            double activation = biais_sorties[j];
            for (int k = 0; k < NUM_CACHES; k++) {
                activation += noeuds_caches[k] * poids_caches_sorties[k][j];
            }
            noeuds_sorties[j] = sigmoide(activation);
        }

        // Affichage des résultats
        printf("Entrée: [%.0f, %.0f]  |  Sortie attendue: %.0f  |  Prédiction de l'IA: %f\n", 
               entrees_entrainement[i][0], 
               entrees_entrainement[i][1], 
               sorties_attendues[i][0], 
               noeuds_sorties[0]);
    }

    return 0;
}