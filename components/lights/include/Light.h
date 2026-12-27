// ============================================================================
// Light.h — Une ampoule, vue du reste du programme
// ============================================================================
#pragma once

#include <string>

namespace lumi::lights {

    // Ce que l'on sait du lien avec l'ampoule.
    // « enum class » ≈ un enum C# : ses valeurs s'écrivent Link::Reachable.
    enum class Link
    {
        Unknown,       // pas encore interrogée (la carte vient de démarrer)
        Reachable,     // elle a répondu à la dernière question
        Unreachable,   // elle ne répond plus : sans courant (interrupteur), ou hors de portée
    };

    // struct : comme une classe, mais tout y est public par défaut (≈ un record C#).
    struct Light
    {
        // L'identifiant de l'ampoule : son numéro de fabrication Zigbee (« adresse
        // IEEE »), 16 caractères hexadécimaux, par exemple "a4c138f0e1b2c3d4".
        // Il ne change jamais, même si l'ampoule quitte puis rejoint le réseau.
        std::string id;

        // Le nom donné par l'utilisateur (« Salon »). Vide : elle n'en a pas.
        std::string name;

        Link link = Link::Unknown;

        // L'ampoule a-t-elle répondu au moins une fois depuis le démarrage de la carte ?
        // Une ampoule peut être « injoignable » sans jamais avoir répondu : la carte ne
        // sait alors rien de son état.
        bool answered = false;

        // L'état LU sur l'ampoule la dernière fois qu'elle a répondu. Tant que le lien
        // n'a jamais été Reachable, ces valeurs ne veulent rien dire.
        bool on = false;
        int brightness = 0;     // en pour cent
        // L'ampoule a-t-elle déjà dit si elle est en blanc ou en couleur ? Cette réponse
        // arrive à part de l'allumage et de la luminosité, parfois bien après : tant
        // qu'elle manque, "colored", "kelvin", "x" et "y" ne veulent rien dire.
        bool colorKnown = false;
        bool colored = false;   // true : en couleur (x, y) ; false : en blanc (kelvin)
        int kelvin = 0;
        double x = 0.0;
        double y = 0.0;
    };

} // namespace lumi::lights