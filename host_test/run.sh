#!/usr/bin/env bash
# =============================================================================
# Compile et lance tous les tests, sur PC. La carte n'est pas nécessaire.
#
#   bash host_test/run.sh        (Linux, macOS, ou WSL sous Windows ; il faut g++)
#
# Chaque composant a son dossier host_test ; un fichier = un programme de test.
# Rend 0 si tout est juste, 1 sinon.
# =============================================================================
cd "$(dirname "$0")/.." || exit 1

out=$(mktemp -d)                 # les programmes compilés vont dans un dossier passager,
trap 'rm -rf "$out"' EXIT        # effacé à la fin quoi qu'il arrive
result=0

# run <composant> <test> [fichiers .cpp du composant à compiler avec lui]
run()
{
    local folder="components/$1" name="$2" sources=()
    shift 2
    for file in "$@"; do sources+=("$folder/$file"); done

    # components/lights/include : Light.h et LightUnits.h, la frontière que les autres
    # composants ont le droit de connaître.
    # -fsanitize : le programme s'arrête avec un message s'il lit ou écrit hors d'un
    # tableau, ou fait un calcul sans résultat défini. En C++, sans cela, ces fautes
    # passent souvent inaperçues (en C#, ce serait une IndexOutOfRangeException).
    if ! g++ -std=c++20 -Wall -Wextra -g -fsanitize=address,undefined -fno-sanitize-recover=all \
        -Ihost_test -I"$folder" -I"$folder/include" -Icomponents/lights/include \
        "$folder/host_test/$name.cpp" "${sources[@]}" -o "$out/$name" || ! "$out/$name"; then
        result=1
    fi
}

run access      AccessRulesTest
run board       HoldButtonTest
run lights      LightNameTest
run lights      LightUnitsTest
run portal      PortalRulesTest
run remote      LightElementTest
run web         DnsAnswerTest
run web         LightFormTest
run web         WebTextTest
run zigbee      DeviceTableTest
run zigbee      LightStatesTest
run zigbee      OrderRetriesTest

echo
[ $result -eq 0 ] && echo "Tout est juste." || echo "DES ECHECS."
exit $result
