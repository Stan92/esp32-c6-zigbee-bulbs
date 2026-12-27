// ============================================================================
// LightUnits.h — De nos unités à celles du Zigbee
// ============================================================================
// Calcul pur : aucun matériel, testé sur PC (host_test/LightUnitsTest.cpp).
//
//   Luminosité  : le Zigbee compte de 0 à 254 ; nous, en pourcentage.
//   Blanc       : le Zigbee compte en « mireds » = 1 000 000 / kelvins.
//                 2700 K (chaud) = 370 mireds ; 6500 K (froid) = 154 mireds.
//   Couleur     : x et y vont de 0 à 1 ; le Zigbee les multiplie par 65536, et
//                 s'arrête à 65279 (0xFEFF).
//   Écran       : une page web ou Kiwibi donnent une couleur en rouge, vert, bleu
//                 (« ff8800 ») ; XyFromRgb la traduit en x et y.
//
// Chaque conversion existe dans les deux sens : vers le Zigbee pour donner un ordre,
// depuis le Zigbee pour montrer l'état lu sur l'ampoule.
// ============================================================================
#pragma once

#include <algorithm>   // std::clamp : borne une valeur (≈ Math.Clamp)
#include <cmath>       // std::lround : arrondit au plus proche
#include <cstdint>

namespace lumi::lights {

    constexpr int kMaxLevel = 254;
    constexpr int kMaxColor = 0xFEFF;

    // Les blancs que nous acceptons. Chaque ampoule a ses propres limites, souvent
    // plus étroites : elle s'arrête alors à la sienne.
    constexpr int kMinKelvin = 1500;
    constexpr int kMaxKelvin = 10000;

    // inline : la fonction est écrite dans l'en-tête, et peut donc être incluse par
    // plusieurs fichiers sans erreur d'édition de liens.
    inline uint8_t LevelFromPercent(int percent)
    {
        const int bounded = std::clamp(percent, 0, 100);
        return static_cast<uint8_t>(std::lround(bounded * kMaxLevel / 100.0));
    }

    inline uint16_t MiredsFromKelvin(int kelvin)
    {
        const int bounded = std::clamp(kelvin, kMinKelvin, kMaxKelvin);
        return static_cast<uint16_t>(std::lround(1'000'000.0 / bounded));
    }

    // Pour x comme pour y.
    inline uint16_t ColorFromUnit(double value)
    {
        // Écrit ainsi, un « pas un nombre » (NaN) donne 0 au lieu d'un résultat indéfini.
        if (!(value > 0.0))
        {
            return 0;
        }
        const long scaled = std::lround(std::min(value, 1.0) * 65536.0);
        return static_cast<uint16_t>(std::min<long>(scaled, kMaxColor));
    }

    // Une couleur comme l'ampoule la comprend : un point du « diagramme de
    // chromaticité », la carte de toutes les couleurs visibles. x et y disent quelle
    // couleur, pas quelle luminosité.
    struct Xy
    {
        double x = 0.3127;   // par défaut : le blanc de référence, dit « D65 »
        double y = 0.3290;
    };

    // D'une couleur d'écran (rouge, vert, bleu, de 0 à 255 chacun, norme sRGB) à x et y.
    // Le noir n'a pas de couleur : il donne le blanc de référence. La luminosité de la
    // couleur est ignorée : « 800000 » et « ff0000 » sont le même rouge pour l'ampoule,
    // qui garde sa luminosité du moment.
    inline Xy XyFromRgb(int red, int green, int blue)
    {
        // 1. Un écran ne monte pas en ligne droite : 128 n'éclaire pas moitié moins que
        //    255. On retrouve d'abord la vraie quantité de lumière, de 0 à 1.
        const auto linear = [](int value) {
            const double unit = std::clamp(value, 0, 255) / 255.0;
            return unit <= 0.04045 ? unit / 12.92 : std::pow((unit + 0.055) / 1.055, 2.4);
        };
        const double r = linear(red);
        const double g = linear(green);
        const double b = linear(blue);

        // 2. Des trois lumières de l'écran aux trois grandeurs X, Y, Z de la mesure des
        //    couleurs (les nombres sont ceux de la norme sRGB).
        const double X = 0.4124 * r + 0.3576 * g + 0.1805 * b;
        const double Y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        const double Z = 0.0193 * r + 0.1192 * g + 0.9505 * b;

        // 3. x et y sont des parts du total : la luminosité disparaît.
        const double sum = X + Y + Z;
        if (!(sum > 0.0))
        {
            return {};
        }
        return {X / sum, Y / sum};
    }

    // D'une teinte et d'une saturation, telles que le Zigbee les compte (de 0 à 254
    // chacune), à x et y. La teinte est un angle sur le cercle des couleurs : 0 rouge,
    // 85 vert, 170 bleu. La saturation dit si la couleur est vive (254) ou délavée (0 :
    // blanc). Certaines ampoules ne donnent leur couleur que sous cette forme.
    inline Xy XyFromHueSaturation(int hue, int saturation)
    {
        const double degrees = std::clamp(hue, 0, kMaxLevel) * 360.0 / kMaxLevel;
        const double vivid = std::clamp(saturation, 0, kMaxLevel) / static_cast<double>(kMaxLevel);

        // Le cercle est fait de six tranches de 60 degrés ; dans chacune, une des trois
        // lumières est au maximum, une autre monte ou descend, la troisième est au plus bas.
        const double sector = degrees / 60.0;
        const double rising = 1.0 - std::abs(std::fmod(sector, 2.0) - 1.0);   // de 0 à 1 puis de 1 à 0
        const double low = 1.0 - vivid;                 // le niveau de la lumière la plus faible
        const double middle = low + vivid * rising;     // celui de la lumière intermédiaire
        double r = 1.0, g = 1.0, b = 1.0;
        switch (static_cast<int>(sector) % 6)
        {
        case 0: r = 1.0; g = middle; b = low; break;      // du rouge au jaune
        case 1: r = middle; g = 1.0; b = low; break;      // du jaune au vert
        case 2: r = low; g = 1.0; b = middle; break;      // du vert au cyan
        case 3: r = low; g = middle; b = 1.0; break;      // du cyan au bleu
        case 4: r = middle; g = low; b = 1.0; break;      // du bleu au magenta
        default: r = 1.0; g = low; b = middle; break;     // du magenta au rouge
        }
        return XyFromRgb(static_cast<int>(std::lround(r * 255.0)), static_cast<int>(std::lround(g * 255.0)),
                         static_cast<int>(std::lround(b * 255.0)));
    }

    // D'un blanc, en kelvins, à x et y : la couleur qu'a ce blanc (orangé quand il est
    // chaud, bleuté quand il est froid). Sert à MONTRER un blanc sur un écran ; pour
    // le commander, on envoie les kelvins eux-mêmes. 0 ou moins : le blanc de référence.
    //
    // Les blancs suivent une courbe sur la carte des couleurs (celle d'un métal chauffé).
    // Ces polynômes en sont une approximation connue (Kim et al., 2002), juste à
    // quelques millièmes près de 1667 à 25000 K.
    inline Xy XyFromKelvin(int kelvin)
    {
        if (kelvin <= 0)
        {
            return {};
        }
        const double t = std::clamp(kelvin, 1667, 25000);
        const double x = t <= 4000.0 ? -0.2661239e9 / (t * t * t) - 0.2343589e6 / (t * t) + 0.8776956e3 / t + 0.179910
                                     : -3.0258469e9 / (t * t * t) + 2.1070379e6 / (t * t) + 0.2226347e3 / t + 0.240390;
        const double y = t <= 2222.0   ? -1.1063814 * x * x * x - 1.34811020 * x * x + 2.18555832 * x - 0.20219683
                         : t <= 4000.0 ? -0.9549476 * x * x * x - 1.37418593 * x * x + 2.09137015 * x - 0.16748867
                                       : 3.0817580 * x * x * x - 5.87338670 * x * x + 3.75112997 * x - 0.37001483;
        return {x, y};
    }

    // ------------------------------------------------------------------------
    // Le sens inverse : de ce que l'ampoule répond à nos unités.
    // ------------------------------------------------------------------------

    // Une ampoule allumée au plus bas (niveau 1) donne 1 %, pas 0 : 0 % laisserait
    // croire qu'elle est éteinte.
    inline int PercentFromLevel(int level)
    {
        const int bounded = std::clamp(level, 0, kMaxLevel);
        const int percent = static_cast<int>(std::lround(bounded * 100.0 / kMaxLevel));
        return bounded > 0 && percent == 0 ? 1 : percent;
    }

    // 0 mired n'existe pas (division par zéro) : il donne 0, « inconnu ».
    inline int KelvinFromMireds(int mireds)
    {
        return mireds > 0 ? static_cast<int>(std::lround(1'000'000.0 / mireds)) : 0;
    }

    // Pour x comme pour y.
    inline double UnitFromColor(int value)
    {
        return std::clamp(value, 0, kMaxColor) / 65536.0;
    }

    // Une couleur d'écran. Par défaut : blanc.
    struct Rgb
    {
        int red = 255;
        int green = 255;
        int blue = 255;
    };

    // De x et y à une couleur d'écran, la plus lumineuse possible : x et y ne disent
    // pas la luminosité. Sert à montrer dans la page la couleur de l'ampoule.
    // Une couleur que l'écran ne sait pas rendre est ramenée à la plus proche.
    inline Rgb RgbFromXy(double x, double y)
    {
        if (!(y > 0.0) || !(x >= 0.0))
        {
            return {};
        }

        // 1. De x et y aux grandeurs X, Y, Z, en fixant la luminosité Y à 1.
        const double X = x / y;
        const double Z = (1.0 - x - y) / y;

        // 2. Vers les trois lumières de l'écran : l'inverse du calcul de XyFromRgb.
        //    Un résultat négatif veut dire « hors de ce que l'écran sait faire » : 0.
        const double r = std::max(0.0, 3.2406 * X - 1.5372 - 0.4986 * Z);
        const double g = std::max(0.0, -0.9689 * X + 1.8758 + 0.0415 * Z);
        const double b = std::max(0.0, 0.0557 * X - 0.2040 + 1.0570 * Z);

        // 3. La plus forte des trois est portée au maximum.
        const double highest = std::max({r, g, b});
        if (!(highest > 0.0))
        {
            return {};
        }

        // 4. De la quantité de lumière au nombre de l'écran, de 0 à 255.
        const auto screen = [highest](double light) {
            const double unit = light / highest;
            const double curved = unit <= 0.0031308 ? unit * 12.92 : 1.055 * std::pow(unit, 1.0 / 2.4) - 0.055;
            return static_cast<int>(std::lround(std::clamp(curved, 0.0, 1.0) * 255.0));
        };
        return {screen(r), screen(g), screen(b)};
    }

} // namespace lumi::lights
