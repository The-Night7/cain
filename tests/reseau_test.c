#include "reseau.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void) {
    Config c = {32, 8, 2, 2, 16};
    Reseau *r = reseau_creer(c, 42);
    uint16_t in[] = {1, 2, 3, 4};
    uint16_t targets[] = {UINT16_MAX, UINT16_MAX, UINT16_MAX, 5};
    float expected = -logf(reseau_predire(r, in, 4)[5]);
    float loss = reseau_perte_et_gradients(r, in, targets, 1, 4);
    assert(fabsf(loss - expected) < 1e-5f);
    // Les gradients masqués doivent eux aussi correspondre à la perte numérique.
    float *p = reseau_parametres(r);
    for (size_t i = 0; i < reseau_nb_parametres(r); i += 17) {
        float a = reseau_gradient(r, i), old = p[i];
        p[i] = old + 1e-3f;
        float plus = reseau_evaluer(r, in, targets, 1, 4);
        p[i] = old - 1e-3f;
        float minus = reseau_evaluer(r, in, targets, 1, 4);
        p[i] = old;
        float num = (plus - minus) / 2e-3f;
        assert(fabsf(a - num) < 3e-4f + 0.02f * (fabsf(a) + fabsf(num)));
    }
    for (int i = 0; i < 100; i++) reseau_apprendre(r, in, targets, 1, 4, 0.005f, 0);
    assert(reseau_evaluer(r, in, targets, 1, 4) < loss * 0.1f);
    targets[3] = UINT16_MAX;
    assert(reseau_perte_et_gradients(r, in, targets, 1, 4) == 0);
    for (size_t i = 0; i < reseau_nb_parametres(r); i++) assert(reseau_gradient(r, i) == 0);
    reseau_liberer(r);
    puts("Masquage, gradients et apprentissage : OK");
}
