"""Vérifie ./cain serveur (protocole de l'interface) et ./cain apprendre-corrections, sur un réseau miniature."""
import hashlib
import os
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ENV = {**os.environ, 'OMP_NUM_THREADS': '1'}
with tempfile.TemporaryDirectory(prefix='cain-corrections-') as tmp:
    tmp = Path(tmp)
    (tmp / 'cerveau').mkdir()
    (tmp / 'parole').mkdir()
    helper = tmp / 'fixture.c'
    helper.write_text('''
#include "reseau.h"
#include "jetons.h"
int main(void) {
    const char *t = "Utilisateur : Bonjour\\nCain : Bonjour !\\n\\nUtilisateur : Qui es-tu ?\\nCain : Je suis Cain.\\n\\n";
    Jetons *j = jetons_apprendre(t, 80, 300);
    if (!j || jetons_sauver(j, "cerveau/jetons.bin")) return 1;
    Reseau *r = reseau_creer((Config){jetons_taille(j), 128, 1, 2, 16}, 42);
    int erreur = reseau_sauver(r, "cerveau/cain.bin");
    reseau_liberer(r); jetons_liberer(j); return erreur;
}
''')
    subprocess.run(['cc', '-std=c11', '-D_DEFAULT_SOURCE', '-O2', '-I', str(ROOT), str(helper), str(ROOT / 'reseau.c'),
                    str(ROOT / 'jetons.c'), '-lm', '-o', str(tmp / 'fixture')], check=True)
    subprocess.run([str(tmp / 'fixture')], cwd=tmp, check=True, capture_output=True)
    original = hashlib.sha256((tmp / 'cerveau/cain.bin').read_bytes()).digest()

    # Le serveur : une ligne par requête, champs échappés, historique fourni à chaque question.
    requetes = 'INFO\nREPONDRE\t0.8\t2\tBonjour\tBonjour !\\nSalut\tQui es-tu ?\nCALCUL\t(12 + 3) * 4\nZUT\n'
    s = subprocess.run([str(ROOT / 'cain'), 'serveur'], cwd=tmp, env=ENV, input=requetes, capture_output=True, text=True, errors='replace', timeout=60)
    lignes = s.stdout.split('\n')
    assert s.returncode == 0 and lignes[0] == 'PRET' and lignes[1].startswith('OK\tcerveau/cain.bin\t'), s.stdout
    assert lignes[2] == lignes[1], s.stdout
    fin = next(i for i, l in enumerate(lignes) if l.startswith('FIN\t'))
    assert all(l.startswith('CANDIDAT\t') and '\n' not in l for l in lignes[3:fin]), s.stdout
    assert lignes[fin + 1].startswith('OK\t1\t') and '60' in lignes[fin + 1], s.stdout
    assert lignes[fin + 2].startswith('ERREUR\t'), s.stdout

    # Sans corrections : refus propre.
    vide = subprocess.run([str(ROOT / 'cain'), 'apprendre-corrections'], cwd=tmp, env=ENV, capture_output=True, text=True, errors='replace', timeout=30)
    assert vide.returncode != 0 and not (tmp / 'cerveau/cain-corrige.bin').exists()

    # Avec des corrections : cain.bin reste intact, le résultat retenu va dans cain-corrige.bin.
    (tmp / 'parole/apprises.tsv').write_text('Qui es-tu ?\tJe suis Cain.\nBonjour\tBonjour !\n')
    run = subprocess.run([str(ROOT / 'cain'), 'apprendre-corrections', '--etapes', '40'], cwd=tmp, env=ENV,
                         capture_output=True, text=True, errors='replace', timeout=60)
    assert run.returncode == 0, (run.stdout, run.stderr)
    assert 'RETENU' in run.stdout and (tmp / 'cerveau/cain-corrige.bin').exists(), run.stdout
    assert hashlib.sha256((tmp / 'cerveau/cain.bin').read_bytes()).digest() == original
    # Le serveur prend ensuite le cerveau le plus récent.
    s = subprocess.run([str(ROOT / 'cain'), 'serveur'], cwd=tmp, env=ENV, input='INFO\n', capture_output=True, text=True, errors='replace', timeout=30)
    assert s.stdout.split('\n')[1].startswith('OK\tcerveau/cain-corrige.bin\t'), s.stdout
    print('Interface : protocole du serveur, corrections retenues, cain.bin conservé : OK')
