"""Parcours CLI isolé : ne lit ni ne modifie les cerveaux personnels."""
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
ENV = {**os.environ, 'OMP_NUM_THREADS': '1'}

with tempfile.TemporaryDirectory(prefix='cain-dialogue-') as tmp:
    tmp = Path(tmp)
    (tmp / 'cerveau').mkdir()
    helper = tmp / 'fixture.c'
    helper.write_text('''
#include "reseau.h"
#include "jetons.h"
int main(void) {
    Jetons *j = jetons_apprendre("bonjour", 7, 256);
    if (!j || jetons_sauver(j, "cerveau/jetons.bin")) return 1;
    Reseau *r = reseau_creer((Config){256, 512, 1, 2, 16}, 42);
    int erreur = reseau_sauver(r, "cerveau/cain.bin");
    reseau_liberer(r); jetons_liberer(j);
    return erreur;
}
''')
    subprocess.run(['cc', '-std=c11', '-D_DEFAULT_SOURCE', '-O2', '-I', str(ROOT),
                    str(helper), str(ROOT / 'reseau.c'), str(ROOT / 'jetons.c'),
                    '-lm', '-o', str(tmp / 'fixture')], check=True)
    subprocess.run([str(tmp / 'fixture')], cwd=tmp, env=ENV, check=True, capture_output=True)

    def run(*args, expected=0, input=None):
        p = subprocess.run([str(ROOT / 'cain'), *(args or ('labo',))], cwd=tmp, env=ENV,
                           text=True, input=input, capture_output=True, timeout=30)
        assert p.returncode == expected, (p.returncode, p.stdout, p.stderr)
        return p.stdout + p.stderr

    def digest(name):
        return hashlib.sha256((tmp / 'cerveau' / name).read_bytes()).digest()

    original = digest('cain.bin')
    assert 'doit encore' in run(expected=1)
    out = run('entrainer', '--dialogues', str(ROOT / 'dialogues.tsv'), '--heures', '0.00005')
    assert '40 échanges' in out and '4 échanges réservés' in out
    assert digest('cain.bin') == original
    dialogue = digest('dialogue.bin')
    assert 'historique récent' in run(input='/quitter\n')
    assert 'Commence une phrase' in run('continuer', input='/quitter\n')
    (tmp / 'bad.tsv').write_text('sans tabulation\n')
    assert ':1 :' in run('entrainer', '--dialogues', 'bad.tsv', expected=1)
    (tmp / 'bad.tsv').write_text('question\t' + 'x' * 600 + '\n')
    assert 'trop long' in run('entrainer', '--dialogues', 'bad.tsv', expected=1)
    (tmp / 'bad.tsv').write_text('# vide\n')
    assert 'Aucun dialogue' in run('entrainer', '--dialogues', 'bad.tsv', expected=1)
    assert 'Durée invalide' in run('entrainer', '--dialogues', str(ROOT / 'dialogues.tsv'),
                                  '--heures', 'nan', expected=1)
    assert digest('dialogue.bin') == dialogue
    # Reprise : chaque état retenu doit garder le cerveau des livres intact.
    run('entrainer', '--dialogues', str(ROOT / 'dialogues.tsv'), '--heures', '0.00005')
    assert digest('cain.bin') == original
    out = run(input='/calcul (12 + 3) * 4\n/historique\n/nouveau\n/historique\n/quitter\n')
    assert out.count('Résultat : 60.') == 2 and 'Historique vide' in out
    (tmp / 'multi.tsv').write_text('g1\tMon nom est Lina.\tBonjour Lina.\ng1\tQuel est mon nom ?\tLina.\n')
    out = run('entrainer', '--dialogues', 'multi.tsv', '--heures', '0.01', '--epoques', '1')
    assert '2 échanges' in out and 'étape 1' in out and 'Époque 1' in out
    (tmp / 'bad.tsv').write_text('g1\tA\tB\ng2\tC\tD\ng1\tE\tF\n')
    assert 'non contiguë' in run('entrainer', '--dialogues', 'bad.tsv', expected=1)
    assert 'époques invalide' in run('entrainer', '--dialogues', 'multi.tsv', '--epoques', '0', expected=1)
    out = run('entrainer', '--dialogues', str(ROOT / 'conversations.tsv'), '--heures', '0.00005')
    assert '137 échanges' in out and 'validation' in out
    # Un groupe réservé doit garder tous ses tours du côté validation.
    grouped = ''.join(f'c{i}\tQuestion {i} ?\tRéponse {i}.\nc{i}\tPourquoi ?\tExplication {i}.\n' for i in range(10))
    (tmp / 'grouped.tsv').write_text(grouped)
    out = run('entrainer', '--dialogues', 'grouped.tsv', '--heures', '0.01', '--epoques', '1')
    assert '2 échanges réservés' in out and '18 étapes effectuées' in out
    assert out.count('Époque 1 :') == 1 and 'Époque 2 :' not in out
    assert digest('cain.bin') == original
    print('CLI dialogue : entraînement, reprise, validation, erreurs et conservation : OK')
