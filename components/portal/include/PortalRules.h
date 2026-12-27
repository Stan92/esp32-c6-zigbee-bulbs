// ============================================================================
// PortalRules.h — Quand fermer le réseau de la carte, quand réessayer la box
// ============================================================================
// Le « portail » est le réseau Wi-Fi que la carte crée pour qu'on la configure.
// Cette classe ne fait que décider, à partir de l'heure qu'on lui donne ; c'est le
// programme principal qui agit. Elle ne touche à aucun matériel et s'essaie donc
// sur PC (host_test/PortalRulesTest.cpp), sans attendre de vraies minutes.
//
// Comparaison C# : c'est la raison pour laquelle on injecte un TimeProvider plutôt
// que d'appeler DateTime.Now.
//
// Tous les instants sont en millisecondes depuis le démarrage.
// ============================================================================
#pragma once

#include <algorithm>
#include <cstdint>

namespace lumi::portal {

    // Après une connexion réussie, le portail reste ouvert au plus ce temps-là : la page
    // doit pouvoir lire le résultat avant que le réseau disparaisse.
    inline constexpr int64_t kCloseMs = 30 * 1000;

    // Dès que la page a affiché la réussite, il ne reste plus que ce délai.
    inline constexpr int64_t kCloseSeenMs = 4 * 1000;

    // Un réseau est retenu mais ne répond pas (box éteinte) : le temps entre deux essais.
    inline constexpr int64_t kRetryMs = 60 * 1000;

    class PortalRules
    {
    public:
        // Le portail vient d'ouvrir.
        void Opened(int64_t now)
        {
            connected_ = false;
            lastTry_ = now;
        }

        // La carte vient de rejoindre le réseau donné par la page.
        void Connected(int64_t now)
        {
            connected_ = true;
            closeAt_ = now + kCloseMs;
        }

        // La page a affiché la réussite. Le délai ne fait que raccourcir : la page peut
        // le dire plusieurs fois sans repousser la fermeture.
        void ResultSeen(int64_t now)
        {
            closeAt_ = std::min(closeAt_, now + kCloseSeenMs);
        }

        // Faut-il fermer le portail maintenant ?
        bool ShouldClose(int64_t now) const
        {
            return connected_ && now >= closeAt_;
        }

        // Faut-il réessayer le réseau retenu ? Un essai perturbe le réseau de la carte,
        // qui n'a qu'une radio : jamais quand un téléphone y est connecté. Le délai
        // repart de zéro au départ du téléphone.
        //   clients : le nombre d'appareils sur le réseau de la carte
        bool ShouldRetry(int64_t now, int clients, bool hasSavedNetwork)
        {
            if (clients > 0)
            {
                lastTry_ = now;
                return false;
            }

            if (connected_ || !hasSavedNetwork || now - lastTry_ < kRetryMs)
            {
                return false;
            }

            lastTry_ = now;
            return true;
        }

    private:
        bool connected_ = false;   // la carte a rejoint le réseau de la maison
        int64_t closeAt_ = 0;      // l'heure de fermeture ; n'a de sens que si connected_
        int64_t lastTry_ = 0;      // le dernier essai du réseau retenu
    };

} // namespace lumi::portal
