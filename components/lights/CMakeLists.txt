# =============================================================================
# components/lights/CMakeLists.txt — Le composant "lights" (la couche service)
# =============================================================================
#   ILightService.h : ce que le programme sait faire d'une ampoule, sans dire
#                     comment. La page web et la liaison Kiwibi ne connaissent
#                     que cette interface ; le Zigbee est derrière.
#   Light.h         : une ampoule, vue du reste du programme
#   LightUnits.h*   : conversions entre nos unités (%, kelvins, x et y de 0 à 1)
#                     et celles du Zigbee
#
# * calcul pur, testé sur PC dans host_test/.
#
# Aucun fichier .cpp : le composant n'est fait que d'en-têtes (≈ un projet qui ne
# contiendrait que des interfaces et des méthodes statiques).
# =============================================================================

idf_component_register(
    INCLUDE_DIRS "include"
)
