// ============================================================================
// ZigbeeGateway.h — Le réseau Zigbee et ses ampoules
// ============================================================================
// La carte est le « coordinateur » : l'appareil, unique, qui crée le réseau Zigbee
// et y accueille les autres. Cette classe :
//   - démarre la pile Zigbee d'Espressif dans sa propre tâche ;
//   - crée le réseau au premier démarrage, et le retrouve aux suivants (il est gardé
//     par la pile dans la partition « zigbee ») ;
//   - note chaque ampoule qui rejoint le réseau ;
//   - traduit les ordres de ILightService en commandes Zigbee ;
//   - demande régulièrement leur état aux ampoules (calendrier : LightStates.h).
//
// La liste des ampoules, avec leurs noms, est gardée en mémoire permanente (NVS) : elle est retrouvée
// après un redémarrage de la carte, sans attendre que les ampoules se réannoncent.
//
// Il ne peut y avoir qu'un seul objet de cette classe : la pile Zigbee est unique.
// ============================================================================
#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "DeviceTable.h"
#include "ILightService.h"
#include "LightStates.h"
#include "OrderRetries.h"

namespace lumi::zigbee {

    // « : public ILightService » ≈ « : ILightService » en C#.
    class ZigbeeGateway : public lights::ILightService
    {
    public:
        // Démarre la pile Zigbee. La mémoire permanente (nvs_flash_init) doit déjà
        // être prête. Le réseau reste fermé aux nouvelles ampoules : c'est OpenPairing
        // (le bouton « Ajouter une ampoule » de la page) qui l'ouvre.
        void Start();

        // --- ILightService. « override » se place après, pas avant. ---
        std::vector<lights::Light> Lights() override;
        void OpenPairing(int seconds) override;
        int PairingSecondsLeft() override;
        bool SetName(const std::string& id, const std::string& name) override;
        bool Remove(const std::string& id) override;
        bool SetOn(const std::string& id, bool on, lights::OrderEnded ended = nullptr) override;
        bool SetBrightness(const std::string& id, int percent, lights::OrderEnded ended = nullptr) override;
        bool SetColorTemperature(const std::string& id, int kelvin, lights::OrderEnded ended = nullptr) override;
        bool SetColor(const std::string& id, double x, double y, lights::OrderEnded ended = nullptr) override;

        // --- Pour la pile Zigbee seulement (appelées dans sa tâche) ---
        void Remember(const Device& device);
        void RunPending();
        // Une ampoule a répondu à une question : les valeurs lues dans tel cluster.
        // "message" : le numéro de la question, recopié dans la réponse.
        struct Reading
        {
            uint16_t attribute;
            int value;
        };
        void Learn(uint16_t shortAddress, uint16_t cluster, const std::vector<Reading>& readings, uint8_t message);
        // Le réseau vient de s'ouvrir pour "seconds" secondes, ou de se fermer (0).
        void OnPairingChanged(int seconds);
        // Une question est partie vers une ampoule, sous ce numéro de message.
        void OnQuestionSent(uint16_t shortAddress, uint16_t cluster, uint8_t message);
        // La pile dit ce qu'est devenu l'envoi d'un ordre, désigné par notre ticket.
        void OnOrderSent(uint8_t ticket, bool departed, uint8_t message);
        // Une ampoule a répondu à un ordre. "status" : 0 si elle l'a exécuté.
        void OnOrderAnswered(uint16_t shortAddress, uint16_t cluster, uint8_t message, uint8_t status);

    private:
        // Dépose un travail que la tâche Zigbee exécutera (dans les 50 ms).
        void Post(std::function<void()> work);

        // Ce qu'un ordre change sur l'ampoule : tel attribut de tel cluster vaudra "value".
        struct Effect
        {
            uint16_t cluster;
            uint16_t attribute;
            int value;
        };

        // Un ordre pour une ampoule.
        struct Order
        {
            // Remet la commande à la pile, avec notre ticket. false : la pile la refuse.
            // std::function<bool(const Device&, uint8_t)> ≈ Func<Device, byte, bool> en C#.
            std::function<bool(const Device&, uint8_t)> send;
            // Dès que l'ampoule a répondu, on tient ces valeurs pour acquises, sans
            // attendre de les relire : la page et Kiwibi montrent tout de suite le nouvel
            // état. La lecture qui suit (1,5 s après) corrige si l'ampoule a fait autrement.
            std::vector<Effect> effects;
            // À prévenir de la fin de l'ordre ; vide : personne n'attend.
            lights::OrderEnded ended;
        };

        // Cherche l'ampoule, puis range l'ordre pour elle : il partira dans les 50 ms,
        // et sera renvoyé s'il n'arrive pas (OrderRetries.h). false : ampoule inconnue.
        bool Send(const std::string& id, OrderKind kind, Order order);

        // Envoie les ordres dont le moment est venu (premier envoi ou nouvel essai),
        // et renonce à ceux qui ont trop attendu.
        void SendDue();

        // L'ordre est fini, arrivé ou abandonné : prévient qui attendait. Sans verrou.
        static void Finish(const OrderRetries<Order>::Outcome& outcome);

        // Interroge l'ampoule dont le moment est venu, s'il y en a une.
        void AskDue();

        std::mutex lock_;      // protège table_, states_, orders_ et pending_ (≈ l'objet d'un « lock » en C#)
        DeviceTable table_;
        LightStates states_;   // l'état lu sur chaque ampoule
        OrderRetries<Order> orders_;   // les ordres à envoyer et leurs nouveaux essais
        std::vector<std::function<void()>> pending_;   // les travaux en attente
        // Le moment où le réseau se refermera ; 0 : fermé. Écrit par la tâche Zigbee, lu par
        // celle de la page : std::atomic évite un verrou pour une seule valeur (≈ Interlocked).
        std::atomic<int64_t> pairingEndMs_{0};
        uint8_t lastTicket_ = 0;       // le numéro donné au dernier envoi d'un ordre (tâche Zigbee seulement)
    };

} // namespace lumi::zigbee
