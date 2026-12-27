// Essais de LightForm.h, sur PC : voir host_test/run.sh.
#include "Check.h"
#include "LightForm.h"

using lumi::test::Check;
using namespace lumi::web;

int main()
{
    // L'identifiant d'une ampoule.
    Check(IsLightId("a4c138f0e1b2c3d4"), "16 chiffres hexadecimaux");
    Check(!IsLightId("a4c138f0e1b2c3d"), "15 caracteres : refuse");
    Check(!IsLightId("a4c138f0e1b2c3d45"), "17 caracteres : refuse");
    Check(!IsLightId("A4C138F0E1B2C3D4"), "majuscules : refuse, la carte ecrit en minuscules");
    Check(!IsLightId("a4c138f0e1b2c3\"}"), "des caracteres qui casseraient le JSON : refuse");
    Check(!IsLightId(""), "vide : refuse");

    // Un nombre entre deux limites.
    int value = -1;
    Check(ReadNumber("80", 1, 100, value) && value == 80, "un nombre dans les limites");
    Check(ReadNumber("1", 1, 100, value) && value == 1, "la limite basse est permise");
    Check(ReadNumber("100", 1, 100, value) && value == 100, "la limite haute est permise");
    value = 7;
    Check(!ReadNumber("101", 1, 100, value) && value == 7, "trop grand : refuse, la valeur n'est pas touchee");
    Check(!ReadNumber("0", 1, 100, value), "trop petit : refuse");
    Check(!ReadNumber("", 1, 100, value), "vide : refuse");
    Check(!ReadNumber("-5", -10, 100, value), "un signe : refuse");
    Check(!ReadNumber("12abc", 1, 100, value), "des lettres apres le nombre : refuse");
    Check(!ReadNumber(" 12", 1, 100, value), "un espace : refuse");
    Check(!ReadNumber("1.5", 1, 100, value), "une virgule : refuse");
    Check(!ReadNumber("9999999", 0, 99999999, value), "plus de 6 chiffres : refuse, pas de debordement");

    // Une couleur d'ecran.
    int red = 0, green = 0, blue = 0;
    Check(ReadHexColor("ff8800", red, green, blue) && red == 255 && green == 136 && blue == 0, "ff8800");
    Check(ReadHexColor("#00FF7f", red, green, blue) && red == 0 && green == 255 && blue == 127, "avec un diese et des majuscules");
    red = 9;
    Check(!ReadHexColor("ff880", red, green, blue) && red == 9, "5 chiffres : refuse, rien n'est touche");
    Check(!ReadHexColor("ff88001", red, green, blue), "7 chiffres : refuse");
    Check(!ReadHexColor("gg8800", red, green, blue), "pas de l'hexadecimal : refuse");
    Check(!ReadHexColor("", red, green, blue), "vide : refuse");
    Check(!ReadHexColor("#", red, green, blue), "un diese seul : refuse");

    // Une couleur d'ecran en texte.
    Check(HexColor(255, 136, 0) == "ff8800", "ff8800 ecrit");
    Check(HexColor(0, 0, 0) == "000000", "noir ecrit avec ses zeros");
    Check(HexColor(999, -4, 16) == "ff0010", "valeurs hors limites bornees");

    return lumi::test::Finish("LightFormTest");
}