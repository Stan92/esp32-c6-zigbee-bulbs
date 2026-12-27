// ============================================================================
// main.cpp — Le programme principal
// ============================================================================
// La carte est une passerelle : elle crée un réseau Zigbee, y accueille des
// ampoules, et permet de les commander depuis une page web protégée par un mot de
// passe.
//
//   Au démarrage, la carte essaie le réseau Wi-Fi qu'elle a retenu.
//     - Elle y arrive : elle sert sa page (http://lumi-xxxx.local/).
//     - Sinon, ou si elle n'en connaît aucun, elle ouvre le « portail » : elle crée
//       son propre réseau Wi-Fi. Un téléphone qui le rejoint voit s'ouvrir la page
//       Wi-Fi, où l'on choisit le réseau de la maison.
//   Le bouton BOOT, tenu trois secondes, fait oublier le réseau Wi-Fi et le mot de
//   passe de la page, puis rouvre le portail. Il ne touche ni au réseau Zigbee ni
//   aux ampoules.
//
// Trois tâches se partagent le travail : la tâche principale (ce fichier) s'occupe
// du Wi-Fi et du bouton ; celle de la pile Zigbee, créée par ZigbeeGateway, parle aux
// ampoules ; celle du serveur web répond aux pages.
//
// La puce n'a qu'une radio pour le Wi-Fi et le Zigbee. Elle sait partager la radio
// entre le Zigbee et une connexion à la box, mais PAS entre le Zigbee et son propre
// réseau Wi-Fi (le portail) : le Zigbee ne démarre donc qu'une fois le portail
// fermé, et rouvrir le portail demande un redémarrage.
// ============================================================================
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "Access.h"
#include "Board.h"
#include "CaptiveDns.h"
#include "HoldButton.h"
#include "ILightService.h"
#include "PortalRules.h"
#include "WebServer.h"
#include "WifiService.h"
#include "KiwibiLink.h"
#include "ZigbeeGateway.h"

#include "esp_app_desc.h"      // la version du programme
#include "hal/modem_lpcon_ll.h"   // remise à zéro des radios (voir ResetRadios)
#include "hal/modem_syscon_ll.h"
#include "soc/pcr_reg.h"
#include "esp_coexist.h"       // le partage de la radio entre Wi-Fi et Zigbee
#include "esp_heap_caps.h"     // la mémoire libre
#include "esp_log.h"
#include "esp_netif_sntp.h"   // l'heure, demandée à Internet
#include "esp_mac.h"           // l'identifiant unique de la puce
#include "esp_random.h"        // le générateur de nombres aléatoires de la puce
#include "esp_system.h"        // esp_restart
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mdns.h"              // le nom de la carte sur le réseau local
#include "nvs.h"
#include "nvs_flash.h"

// Espace de noms anonyme : rien d'ici n'est visible des autres fichiers
// (≈ des membres private d'une classe Program).
namespace {

    using namespace lumi;

    const char* TAG = "principal";

    constexpr const char* kNamespace = "lumi";         // notre « dossier » de mémoire permanente
    constexpr const char* kApPasswordKey = "ap_pass";  // le mot de passe du réseau de la carte
    constexpr size_t kApPasswordLength = 10;

    constexpr int kTickMs = 50;               // la période de la boucle principale
    constexpr int kLightsCheckMs = 1000;      // on regarde si une ampoule est arrivée
    constexpr int kForgetHoldMs = 3000;       // durée d'appui sur BOOT pour oublier
    constexpr int kRetryTimeoutMs = 10000;    // un essai du réseau retenu, portail ouvert

    // Le seul objet qui parle Zigbee. Le reste du programme ne le connaît que par
    // l'interface ILightService (≈ une injection de dépendance faite à la main).
    zigbee::ZigbeeGateway gateway;

    wifi::WifiService wifiLink;
    web::WebServer server;
    web::CaptiveDns dns;
    access::Access pageAccess;
    remote::KiwibiLink kiwibiLink;   // la liaison avec Kiwibi, facultative
    board::HoldButton bootButton(kForgetHoldMs);
    portal::PortalRules rules;

    std::string boardName;      // écrits une fois au démarrage, avant le serveur web
    std::string apPassword;

    std::atomic<bool> portalActive{false};   // la carte a son propre réseau Wi-Fi
    std::atomic<bool> resultSeen{false};     // la page a affiché la réussite
    int64_t lastRetry = 0;                   // dernier essai du réseau, portail fermé
    bool wifiReady = false;                  // le Wi-Fi a démarré
    bool zigbeeStarted = false;              // la pile Zigbee tourne (elle ne s'arrête plus)
    size_t knownLights = 0;                  // le nombre d'ampoules déjà signalées

    // Ce que la tâche principale et celle du serveur web partagent, protégé par un
    // verrou (≈ lock en C#).
    struct Shared
    {
        std::string network;             // le réseau rejoint, ou en cours d'essai
        std::string address;
        std::string attempt;             // voir WebWifi::attempt
        bool hasRequest = false;         // la page a donné un réseau à rejoindre…
        wifi::WifiCredentials request;   // …celui-ci
    };
    Shared shared;
    std::mutex sharedLock;

    int64_t NowMs()
    {
        return esp_timer_get_time() / 1000;
    }

    void Wait(int ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

    // La mémoire permanente « clé → valeur ». Si elle est illisible (première mise
    // sous tension, ou format changé par une nouvelle version d'ESP-IDF), on l'efface.
    void StartStorage()
    {
        esp_err_t result = nvs_flash_init();
        if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND)
        {
            ESP_ERROR_CHECK(nvs_flash_erase());
            result = nvs_flash_init();
        }
        ESP_ERROR_CHECK(result);   // ≈ une exception non rattrapée : la carte redémarre
    }

    // Met à jour ce que la page Wi-Fi lira.
    void Publish(const std::string& attempt, const std::string& network, const std::string& address)
    {
        std::lock_guard<std::mutex> lock(sharedLock);   // rendu à la fin du bloc
        shared.attempt = attempt;
        shared.network = network;
        shared.address = address;
    }

    // -----------------------------------------------------------------------------
    // Ce que le serveur web demande. ATTENTION : exécuté dans la tâche du serveur.
    // -----------------------------------------------------------------------------
    class Source : public web::IWebSource
    {
    public:
        void Wifi(web::WebWifi& wifi) override
        {
            wifi.board = boardName;
            wifi.accessPoint = portalActive.load();
            wifi.connected = wifiLink.IsConnected();
            std::lock_guard<std::mutex> lock(sharedLock);
            wifi.network = shared.network;
            wifi.address = shared.address;
            wifi.attempt = shared.attempt;
        }

        void Networks(std::vector<web::WebNetwork>& networks) override
        {
            std::vector<wifi::WifiNetwork> found;
            wifiLink.Scan(found);
            for (const wifi::WifiNetwork& network : found)
            {
                networks.push_back({network.ssid, network.rssi, network.secured});
            }
        }

        // Dépose la demande ; la tâche principale la traitera au prochain passage.
        void Connect(const std::string& network, const std::string& password) override
        {
            std::lock_guard<std::mutex> lock(sharedLock);
            shared.request = {network, password, password.empty(), false};
            shared.hasRequest = true;
            shared.attempt = "en cours";
            shared.network = network;
            shared.address.clear();
        }

        void ResultSeen() override
        {
            resultSeen.store(true);
        }

        void Status(web::WebStatus& status) override
        {
            status.board = boardName;
            status.address = wifiLink.IpAddress();
            status.version = esp_app_get_description()->version;
            status.signal = wifiLink.Signal();
            status.freeMemoryKb = static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
            status.uptimeSeconds = static_cast<int>(NowMs() / 1000);
            std::lock_guard<std::mutex> lock(sharedLock);
            status.network = shared.network;
        }

        bool HasPassword() override { return pageAccess.HasPassword(); }
        void Kiwibi(bool& configured, bool& connected, std::string& lastError, unsigned& errorCount) override
        {
            kiwibiLink.State(configured, connected);
            if (const auto last = kiwibi::LastConnectionError(); last && !connected)
            {
                lastError = kiwibi::CodeOf(last->error);
                errorCount = last->count;
            }
        }
        bool ConnectKiwibi(const std::string& code) override { return kiwibiLink.SetCode(code); }
        bool IsValidToken(const std::string& token) override { return pageAccess.IsValidToken(token); }

        web::WebLogin Login(const std::string& password, std::string& token) override
        {
            switch (pageAccess.Login(password, token))
            {
                case access::LoginResult::Ok:      return web::WebLogin::Ok;
                case access::LoginResult::Wrong:   return web::WebLogin::Wrong;
                case access::LoginResult::Locked:  return web::WebLogin::Locked;
                case access::LoginResult::Invalid: return web::WebLogin::Invalid;
                default:                           return web::WebLogin::Failed;
            }
        }
    };
    Source source;

    // -----------------------------------------------------------------------------
    // Le nom de la carte et le mot de passe de son réseau
    // -----------------------------------------------------------------------------

    // « lumi- » suivi de la fin de l'identifiant matériel de la puce (son adresse
    // MAC, unique au monde) : deux cartes n'auront pas le même nom.
    std::string MakeBoardName()
    {
        uint8_t mac[6] = {};
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        char name[16];
        snprintf(name, sizeof(name), "lumi-%02x%02x", mac[4], mac[5]);
        return name;
    }

    // Dix caractères tirés au hasard la première fois, puis gardés en mémoire
    // permanente : chaque carte a son propre mot de passe.
    std::string LoadOrCreateApPassword()
    {
        nvs_handle_t handle = 0;
        const bool open = nvs_open(kNamespace, NVS_READWRITE, &handle) == ESP_OK;
        if (!open)
        {
            ESP_LOGW(TAG, "Memoire permanente inaccessible : mot de passe provisoire");
        }

        char saved[16] = {};
        size_t size = sizeof(saved);
        if (open && nvs_get_str(handle, kApPasswordKey, saved, &size) == ESP_OK &&
            std::string(saved).size() == kApPasswordLength)
        {
            nvs_close(handle);
            return saved;
        }

        // Un alphabet sans caractères qui se confondent (pas de l, 1, o, 0, i).
        static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
        std::string password;
        for (size_t i = 0; i < kApPasswordLength; i++)
        {
            password += alphabet[esp_random() % (sizeof(alphabet) - 1)];
        }

        if (open)
        {
            nvs_set_str(handle, kApPasswordKey, password.c_str());
            nvs_commit(handle);
            nvs_close(handle);
        }

        return password;
    }

    // Annonce la carte sur le réseau local sous son nom : « http://lumi-xxxx.local »
    // mène alors à elle, sans connaître son adresse IP. Le mécanisme s'appelle mDNS ;
    // les iPhone, les Mac et Windows 10/11 le comprennent, certains Android non.
    void StartLocalName()
    {
        if (mdns_init() != ESP_OK || mdns_hostname_set(boardName.c_str()) != ESP_OK)
        {
            ESP_LOGW(TAG, "Nom local indisponible");
            return;
        }

        // Dire aussi qu'un serveur web écoute sur le port 80.
        mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
    }

    // Remet à zéro les radios de la puce (Wi-Fi, Bluetooth, 802.15.4 pour le Zigbee).
    //
    // Pourquoi : un redémarrage demandé par la prise USB de la puce (celui que fait
    // l'outil de flash, « rst:0x15 ») relance le programme SANS remettre les radios à
    // zéro. La radio Zigbee de l'exécution précédente reste alors à l'écoute et garde
    // l'antenne : le Wi-Fi ne voit plus aucun réseau (vu sur la carte le 20/12/2026,
    // et rapporté à Espressif : esp-idf, rapport n° 19223). Une mise sous tension ou
    // esp_restart() font cette remise à zéro ; on la fait donc nous-mêmes, dans tous
    // les cas, avec les mêmes appels qu'esp_restart() (esp_system_reset_modules_on_exit).
    void ResetRadios()
    {
        modem_syscon_ll_reset_all(&MODEM_SYSCON);
        modem_lpcon_ll_reset_all(&MODEM_LPCON);
        SET_PERI_REG_MASK(PCR_MODEM_APB_CONF_REG, PCR_MODEM_RST_EN);
        CLEAR_PERI_REG_MASK(PCR_MODEM_APB_CONF_REG, PCR_MODEM_RST_EN);
    }

    // Démarre le Zigbee, une seule fois. JAMAIS pendant que le portail est ouvert :
    // la puce ne sait pas tenir son propre réseau Wi-Fi et un réseau Zigbee à la fois
    // (un téléphone n'arrive alors pas à rejoindre le portail).
    void StartZigbee()
    {
        if (zigbeeStarted)
        {
            return;
        }

        zigbeeStarted = true;
        if (wifiReady)
        {
            // Une seule radio pour deux réseaux : on demande à la puce de la partager
            // entre le Wi-Fi et le Zigbee, juste avant que le Zigbee ne s'en serve.
#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE   // l'appel n'existe que si l'option est activée
            esp_coex_wifi_i154_enable();
#endif
        }
        gateway.Start();
        // Les ampoules déjà connues ne sont pas des arrivées : on part de leur nombre.
        knownLights = gateway.Lights().size();
        ESP_LOGI(TAG, "Zigbee demarre, %u ampoule(s) connue(s)", static_cast<unsigned>(knownLights));
    }

    // -----------------------------------------------------------------------------
    // Le portail : le réseau Wi-Fi que la carte crée pour qu'on la configure
    // -----------------------------------------------------------------------------
    void StartPortal()
    {
        if (portalActive.load())
        {
            return;
        }

        if (!wifiLink.StartAccessPoint(boardName, apPassword))
        {
            ESP_LOGE(TAG, "Le reseau de la carte n'a pas pu etre cree");
            return;
        }

        // Le serveur de noms répond « c'est moi » à tout, et le serveur web renvoie
        // toute adresse inconnue vers la page : c'est ce qui la fait s'ouvrir seule.
        const uint8_t address[4] = {192, 168, 4, 1};
        dns.Start(address);
        server.SetCaptive(true);

        resultSeen.store(false);
        rules.Opened(NowMs());
        portalActive.store(true);

        // Sans écran, la prise USB est le seul endroit où lire ce mot de passe. Il ne
        // protège que ce réseau provisoire ; celui de la maison, lui, n'est jamais écrit.
        ESP_LOGI(TAG, "Portail ouvert. Reseau : %s  Mot de passe : %s  Page : http://%s/", boardName.c_str(),
                 apPassword.c_str(), wifi::WifiService::kAccessPointAddress);
    }

    void StopPortal()
    {
        if (!portalActive.load())
        {
            return;
        }

        server.SetCaptive(false);
        dns.Stop();
        wifiLink.StopAccessPoint();
        portalActive.store(false);
        ESP_LOGI(TAG, "Portail ferme");
    }

    // Ferme le portail parce que la carte a rejoint la box : le Zigbee peut démarrer.
    void ClosePortalAndStartZigbee()
    {
        StopPortal();
        StartZigbee();
    }

    // Met la carte à l'heure, une seule fois : elle n'a pas de pile, son horloge repart
    // de zéro à chaque démarrage. SNTP est le protocole qui demande l'heure à un serveur
    // d'Internet ; il la redemande ensuite de lui-même, toutes les heures.
    //
    // Pourquoi : Kiwibi date chaque ordre, et un ordre trop ancien ne doit pas être
    // exécuté (une lampe ne s'allume pas une heure après). Sans heure, la carte ne peut
    // pas le savoir. Personne n'attend la réponse : tant qu'elle n'est pas arrivée,
    // la carte fonctionne comme avant. L'heure reste en temps universel (UTC), celui
    // des messages de Kiwibi : la carte n'affiche l'heure nulle part.
    void StartClock()
    {
        static bool started = false;   // "static" : gardé d'un appel à l'autre
        if (started)
        {
            return;
        }

        started = true;
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        config.wait_for_sync = false;
        // Appelée par le système quand l'heure arrive. « + » devant la lambda : la
        // transforme en simple pointeur de fonction, ce que le C attend.
        config.sync_cb = +[](struct timeval*) { ESP_LOGI(TAG, "Carte a l'heure"); };
        if (esp_netif_sntp_init(&config) != ESP_OK)
        {
            ESP_LOGW(TAG, "Mise a l'heure impossible : les ordres de Kiwibi ne seront pas dates");
        }
    }

    void OnConnected()
    {
        StartClock();
        ESP_LOGI(TAG, "Page de la carte : http://%s.local/ ou http://%s/", boardName.c_str(), wifiLink.IpAddress().c_str());
    }

    // Le code d'échec que la page comprend.
    const char* FailureCode(wifi::WifiState state)
    {
        switch (state)
        {
            case wifi::WifiState::WrongPassword: return "mot_de_passe";
            case wifi::WifiState::NotFound:      return "introuvable";
            default:                             return "echec";
        }
    }

    // La page a donné un réseau : on tente la connexion (bloquant, vingt secondes au plus).
    void Attempt(const wifi::WifiCredentials& request)
    {
        resultSeen.store(false);
        const wifi::WifiState state = wifiLink.Connect(request);
        if (state == wifi::WifiState::Connected)
        {
            rules.Connected(NowMs());   // avant Publish : la page peut répondre aussitôt
            Publish("connecte", request.ssid, wifiLink.IpAddress());
            OnConnected();
            return;
        }

        Publish(FailureCode(state), request.ssid, "");
    }

    // Prend la demande déposée par la page, s'il y en a une.
    bool TakeRequest(wifi::WifiCredentials& request)
    {
        std::lock_guard<std::mutex> lock(sharedLock);
        if (!shared.hasRequest)
        {
            return false;
        }

        request = shared.request;
        shared.request = {};   // ne pas garder le mot de passe plus longtemps qu'il ne faut
        shared.hasRequest = false;
        return true;
    }

    // Un passage de la boucle quand le portail est ouvert.
    void TickPortal(int64_t now)
    {
        wifi::WifiCredentials request;
        if (TakeRequest(request))
        {
            Attempt(request);
            return;
        }

        if (resultSeen.exchange(false))   // lit et remet à false d'un seul geste
        {
            rules.ResultSeen(now);
        }

        if (rules.ShouldClose(now))
        {
            ClosePortalAndStartZigbee();
            return;
        }

        // Un réseau est retenu mais n'a pas répondu au démarrage (box éteinte, par
        // exemple) : on le réessaie quand aucun téléphone n'est là.
        if (rules.ShouldRetry(now, wifiLink.AccessPointClients(), wifiLink.HasSaved()))
        {
            if (wifiLink.ConnectSaved(kRetryTimeoutMs) == wifi::WifiState::Connected)
            {
                Publish("", wifiLink.Ssid(), wifiLink.IpAddress());
                ClosePortalAndStartZigbee();
                OnConnected();
            }
        }
    }

    // Un passage de la boucle quand la carte est sur le réseau de la maison, ou l'attend.
    void TickHome(int64_t now)
    {
        static bool wasConnected = true;   // "static" : gardé d'un appel à l'autre
        const bool connected = wifiLink.IsConnected();
        if (connected != wasConnected)
        {
            wasConnected = connected;
            Publish("", wifiLink.Ssid(), wifiLink.IpAddress());
            if (connected)
            {
                OnConnected();
            }
            else
            {
                // Le réseau vient de disparaître (box redémarrée…). WifiService insiste un
                // peu de lui-même, puis nous prenons le relais.
                ESP_LOGW(TAG, "Reseau Wi-Fi perdu");
                lastRetry = now;
            }
        }

        // Un essai par minute, sans l'attendre.
        if (!connected && now - lastRetry >= portal::kRetryMs)
        {
            lastRetry = now;
            wifiLink.StartConnectSaved();
        }
    }

    void ForgetNetwork()
    {
        ESP_LOGI(TAG, "Bouton BOOT : reseau Wi-Fi, mot de passe de la page et liaison avec Kiwibi oublies");
        pageAccess.Forget();
        kiwibiLink.SetCode("");   // le code est effacé de la mémoire permanente
        kiwibiLink.Stop();        // Kiwibi voit la carte partir
        {
            std::lock_guard<std::mutex> lock(sharedLock);
            shared = {};   // une demande en attente est abandonnée aussi
        }
        wifiLink.Forget();
        if (zigbeeStarted)
        {
            // Le portail et le Zigbee ne vont pas ensemble, et la pile Zigbee ne
            // s'arrête pas : on redémarre. Sans réseau retenu, la carte ouvrira le
            // portail avant de démarrer le Zigbee.
            ESP_LOGI(TAG, "Redemarrage pour ouvrir le portail");
            Wait(200);   // le temps que ce message parte
            esp_restart();
        }

        StopPortal();      // s'il était déjà ouvert, on repart d'un portail neuf
        StartPortal();
    }

} // namespace

// -----------------------------------------------------------------------------
// Le point d'entrée (≈ static void Main). ESP-IDF est écrit en C et cherche une
// fonction C nommée app_main : d'où extern "C".
// -----------------------------------------------------------------------------
extern "C" void app_main(void)
{
    ResetRadios();   // avant tout usage du Wi-Fi ou du Zigbee
    ESP_LOGI(TAG, "Passerelle Zigbee, version %s", esp_app_get_description()->version);

    // 1. La mémoire permanente, puis le bouton BOOT : une entrée, tenue au niveau
    //    haut par une résistance interne quand le bouton est relâché.
    StartStorage();
    gpio_config_t button = {};
    button.pin_bit_mask = 1ULL << board::kBootButton;
    button.mode = GPIO_MODE_INPUT;
    button.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&button);
    pageAccess.Load();

    // 2. Le Wi-Fi. S'il ne démarre pas, la carte continue : les ampoules restent
    //    sur le réseau Zigbee, seule la page manque.
    boardName = MakeBoardName();
    wifiReady = wifiLink.Init();
    if (!wifiReady)
    {
        ESP_LOGE(TAG, "Le Wi-Fi n'a pas demarre : pas de page");
    }
    else
    {
        kiwibi::WatchConnection();   // avant la connexion : Kiwibi saura pourquoi la carte n'a pas pu le joindre
    }

    // 3. Tout le reste du programme passe par "service", jamais par "gateway".
    lights::ILightService& service = gateway;

    // 4. Le serveur web, puis le réseau retenu s'il y en a un ; sinon le portail.
    //    Le Zigbee démarre dès que la carte est sur la box ; avec le portail, il
    //    attend sa fermeture (voir StartZigbee).
    if (wifiReady)
    {
        apPassword = LoadOrCreateApPassword();   // après le Wi-Fi : la radio nourrit le hasard
        server.Start(source, service);
        // La liaison avec Kiwibi : elle relit son code, et ne se connecte (dans Tick)
        // que si la carte en a un et qu'elle est sur le réseau de la maison.
        kiwibiLink.Start(service, esp_app_get_description()->version);
        StartLocalName();

        wifi::WifiState state = wifi::WifiState::Off;
        if (wifiLink.HasSaved())
        {
            state = wifiLink.ConnectSaved();
        }

        Publish("", wifiLink.Ssid(), wifiLink.IpAddress());
        if (state == wifi::WifiState::Connected)
        {
            OnConnected();
            StartZigbee();
        }
        else
        {
            StartPortal();
        }
    }
    else
    {
        StartZigbee();   // pas de Wi-Fi du tout : rien n'empêche le Zigbee
    }

    // 5. La boucle principale. vTaskDelay rend la main aux autres tâches pendant
    //    l'attente (≈ await Task.Delay).
    int64_t lastLightsCheck = 0;
    while (true)
    {
        const int64_t now = NowMs();
        if (wifiReady)
        {
            if (bootButton.Update(gpio_get_level(board::kBootButton) == 0, now))
            {
                ForgetNetwork();
            }
            else if (portalActive.load())
            {
                TickPortal(now);
            }
            else
            {
                TickHome(now);
            }
            kiwibiLink.Tick(now, wifiLink.IsConnected() && !portalActive.load(), zigbeeStarted);
            if (kiwibiLink.TakeReboot())
            {
                ESP_LOGI(TAG, "Redemarrage demande par Kiwibi");
                Wait(1000);          // le temps que la réponse à l'ordre parte
                kiwibiLink.Stop();   // Kiwibi voit la carte partir
                esp_restart();
            }
        }

        // Une ampoule vient-elle de rejoindre la carte ?
        if (zigbeeStarted && now - lastLightsCheck >= kLightsCheckMs)
        {
            lastLightsCheck = now;
            const std::vector<lights::Light> lights = service.Lights();
            if (lights.size() != knownLights)
            {
                knownLights = lights.size();
                ESP_LOGI(TAG, "%u ampoule(s) connue(s)", static_cast<unsigned>(knownLights));
            }
        }

        vTaskDelay(pdMS_TO_TICKS(kTickMs));
    }
}
