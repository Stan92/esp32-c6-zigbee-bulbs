// ============================================================================
// WebText.h — Les textes échangés avec les pages web
// ============================================================================
// Écrire du JSON, lire un formulaire, vérifier un réseau saisi. Rien ici ne
// touche à la carte : ces fonctions s'essaient sur PC (host_test/WebTextTest.cpp).
// ============================================================================
#pragma once

#include <cctype>    // isxdigit
#include <cstdlib>   // strtol
#include <string>

namespace lumi::web {

    // Écrit un texte entre guillemets dans du JSON. Les guillemets, les barres
    // obliques inverses et les caractères de commande sont protégés ; le reste
    // (lettres accentuées en UTF-8 comprises) passe tel quel. Un nom de réseau
    // peut contenir n'importe quoi : sans cette précaution, il casserait la réponse.
    inline std::string JsonText(const std::string& text)
    {
        std::string out = "\"";
        for (const char c : text)
        {
            if (c == '"' || c == '\\')
            {
                out += '\\';
                out += c;
            }
            else if (static_cast<unsigned char>(c) < 0x20)
            {
                out += ' ';
            }
            else
            {
                out += c;
            }
        }

        out += '"';
        return out;
    }

    // Remet en clair une valeur de formulaire : « + » vaut une espace, « %XX » un
    // octet écrit en hexadécimal. Un « % » mal suivi est gardé tel quel.
    inline std::string DecodeForm(const char* raw)
    {
        std::string value;
        for (size_t i = 0; raw[i] != '\0'; i++)
        {
            const auto hex = [](char c) { return isxdigit(static_cast<unsigned char>(c)) != 0; };
            if (raw[i] == '+')
            {
                value += ' ';
            }
            else if (raw[i] == '%' && hex(raw[i + 1]) && hex(raw[i + 2]))
            {
                const char code[3] = {raw[i + 1], raw[i + 2], '\0'};
                value += static_cast<char>(strtol(code, nullptr, 16));
                i += 2;
            }
            else
            {
                value += raw[i];
            }
        }

        return value;
    }

    // Un réseau acceptable : un nom de 1 à 32 octets (une lettre accentuée en compte
    // deux), un mot de passe de 8 à 64 caractères, ou aucun pour un réseau ouvert.
    // Ce sont les limites de la norme Wi-Fi.
    inline bool IsValidNetwork(const std::string& name, const std::string& password)
    {
        return !name.empty() && name.size() <= 32 &&
               (password.empty() || (password.size() >= 8 && password.size() <= 64));
    }

} // namespace lumi::web
