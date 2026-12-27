// Test sur PC de LightUnits.h : voir host_test/run.sh.
#include <limits>

#include "Check.h"
#include "LightUnits.h"

using namespace lumi::lights;
using lumi::test::Check;

int main()
{
    Check(LevelFromPercent(0) == 0, "0 % = niveau 0");
    Check(LevelFromPercent(100) == 254, "100 % = niveau 254");
    Check(LevelFromPercent(50) == 127, "50 % = niveau 127");
    Check(LevelFromPercent(-5) == 0, "un pourcentage negatif vaut 0");
    Check(LevelFromPercent(250) == 254, "un pourcentage trop grand vaut 100");

    Check(MiredsFromKelvin(2700) == 370, "2700 K = 370 mireds");
    Check(MiredsFromKelvin(6500) == 154, "6500 K = 154 mireds");
    Check(MiredsFromKelvin(0) == MiredsFromKelvin(kMinKelvin), "un blanc trop chaud est borne");
    Check(MiredsFromKelvin(99999) == MiredsFromKelvin(kMaxKelvin), "un blanc trop froid est borne");

    Check(ColorFromUnit(0.0) == 0, "0 = 0");
    Check(ColorFromUnit(0.5) == 32768, "0,5 = 32768");
    Check(ColorFromUnit(1.0) == kMaxColor, "1 s'arrete a 0xFEFF");
    Check(ColorFromUnit(-1.0) == 0, "une valeur negative vaut 0");
    Check(ColorFromUnit(7.0) == kMaxColor, "une valeur trop grande est bornee");
    Check(ColorFromUnit(std::numeric_limits<double>::quiet_NaN()) == 0, "pas un nombre = 0");

    // D'une couleur d'écran à x et y. Les valeurs attendues sont celles de la norme
    // sRGB : rouge (0,64 ; 0,33), vert (0,30 ; 0,60), bleu (0,15 ; 0,06).
    const auto near = [](double value, double expected) { return value > expected - 0.002 && value < expected + 0.002; };
    const Xy red = XyFromRgb(255, 0, 0);
    Check(near(red.x, 0.640) && near(red.y, 0.330), "rouge");
    const Xy green = XyFromRgb(0, 255, 0);
    Check(near(green.x, 0.300) && near(green.y, 0.600), "vert");
    const Xy blue = XyFromRgb(0, 0, 255);
    Check(near(blue.x, 0.150) && near(blue.y, 0.060), "bleu");
    const Xy white = XyFromRgb(255, 255, 255);
    Check(near(white.x, 0.3127) && near(white.y, 0.3290), "blanc : le blanc de reference");
    const Xy black = XyFromRgb(0, 0, 0);
    Check(near(black.x, 0.3127) && near(black.y, 0.3290), "noir : pas de couleur, donc blanc, sans division par zero");
    const Xy dark = XyFromRgb(128, 0, 0);
    Check(near(dark.x, red.x) && near(dark.y, red.y), "un rouge sombre est le meme rouge");
    const Xy wild = XyFromRgb(999, -5, 0);
    Check(near(wild.x, red.x) && near(wild.y, red.y), "les valeurs hors limites sont bornees");

    // Le sens inverse : de ce que l'ampoule repond a nos unites.
    Check(PercentFromLevel(254) == 100, "niveau 254 : 100 %");
    Check(PercentFromLevel(127) == 50, "niveau 127 : 50 %");
    Check(PercentFromLevel(0) == 0, "niveau 0 : 0 %");
    Check(PercentFromLevel(1) == 1, "niveau 1 : 1 %, pas 0");
    Check(PercentFromLevel(255) == 100 && PercentFromLevel(-3) == 0, "niveaux hors limites bornes");
    Check(PercentFromLevel(LevelFromPercent(80)) == 80, "80 % : aller et retour");
    Check(KelvinFromMireds(370) == 2703, "370 mireds : 2703 K");
    Check(KelvinFromMireds(154) == 6494, "154 mireds : 6494 K");
    Check(KelvinFromMireds(0) == 0, "0 mired : inconnu, sans division par zero");
    Check(near(UnitFromColor(ColorFromUnit(0.64)), 0.64), "x : aller et retour");
    Check(UnitFromColor(-5) == 0.0, "x negatif : 0");

    // De x et y a une couleur d'ecran : aller et retour, a deux pas pres.
    const auto same = [](Rgb color, int r, int g, int b) {
        const auto close = [](int a, int e) { return a >= e - 2 && a <= e + 2; };
        return close(color.red, r) && close(color.green, g) && close(color.blue, b);
    };
    Check(same(RgbFromXy(red.x, red.y), 255, 0, 0), "rouge : aller et retour");
    Check(same(RgbFromXy(green.x, green.y), 0, 255, 0), "vert : aller et retour");
    Check(same(RgbFromXy(blue.x, blue.y), 0, 0, 255), "bleu : aller et retour");
    Check(same(RgbFromXy(white.x, white.y), 255, 255, 255), "blanc : aller et retour");
    const Xy orange = XyFromRgb(255, 136, 0);
    Check(same(RgbFromXy(orange.x, orange.y), 255, 136, 0), "orange : aller et retour");
    Check(same(RgbFromXy(dark.x, dark.y), 255, 0, 0), "un rouge sombre revient en rouge vif : la luminosite n'est pas dans x et y");
    Check(same(RgbFromXy(0.3, 0.0), 255, 255, 255), "y nul : blanc, sans division par zero");
    const Rgb outside = RgbFromXy(0.73, 0.26);   // un rouge plus pur que celui d'un ecran
    Check(outside.red == 255 && outside.green == 0, "hors de l'ecran : ramene au plus proche");

    // De la teinte et de la saturation a x et y.
    const Xy hueRed = XyFromHueSaturation(0, 254);
    Check(near(hueRed.x, red.x) && near(hueRed.y, red.y), "teinte 0, saturation pleine : rouge");
    const Xy hueGreen = XyFromHueSaturation(85, 254);
    Check(hueGreen.y > 0.55 && hueGreen.x < 0.35, "teinte 85 : vert");
    const Xy hueBlue = XyFromHueSaturation(171, 242);   // lu sur la P3Z le 20/12/2026, ampoule bleue
    // 171 sur 254 fait 242 degres, juste apres le bleu pur (240) ; saturation 95 % :
    // rouge 22, vert 12, bleu 255.
    Check(same(RgbFromXy(hueBlue.x, hueBlue.y), 22, 12, 255), "teinte 171, saturation 242 : le bleu de la P3Z");
    const Xy pale = XyFromHueSaturation(120, 0);
    Check(near(pale.x, white.x) && near(pale.y, white.y), "saturation nulle : blanc, quelle que soit la teinte");
    const Xy wrapped = XyFromHueSaturation(254, 254);
    Check(near(wrapped.x, red.x) && near(wrapped.y, red.y), "teinte 254 : le tour est fait, rouge de nouveau");
    const Xy wild2 = XyFromHueSaturation(999, -3);
    Check(near(wild2.x, white.x) && near(wild2.y, white.y), "valeurs hors limites bornees");

    // D'un blanc en kelvins a sa couleur.
    const Xy day = XyFromKelvin(6500);
    Check(std::abs(day.x - 0.3135) < 0.003 && std::abs(day.y - 0.3237) < 0.003, "6500 K : presque le blanc de reference");
    const Xy warm = XyFromKelvin(2700);
    Check(std::abs(warm.x - 0.4599) < 0.005 && std::abs(warm.y - 0.4106) < 0.005, "2700 K : un blanc chaud");
    const Rgb warmRgb = RgbFromXy(warm.x, warm.y);
    Check(same(warmRgb, 255, 173, 89), "2700 K a l'ecran : orange clair");
    const Rgb coldRgb = RgbFromXy(XyFromKelvin(6536).x, XyFromKelvin(6536).y);
    Check(coldRgb.red > 240 && coldRgb.green > 240 && coldRgb.blue > 240, "6536 K a l'ecran : blanc");
    const Rgb lowRgb = RgbFromXy(XyFromKelvin(2000).x, XyFromKelvin(2000).y);
    Check(lowRgb.red == 255 && lowRgb.blue < warmRgb.blue, "2000 K : plus orange que 2700 K");
    const Xy unknown = XyFromKelvin(0);
    Check(near(unknown.x, white.x) && near(unknown.y, white.y), "blanc inconnu (0) : le blanc de reference");
    const Xy tiny = XyFromKelvin(100);
    Check(tiny.x > 0.5 && tiny.x < 0.6, "hors limites : borne, sans valeur absurde");

    return lumi::test::Finish("LightUnitsTest");
}
