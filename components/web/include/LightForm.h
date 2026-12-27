// ============================================================================
// LightForm.h — Lire ce que la page envoie pour commander une ampoule
// ============================================================================
// Ces fonctions servent aussi à la liaison Kiwibi : elles sont donc écrites dans
// components/lights (LightText.h). Ici, on les rend seulement visibles sous leur nom
// d'origine, « lumi::web::ReadNumber » par exemple.
//
// « using lights::X; » ≈ « using static » en C# : le nom X se lit ici sans préfixe.
// ============================================================================
#pragma once

#include "LightText.h"

namespace lumi::web {

    using lights::HexColor;
    using lights::HexDigit;
    using lights::IsLightId;
    using lights::ReadHexColor;
    using lights::ReadNumber;

} // namespace lumi::web
