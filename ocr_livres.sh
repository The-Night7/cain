#!/usr/bin/env bash
# =========================================================
#  Rend lisibles par Cain les PDF scannés (images sans texte)
# ---------------------------------------------------------
#  Repère dans livres/ les PDF qui n'ont pas (ou presque pas) de
#  texte, lance la reconnaissance de texte (ocrmypdf) dessus, et
#  range le texte reconnu dans livres/.texte/, là où Cain le lit.
#  Les PDF d'origine ne sont PAS modifiés.
#
#  Utilisation :  ./ocr_livres.sh [dossier]      (défaut : livres)
#  Estimation :   ./ocr_livres.sh --estimer      (compte, ne modifie rien)
#  Langues :      LANGUES=fra ./ocr_livres.sh    (défaut : fra+eng)
#  On peut l'interrompre (Ctrl+C) et le relancer : il reprend.
# =========================================================
set -u

ESTIMER=0
if [ "${1:-}" = "--estimer" ]; then
    ESTIMER=1
    shift
fi
DOSSIER="${1:-livres}"
DOSSIER="${DOSSIER%/}"
LANGUES="${LANGUES:-fra+eng}"
SEUIL=100   # caractères par page en dessous desquels on considère le PDF scanné

outils="ocrmypdf pdftotext pdfinfo"
[ "$ESTIMER" = 1 ] && outils="pdftotext pdfinfo"
for outil in $outils; do
    if ! command -v "$outil" >/dev/null 2>&1; then
        echo "Il manque $outil."
        [ "$outil" = ocrmypdf ] && echo "  -> pipx install ocrmypdf" || echo "  -> sudo pacman -S poppler"
        exit 1
    fi
done
[ -d "$DOSSIER" ] || { echo "Dossier $DOSSIER introuvable."; exit 1; }
mkdir -p "$DOSSIER/.texte"

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# nombre de caractères (hors espaces) par page
densite() {   # densite fichier_texte pages
    local n
    n=$(tr -d '[:space:]' < "$1" | wc -c)
    echo $(( n / $2 ))
}

traites=0; deja=0; echecs=0; pages_a_faire=0; vus=0
while IFS= read -r -d '' pdf; do
    rel="${pdf#"$DOSSIER"/}"
    cache="$DOSSIER/.texte/${rel//\//__}.txt"   # même nom que celui utilisé par Cain
    [ -s "$pdf" ] || continue
    vus=$((vus + 1))
    [ "$ESTIMER" = 1 ] && [ $((vus % 50)) = 0 ] && echo "  ... $vus PDF examinés" >&2

    pages=$(pdfinfo "$pdf" 2>/dev/null | awk '/^Pages:/ {print $2}')
    if [ -z "$pages" ] || [ "$pages" -le 0 ]; then
        echo "  ? $rel : PDF illisible, ignoré"
        continue
    fi

    # déjà fait lors d'un passage précédent ?
    if [ -s "$cache" ] && [ "$cache" -nt "$pdf" ] && [ "$(densite "$cache" "$pages")" -ge "$SEUIL" ]; then
        continue
    fi

    # le PDF contient-il déjà du texte ?
    pdftotext -enc UTF-8 "$pdf" "$tmp/texte.txt" 2>/dev/null
    if [ -s "$tmp/texte.txt" ] && [ "$(densite "$tmp/texte.txt" "$pages")" -ge "$SEUIL" ]; then
        deja=$((deja + 1))
        continue
    fi

    if [ "$ESTIMER" = 1 ]; then
        traites=$((traites + 1))
        pages_a_faire=$((pages_a_faire + pages))
        echo "  $rel : $pages pages"
        continue
    fi

    echo ">> $rel ($pages pages) : reconnaissance du texte..."
    if ocrmypdf -q --skip-text --rotate-pages --output-type pdf -l "$LANGUES" "$pdf" "$tmp/ocr.pdf" \
        && pdftotext -enc UTF-8 "$tmp/ocr.pdf" "$tmp/ocr.txt"; then
        mv "$tmp/ocr.txt" "$cache"
        traites=$((traites + 1))
        echo "   ok"
    else
        echo "   ! échec (PDF protégé ou abîmé ?)"
        echecs=$((echecs + 1))
    fi
    rm -f "$tmp/ocr.pdf"
done < <(find "$DOSSIER" -path "$DOSSIER/.texte" -prune -o -type f -iname '*.pdf' -print0 | sort -z)

echo
if [ "$ESTIMER" = 1 ]; then
    echo "$traites PDF scanné(s) à traiter, $pages_a_faire pages au total ($deja PDF ont déjà du texte)."
    echo "Durée probable : entre $((pages_a_faire / 120)) et $((pages_a_faire * 2 / 60)) minutes (0,5 à 2 s par page)."
    echo "Pour lancer la reconnaissance : make ocr"
    exit 0
fi
echo "Terminé : $traites PDF scanné(s) rendu(s) lisible(s), $deja PDF avaient déjà du texte, $echecs échec(s)."
[ "$traites" -gt 0 ] && echo "Relance ./cain pour qu'il les lise."
exit 0
