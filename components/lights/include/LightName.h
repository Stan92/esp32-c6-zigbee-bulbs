// ============================================================================
// LightName.h — Le nom donné à une ampoule (« Salon », « Chambre »)
// ============================================================================
// Calcul pur : aucun matériel, testé sur PC (host_test/LightNameTest.cpp).
//
// Le Zigbee ne prévoit pas de nom dans l'ampoule : c'est la carte qui le garde.
// Le nom vient d'un champ de saisie : on le nettoie avant de le garder.
// ============================================================================
#pragma once

#include <cstddef>
#include <string>

namespace lumi::lights {

    // En octets, pas en caractères : en UTF-8, « é » en prend deux. 40 octets
    // laissent une trentaine de lettres accentuées.
    constexpr size_t kMaxNameBytes = 40;

    // Le nom tel qu'il sera gardé :
    //   - sans caractères de commande (retour à la ligne, tabulation…) : le nom est
    //     rangé sur une ligne en mémoire, et montré sur une ligne ;
    //   - sans espaces au début ni à la fin ;
    //   - coupé à 40 octets, jamais au milieu d'un caractère.
    // Un nom vide est permis : l'ampoule n'a alors plus de nom.
    inline std::string CleanName(const std::string& text)
    {
        std::string name;
        for (const char c : text)
        {
            // unsigned char : en C++, un « char » peut être négatif au-delà de 127,
            // ce qui fausserait la comparaison pour les lettres accentuées.
            const unsigned char byte = static_cast<unsigned char>(c);
            if (byte >= 0x20 && byte != 0x7F)
            {
                name += c;
            }
        }

        const size_t first = name.find_first_not_of(' ');
        if (first == std::string::npos)
        {
            return "";   // rien que des espaces
        }
        name = name.substr(first, name.find_last_not_of(' ') - first + 1);

        if (name.size() > kMaxNameBytes)
        {
            // En UTF-8, les octets de SUITE d'un caractère s'écrivent 10xxxxxx. On
            // recule tant que la coupe tombe sur l'un d'eux.
            size_t cut = kMaxNameBytes;
            while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80)
            {
                cut--;
            }
            name.resize(cut);
            name.erase(name.find_last_not_of(' ') + 1);   // la coupe a pu laisser un espace final
        }
        return name;
    }

} // namespace lumi::lights