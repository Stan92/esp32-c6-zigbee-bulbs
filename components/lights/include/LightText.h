// ============================================================================
// LightText.h — Lire et écrire les valeurs d'une ampoule sous forme de texte
// ============================================================================
// La page web comme Kiwibi envoient du texte : « 80 », « ff8800 »,
// « a4c138f0e1b2c3d4 ». Ces fonctions le vérifient et le traduisent, dans les deux
// sens. Calcul pur : aucun matériel, testé sur PC (components/web/host_test/LightFormTest.cpp).
//
// Tout ce qui vient de l'extérieur est suspect : chaque fonction refuse ce qui
// n'a pas exactement la forme attendue (≈ la validation d'un modèle en ASP.NET).
// ============================================================================
#pragma once

#include <string>

namespace lumi::lights {

    // La valeur d'un chiffre hexadécimal, ou -1 si ce n'en est pas un.
    inline int HexDigit(char c)
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    // L'identifiant d'une ampoule : exactement 16 chiffres hexadécimaux en minuscules,
    // comme les écrit la carte. Il peut alors être recopié tel quel dans du JSON.
    inline bool IsLightId(const std::string& text)
    {
        if (text.size() != 16)
        {
            return false;
        }
        for (const char c : text)
        {
            const bool digit = c >= '0' && c <= '9';
            const bool letter = c >= 'a' && c <= 'f';
            if (!digit && !letter)
            {
                return false;
            }
        }
        return true;
    }

    // Lit un nombre entier sans signe, de 1 à 6 chiffres, compris entre "lowest" et
    // "highest". false : ce n'est pas un tel nombre ; "value" n'est alors pas touché.
    // (Écrit à la main plutôt qu'avec strtol : pas d'espaces, pas de signe, pas de
    // « 12abc » accepté à moitié.)
    inline bool ReadNumber(const std::string& text, int lowest, int highest, int& value)
    {
        if (text.empty() || text.size() > 6)
        {
            return false;
        }
        int number = 0;
        for (const char c : text)
        {
            if (c < '0' || c > '9')
            {
                return false;
            }
            number = number * 10 + (c - '0');
        }
        if (number < lowest || number > highest)
        {
            return false;
        }
        value = number;
        return true;
    }

    // Lit une couleur d'écran « ff8800 » (ou « #ff8800 ») : rouge, vert, bleu, deux
    // chiffres hexadécimaux chacun. false : ce n'est pas une couleur.
    inline bool ReadHexColor(const std::string& text, int& red, int& green, int& blue)
    {
        const size_t start = !text.empty() && text[0] == '#' ? 1 : 0;
        if (text.size() - start != 6)
        {
            return false;
        }
        int parts[3] = {};
        for (int i = 0; i < 3; i++)
        {
            const int high = HexDigit(text[start + i * 2]);
            const int low = HexDigit(text[start + i * 2 + 1]);
            if (high < 0 || low < 0)
            {
                return false;
            }
            parts[i] = high * 16 + low;
        }
        red = parts[0];
        green = parts[1];
        blue = parts[2];
        return true;
    }

    // L'inverse : une couleur d'écran en texte, « ff8800 », pour la donner à la page.
    inline std::string HexColor(int red, int green, int blue)
    {
        static constexpr char kDigits[] = "0123456789abcdef";
        std::string text;
        for (const int part : {red, green, blue})
        {
            const int bounded = part < 0 ? 0 : part > 255 ? 255 : part;
            text += kDigits[bounded >> 4];
            text += kDigits[bounded & 0x0F];
        }
        return text;
    }

} // namespace lumi::lights