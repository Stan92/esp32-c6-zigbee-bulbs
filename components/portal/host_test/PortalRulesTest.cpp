// ============================================================================
// PortalRulesTest.cpp — Essai des règles du portail, sur PC
// ============================================================================
// Lancement de tous les tests : bash host_test/run.sh
// ============================================================================
#include "Check.h"
#include "PortalRules.h"

using namespace lumi::portal;
using lumi::test::Check;

int main()
{
    // Tant que la carte n'est pas connectée, le portail reste ouvert.
    {
        PortalRules rules;
        rules.Opened(1000);
        Check(!rules.ShouldClose(1000) && !rules.ShouldClose(24LL * 3600 * 1000), "non connectee : jamais ferme");
        rules.ResultSeen(2000);
        Check(!rules.ShouldClose(10000), "resultat vu sans connexion : reste ouvert");
    }

    // Connectée, sans nouvelle de la page : fermeture au bout du délai long.
    {
        PortalRules rules;
        rules.Opened(0);
        rules.Connected(5000);
        Check(!rules.ShouldClose(5000 + kCloseMs - 1), "connectee : ouvert jusqu'au delai");
        Check(rules.ShouldClose(5000 + kCloseMs), "connectee : ferme au delai");
    }

    // La page a montré la réussite : fermeture rapide, et jamais repoussée.
    {
        PortalRules rules;
        rules.Opened(0);
        rules.Connected(5000);
        rules.ResultSeen(6000);
        Check(!rules.ShouldClose(6000 + kCloseSeenMs - 1), "resultat vu : encore quelques secondes");
        rules.ResultSeen(9000);
        Check(rules.ShouldClose(6000 + kCloseSeenMs), "resultat vu deux fois : pas repousse");
    }

    // Résultat vu juste avant la fin du délai long : celui-ci reste la limite.
    {
        PortalRules rules;
        rules.Opened(0);
        rules.Connected(0);
        rules.ResultSeen(kCloseMs - 1);
        Check(rules.ShouldClose(kCloseMs), "resultat vu tard : le delai long tient");
    }

    // Rouvert après une connexion : les anciens délais sont oubliés.
    {
        PortalRules rules;
        rules.Opened(0);
        rules.Connected(0);
        rules.Opened(1000000);
        Check(!rules.ShouldClose(2000000), "rouvert : ne se ferme pas aussitot");
    }

    // Les essais du réseau retenu.
    {
        PortalRules rules;
        rules.Opened(0);
        Check(!rules.ShouldRetry(kRetryMs - 1, 0, true), "essai : pas avant le delai");
        Check(!rules.ShouldRetry(kRetryMs, 0, false), "essai : jamais sans reseau retenu");
        Check(rules.ShouldRetry(kRetryMs, 0, true), "essai : au delai");
        Check(!rules.ShouldRetry(kRetryMs + 1, 0, true), "essai : un seul par delai");
        Check(rules.ShouldRetry(2 * kRetryMs, 0, true), "essai : encore au delai suivant");
    }

    // Un téléphone est là : pas d'essai, et le délai repart à son départ.
    {
        PortalRules rules;
        rules.Opened(0);
        Check(!rules.ShouldRetry(10 * kRetryMs, 1, true), "telephone present : pas d'essai");
        Check(!rules.ShouldRetry(10 * kRetryMs + 1000, 0, true), "telephone parti : pas tout de suite");
        Check(rules.ShouldRetry(11 * kRetryMs, 0, true), "telephone parti : apres le delai");
    }

    // Déjà connectée : rien à réessayer.
    {
        PortalRules rules;
        rules.Opened(0);
        rules.Connected(0);
        Check(!rules.ShouldRetry(5 * kRetryMs, 0, true), "connectee : pas d'essai");
    }

    return lumi::test::Finish("PortalRules");
}
