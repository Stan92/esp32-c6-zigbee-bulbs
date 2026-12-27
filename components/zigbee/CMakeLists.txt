# =============================================================================
# components/zigbee/CMakeLists.txt — Le composant "zigbee"
# =============================================================================
#   ZigbeeGateway  : crée le réseau Zigbee (rôle de coordinateur), y accueille les
#                    ampoules et leur envoie les ordres. C'est lui qui réalise
#                    l'interface lights::ILightService.
#   DeviceTable.h* : la liste des ampoules et de leurs adresses sur le réseau
#   LightStates.h* : l'état lu sur chaque ampoule, et le moment de le redemander
#
# * calcul pur, testé sur PC dans host_test/.
#
# REQUIRES (visible de ceux qui utilisent ce composant) :
#   lights : l'interface ILightService, citée dans ZigbeeGateway.h
# PRIV_REQUIRES (pour nos .cpp seulement) :
#   ieee802154 : la radio 802.15.4 de la puce, sur laquelle repose le Zigbee
#   esp_coex   : l'arbitrage de la radio entre Wi-Fi et Zigbee
#   esp_timer  : l'heure, pour le calendrier des lectures d'état
#   nvs_flash  : la mémoire permanente : la liste des ampoules, et le réseau de la pile
#
# La pile Zigbee elle-même (esp-zigbee-lib) est un composant externe, déclaré dans
# idf_component.yml.
# =============================================================================

idf_component_register(
    SRCS "ZigbeeGateway.cpp"
    INCLUDE_DIRS "include"
    REQUIRES lights
    PRIV_REQUIRES ieee802154 esp_coex esp_timer nvs_flash
)
