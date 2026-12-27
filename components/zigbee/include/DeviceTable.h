// ============================================================================
// DeviceTable.h — Les ampoules et leurs adresses sur le réseau Zigbee
// ============================================================================
// Calcul pur : aucun matériel, testé sur PC (host_test/DeviceTableTest.cpp).
//
// Une ampoule a trois adresses :
//   - son numéro de fabrication (« adresse IEEE », 8 octets), qui ne change jamais :
//     c'est notre identifiant ;
//   - son adresse courte (16 bits), donnée par le réseau quand elle le rejoint, et
//     qui PEUT CHANGER si elle le rejoint de nouveau : c'est à elle qu'on écrit ;
//   - le numéro de son « endpoint » : un appareil Zigbee peut contenir plusieurs
//     fonctions, chacune à un numéro (≈ un port sur une adresse IP).
//
// Cette classe n'est pas protégée contre les accès simultanés : c'est à celui qui
// s'en sert de le faire (ZigbeeGateway le fait avec un verrou).
// ============================================================================
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>      // snprintf, sscanf : écrire et lire un texte selon un modèle
#include <optional>
#include <string>
#include <vector>

#include "LightName.h"   // CleanName : le nom est nettoyé avant d'être gardé

namespace lumi::zigbee {

    struct Device
    {
        std::string id;              // l'adresse IEEE, en 16 caractères hexadécimaux
        uint16_t shortAddress = 0;
        uint8_t endpoint = 0;
        std::string name;            // donné par l'utilisateur ; vide : pas de nom

        // Demande au compilateur d'écrire == pour nous, champ par champ.
        bool operator==(const Device&) const = default;
    };

    // L'adresse IEEE en texte. La pile Zigbee range les 8 octets à l'envers (le
    // moins significatif en premier) : on les écrit donc du dernier au premier,
    // pour retrouver l'adresse telle qu'elle est imprimée sur les emballages.
    inline std::string IeeeText(const uint8_t ieee[8])
    {
        static constexpr char kDigits[] = "0123456789abcdef";
        std::string text;
        text.reserve(16);
        for (int i = 7; i >= 0; i--)
        {
            text += kDigits[ieee[i] >> 4];     // les 4 bits de gauche
            text += kDigits[ieee[i] & 0x0F];   // les 4 bits de droite
        }
        return text;
    }

    // L'inverse : du texte aux 8 octets, rangés à l'envers comme la pile les attend.
    // false : le texte n'est pas une adresse (16 chiffres hexadécimaux en minuscules).
    inline bool IeeeFromText(const std::string& text, uint8_t ieee[8])
    {
        if (text.size() != 16)
        {
            return false;
        }
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        uint8_t bytes[8] = {};
        for (int i = 0; i < 8; i++)
        {
            const int high = digit(text[i * 2]);
            const int low = digit(text[i * 2 + 1]);
            if (high < 0 || low < 0)
            {
                return false;
            }
            bytes[7 - i] = static_cast<uint8_t>(high * 16 + low);   // le premier du texte va en dernier
        }
        std::copy(bytes, bytes + 8, ieee);   // rien n'est écrit si le texte est refusé
        return true;
    }

    class DeviceTable
    {
    public:
        // Ajoute l'ampoule, ou met à jour ses adresses si elle est déjà connue. Le nom
        // d'une ampoule connue n'est PAS touché : il ne change que par Rename. Une
        // ampoule qui revient sur le réseau garde ainsi le sien.
        // true : la table a changé.
        bool Put(const Device& device)
        {
            // std::find_if ≈ FirstOrDefault de LINQ ; il rend une position
            // (« itérateur »), égale à end() si rien n'est trouvé.
            const auto found = std::find_if(devices_.begin(), devices_.end(),
                                            [&](const Device& d) { return d.id == device.id; });
            if (found == devices_.end())
            {
                devices_.push_back(device);
                return true;
            }
            if (found->shortAddress == device.shortAddress && found->endpoint == device.endpoint)
            {
                return false;
            }
            found->shortAddress = device.shortAddress;
            found->endpoint = device.endpoint;
            return true;
        }

        // Change le nom de l'ampoule. false : ampoule inconnue.
        bool Rename(const std::string& id, const std::string& name)
        {
            for (Device& device : devices_)
            {
                if (device.id == id)
                {
                    device.name = lights::CleanName(name);
                    return true;
                }
            }
            return false;
        }

        // Retire l'ampoule de la table. false : elle n'y était pas.
        bool Remove(const std::string& id)
        {
            // std::erase_if (C++20) ≈ List.RemoveAll : rend le nombre d'éléments retirés.
            return std::erase_if(devices_, [&](const Device& d) { return d.id == id; }) > 0;
        }

        // std::optional ≈ un type nullable : vide si l'ampoule est inconnue.
        std::optional<Device> Find(const std::string& id) const
        {
            for (const Device& device : devices_)
            {
                if (device.id == id)
                {
                    return device;
                }
            }
            return std::nullopt;
        }

        // Par l'adresse courte : c'est elle que porte une réponse reçue du réseau.
        std::optional<Device> FindByShort(uint16_t shortAddress) const
        {
            for (const Device& device : devices_)
            {
                if (device.shortAddress == shortAddress)
                {
                    return device;
                }
            }
            return std::nullopt;
        }

        const std::vector<Device>& All() const { return devices_; }

        // La table en texte, pour la garder en mémoire permanente : une ampoule par
        // ligne, "identifiant,adresse courte,endpoint,nom", par exemple
        // "a4c138f0e1b2c3d4,50f1,1,Salon". L'adresse courte est en hexadécimal. Le nom
        // vient en dernier parce qu'il peut contenir des virgules ; il ne contient
        // jamais de retour à la ligne (CleanName les retire).
        std::string ToText() const
        {
            std::string text;
            for (const Device& device : devices_)
            {
                char line[40];
                snprintf(line, sizeof(line), "%s,%04x,%u,", device.id.c_str(), device.shortAddress, device.endpoint);
                text += line + device.name + "\n";
            }
            return text;
        }

        // L'inverse de ToText. Une ligne illisible est ignorée, les autres sont gardées :
        // une mémoire abîmée ne doit pas empêcher la carte de démarrer.
        static DeviceTable FromText(const std::string& text)
        {
            DeviceTable table;
            size_t start = 0;
            while (start < text.size())
            {
                size_t end = text.find('\n', start);
                if (end == std::string::npos)   // npos : « pas trouvé » (≈ -1 de IndexOf)
                {
                    end = text.size();
                }
                const std::string line = text.substr(start, end - start);
                start = end + 1;

                char id[17] = {};
                unsigned shortAddress = 0;
                unsigned endpoint = 0;
                int read = 0;   // nombre de caractères lus par sscanf, rempli par %n
                // %16[0-9a-f] : au plus 16 chiffres hexadécimaux. sscanf rend le nombre
                // de valeurs lues : 3 si la ligne est entière (%n ne compte pas).
                if (sscanf(line.c_str(), "%16[0-9a-f],%4x,%3u%n", id, &shortAddress, &endpoint, &read) == 3
                    && std::string(id).size() == 16 && endpoint >= 1 && endpoint <= 240)
                {
                    table.Put({id, static_cast<uint16_t>(shortAddress), static_cast<uint8_t>(endpoint), ""});
                    // Le nom : ce qui suit la virgule. Les lignes écrites avant que
                    // les noms existent n'en ont pas, et restent lisibles.
                    const size_t after = static_cast<size_t>(read);
                    if (after < line.size() && line[after] == ',')
                    {
                        table.Rename(id, line.substr(after + 1));
                    }
                }
            }
            return table;
        }

    private:
        std::vector<Device> devices_;   // ≈ List<Device>
    };

} // namespace lumi::zigbee
