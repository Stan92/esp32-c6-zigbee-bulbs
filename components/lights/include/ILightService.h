// ============================================================================
// ILightService.h — Ce que le programme sait faire des ampoules
// ============================================================================
// C'est la frontière entre « qui demande » (la page web, Kiwibi) et « qui fait »
// (le Zigbee). Changer de radio ou de protocole ne touche que ce qui est derrière.
//
// Comparaison C# : une interface. Le C++ n'a pas ce mot : on écrit une classe dont
// toutes les méthodes sont « virtual … = 0 » (≈ abstract), sans aucune donnée.
//
// Les méthodes peuvent être appelées depuis n'importe quelle tâche.
//
// Les ordres rendent true quand ils sont PARTIS vers l'ampoule, false si l'ampoule
// est inconnue. true ne prouve pas que l'ampoule a obéi : elle peut être débranchée.
// Qui veut connaître la suite donne une fonction "ended" : elle est appelée une
// seule fois, plus tard, avec ce que l'ordre est devenu (voir OrderEnd).
// ============================================================================
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Light.h"

namespace lumi::lights {

    // Ce qu'un ordre est devenu.
    enum class OrderEnd
    {
        Delivered,     // l'ampoule en a accusé réception
        Unreachable,   // tous les envois ont échoué : on a renoncé
        Replaced,      // un ordre plus récent de la même sorte a pris sa place
        Removed,       // l'ampoule a été retirée entre-temps
    };

    // La fonction à prévenir de la fin d'un ordre. Vide : personne n'attend la suite.
    // ATTENTION : elle est appelée depuis une autre tâche que celle qui a donné l'ordre
    // (≈ un rappel exécuté sur un autre thread). std::function ≈ Action<OrderEnd> en C#.
    using OrderEnded = std::function<void(OrderEnd)>;

    class ILightService
    {
    public:
        // Destructeur virtuel : obligatoire pour une interface en C++, afin qu'un
        // objet détruit à travers elle le soit entièrement.
        virtual ~ILightService() = default;

        // Les ampoules connues.
        virtual std::vector<Light> Lights() = 0;

        // Ouvre le réseau aux nouvelles ampoules pendant "seconds" secondes
        // (254 au plus). 0 : le referme.
        virtual void OpenPairing(int seconds) = 0;

        // Combien de secondes le réseau restera encore ouvert ; 0 : il est fermé. C'est
        // l'état réel, quel que soit celui qui l'a ouvert (la page ou Kiwibi).
        virtual int PairingSecondsLeft() = 0;

        // Donne un nom à l'ampoule (« Salon »), gardé par la carte. Le nom est nettoyé
        // (voir LightName.h) ; vide, il retire le nom. false : ampoule inconnue.
        virtual bool SetName(const std::string& id, const std::string& name) = 0;

        // Retire l'ampoule : la carte l'oublie (nom compris) et lui demande de quitter
        // le réseau. Pour la reprendre, il faudra l'appairer de nouveau.
        // false : ampoule inconnue.
        virtual bool Remove(const std::string& id) = 0;

        virtual bool SetOn(const std::string& id, bool on, OrderEnded ended = nullptr) = 0;

        // De 0 à 100 %.
        virtual bool SetBrightness(const std::string& id, int percent, OrderEnded ended = nullptr) = 0;

        // Blanc chaud ou froid, en kelvins : 2700 = chaud, 6500 = froid.
        virtual bool SetColorTemperature(const std::string& id, int kelvin, OrderEnded ended = nullptr) = 0;

        // Une couleur, par ses coordonnées x et y (de 0 à 1) dans le diagramme CIE
        // 1931 : la façon dont le Zigbee désigne une couleur.
        virtual bool SetColor(const std::string& id, double x, double y, OrderEnded ended = nullptr) = 0;
    };

} // namespace lumi::lights
