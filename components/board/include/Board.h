// ============================================================================
// Board.h — Le câblage de la carte Waveshare ESP32-C6-DEV-KIT-N8
// ============================================================================
// Les numéros de broches (GPIO) imposés par la carte. Ils sont tous ici : le reste
// du programme ne contient aucun numéro de broche.
// ============================================================================
#pragma once

#include "driver/gpio.h"

namespace lumi::board {

    // Le petit bouton BOOT. Appuyé, il relie la broche à la masse : elle se lit 0.
    // Sur un ESP32-C6, c'est la broche 9 : celle que la puce regarde à la mise sous
    // tension pour savoir si elle doit attendre un nouveau programme.
    inline constexpr gpio_num_t kBootButton = GPIO_NUM_9;

} // namespace lumi::board
