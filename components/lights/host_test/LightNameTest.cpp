// Test sur PC de LightName.h : voir host_test/run.sh.
#include "Check.h"
#include "LightName.h"

using namespace lumi::lights;
using lumi::test::Check;

int main()
{
    Check(CleanName("Salon") == "Salon", "un nom simple est garde");
    Check(CleanName("  Chambre du fond  ") == "Chambre du fond", "espaces du debut et de la fin retires");
    Check(CleanName("Entr\xC3\xA9" "e") == "Entr\xC3\xA9" "e", "les lettres accentuees passent");
    Check(CleanName("Sal\non\t1\r") == "Salon1", "retours a la ligne et tabulations retires");
    Check(CleanName("") == "" && CleanName("   ") == "" && CleanName("\n") == "", "vide : pas de nom");
    Check(CleanName("a,b\"c") == "a,b\"c", "virgules et guillemets sont permis");

    const std::string longName(60, 'x');
    Check(CleanName(longName).size() == kMaxNameBytes, "coupe a 40 octets");

    // 39 lettres puis un « é » (deux octets) : la coupe tomberait au milieu du « é ».
    const std::string accented = std::string(39, 'x') + "\xC3\xA9" "suite";
    Check(CleanName(accented) == std::string(39, 'x'), "jamais de coupe au milieu d'un caractere");

    const std::string spaced = std::string(39, 'x') + " yyy";
    Check(CleanName(spaced) == std::string(39, 'x'), "pas d'espace final apres la coupe");

    return lumi::test::Finish("LightNameTest");
}