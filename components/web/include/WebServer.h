// ============================================================================
// WebServer.h — Le petit serveur web de la carte
// ============================================================================
// Les pages et les adresses que leur programme interroge :
//
//     /                la page de la carte, celle du mot de passe si le navigateur n'a
//                      pas de session, ou la page Wi-Fi si la carte n'a pas de réseau
//     /wifi            la page Wi-Fi, par laquelle on lui donne le réseau de la maison
//     /api/acces       lue : un mot de passe est-il choisi ? écrite : le donner
//     /api/etat      * l'état de la carte
//     /api/ampoules  * les ampoules connues
//     /api/ampoules/ordre * écrite : allumer, éteindre, luminosité, blanc, couleur
//     /api/ampoules/nom * écrite : nommer une ampoule
//     /api/ampoules/retrait * écrite : retirer une ampoule
//     /api/appairage * écrite : ouvrir le réseau Zigbee aux nouvelles ampoules, ou le fermer
//     /api/wifi        lue : l'état du Wi-Fi ; écrite : le réseau à rejoindre
//     /api/wifi/vu     écrite quand la page a affiché la réussite
//     /api/reseaux     les réseaux à portée de la carte
//
// * : refusée (401) sans session.
//
// Le serveur ne sait rien du Wi-Fi ni du Zigbee. Il passe par deux interfaces :
//   - IWebSource, que le programme principal implémente (Wi-Fi, état, mot de passe) ;
//   - ILightService, pour les ampoules.
// C'est une inversion de dépendance, comme en C# : le composant "web" ne dépend ni
// du composant "wifi" ni du composant "zigbee".
// ============================================================================
#pragma once

#include <string>
#include <vector>

#include "ILightService.h"

namespace lumi::web {

    // L'état du Wi-Fi, tel que la page le montre.
    struct WebWifi
    {
        std::string board;          // le nom de la carte (« lumi-2830 »)
        bool accessPoint = false;   // true : la carte a créé son propre réseau
        bool connected = false;     // true : elle est connectée à un réseau
        std::string network;        // le réseau rejoint, ou en cours d'essai
        std::string address;        // son adresse IP sur ce réseau
        // Le résultat de la dernière tentative demandée par la page :
        // "" (aucune), "en cours", "connecte", "mot_de_passe", "introuvable", "echec".
        std::string attempt;
    };

    // Un réseau à portée de la carte.
    struct WebNetwork
    {
        std::string name;
        int signal = 0;         // en dBm : -50 = très bon, -85 = faible
        bool secured = false;   // true : il demande un mot de passe
    };

    // L'état de la carte, pour la page d'accueil.
    struct WebStatus
    {
        std::string board;        // le nom de la carte
        std::string network;      // le réseau rejoint
        std::string address;      // son adresse IP sur ce réseau
        std::string version;      // la version du programme
        int signal = 0;           // la force du signal Wi-Fi, en dBm
        int freeMemoryKb = 0;     // la mémoire libre
        int uptimeSeconds = 0;    // le temps écoulé depuis le démarrage
    };

    // La réponse à un mot de passe.
    enum class WebLogin
    {
        Ok,
        Wrong,     // mauvais mot de passe
        Locked,    // trop d'essais
        Invalid,   // première visite : trop court ou trop long
        Failed,    // la carte n'a pas pu
    };

    // Ce que le serveur demande au reste du programme (≈ une interface C#).
    // ATTENTION : ces méthodes sont appelées par la tâche du serveur, pas par la
    // tâche principale. Elles doivent protéger ce qu'elles partagent.
    class IWebSource
    {
    public:
        virtual ~IWebSource() = default;

        // Remplit l'état du Wi-Fi.
        virtual void Wifi(WebWifi& wifi) = 0;

        // Cherche les réseaux à portée (deux à trois secondes).
        virtual void Networks(std::vector<WebNetwork>& networks) = 0;

        // La page demande de rejoindre ce réseau. Ne doit pas attendre le résultat :
        // la page le suivra en relisant /api/wifi.
        virtual void Connect(const std::string& network, const std::string& password) = 0;

        // La page a affiché « La carte est connectée ».
        virtual void ResultSeen() = 0;

        // L'état de la carte.
        virtual void Status(WebStatus& status) = 0;

        // Le mot de passe de la page. Login rend dans "token" le jeton de la session.
        virtual bool HasPassword() = 0;
        virtual WebLogin Login(const std::string& password, std::string& token) = 0;
        virtual bool IsValidToken(const std::string& token) = 0;

        // La liaison avec Kiwibi, facultative. "configured" : un code de connexion
        // est retenu ; "connected" : la liaison est établie en ce moment ; "lastError" :
        // pourquoi la carte n'a pas pu joindre Kiwibi depuis sa dernière liaison
        // (« wifi_password »…), vide sinon ; "errorCount" : combien de fois.
        virtual void Kiwibi(bool& configured, bool& connected, std::string& lastError, unsigned& errorCount) = 0;

        // Donne à la carte son code de connexion Kiwibi, ou un code vide pour couper
        // la liaison. false : le code est incorrect. Le code contient une clé : il
        // n'est jamais rendu ni écrit dans un log.
        virtual bool ConnectKiwibi(const std::string& code) = 0;
    };

    class WebServer
    {
    public:
        // Lance le serveur sur le port 80. "source" et "lights" doivent vivre aussi
        // longtemps que lui. false : le serveur n'a pas pu démarrer.
        bool Start(IWebSource& source, lights::ILightService& lights);

        // Mode « page d'accueil » (portail captif) : toute adresse inconnue est
        // renvoyée vers la page Wi-Fi. C'est ce qui fait s'ouvrir la page toute
        // seule sur un téléphone qui vient de rejoindre le réseau de la carte.
        void SetCaptive(bool on);

    private:
        // void* : le type exact (httpd_handle_t) reste dans le .cpp, pour que ceux
        // qui incluent cet en-tête n'aient pas à connaître le serveur d'ESP-IDF.
        void* server_ = nullptr;
    };

} // namespace lumi::web
