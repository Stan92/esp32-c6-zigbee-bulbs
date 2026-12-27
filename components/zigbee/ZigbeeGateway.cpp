// ============================================================================
// ZigbeeGateway.cpp — Voir ZigbeeGateway.h
// ============================================================================
// Repères pour lire ce fichier :
//
//   - La pile Zigbee d'Espressif est écrite en C. Elle tourne dans SA tâche, et
//     nous prévient par des fonctions qu'elle appelle elle-même (« callbacks ») :
//     ces fonctions s'exécutent donc dans la tâche Zigbee.
//   - Les autres tâches n'appellent donc jamais la pile : elles déposent leur
//     demande dans une file (Post), que la tâche Zigbee relève toutes les 50 ms
//     (Pump). Voir le commentaire de Pump pour la raison.
//   - La pile est esp-zigbee-lib 2.x, écrite par Espressif. Ses fonctions commencent
//     par ezb_ (le Zigbee) ou esp_zigbee_ (le démarrage). La 1.6 gardait parfois un
//     message reçu jusqu'à l'arrivée du suivant : réponses en retard de plusieurs
//     secondes (https://github.com/espressif/esp-zigbee-sdk/issues/961).
//   - Vocabulaire : un « cluster » est un groupe de commandes d'un même sujet
//     (allumage, niveau, couleur), désigné par un numéro.
// ============================================================================
#include "ZigbeeGateway.h"

#include "LightUnits.h"

#include <algorithm>   // min
#include <cstring>   // memcpy

#include "esp_ieee802154.h"   // la radio du Zigbee, et sa priorité face au Wi-Fi
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_zigbee.h"
#include "ezbee/zha.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

namespace {

    using namespace lumi;
    using lumi::zigbee::Device;
    using lumi::zigbee::IeeeFromText;
    using lumi::zigbee::ZigbeeGateway;

    const char* TAG = "zigbee";

    // La partition où la pile garde son réseau (partitions.csv).
    constexpr const char* kStackPartition = "zigbee";
    constexpr uint8_t kEndpoint = 1;             // le numéro de notre propre fonction sur le réseau
    constexpr uint8_t kMaxChildren = 10;         // ampoules reliées directement à la carte
    constexpr uint16_t kTransition = 5;          // durée d'un changement, en dixièmes de seconde
    constexpr int kStackSize = 8192;             // la pile (mémoire) de la tâche Zigbee
    constexpr int kPriority = 5;
    constexpr int kRetryFormationMs = 1000;
    constexpr uint32_t kAllChannels = 0x07FFF800;   // un bit par canal Zigbee, de 11 à 26
    constexpr uint16_t kUnknownAddress = 0xFFFF;    // aucune ampoule n'a cette adresse courte
    constexpr int kPumpMs = 50;                  // période de relève des ordres déposés par les autres tâches

    // Nom et modèle annoncés aux autres appareils. Le premier octet est la longueur
    // du texte : c'est ainsi que le Zigbee écrit une chaîne.
    char manufacturerName[] = "\x04" "Lumi";
    char modelIdentifier[] = "\x08" "esp32-c6";

    // La pile nous appelle par des fonctions C, sans objet : on retient ici l'unique
    // passerelle, pour la retrouver (≈ un singleton).
    ZigbeeGateway* instance = nullptr;

    // Le moment de réessayer de créer le réseau, après un refus ; 0 : rien à refaire.
    // Lu et écrit dans la tâche Zigbee seulement.
    int64_t formationRetryMs = 0;

    // Le réseau existe (créé ou retrouvé). Avant cela, rien ne doit partir vers les
    // ampoules : les ordres attendent dans leur file. Tâche Zigbee seulement.
    bool networkReady = false;

#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE
    // Les priorités de la radio Zigbee face au Wi-Fi, telles qu'ESP-IDF les a réglées.
    // Relevées avant que FormNetwork ne les change.
    esp_ieee802154_coex_config_t normalPriorities = {};
#endif

    // --- La liste des ampoules en mémoire permanente (NVS) -----------------------
    // NVS range des valeurs par « dossier » (namespace) et par clé, 15 caractères au
    // plus chacun. La liste y est gardée en texte : voir DeviceTable::ToText.
    constexpr const char* kStorageNamespace = "lumi";
    constexpr const char* kDevicesKey = "ampoules";

    void SaveDevices(const zigbee::DeviceTable& table)
    {
        nvs_handle_t handle;
        if (nvs_open(kStorageNamespace, NVS_READWRITE, &handle) != ESP_OK)
        {
            ESP_LOGE(TAG, "Memoire permanente inaccessible : ampoules non gardees");
            return;
        }
        // nvs_commit : rien n'est vraiment écrit avant (≈ SaveChanges).
        if (nvs_set_str(handle, kDevicesKey, table.ToText().c_str()) != ESP_OK || nvs_commit(handle) != ESP_OK)
        {
            ESP_LOGE(TAG, "Ecriture des ampoules refusee");
        }
        nvs_close(handle);
    }

    zigbee::DeviceTable LoadDevices()
    {
        nvs_handle_t handle;
        if (nvs_open(kStorageNamespace, NVS_READONLY, &handle) != ESP_OK)
        {
            return {};   // jamais rien écrit : table vide
        }
        std::string text;
        size_t size = 0;   // longueur du texte, zéro final compris
        // Premier appel sans tampon : NVS donne seulement la taille. Second : le texte.
        if (nvs_get_str(handle, kDevicesKey, nullptr, &size) == ESP_OK && size > 1)
        {
            text.resize(size);
            if (nvs_get_str(handle, kDevicesKey, text.data(), &size) == ESP_OK)
            {
                text.resize(size - 1);   // sans le zéro final
            }
            else
            {
                text.clear();
            }
        }
        nvs_close(handle);
        return zigbee::DeviceTable::FromText(text);
    }

    // Le temps écoulé depuis le démarrage de la carte, en millisecondes.
    int64_t NowMs()
    {
        return esp_timer_get_time() / 1000;   // esp_timer_get_time compte en microsecondes
    }

    void StartCommissioning(ezb_bdb_comm_mode_mask_t mode)
    {
        if (ezb_bdb_start_top_level_commissioning(mode) != EZB_ERR_NONE)
        {
            ESP_LOGE(TAG, "Etape de mise en reseau refusee (mode 0x%02x)", static_cast<unsigned>(mode));
        }
    }

    // Crée le réseau. Pour choisir son canal, la pile mesure le bruit sur chacun. Or le
    // Wi-Fi partage la radio, et une mesure qu'il interrompt n'est jamais rendue : la
    // pile l'attendrait sans fin (vu sur la carte le 27/12/2026). Le Zigbee passe donc
    // avant le Wi-Fi le temps de cette création, quelques secondes, une seule fois dans
    // la vie du réseau ; ShareRadio rétablit ensuite le partage normal.
    void FormNetwork()
    {
#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE
        esp_ieee802154_set_coex_config({IEEE802154_HIGH, IEEE802154_HIGH, IEEE802154_HIGH});
#endif
        StartCommissioning(EZB_BDB_MODE_NETWORK_FORMATION);
    }

    void ShareRadio()
    {
#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE
        esp_ieee802154_set_coex_config(normalPriorities);
#endif
    }

    // L'adresse courte d'une adresse donnée par la pile. Elle peut aussi contenir une
    // adresse longue ou un groupe : ce n'est alors pas l'une de nos ampoules.
    uint16_t ShortAddress(const ezb_address_t& address)
    {
        return address.addr_mode == EZB_ADDR_MODE_SHORT ? address.u.short_addr : kUnknownAddress;
    }

    // La réponse à « as-tu une fonction d'éclairage ? » : l'appareil qui vient
    // d'arriver en a une, à cet endpoint.
    void OnLightFound(const ezb_zdo_match_desc_req_result_t* result, void*)
    {
        if (instance == nullptr || result->error != EZB_ERR_NONE || result->rsp == nullptr ||
            result->rsp->status != EZB_ZDP_STATUS_SUCCESS || result->rsp->match_length == 0)
        {
            return;
        }
        const uint16_t shortAddress = result->rsp->nwk_addr_of_interest;
        ezb_extaddr_t ieee = {};
        if (ezb_address_extended_by_short(shortAddress, &ieee) != EZB_ERR_NONE)
        {
            ESP_LOGW(TAG, "Adresse IEEE inconnue pour 0x%04x", shortAddress);
            return;
        }
        // Une ampoule n'a qu'une fonction d'éclairage : le premier endpoint suffit.
        // Le nom déjà donné est gardé.
        instance->Remember({zigbee::IeeeText(ieee.u8), shortAddress, result->rsp->match_list[0], ""});
    }

    // Un appareil vient de rejoindre le réseau, ou d'y revenir. On lui demande s'il
    // sait allumer et éteindre : la réponse arrive dans OnLightFound.
    void OnDeviceAnnounced(uint16_t shortAddress)
    {
        ESP_LOGI(TAG, "Appareil arrive (adresse courte 0x%04x)", shortAddress);
        uint16_t clusters[] = {zigbee::kOnOffCluster};
        ezb_zdo_match_desc_req_t request = {};
        request.dst_nwk_addr = shortAddress;
        request.field.nwk_addr_of_interest = shortAddress;
        request.field.profile_id = EZB_AF_HA_PROFILE_ID;   // le profil « domotique »
        request.field.num_in_clusters = 1;                 // « in » : que l'appareil sait exécuter
        request.field.cluster_list = clusters;
        request.cb = OnLightFound;
        if (ezb_zdo_match_desc_req(&request) != EZB_ERR_NONE)
        {
            ESP_LOGW(TAG, "Question a l'appareil 0x%04x refusee par la pile", shortAddress);
        }
    }

    // Décrit la carte aux autres appareils : un endpoint, avec les clusters dont
    // elle ENVOIE les commandes (rôle « client » : la télécommande ; l'ampoule, elle,
    // est « serveur »).
    void RegisterEndpoint()
    {
        ezb_af_ep_config_t config = {};
        config.ep_id = kEndpoint;
        config.app_profile_id = EZB_AF_HA_PROFILE_ID;
        config.app_device_id = EZB_ZHA_REMOTE_CONTROL_DEVICE_ID;   // nous sommes une télécommande
        ezb_af_ep_desc_t endpoint = ezb_af_create_gateway_endpoint(&config);

        ezb_zcl_cluster_desc_t basic = ezb_zcl_basic_create_cluster_desc(nullptr, EZB_ZCL_CLUSTER_SERVER);
        ezb_zcl_basic_cluster_desc_add_attr(basic, EZB_ZCL_ATTR_BASIC_MANUFACTURER_NAME_ID, manufacturerName);
        ezb_zcl_basic_cluster_desc_add_attr(basic, EZB_ZCL_ATTR_BASIC_MODEL_IDENTIFIER_ID, modelIdentifier);

        // Une boucle sur une liste écrite sur place (≈ foreach (var c in new[] { … })).
        for (ezb_zcl_cluster_desc_t cluster :
             {basic, ezb_zcl_identify_create_cluster_desc(nullptr, EZB_ZCL_CLUSTER_SERVER),
              ezb_zcl_on_off_create_cluster_desc(nullptr, EZB_ZCL_CLUSTER_CLIENT),
              ezb_zcl_level_create_cluster_desc(nullptr, EZB_ZCL_CLUSTER_CLIENT),
              ezb_zcl_color_control_create_cluster_desc(nullptr, EZB_ZCL_CLUSTER_CLIENT)})
        {
            ESP_ERROR_CHECK(esp_zigbee_err_to_esp(ezb_af_endpoint_add_cluster_desc(endpoint, cluster)));
        }

        ezb_af_device_desc_t device = ezb_af_create_device_desc();
        ESP_ERROR_CHECK(esp_zigbee_err_to_esp(ezb_af_device_add_endpoint_desc(device, endpoint)));
        ESP_ERROR_CHECK(esp_zigbee_err_to_esp(ezb_af_device_desc_register(device)));
    }

    // Exécutée dans la tâche Zigbee toutes les kPumpMs : les ordres déposés par les
    // autres tâches partent d'ici.
    //
    // Pourquoi ne pas appeler la pile directement depuis les autres tâches, sous son
    // verrou (esp_zigbee_lock_acquire), comme le font les exemples ? Les deux sont
    // permis. Ici, tout appel ezb_… est fait dans la tâche de la pile : un seul endroit
    // à comprendre, et aucun verrou de la pile à tenir ailleurs.
    void Pump(void*)
    {
        if (formationRetryMs != 0 && NowMs() >= formationRetryMs)
        {
            formationRetryMs = 0;
            FormNetwork();
        }
        if (instance != nullptr && networkReady)
        {
            instance->RunPending();
        }
    }

    // La minuterie qui déclenche Pump. Elle sonne dans une autre tâche (celle
    // d'esp_timer) : elle ne fait donc que déposer Pump dans la file de la pile.
    void StartPump()
    {
        esp_timer_create_args_t config = {};
        config.callback = [](void*) {
            // Un refus (file pleine) est sans conséquence : on repasse dans 50 ms.
            (void)esp_zigbee_task_queue_post(Pump, nullptr);
        };
        config.name = "zigbee-pump";
        config.skip_unhandled_events = true;   // en retard : ne pas rattraper les tours manqués
        esp_timer_handle_t timer = nullptr;
        ESP_ERROR_CHECK(esp_timer_create(&config, &timer));
        ESP_ERROR_CHECK(esp_timer_start_periodic(timer, kPumpMs * 1000));   // en microsecondes
    }

    // Annonce de fonctions écrites plus bas. En C++, contrairement au C#, on ne peut
    // se servir que de ce qui est déjà déclaré plus haut dans le fichier.
    void OnAction(ezb_zcl_core_action_callback_id_t id, void* message);
    bool OnSignal(const ezb_app_signal_t* signal);

    // La tâche Zigbee : elle prépare la pile, puis ne rend plus jamais la main.
    void RunStack(void*)
    {
        esp_zigbee_config_t config = {};
        config.device_config.device_type = EZB_NWK_DEVICE_TYPE_COORDINATOR;
        config.device_config.install_code_policy = false;   // pas de code d'installation à saisir par ampoule
        config.device_config.zczr_config.max_children = kMaxChildren;
        config.platform_config.storage_partition_name = kStackPartition;
        // La radio est celle de la puce, pas une seconde puce reliée par un port série.
        config.platform_config.radio_config.radio_mode = ESP_ZIGBEE_RADIO_MODE_NATIVE;
        ESP_ERROR_CHECK(esp_zigbee_init(&config));

#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE
        normalPriorities = esp_ieee802154_get_coex_config();
#endif

        // Un réseau « centralisé » : c'est le coordinateur qui y admet les appareils.
        ezb_aps_secur_enable_distributed_security(false);
        // Tous les canaux sont permis : la pile choisit le plus calme en créant le réseau.
        ESP_ERROR_CHECK(esp_zigbee_err_to_esp(ezb_bdb_set_primary_channel_set(kAllChannels)));
        ESP_ERROR_CHECK(esp_zigbee_err_to_esp(ezb_app_signal_add_handler(OnSignal)));   // les étapes du réseau

        RegisterEndpoint();
        ezb_zcl_core_action_handler_register(OnAction);   // ce que les ampoules répondent
        ESP_ERROR_CHECK(esp_zigbee_start(false));
        StartPump();
        esp_zigbee_launch_mainloop();   // ne revient pas
        vTaskDelete(nullptr);
    }

    // La réponse à une lecture d'attributs : une liste chaînée de valeurs, chacune
    // avec son numéro d'attribut.
    void OnAttributesRead(const ezb_zcl_cmd_read_attr_rsp_message_t& response)
    {
        const ezb_zcl_cmd_hdr_t& header = *response.in.header;
        std::vector<ZigbeeGateway::Reading> readings;
        for (const auto* variable = response.in.variables; variable != nullptr; variable = variable->next)
        {
            if (variable->status != EZB_ZCL_STATUS_SUCCESS || variable->attr_value == nullptr)
            {
                continue;   // l'ampoule n'a pas cet attribut
            }
            // Les valeurs qui nous servent tiennent sur 1 ou 2 octets. memcpy plutôt
            // qu'une lecture directe : rien ne garantit que l'adresse soit alignée.
            const uint16_t size = ezb_zcl_get_attr_value_size(
                static_cast<ezb_zcl_attr_type_t>(variable->attr_type), variable->attr_value);
            int value = 0;
            if (size == 1)
            {
                value = *static_cast<const uint8_t*>(variable->attr_value);
            }
            else if (size == 2)
            {
                uint16_t wide = 0;
                memcpy(&wide, variable->attr_value, sizeof(wide));
                value = wide;
            }
            else
            {
                continue;
            }
            readings.push_back({variable->attr_id, value});
        }
        instance->Learn(ShortAddress(header.src_addr), header.cluster_id, readings, header.tsn);
    }

    // La pile nous remet ici ce qu'elle reçoit des ampoules. Deux messages nous
    // intéressent : les valeurs demandées, et la réponse à un ordre (« Default
    // Response » : quelle commande, et comment elle s'est passée). Dans la tâche Zigbee.
    void OnAction(ezb_zcl_core_action_callback_id_t id, void* message)
    {
        if (message == nullptr || instance == nullptr)
        {
            return;
        }
        if (id == EZB_ZCL_CORE_READ_ATTR_RSP_CB_ID)
        {
            OnAttributesRead(*static_cast<const ezb_zcl_cmd_read_attr_rsp_message_t*>(message));
        }
        else if (id == EZB_ZCL_CORE_DEFAULT_RSP_CB_ID)
        {
            const auto& answer = *static_cast<const ezb_zcl_cmd_default_rsp_message_t*>(message);
            const ezb_zcl_cmd_hdr_t& header = *answer.in.header;
            instance->OnOrderAnswered(ShortAddress(header.src_addr), header.cluster_id, header.tsn,
                                      answer.in.status_code);
        }
    }

    // La réponse de l'ampoule à qui l'on a demandé de quitter le réseau. Sans réponse,
    // la pile nous appelle quand même, avec une erreur (délai dépassé).
    void OnLeft(const ezb_zdo_nwk_mgmt_leave_req_result_t* result, void*)
    {
        if (result->error == EZB_ERR_NONE && result->rsp != nullptr && result->rsp->status == EZB_ZDP_STATUS_SUCCESS)
        {
            ESP_LOGI(TAG, "L'ampoule retiree a quitte le reseau");
        }
        else
        {
            ESP_LOGW(TAG, "L'ampoule retiree n'a pas confirme son depart (erreur 0x%04x) : sans courant ?",
                     static_cast<unsigned>(result->error));
        }
    }

    // La pile dit ce qu'est devenu l'envoi d'un ordre. "context" est ce que nous lui
    // avions confié : notre ticket, rangé dans un pointeur qui ne pointe sur rien.
    void OnOrderSent(ezb_zcl_cmd_cnf_t* result, void* context)
    {
        if (instance != nullptr)
        {
            instance->OnOrderSent(static_cast<uint8_t>(reinterpret_cast<uintptr_t>(context)), result->status == 0,
                                  result->tsn);
        }
    }

    // Même chose pour une question.
    void OnQuestionSent(ezb_zcl_cmd_cnf_t* result, void*)
    {
        if (instance != nullptr && result->status == 0)
        {
            instance->OnQuestionSent(ShortAddress(result->dst_addr), result->cluster_id, result->tsn);
        }
    }

    // La destination d'un ordre : telle ampoule, tel endpoint. dis_default_rsp reste à
    // false : on veut que l'ampoule réponde, c'est notre preuve qu'elle a reçu l'ordre.
    ezb_zcl_cluster_cmd_ctrl_t Target(const Device& device, uint8_t ticket)
    {
        ezb_zcl_cluster_cmd_ctrl_t target = {};
        ezb_address_set_short(&target.dst_addr, device.shortAddress);
        target.dst_ep = device.endpoint;
        target.src_ep = kEndpoint;
        target.cnf_ctx.cb = OnOrderSent;
        target.cnf_ctx.user_ctx = reinterpret_cast<void*>(static_cast<uintptr_t>(ticket));
        return target;
    }

    // Demande à l'ampoule la valeur de "count" attributs d'un cluster. La réponse
    // arrive plus tard, dans OnAttributesRead. Dans la tâche Zigbee seulement.
    void ReadAttributes(const Device& device, uint16_t cluster, uint16_t* attributes, uint8_t count)
    {
        ezb_zcl_read_attr_cmd_t command = {};
        ezb_address_set_short(&command.cmd_ctrl.dst_addr, device.shortAddress);
        command.cmd_ctrl.dst_ep = device.endpoint;
        command.cmd_ctrl.src_ep = kEndpoint;
        command.cmd_ctrl.cluster_id = cluster;
        command.cmd_ctrl.cnf_ctx.cb = OnQuestionSent;
        command.payload.attr_number = count;
        command.payload.attr_field = attributes;
        if (const ezb_err_t error = ezb_zcl_read_attr_cmd_req(&command); error != EZB_ERR_NONE)
        {
            // Sans suite : la question sera reposée d'elle-même (LightStates.h).
            ESP_LOGW(TAG, "Question refusee par la pile (0x%04x)", static_cast<unsigned>(error));
        }
    }

    // Les trois questions qui donnent l'état d'une ampoule.
    void AskState(const Device& device)
    {
        uint16_t onOff[] = {zigbee::kOnOffAttribute};
        uint16_t level[] = {zigbee::kLevelAttribute};
        // Une ampoule qui n'est pas de Tuya refuse le dernier attribut, ce qui est sans
        // conséquence.
        uint16_t color[] = {zigbee::kColorXAttribute,           zigbee::kColorYAttribute,   zigbee::kHueAttribute,
                            zigbee::kSaturationAttribute,       zigbee::kColorTemperatureAttribute,
                            zigbee::kColorModeAttribute,        zigbee::kTuyaModeAttribute};
        ReadAttributes(device, zigbee::kOnOffCluster, onOff, 1);
        ReadAttributes(device, zigbee::kLevelCluster, level, 1);
        ReadAttributes(device, zigbee::kColorCluster, color, 7);
    }

    // La sorte d'ordre que commande un cluster. Vide : aucun de nos ordres.
    std::optional<zigbee::OrderKind> KindOf(uint16_t cluster)
    {
        switch (cluster)
        {
        case zigbee::kOnOffCluster: return zigbee::OrderKind::OnOff;
        case zigbee::kLevelCluster: return zigbee::OrderKind::Level;
        case zigbee::kColorCluster: return zigbee::OrderKind::Color;
        default: return std::nullopt;
        }
    }

    // La pile appelle cette fonction à chaque étape de la vie du réseau (« signal »).
    // Elle rend true : « signal traité ». Dans la tâche Zigbee.
    bool OnSignal(const ezb_app_signal_t* signal)
    {
        const ezb_app_signal_type_t type = ezb_app_signal_get_type(signal);
        const void* params = ezb_app_signal_get_params(signal);

        switch (type)
        {
        case EZB_ZDO_SIGNAL_SKIP_STARTUP:
            // La pile est prête : on lui demande de s'initialiser.
            StartCommissioning(EZB_BDB_MODE_INITIALIZATION);
            break;

        case EZB_BDB_SIGNAL_DEVICE_FIRST_START:
        case EZB_BDB_SIGNAL_DEVICE_REBOOT:
            if (const uint8_t status = static_cast<const ezb_bdb_signal_simple_params_t*>(params)->status;
                status != EZB_BDB_STATUS_SUCCESS)
            {
                ESP_LOGE(TAG, "La pile Zigbee n'a pas demarre (statut 0x%02x)", status);
            }
            else if (ezb_bdb_is_factory_new())
            {
                ESP_LOGI(TAG, "Premier demarrage : creation du reseau");
                FormNetwork();
            }
            else
            {
                ESP_LOGI(TAG, "Reseau retrouve (identifiant 0x%04x, canal %d)", ezb_get_panid(),
                         ezb_get_current_channel());
                networkReady = true;
            }
            break;

        case EZB_BDB_SIGNAL_FORMATION:
            if (const uint8_t status = static_cast<const ezb_bdb_signal_simple_params_t*>(params)->status;
                status == EZB_BDB_STATUS_SUCCESS)
            {
                ShareRadio();
                ESP_LOGI(TAG, "Reseau cree (identifiant 0x%04x, canal %d)", ezb_get_panid(), ezb_get_current_channel());
                networkReady = true;
            }
            else
            {
                ESP_LOGW(TAG, "Creation du reseau refusee (statut 0x%02x), nouvel essai", status);
                formationRetryMs = NowMs() + kRetryFormationMs;   // Pump s'en chargera
            }
            break;

        case EZB_ZDO_SIGNAL_DEVICE_ANNCE:
            OnDeviceAnnounced(static_cast<const ezb_zdo_signal_device_annce_params_t*>(params)->short_addr);
            break;

        case EZB_NWK_SIGNAL_PERMIT_JOIN_STATUS:
        {
            const int seconds = static_cast<const ezb_nwk_signal_permit_join_status_params_t*>(params)->duration;
            instance->OnPairingChanged(seconds);
            if (seconds > 0)
            {
                ESP_LOGI(TAG, "Reseau ouvert aux ampoules pendant %d s", seconds);
            }
            else
            {
                ESP_LOGI(TAG, "Reseau ferme aux nouvelles ampoules");
            }
            break;
        }

        case EZB_NWK_SIGNAL_NETWORK_STATUS:
        {
            // Un souci de route vers une ampoule (0x00 : plus de route ; 0x09 : lien
            // rompu). Affiché en mode détaillé seulement : les ordres sont renvoyés
            // d'eux-mêmes (OrderRetries.h).
            const auto* detail = static_cast<const ezb_nwk_signal_network_status_params_t*>(params);
            ESP_LOGD(TAG, "Etat reseau 0x%02x pour 0x%04x", detail->status, detail->network_addr);
            break;
        }

        case EZB_ZDO_SIGNAL_DEVICE_UNAVAILABLE:
            // Un envoi n'a pas abouti. Même remarque.
            break;

        default:
            ESP_LOGI(TAG, "Signal %s (0x%x)", ezb_app_signal_to_string(type), type);
            break;
        }
        return true;
    }

} // namespace

namespace lumi::zigbee {

    void ZigbeeGateway::Start()
    {
        instance = this;

        // Les ampoules déjà admises : la pile Zigbee les connaît encore, mais pas nous.
        table_ = LoadDevices();
        ESP_LOGI(TAG, "%u ampoule(s) retenue(s)", static_cast<unsigned>(table_.All().size()));

        // La pile garde son réseau dans une mémoire NVS à elle : il faut l'ouvrir avant.
        const esp_err_t storage = nvs_flash_init_partition(kStackPartition);
        if (storage == ESP_ERR_NVS_NO_FREE_PAGES || storage == ESP_ERR_NVS_NEW_VERSION_FOUND)
        {
            // Contenu illisible (par exemple les restes d'un autre programme) : on
            // repart d'une mémoire vide, donc d'un nouveau réseau.
            ESP_LOGE(TAG, "Memoire du reseau Zigbee illisible (%s) : effacee", esp_err_to_name(storage));
            ESP_ERROR_CHECK(nvs_flash_erase_partition(kStackPartition));
            ESP_ERROR_CHECK(nvs_flash_init_partition(kStackPartition));
        }
        else
        {
            ESP_ERROR_CHECK(storage);
        }

        xTaskCreate(RunStack, "zigbee", kStackSize, nullptr, kPriority, nullptr);
    }

    void ZigbeeGateway::Remember(const Device& device)
    {
        // std::lock_guard prend le verrou, et le rend tout seul à l'accolade fermante
        // (≈ un bloc « lock (…) { } »).
        std::lock_guard<std::mutex> guard(lock_);
        if (table_.Put(device))
        {
            ESP_LOGI(TAG, "Ampoule %s : adresse courte 0x%04x, endpoint %d", device.id.c_str(), device.shortAddress,
                     device.endpoint);
            SaveDevices(table_);
        }
        // Elle vient d'arriver ou de revenir (le courant est rétabli) : on lui
        // demandera son état sous peu, sans attendre le tour suivant.
        states_.ReadSoon(device.id, NowMs());
    }

    // Toutes les valeurs d'une réponse sont prises sous le même verrou. La couleur se
    // déduit de plusieurs d'entre elles : prises une à une, la page pourrait lire un
    // état à moitié mis à jour (le nouveau mode avec l'ancienne couleur).
    void ZigbeeGateway::Learn(uint16_t shortAddress, uint16_t cluster, const std::vector<Reading>& readings,
                              uint8_t message)
    {
        std::lock_guard<std::mutex> guard(lock_);
        // La réponse porte l'adresse courte de l'ampoule : on retrouve son identifiant.
        if (const std::optional<Device> device = table_.FindByShort(shortAddress))
        {
            for (const Reading& reading : readings)
            {
                states_.Apply(device->id, cluster, reading.attribute, reading.value, NowMs(), message);
            }
        }
    }

    // Dans la tâche Zigbee, toutes les kPumpMs. Le calendrier est dans LightStates.
    void ZigbeeGateway::AskDue()
    {
        std::optional<Device> device;
        {
            std::lock_guard<std::mutex> guard(lock_);
            std::vector<std::string> ids;
            for (const Device& known : table_.All())
            {
                ids.push_back(known.id);
            }
            if (const std::optional<std::string> due = states_.TakeDue(ids, NowMs()))
            {
                device = table_.Find(*due);
            }
        }
        // L'envoi se fait hors du verrou : il n'a pas à retenir les autres tâches.
        if (device)
        {
            AskState(*device);
        }
    }

    // On retient le numéro de la question, pour reconnaître une réponse en retard. Si la
    // réponse a devancé cet avis, elle a déjà été prise : LightStates l'accepte sans numéro.
    void ZigbeeGateway::OnQuestionSent(uint16_t shortAddress, uint16_t cluster, uint8_t message)
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (const std::optional<Device> device = table_.FindByShort(shortAddress))
        {
            states_.Asked(device->id, cluster, message, NowMs());
        }
    }

    std::vector<lights::Light> ZigbeeGateway::Lights()
    {
        std::lock_guard<std::mutex> guard(lock_);
        std::vector<lights::Light> lights;
        for (const Device& device : table_.All())
        {
            lights::Light light = states_.Get(device.id);   // l'identifiant, et l'état lu
            light.name = device.name;
            lights.push_back(std::move(light));
        }
        return lights;
    }

    void ZigbeeGateway::OpenPairing(int seconds)
    {
        Post([seconds] {
            // 254 secondes au plus : 255 voudrait dire « sans limite ».
            const ezb_err_t error =
                seconds > 0 ? ezb_bdb_open_network(static_cast<uint8_t>(std::min(seconds, 254))) : ezb_bdb_close_network();
            if (error != EZB_ERR_NONE)
            {
                ESP_LOGW(TAG, "Ouverture ou fermeture du reseau refusee (0x%04x)", static_cast<unsigned>(error));
            }
        });
    }

    // La pile l'annonce à chaque ouverture, même si le réseau était déjà ouvert, et à la
    // fermeture, demandée ou au bout du temps.
    void ZigbeeGateway::OnPairingChanged(int seconds)
    {
        pairingEndMs_.store(seconds > 0 ? NowMs() + seconds * 1000LL : 0);
    }

    int ZigbeeGateway::PairingSecondsLeft()
    {
        const int64_t left = pairingEndMs_.load() - NowMs();
        return left > 0 ? static_cast<int>((left + 999) / 1000) : 0;   // arrondi à la seconde supérieure
    }

    // Le nom ne concerne pas le réseau Zigbee : il est seulement gardé avec l'ampoule,
    // dans la même liste. Rien n'est envoyé à l'ampoule.
    bool ZigbeeGateway::SetName(const std::string& id, const std::string& name)
    {
        std::lock_guard<std::mutex> guard(lock_);
        if (!table_.Rename(id, name))
        {
            return false;
        }
        SaveDevices(table_);
        return true;
    }

    // Deux choses distinctes :
    //   1. la carte oublie l'ampoule, tout de suite, qu'elle réponde ou non : c'est ce
    //      qui permet de retirer de la liste une ampoule jetée ou donnée ;
    //   2. elle lui demande de quitter le réseau (commande « Mgmt_Leave »). Une ampoule
    //      sous tension obéit et redevient neuve ; une ampoule sans courant ne reçoit
    //      rien. Si celle-ci est rebranchée un jour à portée de la carte, elle
    //      reviendra d'elle-même dans la liste, sans nom : il suffira de la retirer
    //      de nouveau, allumée cette fois.
    bool ZigbeeGateway::Remove(const std::string& id)
    {
        std::optional<Device> device;
        std::vector<Order> forgotten;
        {
            std::lock_guard<std::mutex> guard(lock_);
            device = table_.Find(id);
            if (!device)
            {
                return false;
            }
            table_.Remove(id);
            states_.Forget(id);
            forgotten = orders_.Forget(id);   // ses ordres en attente n'ont plus lieu d'être
            SaveDevices(table_);
        }
        for (const Order& order : forgotten)
        {
            if (order.ended)
            {
                order.ended(lights::OrderEnd::Removed);
            }
        }
        ESP_LOGI(TAG, "Ampoule %s retiree", id.c_str());

        Post([device = *device] {
            ezb_zdo_nwk_mgmt_leave_req_t request = {};
            if (!IeeeFromText(device.id, request.field.device_addr.u8))
            {
                return;
            }
            request.dst_nwk_addr = device.shortAddress;
            request.field.remove_children = false;
            request.field.rejoin = false;   // partir pour de bon, sans chercher à revenir
            request.cb = OnLeft;
            if (ezb_zdo_nwk_mgmt_leave_req(&request) != EZB_ERR_NONE)
            {
                ESP_LOGW(TAG, "Demande de depart refusee par la pile");
            }
        });
        return true;
    }

    // Dépose un travail pour la tâche Zigbee. Appelable de n'importe quelle tâche.
    void ZigbeeGateway::Post(std::function<void()> work)
    {
        std::lock_guard<std::mutex> guard(lock_);
        pending_.push_back(std::move(work));   // std::move : on donne l'objet, sans le copier
    }

    // Dans la tâche Zigbee, toutes les kPumpMs : exécute les travaux déposés.
    void ZigbeeGateway::RunPending()
    {
        std::vector<std::function<void()>> works;
        {
            // On vide la file sous verrou, on travaille sans : un travail peut ainsi
            // appeler Remember, qui prend le même verrou.
            std::lock_guard<std::mutex> guard(lock_);
            works.swap(pending_);
        }
        for (const auto& work : works)
        {
            work();
        }
        SendDue();
        AskDue();
    }

    void ZigbeeGateway::SendDue()
    {
        // Sous verrou : la liste des ordres à envoyer, chacun avec son ampoule.
        std::vector<std::pair<OrderRetries<Order>::Due, Device>> sends;
        std::vector<OrderRetries<Order>::Outcome> abandoned;
        {
            std::lock_guard<std::mutex> guard(lock_);
            for (auto& due : orders_.TakeDue(NowMs(), &abandoned))
            {
                if (const std::optional<Device> device = table_.Find(due.id))
                {
                    sends.emplace_back(std::move(due), *device);
                }
            }
        }
        // Sans verrou, comme tout appel à une fonction "ended" : elle peut vouloir
        // relire la liste des ampoules, qui prend ce même verrou.
        for (const auto& outcome : abandoned)
        {
            Finish(outcome);
        }
        for (const auto& [due, device] : sends)
        {
            if (due.attempt > 1)
            {
                ESP_LOGI(TAG, "Ordre pour %s : envoi n° %d (pas de reponse au precedent)", due.id.c_str(), due.attempt);
            }
            const uint8_t ticket = ++lastTicket_;   // après 255, il revient à 0
            {
                std::lock_guard<std::mutex> guard(lock_);
                orders_.Sent(due.id, due.kind, ticket);
            }
            // Sans verrou : l'appel à la pile.
            const bool accepted = due.request.send(device, ticket);
            ESP_LOGI(TAG, "Ordre pour %s : %s (envoi n° %d, ticket %u)", due.id.c_str(),
                     accepted ? "remis a la radio" : "refuse par la pile", due.attempt, ticket);
            if (!accepted)
            {
                OnOrderSent(ticket, false, 0);
            }
        }
    }

    void ZigbeeGateway::OnOrderSent(uint8_t ticket, bool departed, uint8_t message)
    {
        // std::optional<…> : l'accolade ci-dessous ne sert qu'à relâcher le verrou avant
        // de prévenir celui qui attend la suite (≈ sortir d'un bloc « lock » en C#).
        std::optional<OrderRetries<Order>::Outcome> outcome;
        {
            std::lock_guard<std::mutex> guard(lock_);
            if (departed)
            {
                orders_.Departed(ticket, message);   // reste à attendre la réponse de l'ampoule
            }
            else
            {
                outcome = orders_.Failed(ticket, NowMs());
            }
        }
        if (outcome)
        {
            ESP_LOGI(TAG, "Ordre pour %s : envoi en echec (ticket %u)", outcome->id.c_str(), ticket);
            if (outcome->abandoned)
            {
                Finish(*outcome);
            }
        }
    }

    void ZigbeeGateway::OnOrderAnswered(uint16_t shortAddress, uint16_t cluster, uint8_t message, uint8_t status)
    {
        const std::optional<OrderKind> kind = KindOf(cluster);
        if (!kind)
        {
            return;
        }
        std::optional<OrderRetries<Order>::Outcome> outcome;
        {
            std::lock_guard<std::mutex> guard(lock_);
            const std::optional<Device> device = table_.FindByShort(shortAddress);
            if (!device)
            {
                return;
            }
            outcome = orders_.Answered(device->id, *kind, message);
            if (!outcome)
            {
                return;   // la réponse à un ordre déjà fini, ou remplacé
            }
            if (status == EZB_ZCL_STATUS_SUCCESS)
            {
                // L'ampoule a exécuté l'ordre : on tient son effet pour acquis, et l'on
                // relira bientôt ce qu'elle a vraiment fait.
                for (const Effect& effect : outcome->request.effects)
                {
                    states_.Apply(outcome->id, effect.cluster, effect.attribute, effect.value, NowMs());
                }
            }
            states_.ReadSoon(outcome->id, NowMs());
        }

        ESP_LOGI(TAG, "Ordre pour %s : l'ampoule a repondu (message %u)", outcome->id.c_str(), message);
        if (status != EZB_ZCL_STATUS_SUCCESS)
        {
            // Le renvoyer ne servirait à rien : elle le refuserait encore. Pour nous il
            // est arrivé ; l'état relu montrera ce qu'il en est.
            ESP_LOGW(TAG, "L'ampoule %s a refuse l'ordre (statut 0x%02x)", outcome->id.c_str(), status);
        }
        Finish(*outcome);
    }

    void ZigbeeGateway::Finish(const OrderRetries<Order>::Outcome& outcome)
    {
        if (outcome.abandoned)
        {
            ESP_LOGW(TAG, "Ordre abandonne pour %s : l'ampoule n'a pas pu etre jointe", outcome.id.c_str());
        }
        if (outcome.request.ended)
        {
            outcome.request.ended(outcome.delivered ? lights::OrderEnd::Delivered : lights::OrderEnd::Unreachable);
        }
    }

    // L'ordre n'est pas envoyé ici mais rangé : la tâche Zigbee l'enverra (SendDue),
    // et le renverra tant que l'ampoule n'y a pas répondu. Les ordres sont des fonctions
    // écrites sur place (« lambdas ») qui emportent une COPIE de leurs valeurs ([on],
    // [level]…) : indispensable, puisqu'elles sont exécutées plus tard, quand les
    // variables de la méthode appelante n'existent plus (≈ un objet utilisé après
    // Dispose si l'on gardait des références).
    bool ZigbeeGateway::Send(const std::string& id, OrderKind kind, Order order)
    {
        std::optional<Order> replaced;
        {
            std::lock_guard<std::mutex> guard(lock_);
            if (!table_.Find(id))
            {
                return false;
            }
            // L'ordre va changer l'état de l'ampoule : on le relira sous peu.
            states_.ReadSoon(id, NowMs());
            replaced = orders_.Put(id, kind, std::move(order), NowMs());
        }
        // Un ordre de la même sorte attendait encore : il ne partira plus.
        if (replaced && replaced->ended)
        {
            replaced->ended(lights::OrderEnd::Replaced);
        }
        return true;
    }

    // Cluster On/Off (0x0006) : commande On (0x01) ou Off (0x00).
    bool ZigbeeGateway::SetOn(const std::string& id, bool on, lights::OrderEnded ended)
    {
        Order order;
        order.send = [on](const Device& device, uint8_t ticket) {
            ezb_zcl_on_off_cmd_t command = {};
            command.cmd_ctrl = Target(device, ticket);
            return (on ? ezb_zcl_on_off_on_cmd_req(&command) : ezb_zcl_on_off_off_cmd_req(&command)) == EZB_ERR_NONE;
        };
        order.effects = {{kOnOffCluster, kOnOffAttribute, on ? 1 : 0}};
        order.ended = std::move(ended);
        return Send(id, OrderKind::OnOff, std::move(order));
    }

    // Cluster Level Control (0x0008) : commande Move to Level (0x00).
    bool ZigbeeGateway::SetBrightness(const std::string& id, int percent, lights::OrderEnded ended)
    {
        const uint8_t level = lights::LevelFromPercent(percent);
        Order order;
        order.send = [level](const Device& device, uint8_t ticket) {
            ezb_zcl_level_move_to_level_cmd_t command = {};
            command.cmd_ctrl = Target(device, ticket);
            command.payload.level = level;
            command.payload.transition_time = kTransition;
            return ezb_zcl_level_move_to_level_cmd_req(&command) == EZB_ERR_NONE;
        };
        order.effects = {{kLevelCluster, kLevelAttribute, level}};
        order.ended = std::move(ended);
        return Send(id, OrderKind::Level, std::move(order));
    }

    // Cluster Color Control (0x0300) : commande Move to Color Temperature (0x0A).
    bool ZigbeeGateway::SetColorTemperature(const std::string& id, int kelvin, lights::OrderEnded ended)
    {
        const uint16_t mireds = lights::MiredsFromKelvin(kelvin);
        Order order;
        order.send = [mireds](const Device& device, uint8_t ticket) {
            ezb_zcl_color_control_move_to_color_temperature_cmd_t command = {};
            command.cmd_ctrl = Target(device, ticket);
            command.payload.color_temperature_mireds = mireds;
            command.payload.transition_time = kTransition;
            return ezb_zcl_color_control_move_to_color_temperature_cmd_req(&command) == EZB_ERR_NONE;
        };
        // L'ampoule passe en blanc. Le mode propre à Tuya est remis à zéro avec le mode
        // standard : sinon la règle de LightStates la croirait encore en couleur.
        order.effects = {{kColorCluster, kColorTemperatureAttribute, mireds},
                         {kColorCluster, kTuyaModeAttribute, 0},
                         {kColorCluster, kColorModeAttribute, kWhiteMode}};
        order.ended = std::move(ended);
        return Send(id, OrderKind::Color, std::move(order));
    }

    // Cluster Color Control (0x0300) : commande Move to Color (0x07), par x et y.
    // Vérifié sur une P3Z le 18/12/2026 : elle passe du blanc à la couleur avec cette
    // seule commande standard, sans rien de propre à Tuya.
    bool ZigbeeGateway::SetColor(const std::string& id, double x, double y, lights::OrderEnded ended)
    {
        const uint16_t colorX = lights::ColorFromUnit(x);
        const uint16_t colorY = lights::ColorFromUnit(y);
        Order order;
        order.send = [colorX, colorY](const Device& device, uint8_t ticket) {
            ezb_zcl_color_control_move_to_color_cmd_t command = {};
            command.cmd_ctrl = Target(device, ticket);
            command.payload.color_x = colorX;
            command.payload.color_y = colorY;
            command.payload.transition_time = kTransition;
            return ezb_zcl_color_control_move_to_color_cmd_req(&command) == EZB_ERR_NONE;
        };
        order.effects = {{kColorCluster, kColorXAttribute, colorX},
                         {kColorCluster, kColorYAttribute, colorY},
                         {kColorCluster, kColorModeAttribute, kXyMode}};
        order.ended = std::move(ended);
        return Send(id, OrderKind::Color, std::move(order));
    }
} // namespace lumi::zigbee
