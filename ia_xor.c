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

    printf("====================================================\n");
    printf(" Cain : Bonjour, je m'appelle Cain.\n");
    printf(" Cain : Je suis un jeune réseau de neurones.\n");
    printf(" Cain : Aujourd'hui, vous allez m'apprendre la logique XOR.\n");
    printf("====================================================\n\n");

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
    printf("Cain : Je commence à étudier les données que vous m'avez fournies...\n");
    
    for (int epoch = 0; epoch < epochs; epoch++) {
        
        // Cain exprime ce qu'il ressent pendant l'entraînement
        if (epoch == epochs / 4) printf("Cain : Hmm, c'est un peu difficile, mais je m'accroche.\n");
        if (epoch == epochs / 2) printf("Cain : Je crois que je commence à voir le schéma !\n");
        if (epoch == (epochs * 3) / 4) printf("Cain : Presque ça, mes connexions neuronales se renforcent.\n");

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
    // 4. Test de l'IA après entraînement (Interactif)
    // ---------------------------------------------------------
    printf("Cain : Pfiou ! J'ai terminé mon apprentissage (%d répétitions).\n\n", epochs);
    printf("====================================================\n");
    printf(" Cain : Discutez avec moi ! Donnez-moi deux nombres (0 ou 1)\n");
    printf(" Cain : et je vous dirai ce que j'en déduis.\n");
    printf(" Cain : Ensuite, dites-moi la bonne réponse pour que j'apprenne !\n");
    printf(" Cain : (Entrez -1 au début pour me dire au revoir)\n");
    printf("====================================================\n\n");
    
    while (1) {
        double val1, val2;
        printf("Vous (Entrée 1) : ");
        if (scanf("%lf", &val1) != 1 || val1 == -1) break;
        
        printf("Vous (Entrée 2) : ");
        if (scanf("%lf", &val2) != 1 || val2 == -1) break;

        // On force les valeurs à 0 ou 1
        val1 = (val1 > 0.5) ? 1.0 : 0.0;
        val2 = (val2 > 0.5) ? 1.0 : 0.0;

        double entrees_test[NUM_ENTREES] = {val1, val2};

        // Cain réfléchit (Propagation avant)
        for (int j = 0; j < NUM_CACHES; j++) {
            double activation = biais_caches[j];
            for (int k = 0; k < NUM_ENTREES; k++) {
                activation += entrees_test[k] * poids_entrees_caches[k][j];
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

        // Cain donne sa réponse
        printf("Cain : Laissez-moi réfléchir... Pour [%.0f] et [%.0f], ma réponse est : %f ", val1, val2, noeuds_sorties[0]);
        if (noeuds_sorties[0] > 0.5) {
            printf("(Donc c'est un 1 !)\n");
        } else {
            printf("(Donc c'est un 0 !)\n");
        }

        // NOUVEAU : Cain demande la correction pour apprendre de l'utilisateur
        double bonne_reponse;
        printf("Vous (Quelle était la vraie réponse ? 0, 1 ou -1 pour ignorer) : ");
        if (scanf("%lf", &bonne_reponse) != 1) break;

        if (bonne_reponse == 0.0 || bonne_reponse == 1.0) {
            // Rétropropagation (apprentissage) en direct !
            double delta_sortie[NUM_SORTIES];
            for (int j = 0; j < NUM_SORTIES; j++) {
                double erreur = bonne_reponse - noeuds_sorties[j];
                delta_sortie[j] = erreur * derivee_sigmoide(noeuds_sorties[j]);
            }

            double delta_cache[NUM_CACHES];
            for (int j = 0; j < NUM_CACHES; j++) {
                double erreur_cache = 0.0f;
                for (int k = 0; k < NUM_SORTIES; k++) {
                    erreur_cache += delta_sortie[k] * poids_caches_sorties[j][k];
                }
                delta_cache[j] = erreur_cache * derivee_sigmoide(noeuds_caches[j]);
            }

            // Mise à jour des poids (Cain modifie son cerveau)
            for (int j = 0; j < NUM_SORTIES; j++) {
                biais_sorties[j] += delta_sortie[j] * taux_apprentissage;
                for (int k = 0; k < NUM_CACHES; k++) {
                    poids_caches_sorties[k][j] += noeuds_caches[k] * delta_sortie[j] * taux_apprentissage;
                }
            }

            for (int j = 0; j < NUM_CACHES; j++) {
                biais_caches[j] += delta_cache[j] * taux_apprentissage;
                for (int k = 0; k < NUM_ENTREES; k++) {
                    poids_entrees_caches[k][j] += entrees_test[k] * delta_cache[j] * taux_apprentissage;
                }
            }

            // Réaction de Cain
            double erreur_absolue = fabs(bonne_reponse - noeuds_sorties[0]);
            if (erreur_absolue > 0.5) {
                printf("Cain : Oh, je me suis trompé ! J'ai ajusté mes synapses pour essayer de m'en souvenir la prochaine fois.\n\n");
            } else {
                printf("Cain : J'avais bon ! Ça renforce ce que je savais déjà.\n\n");
            }
        } else {
            printf("Cain : D'accord, je ne modifie pas ma mémoire pour cette fois.\n\n");
        }
    }

    printf("Cain : Au revoir ! J'ai beaucoup aimé apprendre avec vous.\n");
    return 0;
}