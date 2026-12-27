// ============================================================================
// AccessRules.h — Les règles d'accès à la page de la carte
// ============================================================================
// Calculs purs, essayés sur PC (host_test/AccessRulesTest.cpp).
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace lumi::access {

    // Le mot de passe de la page : 8 à 64 octets.
    inline bool IsValidPassword(const std::string& password)
    {
        return password.size() >= 8 && password.size() <= 64;
    }

    // Écrit des octets en hexadécimal : {0x0F, 0xA0} -> « 0fa0 ».
    inline std::string HexText(const uint8_t* bytes, size_t size)
    {
        static const char digits[] = "0123456789abcdef";
        std::string text;
        for (size_t i = 0; i < size; i++)
        {
            text += digits[bytes[i] >> 4];
            text += digits[bytes[i] & 0x0F];
        }

        return text;
    }

    // Compare deux suites d'octets en un temps qui ne dépend pas de leur contenu :
    // s'arrêter à la première différence renseignerait celui qui chronomètre.
    // (≈ CryptographicOperations.FixedTimeEquals en C#.)
    inline bool SameBytes(const uint8_t* a, const uint8_t* b, size_t size)
    {
        uint8_t difference = 0;
        for (size_t i = 0; i < size; i++)
        {
            difference |= a[i] ^ b[i];
        }

        return difference == 0;
    }

    // Freine celui qui essaie des mots de passe au hasard : après cinq échecs de
    // suite, plus aucun essai n'est examiné pendant trente secondes.
    class LoginGuard
    {
    public:
        static constexpr int kMaxFailures = 5;
        static constexpr int64_t kLockMs = 30 * 1000;

        bool Locked(int64_t now) const { return now < lockedUntil_; }

        void Failed(int64_t now)
        {
            if (++failures_ >= kMaxFailures)
            {
                failures_ = 0;
                lockedUntil_ = now + kLockMs;
            }
        }

        void Succeeded() { failures_ = 0; }

    private:
        int failures_ = 0;
        int64_t lockedUntil_ = 0;
    };

} // namespace lumi::access
