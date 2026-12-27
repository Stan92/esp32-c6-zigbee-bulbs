// ============================================================================
// LightStates.h — L'état des ampoules, et le moment de le leur demander
// ============================================================================
// Calcul pur : aucun matériel, testé sur PC (host_test/LightStatesTest.cpp).
//
// Une ampoule ne dit rien d'elle-même : pour connaître son état, la carte le lui
// DEMANDE (« lecture d'attributs »), et l'ampoule répond. Cette classe tient :
//   - le calendrier : quelle ampoule interroger, et quand ;
//   - le résultat : ce que chaque ampoule a répondu la dernière fois ;
//   - le lien : une ampoule qui ne répond plus est marquée injoignable. C'est ainsi
//     que l'on voit une ampoule coupée à l'interrupteur.
//
// Le calendrier :
//   - chaque ampoule est interrogée toutes les 30 secondes ;
//   - et 1,5 seconde après chaque ordre, pour voir vite son effet ;
//   - sans réponse, on redemande 5 secondes plus tard ; après deux questions restées
//     sans réponse, l'ampoule est injoignable, et l'on revient à 30 secondes ;
//   - deux questions sont séparées d'au moins 300 ms : avec dix ampoules, on ne
//     les interroge pas toutes d'un coup, la radio n'y suffirait pas.
//
// Les réponses en retard. Quand le réseau peine, la réponse à une question peut
// arriver APRÈS celle d'une question plus récente (vu sur la carte le 21/12/2026 :
// l'état affiché revenait quelques secondes à une valeur ancienne). Chaque question
// porte donc un numéro d'envoi, que l'ampoule recopie dans sa réponse : on sait ainsi
// à quelle question répond une réponse, et l'on ignore les valeurs d'une réponse
// plus ancienne que celle déjà retenue pour le même sujet (cluster).
//
// Le temps est donné par l'appelant, en millisecondes : cette classe n'a pas
// d'horloge, ce qui permet de la tester sans attendre.
//
// Blanc ou couleur : une bizarrerie des ampoules Tuya (vue sur la P3Z le 20/12/2026).
// Le Zigbee prévoit un attribut « mode de couleur ». La P3Z le tient à jour quand on
// lui donne un ordre, MAIS après une coupure de courant elle se rallume en couleur
// tout en déclarant « mode blanc », avec x et y à zéro. La vérité est alors ailleurs :
// son attribut propre 0xF000 vaut 1, et la couleur est dans teinte et saturation.
//
//     mode déclaré   attribut Tuya   on croit…                  couleur prise dans
//     0 (teinte)     –               couleur                    teinte et saturation
//     1 (x et y)     –               couleur                    x et y
//     2 (blanc)      1               couleur (elle ment)        teinte et saturation
//     2 (blanc)      0 ou absent     blanc                      –
//
// (Après un ordre « couleur » par x et y, l'attribut Tuya reste à 0 et la teinte
// n'est pas mise à jour : on ne peut donc pas se fier à eux dans ce cas-là.)
//
// Elle n'est pas protégée contre les accès simultanés : ZigbeeGateway le fait.
// ============================================================================
#pragma once

#include <cstdint>
#include <map>         // std::map ≈ SortedDictionary<clé, valeur>
#include <optional>
#include <string>
#include <vector>

#include "Light.h"
#include "LightUnits.h"

namespace lumi::zigbee {

    // Les numéros du Zigbee : un « cluster » est un sujet (allumage, niveau, couleur),
    // un « attribut » une valeur que l'on peut y lire.
    constexpr uint16_t kOnOffCluster = 0x0006;
    constexpr uint16_t kLevelCluster = 0x0008;
    constexpr uint16_t kColorCluster = 0x0300;

    constexpr uint16_t kOnOffAttribute = 0x0000;         // 0 : éteinte ; 1 : allumée
    constexpr uint16_t kLevelAttribute = 0x0000;         // de 0 à 254
    constexpr uint16_t kColorXAttribute = 0x0003;        // x, multiplié par 65536
    constexpr uint16_t kColorYAttribute = 0x0004;
    constexpr uint16_t kColorTemperatureAttribute = 0x0007;   // le blanc, en mireds
    constexpr uint16_t kColorModeAttribute = 0x0008;     // 0 : teinte et saturation ; 1 : x et y ; 2 : blanc
    constexpr uint16_t kHueAttribute = 0x0000;           // la teinte, de 0 à 254
    constexpr uint16_t kSaturationAttribute = 0x0001;    // la saturation, de 0 à 254
    constexpr uint16_t kTuyaModeAttribute = 0xF000;      // propre aux ampoules Tuya : 1 = couleur
    constexpr int kXyMode = 1;
    constexpr int kWhiteMode = 2;
    constexpr int kTuyaColorMode = 1;

    constexpr int64_t kReadPeriodMs = 30'000;
    constexpr int64_t kReadAfterOrderMs = 1'500;
    constexpr int64_t kReadRetryMs = 5'000;
    constexpr int64_t kReadSpacingMs = 300;
    constexpr int kUnansweredLimit = 2;
    // Le numéro d'envoi tient sur un octet : il revient à zéro après 255. Une question
    // plus vieille que cette durée est oubliée, pour ne pas la confondre avec une
    // autre qui porterait le même numéro.
    constexpr int64_t kQuestionMemoryMs = 60'000;

    class LightStates
    {
    public:
        // L'ampoule à interroger maintenant, parmi "ids", ou rien. Une seule à la fois.
        // L'appelant doit alors lui envoyer la question : elle est comptée ici.
        std::optional<std::string> TakeDue(const std::vector<std::string>& ids, int64_t nowMs)
        {
            if (nowMs < nextAskMs_)
            {
                return std::nullopt;
            }
            for (const std::string& id : ids)
            {
                // entries_[id] crée la fiche si elle n'existe pas (≈ GetOrAdd). Une
                // fiche neuve a readMs_ = 0 : l'ampoule est interrogée tout de suite.
                Entry& entry = entries_[id];
                const bool periodic = nowMs >= entry.readMs;
                const bool afterOrder = entry.orderReadMs != 0 && nowMs >= entry.orderReadMs;
                if (!periodic && !afterOrder)
                {
                    continue;
                }

                // Les questions précédentes sont restées sans réponse : injoignable.
                if (entry.unanswered >= kUnansweredLimit)
                {
                    entry.light.link = lights::Link::Unreachable;
                }
                entry.unanswered++;
                if (afterOrder)
                {
                    // Seulement si son moment est venu : interrogée trop tôt après
                    // l'ordre, l'ampoule répondrait encore son ancien état.
                    entry.orderReadMs = 0;
                }
                // Tant qu'on espère une réponse, on redemande vite ; ensuite, au rythme normal.
                const bool hoping = entry.light.link != lights::Link::Unreachable;
                entry.readMs = nowMs + (hoping ? kReadRetryMs : kReadPeriodMs);
                nextAskMs_ = nowMs + kReadSpacingMs;
                return id;
            }
            return std::nullopt;
        }

        // Un ordre vient de partir vers l'ampoule, ou elle vient de (re)joindre le
        // réseau : on l'interrogera sous peu.
        void ReadSoon(const std::string& id, int64_t nowMs)
        {
            entries_[id].orderReadMs = nowMs + kReadAfterOrderMs;
        }

        // Une question vient de partir vers l'ampoule, sur tel cluster, avec tel numéro
        // d'envoi (celui que la pile Zigbee a rendu). On retient son rang : les
        // questions sont numérotées dans l'ordre où elles partent.
        void Asked(const std::string& id, uint16_t cluster, uint8_t sequence, int64_t nowMs)
        {
            // erase_if (C++20) ≈ RemoveAll : on retire les questions trop vieilles, et
            // celle qui porterait déjà ce numéro (il a fait le tour).
            std::erase_if(questions_, [&](const Question& question) {
                return nowMs - question.askedMs > kQuestionMemoryMs || question.sequence == sequence;
            });
            questions_.push_back({sequence, id, cluster, ++lastRank_, nowMs});
        }

        // L'ampoule a répondu : tel attribut de tel cluster vaut "value". Un attribut
        // que nous ne suivons pas est ignoré, mais la réponse prouve que le lien marche.
        // "sequence" : le numéro d'envoi recopié dans la réponse, s'il est connu. Il
        // sert à écarter une réponse en retard (voir en tête de fichier).
        void Apply(const std::string& id, uint16_t cluster, uint16_t attribute, int value, int64_t nowMs,
                   std::optional<uint8_t> sequence = std::nullopt)
        {
            Entry& entry = entries_[id];
            lights::Light& light = entry.light;
            // Même en retard, une réponse prouve que l'ampoule est là.
            light.link = lights::Link::Reachable;
            light.answered = true;
            if (entry.unanswered > 0)
            {
                // La question a reçu sa réponse : la prochaine dans 30 secondes.
                entry.unanswered = 0;
                entry.readMs = nowMs + kReadPeriodMs;
            }

            if (sequence)
            {
                // À quelle question répond-elle ? Si on ne la retrouve pas (oubliée, ou
                // posée par quelqu'un d'autre), on prend la valeur comme avant.
                for (const Question& question : questions_)
                {
                    if (question.sequence != *sequence || question.id != id || question.cluster != cluster)
                    {
                        continue;
                    }
                    // operator[] crée le rang 0 s'il manque : toute question le dépasse.
                    uint32_t& applied = entry.appliedRank[cluster];
                    if (question.rank < applied)
                    {
                        return;   // une réponse plus récente a déjà été retenue
                    }
                    applied = question.rank;   // « = » et non « < » : une réponse porte plusieurs valeurs
                    break;
                }
            }

            if (cluster == kOnOffCluster && attribute == kOnOffAttribute)
            {
                light.on = value != 0;
            }
            else if (cluster == kLevelCluster && attribute == kLevelAttribute)
            {
                light.brightness = lights::PercentFromLevel(value);
            }
            else if (cluster == kColorCluster)
            {
                // On garde les valeurs brutes : le mode et la couleur se déduisent de
                // plusieurs d'entre elles (voir le tableau en tête de fichier).
                switch (attribute)
                {
                case kColorXAttribute: entry.x = value; break;
                case kColorYAttribute: entry.y = value; break;
                case kHueAttribute: entry.hue = value; break;
                case kSaturationAttribute: entry.saturation = value; break;
                case kColorModeAttribute:
                    entry.mode = value;
                    light.colorKnown = true;   // sans le mode, on ne sait pas quoi croire
                    break;
                case kTuyaModeAttribute: entry.tuyaMode = value; break;
                case kColorTemperatureAttribute: light.kelvin = lights::KelvinFromMireds(value); break;
                default: break;
                }
                ApplyColor(entry);
            }
        }

        // L'ampoule est retirée : on oublie son état et son calendrier. Si elle revient
        // un jour, elle repart de zéro.
        void Forget(const std::string& id)
        {
            entries_.erase(id);
            std::erase_if(questions_, [&](const Question& question) { return question.id == id; });
        }

        // Ce que l'on sait de l'ampoule. Jamais interrogée : lien inconnu.
        lights::Light Get(const std::string& id) const
        {
            const auto found = entries_.find(id);
            lights::Light light = found != entries_.end() ? found->second.light : lights::Light{};
            light.id = id;
            return light;
        }

    private:
        struct Entry
        {
            lights::Light light;
            // Ce que l'ampoule a déclaré, tel quel.
            int mode = kWhiteMode;
            int tuyaMode = 0;
            int x = 0;
            int y = 0;
            int hue = 0;
            int saturation = 0;
            int unanswered = 0;         // questions posées depuis la dernière réponse
            int64_t readMs = 0;         // moment de la prochaine question régulière
            int64_t orderReadMs = 0;    // moment de la question qui suit un ordre ; 0 : aucune
            // Par cluster, le rang de la question dont la réponse a été retenue.
            std::map<uint16_t, uint32_t> appliedRank;
        };

        // Une question partie, dont la réponse peut encore arriver.
        struct Question
        {
            uint8_t sequence;    // le numéro d'envoi, recopié par l'ampoule dans sa réponse
            std::string id;      // l'ampoule interrogée
            uint16_t cluster;    // le sujet de la question
            uint32_t rank;       // son rang parmi toutes les questions, dans l'ordre des départs
            int64_t askedMs;     // le moment du départ
        };

        // Déduit « blanc ou couleur » et la couleur de ce que l'ampoule a déclaré.
        static void ApplyColor(Entry& entry)
        {
            lights::Light& light = entry.light;
            const bool lying = entry.mode == kWhiteMode && entry.tuyaMode == kTuyaColorMode;
            light.colored = entry.mode != kWhiteMode || lying;
            if (entry.mode == kXyMode)
            {
                light.x = lights::UnitFromColor(entry.x);
                light.y = lights::UnitFromColor(entry.y);
            }
            else if (light.colored)
            {
                const lights::Xy color = lights::XyFromHueSaturation(entry.hue, entry.saturation);
                light.x = color.x;
                light.y = color.y;
            }
        }

        std::map<std::string, Entry> entries_;
        std::vector<Question> questions_;
        uint32_t lastRank_ = 0;         // le rang de la dernière question partie
        int64_t nextAskMs_ = 0;         // pas de question avant ce moment
    };

} // namespace lumi::zigbee