# =============================================================================
# CMakeLists.txt racine du projet ESP-IDF
# =============================================================================
# Équivalent du fichier .sln : il déclare le projet. ESP-IDF trouve tout seul
# le dossier "main" (le point d'entrée) et les dossiers de "components"
# (≈ les projets de la solution).
# =============================================================================

cmake_minimum_required(VERSION 3.16)

# La version du programme.
set(PROJECT_VER "0.4.4")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(esp32-c6-zigbee)
