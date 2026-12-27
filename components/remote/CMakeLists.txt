# =============================================================================
# components/remote/CMakeLists.txt — Le composant "remote"
# =============================================================================
#   KiwibiLink : relie la carte au service Kiwibi (facultatif)
#
# REQUIRES :
#   lights    : l'interface ILightService, par laquelle passent les ordres
#   kiwibi    : les messages chiffrés (composant externe, voir idf_component.yml)
#   nvs_flash : la mémoire permanente, pour le code de connexion
# =============================================================================

idf_component_register(
    SRCS "KiwibiLink.cpp"
    INCLUDE_DIRS "include"
    REQUIRES lights kiwibi
    PRIV_REQUIRES nvs_flash
)
