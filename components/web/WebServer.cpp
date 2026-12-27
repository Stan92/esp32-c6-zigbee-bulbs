// ============================================================================
// WebServer.cpp — Le petit serveur web de la carte
// ============================================================================
// Le serveur d'ESP-IDF (esp_http_server) fonctionne par « adresses » : on lui
// donne un chemin, une méthode (GET pour lire, POST pour écrire) et une fonction ;
// il appelle la fonction quand une requête correspond. C'est l'équivalent, en
// bien plus dépouillé, des « minimal APIs » d'ASP.NET : app.MapGet("/api/wifi", …).
//
// Toutes ces fonctions s'exécutent dans la tâche du serveur.
// ============================================================================
#include "WebServer.h"
#include "LightForm.h"   // vérifier ce que la page envoie pour une ampoule
#include "LightUnits.h"  // d'une couleur d'écran à x et y
#include "WebText.h"     // écrire du JSON, lire un formulaire

#include <atomic>

#include "esp_http_server.h"
#include "esp_log.h"

namespace lumi::web {

    namespace {
        const char* TAG = "web";

        // true : toute adresse inconnue est renvoyée vers la page (voir SetCaptive).
        // Écrit par la tâche principale, lu par celle du serveur : d'où std::atomic.
        std::atomic<bool> captive{false};

        // Les ampoules. Donné une fois, à Start, avant que le serveur ne réponde.
        lights::ILightService* lightService = nullptr;

        // Les pages, rangées dans le firmware par l'éditeur de liens (EMBED_TXTFILES dans
        // CMakeLists.txt). Ces noms marquent le premier octet et celui qui suit le
        // dernier (un zéro final est ajouté : on ne l'envoie pas).
        extern const char kWifiPageStart[] asm("_binary_wifi_html_start");
        extern const char kWifiPageEnd[] asm("_binary_wifi_html_end");
        extern const char kHomePageStart[] asm("_binary_home_html_start");
        extern const char kHomePageEnd[] asm("_binary_home_html_end");
        extern const char kLoginPageStart[] asm("_binary_login_html_start");
        extern const char kLoginPageEnd[] asm("_binary_login_html_end");

        // Le navigateur ne doit rien garder en mémoire : l'état change sans cesse.
        void NoCache(httpd_req_t* request)
        {
            httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        }

        esp_err_t SendJson(httpd_req_t* request, const std::string& json)
        {
            httpd_resp_set_type(request, "application/json");
            NoCache(request);
            return httpd_resp_send(request, json.c_str(), static_cast<ssize_t>(json.size()));
        }

        esp_err_t SendPage(httpd_req_t* request, const char* start, const char* end)
        {
            httpd_resp_set_type(request, "text/html; charset=utf-8");
            NoCache(request);
            return httpd_resp_send(request, start, end - start - 1);
        }

        // Lit le corps d'une requête dans "body" et le termine par un zéro. false : le
        // corps ne tient pas (la réponse d'erreur est alors déjà partie) ou la
        // connexion s'est coupée.
        bool ReadBody(httpd_req_t* request, char* body, size_t size)
        {
            if (request->content_len >= size)
            {
                httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "requete trop longue");
                return false;
            }

            size_t received = 0;
            while (received < request->content_len)
            {
                const int count = httpd_req_recv(request, body + received, request->content_len - received);
                if (count <= 0)
                {
                    return false;
                }

                received += static_cast<size_t>(count);
            }

            body[received] = '\0';
            return true;
        }

        // Cherche "key" dans un corps « clé=valeur&clé=valeur » et rend sa valeur en
        // clair. false si la clé est absente ou la valeur trop longue.
        // "longest" : la place de la valeur telle qu'elle est écrite dans le corps. Un mot de
        // passe de 64 caractères tient en 192 (« %XX » pour chacun).
        bool FormValue(const char* body, const char* key, std::string& value, size_t longest = 200)
        {
            std::string raw(longest, '\0');
            if (httpd_query_key_value(body, key, raw.data(), raw.size()) != ESP_OK)
            {
                return false;
            }

            value = DecodeForm(raw.c_str());
            return true;
        }

        // Chaque fonction retrouve la source dans request->user_ctx : le « contexte »
        // donné à l'enregistrement de l'adresse (≈ un objet injecté).
        IWebSource* Source(httpd_req_t* request)
        {
            return static_cast<IWebSource*>(request->user_ctx);
        }

        // Le navigateur a-t-il une session ? Il joint son jeton à chaque demande, dans un
        // « cookie » nommé session.
        bool HasSession(httpd_req_t* request)
        {
            char token[64] = {};
            size_t size = sizeof(token);
            return httpd_req_get_cookie_val(request, "session", token, &size) == ESP_OK && Source(request)->IsValidToken(token);
        }

        // À appeler au début de chaque fonction protégée (≈ l'attribut [Authorize]).
        // false : la réponse 401 est déjà partie.
        bool Authorize(httpd_req_t* request)
        {
            if (HasSession(request))
            {
                return true;
            }

            httpd_resp_send_err(request, HTTPD_401_UNAUTHORIZED, "mot de passe demande");
            return false;
        }

        // « /wifi » : la page Wi-Fi.
        esp_err_t OnWifiPage(httpd_req_t* request)
        {
            return SendPage(request, kWifiPageStart, kWifiPageEnd);
        }

        // « / » : sans réseau, la page qui sert à en donner un à la carte ; sans session,
        // celle du mot de passe ; sinon la page de la carte.
        esp_err_t OnHomePage(httpd_req_t* request)
        {
            WebWifi wifi;
            Source(request)->Wifi(wifi);
            if (!wifi.connected || wifi.accessPoint)
            {
                return OnWifiPage(request);
            }

            return HasSession(request) ? SendPage(request, kHomePageStart, kHomePageEnd)
                                       : SendPage(request, kLoginPageStart, kLoginPageEnd);
        }

        // La réponse de /api/wifi, lue ou écrite : l'état du Wi-Fi en JSON.
        esp_err_t SendWifi(httpd_req_t* request)
        {
            WebWifi wifi;
            Source(request)->Wifi(wifi);
            return SendJson(request, std::string("{\"carte\":") + JsonText(wifi.board) +
                                         ",\"point_acces\":" + (wifi.accessPoint ? "true" : "false") +
                                         ",\"connecte\":" + (wifi.connected ? "true" : "false") +
                                         ",\"reseau\":" + JsonText(wifi.network) +
                                         ",\"adresse\":" + JsonText(wifi.address) +
                                         ",\"essai\":" + JsonText(wifi.attempt) + "}");
        }

        // « /api/wifi », en lecture.
        esp_err_t OnWifiRead(httpd_req_t* request)
        {
            return SendWifi(request);
        }

        // « /api/reseaux » : les réseaux à portée de la carte. Seulement quand la carte
        // a créé son propre réseau : c'est le seul moment où la page en a besoin.
        esp_err_t OnNetworks(httpd_req_t* request)
        {
            WebWifi wifi;
            Source(request)->Wifi(wifi);
            std::vector<WebNetwork> networks;
            if (wifi.accessPoint)
            {
                Source(request)->Networks(networks);
            }

            std::string json = "{\"reseaux\":[";
            for (size_t i = 0; i < networks.size(); i++)
            {
                json += (i == 0 ? "{\"nom\":" : ",{\"nom\":") + JsonText(networks[i].name) +
                        ",\"signal\":" + std::to_string(networks[i].signal) +
                        ",\"ferme\":" + (networks[i].secured ? "true" : "false") + "}";
            }

            json += "]}";
            return SendJson(request, json);
        }

        // « /api/wifi », en écriture : la page donne le réseau à rejoindre. Rien de ce
        // corps ne va dans un log : il contient un mot de passe.
        esp_err_t OnWifiWrite(httpd_req_t* request)
        {
            char body[512];
            if (!ReadBody(request, body, sizeof(body)))
            {
                return ESP_FAIL;
            }

            // Changer de réseau n'est permis que tant que la carte a son propre réseau,
            // protégé par un mot de passe. Une fois la carte sur le réseau de la maison,
            // cette porte est fermée.
            WebWifi wifi;
            Source(request)->Wifi(wifi);
            if (!wifi.accessPoint)
            {
                return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "seulement depuis le reseau de la carte");
            }

            std::string network;
            std::string password;
            FormValue(body, "motdepasse", password);
            if (!FormValue(body, "nom", network) || !IsValidNetwork(network, password))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "reseau ou mot de passe refuse");
            }

            Source(request)->Connect(network, password);
            return SendWifi(request);
        }

        // « /api/wifi/vu » : la page vient d'afficher « La carte est connectée ».
        esp_err_t OnResultSeen(httpd_req_t* request)
        {
            Source(request)->ResultSeen();
            return SendJson(request, "{}");
        }

        // « /api/etat » : l'état de la carte.
        esp_err_t OnStatusRead(httpd_req_t* request)
        {
            if (!Authorize(request))
            {
                return ESP_OK;
            }

            WebStatus status;
            Source(request)->Status(status);
            return SendJson(request, std::string("{\"carte\":") + JsonText(status.board) +
                                         ",\"reseau\":" + JsonText(status.network) +
                                         ",\"adresse\":" + JsonText(status.address) +
                                         ",\"version\":" + JsonText(status.version) +
                                         ",\"signal\":" + std::to_string(status.signal) +
                                         ",\"memoire\":" + std::to_string(status.freeMemoryKb) +
                                         ",\"duree\":" + std::to_string(status.uptimeSeconds) + "}");
        }

        // « /api/acces », en lecture : un mot de passe a-t-il déjà été choisi ?
        esp_err_t OnAccessRead(httpd_req_t* request)
        {
            return SendJson(request, Source(request)->HasPassword() ? "{\"choisi\":true}" : "{\"choisi\":false}");
        }

        // « /api/acces », en écriture : le mot de passe. Rien de ce corps ne va dans un log.
        esp_err_t OnAccessWrite(httpd_req_t* request)
        {
            char body[256];
            if (!ReadBody(request, body, sizeof(body)))
            {
                return ESP_FAIL;
            }

            std::string password;
            std::string token;
            FormValue(body, "motdepasse", password);
            switch (Source(request)->Login(password, token))
            {
                case WebLogin::Ok:
                    break;
                case WebLogin::Wrong:
                    return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "mauvais mot de passe");
                case WebLogin::Locked:
                    return httpd_resp_send_custom_err(request, "429 Too Many Requests", "trop d'essais");
                case WebLogin::Invalid:
                    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "8 a 64 caracteres");
                case WebLogin::Failed:
                default:
                    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "enregistrement impossible");
            }

            // HttpOnly : le programme d'une page ne peut pas lire le jeton.
            // SameSite=Strict : un autre site ne peut pas le faire envoyer.
            // Le serveur garde un pointeur vers ce texte jusqu'à l'envoi : "cookie" doit
            // donc vivre jusqu'à la fin de la fonction.
            const std::string cookie = "session=" + token + "; Path=/; Max-Age=2592000; HttpOnly; SameSite=Strict";
            httpd_resp_set_hdr(request, "Set-Cookie", cookie.c_str());
            return SendJson(request, "{}");
        }

        // « /api/ampoules » : les ampoules connues et leur état, par exemple
        //   [{"id":"a4c138f0e1b2c3d4","nom":"Salon","lien":"joignable","allumee":true,"luminosite":80,
        //     "mode":"blanc","blanc":2703,"couleur":"ffa757"}, …]
        // "couleur" : la couleur de l'ampoule pour un écran ; en blanc, celle de ce blanc.
        // "lien" : « inconnu » (pas encore interrogée), « joignable » ou « injoignable ».
        // "mode" : « blanc », « couleur », ou « inconnu » tant que l'ampoule ne l'a pas dit
        // (cette réponse arrive à part, parfois bien après les autres).
        // Les autres valeurs sont celles LUES sur l'ampoule la dernière fois qu'elle a
        // répondu ; elles ne veulent rien dire tant que le lien n'a jamais été joignable.
        // Seul le nom est un texte libre : JsonText le protège.
        esp_err_t OnLightsRead(httpd_req_t* request)
        {
            if (!Authorize(request))
            {
                return ESP_OK;
            }

            std::string json = "[";
            for (const lights::Light& light : lightService->Lights())
            {
                const char* link = light.link == lights::Link::Reachable     ? "joignable"
                                   : light.link == lights::Link::Unreachable ? "injoignable"
                                                                             : "inconnu";
                // La couleur de l'ampoule, traduite pour un écran. En blanc, c'est la
                // couleur de ce blanc (orangé s'il est chaud) : la page montre ainsi
                // toujours la vraie couleur de l'ampoule.
                const lights::Xy shown = light.colored ? lights::Xy{light.x, light.y} : lights::XyFromKelvin(light.kelvin);
                const lights::Rgb color = lights::RgbFromXy(shown.x, shown.y);
                json += json.size() == 1 ? "{" : ",{";
                json += "\"id\":\"" + light.id + "\"";
                json += ",\"nom\":" + JsonText(light.name);   // un texte libre : à protéger
                json += std::string(",\"lien\":\"") + link + "\"";
                json += std::string(",\"allumee\":") + (light.on ? "true" : "false");
                json += ",\"luminosite\":" + std::to_string(light.brightness);
                json += std::string(",\"mode\":\"") + (!light.colorKnown ? "inconnu" : light.colored ? "couleur" : "blanc") + "\"";
                json += ",\"blanc\":" + std::to_string(light.kelvin);
                json += ",\"couleur\":\"" + HexColor(color.red, color.green, color.blue) + "\"}";
            }

            return SendJson(request, json + "]");
        }

        // La réponse de « /api/kiwibi », lue ou écrite : {"regle":true,"relie":false}.
        // "regle" : un code est retenu ; "relie" : la liaison est établie. Le code
        // lui-même n'est jamais rendu.
        esp_err_t SendKiwibi(httpd_req_t* request)
        {
            bool configured = false;
            bool connected = false;
            std::string lastError;   // un code fixe du SDK : pas de caractère à échapper
            unsigned errorCount = 0;
            Source(request)->Kiwibi(configured, connected, lastError, errorCount);
            return SendJson(request, std::string("{\"regle\":") + (configured ? "true" : "false") +
                                         ",\"relie\":" + (connected ? "true" : "false") +
                                         ",\"erreur\":\"" + lastError + "\",\"fois\":" + std::to_string(errorCount) + "}");
        }

        esp_err_t OnKiwibiRead(httpd_req_t* request)
        {
            return Authorize(request) ? SendKiwibi(request) : ESP_OK;
        }

        // « /api/kiwibi », en écriture : « code=… », le code de connexion donné par
        // Kiwibi, ou un code vide pour couper la liaison. RIEN de ce corps ne va dans un
        // log : il contient une clé.
        esp_err_t OnKiwibiWrite(httpd_req_t* request)
        {
            if (!Authorize(request))
            {
                return ESP_OK;
            }

            // Le code peut contenir un certificat : plusieurs milliers de caractères. Trop
            // pour la pile de cette tâche : std::string le range dans le tas (≈ new byte[]).
            constexpr size_t kMaxCodeBody = 4400;
            std::string body(kMaxCodeBody, '\0');
            if (!ReadBody(request, body.data(), body.size()))
            {
                return ESP_FAIL;
            }

            std::string code;
            FormValue(body.c_str(), "code", code, body.size());   // absent : code vide, la liaison est coupée
            if (!Source(request)->ConnectKiwibi(code))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "code incorrect");
            }

            return SendKiwibi(request);
        }

        // Les limites de ce que la page peut demander.
        constexpr int kMinPercent = 1;        // 0 n'éteint pas l'ampoule : pour cela, « allume=0 »
        constexpr int kMaxPercent = 100;
        constexpr int kMaxPairingSeconds = 254;   // le plus long que le Zigbee accepte

        // « /api/ampoules/ordre », en écriture : commander une ampoule. Corps :
        //     id=a4c138f0e1b2c3d4            obligatoire
        //     allume=1 ou 0                  allumer, éteindre
        //     luminosite=1 à 100             en pour cent
        //     blanc=1500 à 10000             en kelvins : 2700 chaud, 6500 froid
        //     couleur=ff8800                 rouge, vert, bleu
        // Un ou plusieurs ordres à la fois, exécutés dans cet ordre. Tout est vérifié
        // AVANT d'envoyer quoi que ce soit : une demande refusée ne change rien.
        esp_err_t OnLightOrder(httpd_req_t* request)
        {
            char body[160];
            if (!Authorize(request) || !ReadBody(request, body, sizeof(body)))
            {
                return ESP_OK;
            }

            std::string id;
            if (!FormValue(body, "id", id, 32) || !IsLightId(id))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "ampoule refusee");
            }

            // Chaque ordre est facultatif : "has…" dit s'il est demandé.
            std::string text;
            int on = 0, percent = 0, kelvin = 0, red = 0, green = 0, blue = 0;
            const bool hasOn = FormValue(body, "allume", text, 8);
            bool valid = !hasOn || ReadNumber(text, 0, 1, on);
            const bool hasPercent = FormValue(body, "luminosite", text, 8);
            valid = valid && (!hasPercent || ReadNumber(text, kMinPercent, kMaxPercent, percent));
            const bool hasKelvin = FormValue(body, "blanc", text, 8);
            valid = valid && (!hasKelvin || ReadNumber(text, lights::kMinKelvin, lights::kMaxKelvin, kelvin));
            const bool hasColor = FormValue(body, "couleur", text, 16);
            valid = valid && (!hasColor || ReadHexColor(text, red, green, blue));
            if (!valid || !(hasOn || hasPercent || hasKelvin || hasColor))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "ordre refuse");
            }

            // false : l'ampoule n'est pas (ou plus) connue de la carte.
            bool sent = true;
            if (hasOn)
            {
                sent = sent && lightService->SetOn(id, on == 1);
            }
            if (hasPercent)
            {
                sent = sent && lightService->SetBrightness(id, percent);
            }
            if (hasKelvin)
            {
                sent = sent && lightService->SetColorTemperature(id, kelvin);
            }
            if (hasColor)
            {
                const lights::Xy color = lights::XyFromRgb(red, green, blue);
                sent = sent && lightService->SetColor(id, color.x, color.y);
            }

            return sent ? SendJson(request, "{}") : httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "ampoule inconnue");
        }

        // « /api/ampoules/nom », en écriture : nommer une ampoule. Corps :
        //     id=a4c138f0e1b2c3d4&nom=Salon
        // "nom" absent ou vide : l'ampoule n'a plus de nom. Le nom est nettoyé et
        // raccourci par la carte (LightName.h) : la page relit ensuite ce qui est gardé.
        esp_err_t OnLightName(httpd_req_t* request)
        {
            char body[512];   // un nom de 40 octets peut en prendre 120 une fois écrit « %XX »
            if (!Authorize(request) || !ReadBody(request, body, sizeof(body)))
            {
                return ESP_OK;
            }

            std::string id;
            if (!FormValue(body, "id", id, 32) || !IsLightId(id))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "ampoule refusee");
            }
            std::string name;
            FormValue(body, "nom", name, 400);   // absent : "name" reste vide

            return lightService->SetName(id, name) ? SendJson(request, "{}")
                                                   : httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "ampoule inconnue");
        }

        // « /api/ampoules/retrait », en écriture : retirer une ampoule. Corps :
        //     id=a4c138f0e1b2c3d4
        // La carte l'oublie et lui demande de quitter le réseau ; pour la reprendre, il
        // faudra l'appairer de nouveau. C'est la page qui demande confirmation.
        esp_err_t OnLightRemove(httpd_req_t* request)
        {
            char body[64];
            if (!Authorize(request) || !ReadBody(request, body, sizeof(body)))
            {
                return ESP_OK;
            }

            std::string id;
            if (!FormValue(body, "id", id, 32) || !IsLightId(id))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "ampoule refusee");
            }

            return lightService->Remove(id) ? SendJson(request, "{}")
                                            : httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "ampoule inconnue");
        }

        // « /api/appairage » : combien de secondes le réseau Zigbee reste ouvert aux
        // nouvelles ampoules, par exemple {"reste":142} ; 0 : il est fermé.
        esp_err_t OnPairingRead(httpd_req_t* request)
        {
            return Authorize(request)
                       ? SendJson(request, "{\"reste\":" + std::to_string(lightService->PairingSecondsLeft()) + "}")
                       : ESP_OK;
        }

        // « /api/appairage », en écriture : ouvrir le réseau Zigbee aux nouvelles ampoules
        // pendant « duree » secondes, ou le fermer avec 0.
        esp_err_t OnPairing(httpd_req_t* request)
        {
            char body[32];
            if (!Authorize(request) || !ReadBody(request, body, sizeof(body)))
            {
                return ESP_OK;
            }

            std::string text;
            int seconds = 0;
            if (!FormValue(body, "duree", text, 8) || !ReadNumber(text, 0, kMaxPairingSeconds, seconds))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "duree refusee");
            }

            lightService->OpenPairing(seconds);
            return SendJson(request, "{}");
        }
        // Une adresse que le serveur ne connaît pas. En temps normal : l'erreur 404.
        // Quand la carte a créé son propre réseau, un téléphone qui le rejoint teste
        // l'accès à Internet en demandant une page connue de son fabricant ; grâce au
        // serveur de noms de la carte (CaptiveDns), cette demande arrive ici. On
        // répond « va voir à cette adresse » : le téléphone comprend que le réseau a
        // une page d'accueil, et l'ouvre.
        esp_err_t OnNotFound(httpd_req_t* request, httpd_err_code_t /*erreur*/)
        {
            if (!captive.load())
            {
                return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "page inconnue");
            }

            httpd_resp_set_status(request, "302 Found");
            httpd_resp_set_hdr(request, "Location", "http://192.168.4.1/wifi");
            NoCache(request);
            // Certains téléphones veulent un contenu, même court, pour reconnaître le renvoi.
            return httpd_resp_send(request, "La page de la carte : http://192.168.4.1/wifi", HTTPD_RESP_USE_STRLEN);
        }
    }

    void WebServer::SetCaptive(bool on)
    {
        captive.store(on);
    }

    bool WebServer::Start(IWebSource& source, lights::ILightService& lights)
    {
        if (server_ != nullptr)
        {
            return true;
        }

        lightService = &lights;

        httpd_config_t config = HTTPD_DEFAULT_CONFIG();
        config.stack_size = 8192;          // la recherche de réseaux s'exécute dans cette tâche
        config.max_uri_handlers = 20;      // au moins le nombre d'adresses ci-dessous (8 par défaut)
        config.lru_purge_enable = true;    // connexions toutes prises : la plus ancienne cède sa place

        httpd_handle_t server = nullptr;
        if (httpd_start(&server, &config) != ESP_OK)
        {
            ESP_LOGE(TAG, "Le serveur web n'a pas demarre");
            return false;
        }

        // Une ligne par adresse : le chemin, la méthode, la fonction.
        struct Route
        {
            const char* uri;
            httpd_method_t method;
            esp_err_t (*handler)(httpd_req_t*);
        };
        const Route routes[] = {
            {"/", HTTP_GET, OnHomePage},
            {"/wifi", HTTP_GET, OnWifiPage},
            {"/api/etat", HTTP_GET, OnStatusRead},
            {"/api/acces", HTTP_GET, OnAccessRead},
            {"/api/acces", HTTP_POST, OnAccessWrite},
            {"/api/ampoules", HTTP_GET, OnLightsRead},
            {"/api/ampoules/ordre", HTTP_POST, OnLightOrder},
            {"/api/ampoules/nom", HTTP_POST, OnLightName},
            {"/api/ampoules/retrait", HTTP_POST, OnLightRemove},
            {"/api/appairage", HTTP_GET, OnPairingRead},
            {"/api/appairage", HTTP_POST, OnPairing},
            {"/api/kiwibi", HTTP_GET, OnKiwibiRead},
            {"/api/kiwibi", HTTP_POST, OnKiwibiWrite},
            {"/api/wifi", HTTP_GET, OnWifiRead},
            {"/api/wifi", HTTP_POST, OnWifiWrite},
            {"/api/wifi/vu", HTTP_POST, OnResultSeen},
            {"/api/reseaux", HTTP_GET, OnNetworks},
        };
        for (const Route& route : routes)
        {
            httpd_uri_t address = {};   // tous les champs à zéro, puis ceux qui nous servent
            address.uri = route.uri;
            address.method = route.method;
            address.handler = route.handler;
            address.user_ctx = &source;
            httpd_register_uri_handler(server, &address);
        }

        // Toute autre adresse passe par OnNotFound.
        httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, OnNotFound);

        server_ = server;
        ESP_LOGI(TAG, "Serveur web demarre");
        return true;
    }

} // namespace lumi::web
