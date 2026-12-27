# =============================================================================
# components/access/CMakeLists.txt — Le composant "access"
# =============================================================================
#   Access        : le mot de passe de la page et les sessions
#   AccessRules.h : les règles (calcul pur)
# =============================================================================

idf_component_register(
    SRCS "Access.cpp"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES mbedtls nvs_flash esp_timer esp_hw_support
)
