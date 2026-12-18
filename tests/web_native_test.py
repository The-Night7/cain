"""Vérifie une vraie modification des poids du réseau C à partir du corpus web."""
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from cain_collecte import Store
ENV = {**os.environ, 'OMP_NUM_THREADS': '1'}
with tempfile.TemporaryDirectory(prefix='cain-web-native-') as tmp:
    tmp = Path(tmp)
    (tmp / 'cerveau').mkdir()
    helper = tmp / 'fixture.c'
    helper.write_text('''
#include "reseau.h"
#include "jetons.h"
int main(void) {
    Jetons *j = jetons_apprendre("bonjour", 7, 256);
    if (!j || jetons_sauver(j, "cerveau/jetons.bin")) return 1;
    Reseau *r = reseau_creer((Config){256, 128, 1, 2, 16}, 42);
    int erreur = reseau_sauver(r, "cerveau/dialogue.bin");
    reseau_liberer(r); jetons_liberer(j); return erreur;
}
''')
    subprocess.run(['cc', '-std=c11', '-D_DEFAULT_SOURCE', '-O2', '-I', str(ROOT), str(helper), str(ROOT/'reseau.c'), str(ROOT/'jetons.c'), '-lm', '-o', str(tmp/'fixture')], check=True)
    subprocess.run([str(tmp/'fixture')], cwd=tmp, check=True, capture_output=True)
    original = (tmp/'cerveau/dialogue.bin').read_bytes()
    vocabulary = (tmp/'cerveau/jetons.bin').read_bytes()
    store = Store(tmp/'cerveau/web')
    store.add({'url':'https://exemple.org/page', 'texte':'Python is a programming language. It can read text and compute numbers. ' * 30, 'format':'text/plain'})
    run = subprocess.run([str(ROOT/'cain'), 'entrainer-web', '--etapes', '8'], cwd=tmp, env=ENV, capture_output=True, text=True, timeout=30)
    assert run.returncode == 0, (run.stdout,run.stderr)
    target = tmp/'cerveau/cain-web.bin'
    assert target.exists(), run.stdout
    trained = target.read_bytes()
    assert struct.unpack_from('<q', trained,28)[0] == 8
    # Vérifier les poids, pas uniquement le compteur de pas.
    count = (len(original)-36)//12
    assert original[36:36+count*4] != trained[36:36+count*4]
    assert (tmp/'cerveau/dialogue.bin').read_bytes() == original
    assert (tmp/'cerveau/jetons.bin').read_bytes() == vocabulary
    assert not (tmp/'cerveau/cain.bin').exists()
    default = subprocess.run([str(ROOT/'cain')], cwd=tmp, env=ENV, input='/quitter\n', capture_output=True,text=True,timeout=10)
    assert default.returncode == 0 and 'ton réseau C' in default.stdout, default.stdout
    for i in range(2):
        store.add({'url':f'https://exemple.org/page-{i}', 'texte':('Another programming document. Python can compute and read. '+str(i)+' ') * 30, 'format':'text/plain'})
    heldout = subprocess.run([str(ROOT/'cain'), 'entrainer-web', '--etapes', '1'], cwd=tmp, env=ENV,capture_output=True,text=True,timeout=30)
    assert heldout.returncode == 0 and '1 page(s) réservée(s)' in heldout.stdout, heldout.stdout
    before = hashlib.sha256(target.read_bytes()).digest()
    (tmp/'cerveau/web/index.txt').write_text('../../secret\n')
    bad = subprocess.run([str(ROOT/'cain'), 'entrainer-web'], cwd=tmp, env=ENV,capture_output=True,text=True,timeout=10)
    assert bad.returncode != 0 and hashlib.sha256(target.read_bytes()).digest() == before
    print('Apprentissage web natif : poids modifiés, vocabulaire et origine conservés, mode propre par défaut : OK')
