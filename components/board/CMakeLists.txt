# =============================================================================
# Composant "board" : le câblage de la carte et son bouton
# =============================================================================
# Que des en-têtes : Board.h (les numéros de broches) et HoldButton.h (reconnaître
# un appui long, calcul pur, testé sur PC).
# =============================================================================

idf_component_register(
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_gpio
)