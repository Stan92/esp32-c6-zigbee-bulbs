// ============================================================================
// KiwibiLink.cpp — La liaison de la carte avec Kiwibi (voir KiwibiLink.h)
// ============================================================================
// Quatre tâches (≈ threads) passent par ici :
//   - la tâche principale : Start, Tick, Stop ; c'est elle qui parle à Kiwibi ;
//   - la tâche de la liaison, qui reçoit les ordres ;
//   - la tâche du serveur web : State, SetCode ;
//   - la tâche Zigbee, qui dit ce qu'un ordre d'ampoule est devenu (WhenEnded).
// Ce qu'elles partagent est protégé par lock_, jamais gardé pendant un envoi.
// ============================================================================
#include "KiwibiLink.h"

#include <utility>   // std::move

#include "LightElement.h"
#include "LightName.h"
#include "LightText.h"
#include "LightUnits.h"
#include "esp_log.h"
#include "nvs.h"

namespace lumi::remote {

    namespace {
        const char* TAG = "kiwibi";

        constexpr int kTickMs = 500;             // un code nouveau est appliqué en une demi-seconde
        constexpr int kPairingSeconds = 180;     // comme le bouton de la page
        constexpr int kRadioLifetime = 90;       // validité, en secondes, d'un ordre qui part sur la radio
        constexpr int kLocalLifetime = 30;       // et d'un ordre que la carte exécute elle-même
        constexpr const char* kNamespace = "lumi";
        constexpr const char* kCodeKey = "kiwibi";

        // Le code retenu, ou un texte vide. JAMAIS écrit dans un log : il contient une clé.
        std::string LoadCode()
        {
            nvs_handle_t handle = 0;
            if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK)
            {
                return "";   // rien n'a encore été gardé dans ce « dossier »
            }

            // Premier appel sans tampon : il rend la taille, zéro final compris.
            std::string code;
            size_t size = 0;
            if (nvs_get_str(handle, kCodeKey, nullptr, &size) == ESP_OK && size > 1)
            {
                code.resize(size);
                nvs_get_str(handle, kCodeKey, code.data(), &size);
                code.resize(size - 1);   // sans le zéro final
            }
            nvs_close(handle);
            return code;
        }

        // Un code vide efface celui qui était gardé.
        void SaveCode(const std::string& code)
        {
            nvs_handle_t handle = 0;
            if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK)
            {
                ESP_LOGW(TAG, "Memoire permanente inaccessible : le code ne sera pas garde");
                return;
            }

            if (code.empty())
            {
                nvs_erase_key(handle, kCodeKey);
            }
            else if (nvs_set_str(handle, kCodeKey, code.c_str()) != ESP_OK)
            {
                ESP_LOGW(TAG, "Code non garde : il faudra le redonner apres un redemarrage");
            }
            nvs_commit(handle);   // sans commit, l'écriture peut rester en attente
            nvs_close(handle);
        }
    }

    void KiwibiLink::Start(lights::ILightService& lights, const std::string& version)
    {
        lights_ = &lights;
        version_ = version;
        DeclareOrders();
        DeclareLights();
        DeclareEnglish();

        std::string code = LoadCode();
        std::lock_guard<std::mutex> lock(lock_);
        if (!code.empty())
        {
            configured_ = true;
            newCode_ = std::move(code);   // Tick l'appliquera quand le réseau sera là
        }
    }

    void KiwibiLink::Stop()
    {
        client_.Stop();
    }

    void KiwibiLink::State(bool& configured, bool& connected)
    {
        std::lock_guard<std::mutex> lock(lock_);
        configured = configured_;
        connected = configured_ && client_.IsConnected();
    }

    bool KiwibiLink::SetCode(const std::string& code)
    {
        // ReadConnection ne contacte personne : elle vérifie seulement la forme du code.
        if (!code.empty() && !kiwibi::ReadConnection(code))
        {
            return false;
        }

        SaveCode(code);
        std::lock_guard<std::mutex> lock(lock_);
        newCode_ = code;
        configured_ = !code.empty();
        return true;
    }

    // Applique un code donné par la page (ou relu au démarrage). Un vrai code attend que
    // la carte soit sur le réseau. Un code vide coupe la liaison, mais un passage plus
    // tard (une demi-seconde) : quand c'est Kiwibi qui délie la carte (ordre « unlink »),
    // la réponse « fait » doit avoir le temps de partir avant la coupure.
    void KiwibiLink::ApplyNewCode(bool online)
    {
        std::string code;
        {
            std::lock_guard<std::mutex> lock(lock_);
            if (!newCode_ || (!online && !newCode_->empty()))
            {
                return;
            }

            if (newCode_->empty() && !stopping_)
            {
                stopping_ = true;   // vu : la coupure se fera au passage suivant
                return;
            }
            stopping_ = false;

            code = std::move(*newCode_);
            newCode_.reset();
        }

        if (code.empty())
        {
            client_.Stop();
            ESP_LOGI(TAG, "Liaison coupee");
        }
        else
        {
            ESP_LOGI(TAG, "%s", client_.Start(code, version_) ? "Liaison demandee" : "Liaison impossible");
        }
    }

    void KiwibiLink::Tick(int64_t nowMs, bool online, bool lightsReady)
    {
        AnswerEnded();   // à chaque passage : la réponse à un ordre n'attend pas

        if (nowMs - tickedAt_ < kTickMs)
        {
            return;
        }

        tickedAt_ = nowMs;
        ApplyNewCode(online);
        if (lightsReady)
        {
            WatchLights();
        }
    }

    // -----------------------------------------------------------------------------
    // Les ordres. ATTENTION : exécutés dans la tâche de la liaison, pas dans la tâche
    // principale. ILightService accepte d'être appelée de n'importe quelle tâche.
    // -----------------------------------------------------------------------------
    void KiwibiLink::DeclareOrders()
    {
        // La carte se décrit elle-même : Kiwibi construit sa page d'après ce contrat.
        // Les noms (modèle, ordres) sont ceux convenus avec Kiwibi.
        client_.Describe("light_gateway", "Passerelle d'ampoules");
        client_.SetCategory(kiwibi::Category::Gateway);   // son icône dans Kiwibi

        // Le même geste que le bouton « Ouvrir le réseau pendant 3 minutes » de la page.
        // Sans paramètre : Kiwibi montre un bouton. Le dernier texte est l'avertissement : Kiwibi
        // le fait confirmer avant l'envoi. En avoir un interdit aussi à cet ordre les boutons des
        // écrans muraux et l'envoi automatique par l'assistant : ne pas le retirer.
        kiwibi::OrderInfo pairing{"Ajouter une ampoule", {}, "Ampoules",
                                  "Le réseau Zigbee reste ouvert 3 minutes : une ampoule voisine pourrait aussi s'y joindre. Éteins et rallume l'ampoule trois fois de suite."};
        pairing.about = "Ouvre le réseau Zigbee de la passerelle pendant 3 minutes, pour y accueillir une ampoule.";
        client_.OnOrder("light_pairing", pairing, [this](const kiwibi::Fields&) {
            lights_->OpenPairing(kPairingSeconds);
            return kiwibi::Done();
        });

        // « reboot » et « unlink » appartiennent au vocabulaire commun de Kiwibi : ils se
        // déclarent sans description.
        //
        // Redémarrer : on note la demande et l'on répond tout de suite ; la boucle
        // principale redémarre un instant plus tard, pour que la réponse ait le temps de partir.
        client_.OnOrder("reboot", [this](const kiwibi::Fields&) {
            rebootAsked_.store(true);
            return kiwibi::Done();
        });

        // Délier : Kiwibi l'envoie quand on y délie la carte, attend la réponse 5 secondes,
        // puis lui retire son accès. La carte efface son code de la mémoire permanente,
        // comme si on l'avait vidé dans la page, et répond « fait ». La liaison est coupée
        // par la boucle principale (ApplyNewCode), APRÈS le départ de cette réponse. Tout
        // le reste continue : Zigbee, ampoules, page. La carte ne contacte plus aucun
        // serveur tant qu'on ne lui redonne pas un code.
        client_.OnOrder("unlink", [this](const kiwibi::Fields&) {
            SetCode("");
            return kiwibi::Done();
        });
    }

    // -----------------------------------------------------------------------------
    // Les ampoules : des « éléments » de la sorte « light ».
    // -----------------------------------------------------------------------------
    void KiwibiLink::DeclareLights()
    {
        // « Ampoules » : le titre de la carte où Kiwibi range les ampoules, une par ligne.
        client_.DescribeElementKind("light", "Ampoule", "Ampoules");

        // Déclare un ordre d'ampoule. Tous arrivent dans OnLightOrder, avec leur code.
        // « auto » dans les paramètres d'une lambda ≈ une méthode générique en C#.
        const auto declare = [this](const char* code, kiwibi::OrderInfo info, int lifetimeSeconds, const char* about) {
            info.lifetimeSeconds = lifetimeSeconds;
            info.about = about;
            client_.OnElementOrder("light", code, std::move(info),
                                   [this, code = std::string(code)](const std::string& order, const std::string& element,
                                                                    const kiwibi::Fields& data) {
                                       return OnLightOrder(code, order, element, data);
                                   });
        };

        // 90 secondes de validité pour ce qui part sur la radio : la carte insiste
        // jusqu'à 80 secondes avant de renoncer (OrderRetries.h).
        declare(kOrderOn, {"Allumée", {kiwibi::Switch("value")}}, kRadioLifetime, "Allume ou éteint l'ampoule.");
        declare(kOrderBrightness, {"Luminosité", {kiwibi::Number("value", 1, 100, "%")}}, kRadioLifetime,
                "Règle la luminosité de l'ampoule, sans l'allumer ni l'éteindre.");
        declare(kOrderWhite, {"Blanc", {kiwibi::Number("value", kWhiteMinKelvin, kWhiteMaxKelvin, "K")}}, kRadioLifetime,
                "Met l'ampoule en blanc : 2000 K est chaud, 6536 K est froid.");
        declare(kOrderColor, {"Couleur", {kiwibi::Color("value")}}, kRadioLifetime,
                "Met l'ampoule en couleur. La luminosité se règle à part.");

        // Le nom et le retrait ne passent pas par la radio : la carte répond tout de suite.
        // Le nom peut dire quelque chose de la maison (« Chambre de Léa ») : confidentiel.
        declare(kOrderName,
                {"Nom", {kiwibi::Text("value", static_cast<int>(lights::kMaxNameBytes)).Optional().Confidential()}},
                kLocalLifetime, "Donne un nom à l'ampoule, gardé par la passerelle. Vide : retire le nom.");
        declare(kOrderRemove, {"Retirer", {}, "", "L'ampoule sera oubliée par la passerelle."}, kLocalLifetime,
                "Retire l'ampoule de la passerelle et lui demande de quitter le réseau Zigbee.");

        // Une ampoule ne répond plus (coupée à l'interrupteur, ou hors de portée).
        // Confidentiel : cela dit quelque chose des habitudes de la maison.
        client_.DescribeEvent({"light_lost", "Ampoule injoignable", false, "", true});
    }

    // -----------------------------------------------------------------------------
    // Les mêmes textes en anglais : Kiwibi montre à chacun ceux de sa langue (SDK 0.8.0).
    // Une clé désigne chaque texte (kiwibi::Key) ; ce qui n'est pas traduit reste en
    // français. Les ordres d'une ampoule s'écrivent « light.on », comme dans Kiwibi.
    // « reboot » et « unlink » sont traduits par Kiwibi lui-même.
    // -----------------------------------------------------------------------------
    void KiwibiLink::DeclareEnglish()
    {
        namespace Key = kiwibi::Key;
        // L'ordre d'ampoule « code », sous son nom dans Kiwibi : « light.on ».
        const auto light = [](const char* code) { return std::string("light.") + code; };
        kiwibi::Texts texts;
        // Un texte à la fois : une liste écrite d'un seul bloc ({…}) construit tous ses textes
        // en même temps sur la pile de la tâche, et la fait déborder.
        const auto add = [&texts](std::string key, std::string text) { texts.emplace_back(std::move(key), std::move(text)); };
        add(Key::Name(), "Light gateway");
        add(Key::Group("Ampoules"), "Bulbs");
        add(Key::Kind("light"), "Bulb");
        add(Key::Order("light_pairing"), "Add a bulb");
        add(Key::Warning("light_pairing"), "The Zigbee network stays open for 3 minutes: a nearby bulb could join it too. Turn the bulb off and on three times in a row.");
        add(Key::OrderAbout("light_pairing"), "Opens the gateway's Zigbee network for 3 minutes, so that a bulb can join it.");
        add(Key::Order(light(kOrderOn)), "On");
        add(Key::Parameter(light(kOrderOn), "value"), "On");
        add(Key::OrderAbout(light(kOrderOn)), "Turns the bulb on or off.");
        add(Key::Order(light(kOrderBrightness)), "Brightness");
        add(Key::Parameter(light(kOrderBrightness), "value"), "Brightness");
        add(Key::OrderAbout(light(kOrderBrightness)), "Sets the bulb's brightness, without turning it on or off.");
        add(Key::Order(light(kOrderWhite)), "White");
        add(Key::Parameter(light(kOrderWhite), "value"), "White");
        add(Key::OrderAbout(light(kOrderWhite)), "Switches the bulb to white: 2000 K is warm, 6536 K is cool.");
        add(Key::Order(light(kOrderColor)), "Color");
        add(Key::Parameter(light(kOrderColor), "value"), "Color");
        add(Key::OrderAbout(light(kOrderColor)), "Switches the bulb to color. Brightness is set separately.");
        add(Key::Order(light(kOrderName)), "Name");
        add(Key::Parameter(light(kOrderName), "value"), "Name");
        add(Key::OrderAbout(light(kOrderName)), "Gives the bulb a name, kept by the gateway. Empty: removes the name.");
        add(Key::Order(light(kOrderRemove)), "Remove");
        add(Key::Warning(light(kOrderRemove)), "The bulb will be forgotten by the gateway.");
        add(Key::OrderAbout(light(kOrderRemove)), "Removes the bulb from the gateway and asks it to leave the Zigbee network.");
        add(Key::Signal("light_lost"), "Bulb unreachable");
        client_.Translate("en", std::move(texts));
    }

    // ATTENTION : exécutée dans la tâche de la liaison. Elle ne fait que ranger l'ordre
    // chez ILightService et rend la main : la suite vient par WhenEnded.
    kiwibi::Result KiwibiLink::OnLightOrder(const std::string& code, const std::string& order,
                                            const std::string& element, const kiwibi::Fields& data)
    {
        // « remove » n'a pas de valeur ; pour les autres, une valeur absente se lit comme
        // un texte vide (permis pour « name » seulement : retirer le nom).
        const auto found = data.find("value");
        const std::string value = found != data.end() ? found->second : "";

        const kiwibi::Result unknown = kiwibi::Refused("ampoule inconnue");
        const kiwibi::Result wrong = kiwibi::Refused("valeur incorrecte");

        // Le nom et le retrait : faits sur-le-champ, la liste est annoncée avant la réponse.
        if (code == kOrderName || code == kOrderRemove)
        {
            if (!(code == kOrderName ? lights_->SetName(element, value) : lights_->Remove(element)))
            {
                return unknown;
            }
            PublishLights(lights_->Lights());
            return kiwibi::Done();
        }

        // Les quatre ordres qui partent sur la radio. "sent" : l'ampoule est connue.
        bool sent = false;
        if (code == kOrderOn)
        {
            bool on = false;
            if (!ReadSwitch(value, on))
            {
                return wrong;
            }
            sent = lights_->SetOn(element, on, WhenEnded(order));
        }
        else if (code == kOrderBrightness)
        {
            int percent = 0;
            if (!lights::ReadNumber(value, 1, 100, percent))
            {
                return wrong;
            }
            sent = lights_->SetBrightness(element, percent, WhenEnded(order));
        }
        else if (code == kOrderWhite)
        {
            int kelvin = 0;
            if (!lights::ReadNumber(value, kWhiteMinKelvin, kWhiteMaxKelvin, kelvin))
            {
                return wrong;
            }
            sent = lights_->SetColorTemperature(element, kelvin, WhenEnded(order));
        }
        else if (code == kOrderColor)
        {
            int red = 0, green = 0, blue = 0;
            if (!lights::ReadHexColor(value, red, green, blue))
            {
                return wrong;
            }
            const lights::Xy color = lights::XyFromRgb(red, green, blue);
            sent = lights_->SetColor(element, color.x, color.y, WhenEnded(order));
        }
        else
        {
            return kiwibi::Refused("ordre inconnu");
        }

        // Later : « en cours ». Kiwibi montre l'ordre « Envoyé » jusqu'à notre réponse.
        return sent ? kiwibi::Later() : unknown;
    }

    // La fonction rendue sera appelée par une AUTRE tâche (celle du Zigbee, le plus
    // souvent), une seule fois. Elle ne fait que noter l'issue : c'est la boucle
    // principale qui répond à Kiwibi (AnswerEnded), pour ne jamais faire attendre la radio.
    // [this, order] : la lambda emporte une copie de l'identifiant de l'ordre.
    lights::OrderEnded KiwibiLink::WhenEnded(const std::string& order)
    {
        return [this, order](lights::OrderEnd end) {
            std::lock_guard<std::mutex> lock(lock_);
            ended_.emplace_back(order, end);
        };
    }

    void KiwibiLink::AnswerEnded()
    {
        std::vector<std::pair<std::string, lights::OrderEnd>> ended;
        {
            std::lock_guard<std::mutex> lock(lock_);
            ended.swap(ended_);   // on vide la liste sous verrou, on répond sans verrou
        }
        if (ended.empty())
        {
            return;
        }

        // D'abord la liste des ampoules : Kiwibi montre ainsi le nouvel état au moment
        // où il reçoit « fait ».
        PublishLights(lights_->Lights());

        for (const auto& [order, end] : ended)
        {
            switch (end)
            {
            case lights::OrderEnd::Delivered: client_.Reply(order, kiwibi::Done()); break;
            case lights::OrderEnd::Unreachable: client_.Reply(order, kiwibi::Refused("ampoule injoignable")); break;
            case lights::OrderEnd::Replaced: client_.Reply(order, kiwibi::Refused("remplacé par un ordre plus récent")); break;
            case lights::OrderEnd::Removed: client_.Reply(order, kiwibi::Refused("ampoule retirée")); break;
            }
        }
    }

    // Deux fois par seconde. Le composant « kiwibi » n'envoie la liste que si elle a
    // changé, et une fois par seconde au plus : on peut donc la lui donner sans compter.
    void KiwibiLink::WatchLights()
    {
        const std::vector<lights::Light> lights = lights_->Lights();
        PublishLights(lights);

        // L'événement « injoignable » : une fois, quand une ampoule qui répondait ne
        // répond plus. Son retour ne donne pas d'événement : il se lit dans la liste.
        std::map<std::string, lights::Link> links;
        for (const lights::Light& light : lights)
        {
            links[light.id] = light.link;
            const auto before = links_.find(light.id);
            if (light.link == lights::Link::Unreachable && before != links_.end() &&
                before->second == lights::Link::Reachable)
            {
                client_.Report("light_lost", {{"element", light.id}});
            }
        }
        links_ = std::move(links);   // les ampoules retirées disparaissent avec l'ancienne liste
    }

    void KiwibiLink::PublishLights(const std::vector<lights::Light>& lights)
    {
        std::vector<kiwibi::Element> elements;
        for (const lights::Light& light : lights)
        {
            kiwibi::Element element;
            element.id = light.id;
            element.kind = "light";
            element.name = light.name;
            element.reachable = ElementReachable(light);
            for (auto& [code, value] : ElementState(light))
            {
                element.state[code] = std::move(value);
            }
            // element.orders reste vide : nos ampoules comprennent tous les ordres de la sorte.
            elements.push_back(std::move(element));
        }
        client_.SetElements(elements);   // refusée : le composant l'écrit dans le journal
    }

} // namespace lumi::remote
