# =============================================================================
# main/CMakeLists.txt — Le composant "main" (point d'entrée)
# =============================================================================
# Équivalent d'un .csproj :
#   SRCS          : les fichiers à compiler
#   INCLUDE_DIRS  : où chercher les .h
#   REQUIRES      : les composants dont on dépend (≈ références de projet)
# =============================================================================

idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    REQUIRES access board lights portal remote web wifi zigbee esp_app_format esp_coex hal soc esp_driver_gpio esp_hw_support esp_netif esp_timer espressif__mdns nvs_flash
)
