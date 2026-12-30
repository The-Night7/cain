#!/bin/bash
# Un tour de surveillance d'un entraînement (à répéter au premier plan jusqu'à FINI) :
#   bash outils/surveiller.sh parole     (journal /tmp/parole.log)
#   bash outils/surveiller.sh lecture    (journal /tmp/lecture.log)
# Attend 9 min, affiche la progression ; toutes les heures, enregistre un point de stats (dépôt cain) ;
# la lecture recopie aussi, toutes les heures, les stats des deux entraînements dans le bot (page interface.myriota.fr/stats, mise à jour toute seule).
cd "$(dirname "$0")/.." || exit 1
g="$1"; log="/tmp/$g.log"
[ "$g" = parole ] && motif="cain entrainer --heures" || motif="cain entrainer-ecriture"
sleep 540
tr '\r' '\n' < "$log" | tail -2
age() { echo $(( $(date +%s) - $(stat -c %Y "$1" 2>/dev/null || echo 0) )); }
if [ "$(age /tmp/stats_$g)" -ge 3300 ]; then python3 outils/stats.py mesurer "$g" "$log"; touch /tmp/stats_$g; fi
# une seule recopie par heure (celle de la lecture) : chaque recopie redéploie le bot, limité à 100 déploiements par jour
if [ "$g" = lecture ] && [ "$(age /tmp/miroir_$g)" -ge 3300 ]; then python3 outils/stats.py miroir; touch /tmp/miroir_$g; fi
pgrep -f "$motif" > /dev/null && echo "EN COURS" || echo FINI
