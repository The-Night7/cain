#!/bin/bash
# Un tour de surveillance d'un entraînement (à répéter au premier plan jusqu'à FINI) :
#   bash outils/surveiller.sh parole     (journal /tmp/parole.log)
#   bash outils/surveiller.sh lecture    (journal /tmp/lecture.log)
# Attend 9 min, affiche la progression ; toutes les heures, pousse le cerveau sur GitHub (dépôt cain, main) et enregistre un point de stats ;
# à chaque tour, les derniers points partent en direct au bot (page interface.myriota.fr/stats) ; la lecture recopie aussi, toutes les heures, les fichiers de stats dans le bot.
cd "$(dirname "$0")/.." || exit 1
g="$1"; log="/tmp/$g.log"
[ "$g" = parole ] && motif="cain entrainer --heures" || motif="cain entrainer-ecriture"
sleep 540
tr '\r' '\n' < "$log" | tail -2
age() { echo $(( $(date +%s) - $(stat -c %Y "$1" 2>/dev/null || echo 0) )); }
python3 outils/stats.py direct "$g" "$log"      # page de stats à jour à chaque tour (9 min), sans redéploiement
if [ "$(age /tmp/stats_$g)" -ge 3300 ]; then python3 outils/stats.py mesurer "$g" "$log"; touch /tmp/stats_$g; fi
# le cerveau, toutes les heures (l'entraînement l'enregistre sur le disque toutes les 10 min) : on ne perd au plus qu'une heure
if [ "$(age /tmp/cerveau_$g)" -ge 3300 ]; then
  [ "$g" = parole ] && f=cerveau/cain.bin || f=cerveau/yeux.bin
  a=$(sha1sum "$f" | cut -c1-40); sleep 5; b=$(sha1sum "$f" | cut -c1-40)   # pas pendant une écriture
  if [ -n "$a" ] && [ "$a" = "$b" ] && [ "$g" = parole ]; then
    python3 parole/envoyer.py && touch /tmp/cerveau_$g          # trop gros pour le dépôt : rangé dans la release « cerveaux »
  elif [ -n "$a" ] && [ "$a" = "$b" ]; then
    e=$(python3 -c "import struct,sys;t=open('$f','rb').read(44);print(struct.unpack('<q',t[28:36] if t[:8]==b'CAINRES1' else t[36:44])[0])")
    if git add "$f" && git commit -qm "Cerveau de Cain ($g) : étape $e (sauvegarde horaire)" -- "$f"; then
      ok=0; for i in 1 2 3 4; do git pull -q --rebase --autostash origin main && git push -q origin main && { ok=1; break; }; sleep $((i*15)); done
      [ $ok = 1 ] && echo "Cerveau $g poussé (étape $e)" && touch /tmp/cerveau_$g || echo "Cerveau $g : push refusé, nouvel essai au prochain tour"
    fi
  fi
fi
# une seule recopie par heure (celle de la lecture) : chaque recopie redéploie le bot, limité à 100 déploiements par jour
if [ "$g" = lecture ] && [ "$(age /tmp/miroir_$g)" -ge 3300 ]; then python3 outils/stats.py miroir; touch /tmp/miroir_$g; fi
pgrep -f "$motif" > /dev/null && echo "EN COURS" || echo FINI
