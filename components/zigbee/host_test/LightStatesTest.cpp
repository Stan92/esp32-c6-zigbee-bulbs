// Test sur PC de LightStates.h : voir host_test/run.sh.
#include "Check.h"
#include "LightStates.h"

using namespace lumi::zigbee;
using lumi::lights::Link;
using lumi::test::Check;

int main()
{
    const std::string a = "a4c138f0e1b2c3d4";
    const std::string b = "00124b0000000001";

    // --- Le calendrier, avec une ampoule qui repond ---
    {
        LightStates states;
        Check(states.Get(a).link == Link::Unknown && states.Get(a).id == a, "jamais interrogee : lien inconnu");
        Check(states.TakeDue({a}, 1000) == a, "une ampoule neuve est interrogee tout de suite");
        Check(!states.TakeDue({a}, 1400).has_value(), "pas deux questions de suite");
        states.Apply(a, kOnOffCluster, kOnOffAttribute, 1, 1100);
        Check(states.Get(a).link == Link::Reachable && states.Get(a).on, "elle repond : joignable, allumee");
        Check(!states.TakeDue({a}, 1100 + kReadPeriodMs - 1).has_value(), "pas avant 30 secondes");
        Check(states.TakeDue({a}, 1100 + kReadPeriodMs) == a, "interrogee de nouveau apres 30 secondes");
    }

    // --- Apres un ordre : on regarde vite son effet ---
    {
        LightStates states;
        states.TakeDue({a}, 0);
        states.Apply(a, kOnOffCluster, kOnOffAttribute, 0, 100);
        states.ReadSoon(a, 5000);
        Check(!states.TakeDue({a}, 5000 + kReadAfterOrderMs - 1).has_value(), "pas avant 1,5 seconde");
        Check(states.TakeDue({a}, 5000 + kReadAfterOrderMs) == a, "interrogee 1,5 seconde apres l'ordre");
        Check(!states.TakeDue({a}, 5000 + kReadAfterOrderMs + 400).has_value(), "une seule fois pour cet ordre");
        // Une reponse tardive de la question reguliere ne doit pas annuler celle de l'ordre.
        states.Apply(a, kOnOffCluster, kOnOffAttribute, 1, 7000);
        states.ReadSoon(a, 50'000);
        states.TakeDue({a}, 50'100);   // la question reguliere, due depuis longtemps, part ici
        states.ReadSoon(a, 50'200);    // un second ordre juste apres
        states.Apply(a, kOnOffCluster, kOnOffAttribute, 1, 50'300);
        Check(states.TakeDue({a}, 50'200 + kReadAfterOrderMs) == a, "la question d'un ordre survit a une reponse");
    }

    // --- Une ampoule coupee a l'interrupteur ---
    {
        LightStates states;
        states.TakeDue({a}, 0);
        states.Apply(a, kOnOffCluster, kOnOffAttribute, 1, 100);
        const int64_t start = 100 + kReadPeriodMs;
        Check(states.TakeDue({a}, start) == a, "premiere question sans reponse");
        Check(states.Get(a).link == Link::Reachable, "une question perdue ne suffit pas");
        Check(states.TakeDue({a}, start + kReadRetryMs) == a, "seconde question, 5 secondes apres");
        Check(states.Get(a).link == Link::Reachable, "toujours joignable apres deux questions");
        Check(states.TakeDue({a}, start + 2 * kReadRetryMs) == a, "troisieme question");
        Check(states.Get(a).link == Link::Unreachable, "deux questions sans reponse : injoignable");
        Check(states.Get(a).on, "le dernier etat lu est garde");
        Check(!states.TakeDue({a}, start + 3 * kReadRetryMs).has_value(), "injoignable : on revient a 30 secondes");
        Check(states.TakeDue({a}, start + 2 * kReadRetryMs + kReadPeriodMs) == a, "mais on continue de demander");
        // Le courant revient.
        states.Apply(a, kOnOffCluster, kOnOffAttribute, 0, start + 60'000);
        Check(states.Get(a).link == Link::Reachable && !states.Get(a).on, "elle repond de nouveau : joignable");
    }

    // --- Une ampoule qui n'a jamais repondu ---
    {
        LightStates states;
        states.TakeDue({a}, 0);
        states.TakeDue({a}, kReadRetryMs);
        Check(states.Get(a).link == Link::Unknown, "pas encore de verdict");
        states.TakeDue({a}, 2 * kReadRetryMs);
        Check(states.Get(a).link == Link::Unreachable, "jamais de reponse : injoignable");
    }

    // --- Plusieurs ampoules : une a la fois, espacees ---
    {
        LightStates states;
        Check(states.TakeDue({a, b}, 0) == a, "la premiere d'abord");
        Check(!states.TakeDue({a, b}, kReadSpacingMs - 1).has_value(), "300 ms entre deux questions");
        Check(states.TakeDue({a, b}, kReadSpacingMs) == b, "puis la seconde");
        Check(!states.TakeDue({}, 99'999).has_value(), "aucune ampoule : aucune question");
    }

    // --- Ce que l'ampoule repond ---
    {
        LightStates states;
        states.Apply(a, kLevelCluster, kLevelAttribute, 127, 0);
        Check(states.Get(a).brightness == 50, "niveau 127 : 50 %");
        Check(!states.Get(a).colorKnown, "tant que le mode n'est pas arrive, blanc ou couleur est inconnu");
        states.Apply(a, kColorCluster, kColorTemperatureAttribute, 370, 0);
        Check(!states.Get(a).colorKnown, "le blanc seul ne dit pas le mode");
        states.Apply(a, kColorCluster, kColorModeAttribute, 2, 0);
        states.Apply(a, kColorCluster, kColorTemperatureAttribute, 370, 0);
        Check(states.Get(a).colorKnown && !states.Get(a).colored && states.Get(a).kelvin == 2703, "mode 2 : blanc, 370 mireds");
        states.Apply(a, kColorCluster, kColorModeAttribute, 1, 0);
        states.Apply(a, kColorCluster, kColorXAttribute, 45875, 0);
        states.Apply(a, kColorCluster, kColorYAttribute, 19661, 0);
        const auto light = states.Get(a);
        Check(light.colored && light.x > 0.69 && light.x < 0.71 && light.y > 0.29 && light.y < 0.31,
              "mode 1 : couleur, x et y (les valeurs relues sur la P3Z)");
        states.Apply(a, kColorCluster, kHueAttribute, 85, 0);
        states.Apply(a, kColorCluster, kSaturationAttribute, 254, 0);
        Check(states.Get(a).x > 0.69, "en mode x et y, la teinte declaree est ignoree (elle n'est pas a jour)");
        states.Apply(a, kColorCluster, kColorModeAttribute, 0, 0);
        Check(states.Get(a).colored && states.Get(a).y > 0.55, "mode 0 : couleur aussi, prise dans teinte et saturation (vert)");
        states.Apply(a, 0x0000, 0x0005, 9, 0);
        Check(states.Get(a).brightness == 50, "un attribut inconnu ne change rien");
        Check(states.Get(b).link == Link::Unknown, "l'autre ampoule n'est pas touchee");
    }

    // --- La P3Z apres une coupure de courant : elle eclaire en bleu et declare « blanc » ---
    // Les valeurs sont celles relevees sur l'ampoule le 20/12/2026.
    {
        LightStates states;
        states.Apply(a, kColorCluster, kColorModeAttribute, 2, 0);
        states.Apply(a, kColorCluster, kColorXAttribute, 0, 0);
        states.Apply(a, kColorCluster, kColorYAttribute, 0, 0);
        states.Apply(a, kColorCluster, kColorTemperatureAttribute, 154, 0);
        Check(!states.Get(a).colored, "mode blanc, sans autre indice : blanc");
        states.Apply(a, kColorCluster, kHueAttribute, 171, 0);
        states.Apply(a, kColorCluster, kSaturationAttribute, 242, 0);
        Check(!states.Get(a).colored, "une teinte declaree ne suffit pas");
        states.Apply(a, kColorCluster, kTuyaModeAttribute, 1, 0);
        const auto blue = states.Get(a);
        Check(blue.colored, "attribut Tuya a 1 : elle est en couleur, quoi qu'elle declare");
        Check(blue.x > 0.14 && blue.x < 0.17 && blue.y > 0.05 && blue.y < 0.08, "et sa couleur est le bleu de sa teinte");

        // Un ordre « blanc » : l'attribut Tuya repasse a 0.
        states.Apply(a, kColorCluster, kTuyaModeAttribute, 0, 0);
        Check(!states.Get(a).colored, "attribut Tuya a 0, mode blanc : blanc");

        // Un ordre « couleur » par x et y : mode 1, l'attribut Tuya reste a 0.
        states.Apply(a, kColorCluster, kColorModeAttribute, 1, 0);
        states.Apply(a, kColorCluster, kColorXAttribute, 41031, 0);
        states.Apply(a, kColorCluster, kColorYAttribute, 22353, 0);
        const auto red = states.Get(a);
        Check(red.colored && red.x > 0.62 && red.x < 0.63, "mode x et y : couleur, prise dans x et y");
    }

    // --- Une reponse en retard ne remplace pas une reponse plus recente ---
    {
        LightStates states;
        states.Asked(a, kLevelCluster, 10, 0);        // premiere question, numero d'envoi 10
        states.Asked(a, kLevelCluster, 11, 5000);     // seconde question, numero 11
        states.Apply(a, kLevelCluster, kLevelAttribute, 203, 6000, 11);   // la seconde repond d'abord
        Check(states.Get(a).brightness == 80, "la reponse la plus recente est retenue");
        states.Apply(a, kLevelCluster, kLevelAttribute, 152, 7000, 10);   // la premiere arrive apres
        Check(states.Get(a).brightness == 80, "une reponse en retard est ignoree");
        Check(states.Get(a).link == Link::Reachable, "mais elle prouve que l'ampoule est la");

        // Chaque cluster a son propre fil : le retard de l'un ne bloque pas l'autre.
        states.Asked(a, kOnOffCluster, 12, 7000);
        states.Apply(a, kOnOffCluster, kOnOffAttribute, 1, 7100, 12);
        Check(states.Get(a).on, "un autre cluster n'est pas gene");

        // Une reponse porte plusieurs valeurs sous le meme numero : toutes sont prises.
        states.Asked(a, kColorCluster, 13, 8000);
        states.Apply(a, kColorCluster, kColorTemperatureAttribute, 250, 8100, 13);
        states.Apply(a, kColorCluster, kColorModeAttribute, 2, 8100, 13);
        Check(states.Get(a).kelvin == 4000 && states.Get(a).colorKnown, "toutes les valeurs d'une reponse sont prises");

        // Une reponse dont on ne retrouve pas la question est prise comme avant.
        states.Apply(a, kLevelCluster, kLevelAttribute, 127, 9000, 99);
        Check(states.Get(a).brightness == 50, "question inconnue : la valeur est prise");
        states.Apply(a, kLevelCluster, kLevelAttribute, 254, 9500);
        Check(states.Get(a).brightness == 100, "sans numero d'envoi : la valeur est prise");

        // Le numero d'envoi fait le tour : le meme numero designe la question la plus recente.
        states.Asked(a, kLevelCluster, 10, 20'000);
        states.Apply(a, kLevelCluster, kLevelAttribute, 25, 20'100, 10);
        Check(states.Get(a).brightness == 10, "un numero reutilise designe la nouvelle question");

        // Une question trop vieille est oubliee : sa reponse est prise comme inconnue.
        states.Asked(b, kLevelCluster, 20, 0);
        states.Asked(b, kLevelCluster, 21, 1000);
        states.Apply(b, kLevelCluster, kLevelAttribute, 254, 1100, 21);
        states.Asked(b, kLevelCluster, 22, 70'000);   // fait oublier les questions 20 et 21
        states.Apply(b, kLevelCluster, kLevelAttribute, 127, 70'100, 20);
        Check(states.Get(b).brightness == 50, "question oubliee : la valeur est prise");
    }

    // --- Une ampoule retiree ---
    {
        LightStates states;
        states.TakeDue({a}, 0);
        states.Apply(a, kOnOffCluster, kOnOffAttribute, 1, 100);
        states.Forget(a);
        Check(states.Get(a).link == Link::Unknown && !states.Get(a).on, "retiree : son etat est oublie");
        Check(states.TakeDue({a}, 500) == a, "si elle revient, elle est interrogee tout de suite");
    }

    return lumi::test::Finish("LightStatesTest");
}