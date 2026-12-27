// ============================================================================
// WebTextTest.cpp — Essai des textes échangés avec les pages web, sur PC
// ============================================================================
// Lancement de tous les tests : bash host_test/run.sh
// ============================================================================
#include "Check.h"
#include "WebText.h"

using namespace lumi::web;
using lumi::test::Check;

int main()
{
    // Écrire du JSON. R"( … )" : un texte brut (≈ """ … """ en C#).
    Check(JsonText("") == R"("")", "texte vide : deux guillemets");
    Check(JsonText("Café") == R"("Café")", "accents inchanges");
    Check(JsonText(R"(a"b\c)") == R"("a\"b\\c")", "guillemet et barre inverse proteges");
    Check(JsonText("a\nb") == R"("a b")", "retour a la ligne : une espace");

    // Lire un formulaire.
    Check(DecodeForm("") == "", "valeur vide");
    Check(DecodeForm("un+deux") == "un deux", "+ vaut une espace");
    Check(DecodeForm("1%2B1") == "1+1", "%2B vaut un +");
    Check(DecodeForm("Caf%C3%A9") == "Café" && DecodeForm("Caf%c3%a9") == "Café", "accent, en majuscules ou en minuscules");
    Check(DecodeForm("100%") == "100%", "% final : garde");
    Check(DecodeForm("%4") == "%4" && DecodeForm("%zz") == "%zz", "% mal suivi : garde");
    Check(DecodeForm("%2541") == "%41", "decode une seule fois");

    // Le réseau donné par la page.
    Check(IsValidNetwork("Maison", "motdepasse"), "reseau protege : accepte");
    Check(IsValidNetwork("Cafe", ""), "reseau ouvert : accepte");
    Check(!IsValidNetwork("", "motdepasse"), "nom vide : refuse");
    Check(IsValidNetwork(std::string(32, 'a'), "") && !IsValidNetwork(std::string(33, 'a'), ""), "nom : 32 octets au plus");
    Check(!IsValidNetwork("Maison", "1234567") && IsValidNetwork("Maison", "12345678"), "mot de passe : 8 au moins");
    Check(IsValidNetwork("Maison", std::string(64, 'a')) && !IsValidNetwork("Maison", std::string(65, 'a')),
          "mot de passe : 64 au plus");

    return lumi::test::Finish("WebText");
}
