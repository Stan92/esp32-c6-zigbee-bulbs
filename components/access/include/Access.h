// ============================================================================
// Access.h — Le mot de passe de la page de la carte
// ============================================================================
// La page commande les ampoules de la maison : il faut un mot de passe pour l'ouvrir.
// Il est choisi à la première visite.
//
// La carte ne garde pas le mot de passe mais son « empreinte » : un calcul à sens
// unique, volontairement lent, mêlé à des octets au hasard (le « sel »).
// (≈ Rfc2898DeriveBytes en C# : c'est le même algorithme, PBKDF2.)
//
// Celui qui donne le bon mot de passe reçoit un jeton au hasard, que le navigateur
// joint ensuite à chaque demande (un cookie de session, comme en ASP.NET). Les
// jetons sont oubliés au redémarrage de la carte : il faut alors se reconnecter.
//
// Comme la page n'est pas en HTTPS, le mot de passe circule en clair sur le réseau
// de la maison : ne pas en reprendre un qui sert ailleurs.
// ============================================================================
#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "AccessRules.h"

namespace lumi::access {

    enum class LoginResult
    {
        Ok,
        Wrong,       // mauvais mot de passe
        Locked,      // trop d'échecs : attendre
        Invalid,     // première visite : trop court ou trop long
        Failed,      // la carte n'a pas pu faire le calcul ou l'enregistrer
    };

    class Access
    {
    public:
        // Relit l'empreinte enregistrée. À appeler une fois, après nvs_flash_init().
        void Load();

        bool HasPassword() const;

        // Première visite : adopte ce mot de passe. Ensuite : le vérifie. Si c'est bon,
        // "token" reçoit le jeton à donner au navigateur.
        LoginResult Login(const std::string& password, std::string& token);

        bool IsValidToken(const std::string& token) const;

        // Oublie le mot de passe et ferme toutes les sessions (bouton BOOT).
        void Forget();

    private:
        static constexpr size_t kSaltSize = 16;
        static constexpr size_t kHashSize = 32;
        static constexpr size_t kTokenSize = 16;
        static constexpr size_t kMaxSessions = 8;

        // Ce qui est enregistré : le sel, puis l'empreinte.
        struct Secret
        {
            std::array<uint8_t, kSaltSize> salt{};
            std::array<uint8_t, kHashSize> hash{};
        };

        static bool Derive(const std::string& password, const std::array<uint8_t, kSaltSize>& salt,
                           std::array<uint8_t, kHashSize>& hash);

        mutable std::mutex lock_;
        bool hasSecret_ = false;
        Secret secret_;
        LoginGuard guard_;
        std::vector<std::string> sessions_;   // les jetons en cours, du plus ancien au plus récent
    };

} // namespace lumi::access
