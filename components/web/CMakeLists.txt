# =============================================================================
# Composant "web" : le serveur web de la carte et ses pages
# =============================================================================
# Il ne dépend que de "lights" (l'interface ILightService) : rien de Zigbee, rien
# du Wi-Fi. Les pages HTML sont rangées telles quelles dans le programme par
# EMBED_TXTFILES.
# CaptiveDns : le petit serveur de noms du portail (voir CaptiveDns.h).
# =============================================================================

idf_component_register(
    SRCS "WebServer.cpp" "CaptiveDns.cpp"
    INCLUDE_DIRS "include"
    REQUIRES lights
    PRIV_REQUIRES esp_http_server lwip
    EMBED_TXTFILES "wifi.html" "login.html" "home.html"
)