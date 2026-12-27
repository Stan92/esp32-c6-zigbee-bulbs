// ============================================================================
// AccessRulesTest.cpp — Essai des règles d'accès, sur PC
// ============================================================================
// Lancement de tous les tests : bash host_test/run.sh
// ============================================================================
#include "AccessRules.h"
#include "Check.h"

using namespace lumi::access;
using lumi::test::Check;

int main()
{
    Check(!IsValidPassword("") && !IsValidPassword("1234567"), "mot de passe trop court : refuse");
    Check(IsValidPassword("12345678") && IsValidPassword(std::string(64, 'a')), "8 a 64 : accepte");
    Check(!IsValidPassword(std::string(65, 'a')), "trop long : refuse");

    const uint8_t bytes[] = {0x0F, 0xA0, 0x00, 0xFF};
    Check(HexText(bytes, 4) == "0fa000ff" && HexText(bytes, 0).empty(), "hexadecimal");

    const uint8_t other[] = {0x0F, 0xA0, 0x00, 0xFE};
    Check(SameBytes(bytes, bytes, 4) && !SameBytes(bytes, other, 4) && SameBytes(bytes, other, 3), "comparaison");

    // Cinq échecs de suite : fermé trente secondes, puis cinq nouveaux essais.
    {
        LoginGuard guard;
        for (int i = 0; i < LoginGuard::kMaxFailures - 1; i++)
        {
            guard.Failed(1000);
        }
        Check(!guard.Locked(1000), "quatre echecs : encore ouvert");
        guard.Failed(1000);
        Check(guard.Locked(1000) && guard.Locked(1000 + LoginGuard::kLockMs - 1), "cinq echecs : ferme");
        Check(!guard.Locked(1000 + LoginGuard::kLockMs), "apres trente secondes : rouvert");
        guard.Failed(40000);
        Check(!guard.Locked(40000), "un echec ensuite : encore ouvert");
    }

    // Une réussite efface les échecs.
    {
        LoginGuard guard;
        for (int i = 0; i < 20; i++)
        {
            guard.Failed(0);
            if (i % 3 == 2)
            {
                guard.Succeeded();
            }
        }
        Check(!guard.Locked(0), "reussites intercalees : jamais ferme");
    }

    return lumi::test::Finish("AccessRules");
}
