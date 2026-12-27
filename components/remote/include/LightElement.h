// ============================================================================
// LightElement.h — Une ampoule telle que Kiwibi la voit : un « élément »
// ============================================================================
// Calcul pur : aucun matériel, aucun réseau, testé sur PC
// (host_test/LightElementTest.cpp).
//
// Kiwibi range l'état d'une ampoule par code d'ordre, en texte :
//     on          « on » ou « off »
//     brightness  de 1 à 100
//     white       le blanc, en kelvins            } un seul des deux :
//     color       la couleur, « ff8800 »          } celui qui est en vigueur
//
// Règles convenues avec Kiwibi :
//   - "reachable" reste vide tant que la carte ne sait pas ;
//   - une ampoule injoignable garde son dernier état connu ;
//   - on ne dit rien d'une valeur que l'ampoule n'a jamais donnée ;
//   - jamais de luminosité 0 ; une ampoule éteinte garde sa luminosité.
// ============================================================================
#pragma once

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Light.h"
#include "LightText.h"
#include "LightUnits.h"

namespace lumi::remote {

    // Les codes d'ordre que l'écran de Kiwibi reconnaît pour une ampoule. À garder tels quels.
    constexpr const char* kOrderOn = "on";
    constexpr const char* kOrderBrightness = "brightness";
    constexpr const char* kOrderWhite = "white";
    constexpr const char* kOrderColor = "color";
    constexpr const char* kOrderName = "name";
    constexpr const char* kOrderRemove = "remove";

    // Les blancs que les P3Z savent faire (mesuré le 21/12/2026).
    constexpr int kWhiteMinKelvin = 2000;
    constexpr int kWhiteMaxKelvin = 6536;

    // L'état à annoncer pour cette ampoule : des paires (code d'ordre, valeur).
    // std::pair ≈ un tuple à deux valeurs, (string, string) en C#.
    inline std::vector<std::pair<std::string, std::string>> ElementState(const lights::Light& light)
    {
        std::vector<std::pair<std::string, std::string>> state;
        if (!light.answered)
        {
            return state;   // elle n'a jamais répondu : on ne sait rien
        }

        state.emplace_back(kOrderOn, light.on ? "on" : "off");
        if (light.brightness >= 1)
        {
            state.emplace_back(kOrderBrightness, std::to_string(std::min(light.brightness, 100)));
        }

        if (light.colorKnown && light.colored)
        {
            const lights::Rgb rgb = lights::RgbFromXy(light.x, light.y);
            state.emplace_back(kOrderColor, lights::HexColor(rgb.red, rgb.green, rgb.blue));
        }
        else if (light.colorKnown && light.kelvin > 0)
        {
            state.emplace_back(kOrderWhite, std::to_string(light.kelvin));
        }
        return state;
    }

    // Vide : la carte ne sait pas encore (elle vient de démarrer).
    inline std::optional<bool> ElementReachable(const lights::Light& light)
    {
        switch (light.link)
        {
        case lights::Link::Reachable: return true;
        case lights::Link::Unreachable: return false;
        default: return std::nullopt;
        }
    }

    // « on » → true, « off » → false. false rendu par la fonction : ni l'un ni l'autre.
    inline bool ReadSwitch(const std::string& text, bool& on)
    {
        if (text != "on" && text != "off")
        {
            return false;
        }
        on = text == "on";
        return true;
    }

} // namespace lumi::remote
