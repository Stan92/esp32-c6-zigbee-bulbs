// ============================================================================
// LightElementTest.cpp — Essais de LightElement.h, sur PC
// ============================================================================
#include "LightElement.h"

#include "Check.h"

using lumi::test::Check;
using namespace lumi::remote;
using lumi::lights::Light;
using lumi::lights::Link;

namespace {
    // La valeur rangée sous ce code, ou « (absent) ».
    std::string Value(const std::vector<std::pair<std::string, std::string>>& state, const std::string& code)
    {
        for (const auto& [key, value] : state)
        {
            if (key == code)
            {
                return value;
            }
        }
        return "(absent)";
    }
}

int main()
{
    // --- Une ampoule qui n'a jamais répondu : on ne dit rien ---
    {
        Light light;
        Check(ElementState(light).empty(), "jamais repondu : aucun etat");
        Check(!ElementReachable(light).has_value(), "lien inconnu : reachable vide");

        light.link = Link::Unreachable;
        Check(ElementState(light).empty(), "injoignable sans avoir repondu : toujours aucun etat");
        Check(ElementReachable(light) == std::optional<bool>(false), "injoignable : reachable faux");
    }

    // --- En blanc ---
    {
        Light light;
        light.link = Link::Reachable;
        light.answered = true;
        light.on = true;
        light.brightness = 80;
        light.colorKnown = true;
        light.kelvin = 2700;
        const auto state = ElementState(light);
        Check(ElementReachable(light) == std::optional<bool>(true), "joignable : reachable vrai");
        Check(Value(state, "on") == "on", "allumee");
        Check(Value(state, "brightness") == "80", "luminosite");
        Check(Value(state, "white") == "2700", "blanc en kelvins");
        Check(Value(state, "color") == "(absent)", "en blanc : pas de couleur");
    }

    // --- En couleur, éteinte : elle garde sa luminosité ---
    {
        Light light;
        light.link = Link::Reachable;
        light.answered = true;
        light.on = false;
        light.brightness = 60;
        light.colorKnown = true;
        light.colored = true;
        light.kelvin = 4000;   // le dernier blanc, que l'ampoule garde en mémoire
        light.x = 0.64;
        light.y = 0.33;        // le rouge d'un écran
        const auto state = ElementState(light);
        Check(Value(state, "on") == "off", "eteinte");
        Check(Value(state, "brightness") == "60", "eteinte : la luminosite reste");
        Check(Value(state, "color") == "ff0000", "couleur en hexadecimal, a pleine intensite");
        Check(Value(state, "white") == "(absent)", "en couleur : pas de blanc");
    }

    // --- Ce que l'ampoule n'a pas encore dit n'est pas annoncé ---
    {
        Light light;
        light.link = Link::Reachable;
        light.answered = true;
        light.on = true;
        const auto state = ElementState(light);
        Check(state.size() == 1 && Value(state, "on") == "on", "ni luminosite 0, ni blanc, ni couleur inconnus");

        light.link = Link::Unreachable;
        light.brightness = 40;
        Check(Value(ElementState(light), "brightness") == "40", "injoignable : le dernier etat connu reste");
    }

    // --- La valeur d'un interrupteur ---
    {
        bool on = false;
        Check(ReadSwitch("on", on) && on, "on");
        Check(ReadSwitch("off", on) && !on, "off");
        Check(!ReadSwitch("ON", on) && !ReadSwitch("", on) && !ReadSwitch("1", on), "tout le reste est refuse");
    }

    return lumi::test::Finish("LightElementTest");
}
