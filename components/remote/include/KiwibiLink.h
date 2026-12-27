// ============================================================================
// KiwibiLink.h — La liaison de la carte avec Kiwibi
// ============================================================================
// Kiwibi est un service qui permet de suivre et de commander la carte de partout.
// C'est FACULTATIF : sans code de connexion, la carte ne contacte aucun serveur.
//
// Les messages chiffrés sont l'affaire du composant « kiwibi ». Ici, on relie ses
// ordres à ce que la carte sait déjà faire, par la même porte que la page web
// (lights::ILightService).
//
// Ce que Kiwibi peut commander : ouvrir le réseau Zigbee aux nouvelles ampoules,
// redémarrer la carte, la délier, et CHAQUE AMPOULE : allumage, luminosité, blanc,
// couleur, nom, retrait. Kiwibi appelle les ampoules des « éléments » : la carte lui
// en donne la liste complète, avec leur état, à chaque changement (LightElement.h).
//
// Un ordre pour une ampoule part sur la radio : la carte répond « en cours », puis
// « fait » quand l'ampoule en a accusé réception, ou « ampoule injoignable » si elle
// renonce (au plus tard 80 secondes après).
//
// Le code de connexion est collé dans la page web, une seule fois. IL CONTIENT UNE
// CLÉ : il est gardé en mémoire permanente, et n'est ni relu ni écrit dans un log.
// ============================================================================
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ILightService.h"
#include "kiwibi/Client.h"

namespace lumi::remote {

    class KiwibiLink
    {
    public:
        // Relit le code retenu et déclare les ordres. "lights" doit vivre aussi
        // longtemps que la liaison. N'envoie rien : c'est Tick qui se connecte.
        void Start(lights::ILightService& lights, const std::string& version);

        // À chaque passage de la boucle principale. "online" : la carte est sur le
        // réseau Wi-Fi de la maison (et non sur son portail). "lightsReady" : le Zigbee
        // a démarré, la liste des ampoules est donc la vraie (avant, elle est vide, et
        // l'annoncer ferait croire à Kiwibi que toutes les ampoules ont été retirées).
        void Tick(int64_t nowMs, bool online, bool lightsReady);

        // Avant un redémarrage voulu : Kiwibi voit la carte partir, au lieu de
        // constater son silence.
        void Stop();

        // --- Pour la page web, appelées par la tâche du serveur ---

        // "configured" : un code est retenu ; "connected" : la liaison est établie.
        void State(bool& configured, bool& connected);

        // Un nouveau code, ou vide pour couper la liaison. false : code incorrect.
        // Sert aussi à l'ordre « unlink » de Kiwibi : la carte se délie elle-même.
        bool SetCode(const std::string& code);

        // Kiwibi a-t-il demandé un redémarrage ? true une seule fois : la boucle
        // principale redémarre alors la carte, après avoir appelé Stop.
        bool TakeReboot() { return rebootAsked_.exchange(false); }

    private:
        void DeclareOrders();
        void DeclareLights();
        void DeclareEnglish();
        void ApplyNewCode(bool online);

        // Un ordre de Kiwibi pour une ampoule. "code" : « on », « brightness »… ;
        // "order" : l'identifiant de l'ordre, pour y répondre plus tard ; "element" :
        // l'identifiant de l'ampoule. Exécutée dans la tâche de la liaison.
        kiwibi::Result OnLightOrder(const std::string& code, const std::string& order, const std::string& element,
                                    const kiwibi::Fields& data);
        // La fonction que le Zigbee appellera à la fin de cet ordre.
        lights::OrderEnded WhenEnded(const std::string& order);
        // Répond aux ordres dont la fin est connue.
        void AnswerEnded();
        // Annonce la liste des ampoules, et signale celles qui viennent de se perdre.
        void WatchLights();
        void PublishLights(const std::vector<lights::Light>& lights);

        lights::ILightService* lights_ = nullptr;
        std::string version_;
        kiwibi::Client client_;

        std::mutex lock_;                      // protège les trois lignes suivantes
        std::optional<std::string> newCode_;   // un code à appliquer dès que le réseau est là
        bool configured_ = false;
        // Les ordres d'ampoule qui viennent de finir (identifiant de l'ordre, issue) :
        // déposés par la tâche Zigbee, relevés par la boucle principale, qui y répond.
        std::vector<std::pair<std::string, lights::OrderEnd>> ended_;

        std::atomic<bool> rebootAsked_{false}; // posé par l'ordre « reboot », relevé par la boucle

        // À la tâche principale seule.
        int64_t tickedAt_ = 0;
        bool stopping_ = false;                // un code vide a été vu au passage précédent
        std::map<std::string, lights::Link> links_;   // le lien de chaque ampoule au passage précédent
    };

} // namespace lumi::remote
