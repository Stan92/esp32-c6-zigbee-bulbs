// ============================================================================
// Access.cpp — Le mot de passe de la page de la carte
// ============================================================================
#include "Access.h"

#include <algorithm>   // std::copy

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "nvs.h"
#include "psa/crypto.h"   // la bibliothèque de chiffrement livrée avec ESP-IDF

namespace lumi::access {

    namespace {
        const char* TAG = "acces";
        constexpr const char* kNamespace = "lumi";
        constexpr const char* kKey = "page_pass";

        // Le nombre de tours du calcul : c'est lui qui le rend lent.
        constexpr int kRounds = 2000;

        int64_t NowMs()
        {
            return esp_timer_get_time() / 1000;
        }
    }

    // PBKDF2-HMAC-SHA256 (RFC 8018), pour un seul bloc de 32 octets. ESP-IDF n'active
    // pas la version de sa bibliothèque ; elle s'écrit en quelques lignes à partir de
    // HMAC-SHA256 :  U1 = HMAC(sel + 1), U2 = HMAC(U1)…  empreinte = U1 xor U2 xor …
    bool Access::Derive(const std::string& password, const std::array<uint8_t, kSaltSize>& salt,
                        std::array<uint8_t, kHashSize>& hash)
    {
        if (psa_crypto_init() != PSA_SUCCESS)
        {
            return false;
        }

        const psa_algorithm_t algorithm = PSA_ALG_HMAC(PSA_ALG_SHA_256);
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
        psa_set_key_algorithm(&attributes, algorithm);
        psa_key_id_t key = 0;
        if (psa_import_key(&attributes, reinterpret_cast<const uint8_t*>(password.data()), password.size(), &key) !=
            PSA_SUCCESS)
        {
            return false;
        }

        std::array<uint8_t, kSaltSize + 4> first{};   // le sel, puis le numéro du bloc : 1
        std::copy(salt.begin(), salt.end(), first.begin());
        first.back() = 1;

        std::array<uint8_t, kHashSize> round{};
        size_t length = 0;
        bool ok = psa_mac_compute(key, algorithm, first.data(), first.size(), round.data(), round.size(), &length) ==
                  PSA_SUCCESS;
        hash = round;
        for (int i = 1; i < kRounds && ok; i++)
        {
            std::array<uint8_t, kHashSize> next{};
            ok = psa_mac_compute(key, algorithm, round.data(), round.size(), next.data(), next.size(), &length) ==
                 PSA_SUCCESS;
            round = next;
            for (size_t b = 0; b < kHashSize; b++)
            {
                hash[b] ^= round[b];
            }
        }

        psa_destroy_key(key);
        return ok;
    }

    void Access::Load()
    {
        std::lock_guard<std::mutex> lock(lock_);
        nvs_handle_t handle = 0;
        if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK)
        {
            return;
        }

        size_t size = sizeof(secret_);
        hasSecret_ = nvs_get_blob(handle, kKey, &secret_, &size) == ESP_OK && size == sizeof(secret_);
        nvs_close(handle);
    }

    bool Access::HasPassword() const
    {
        std::lock_guard<std::mutex> lock(lock_);
        return hasSecret_;
    }

    LoginResult Access::Login(const std::string& password, std::string& token)
    {
        std::lock_guard<std::mutex> lock(lock_);
        const int64_t start = NowMs();
        if (guard_.Locked(start))
        {
            return LoginResult::Locked;
        }

        if (hasSecret_)
        {
            std::array<uint8_t, kHashSize> hash{};
            if (!IsValidPassword(password) || !Derive(password, secret_.salt, hash) ||
                !SameBytes(hash.data(), secret_.hash.data(), hash.size()))
            {
                guard_.Failed(NowMs());
                ESP_LOGW(TAG, "Mot de passe de la page refuse");
                return LoginResult::Wrong;
            }

            guard_.Succeeded();
        }
        else
        {
            if (!IsValidPassword(password))
            {
                return LoginResult::Invalid;
            }

            Secret secret;
            esp_fill_random(secret.salt.data(), secret.salt.size());
            nvs_handle_t handle = 0;
            if (!Derive(password, secret.salt, secret.hash) || nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK)
            {
                return LoginResult::Failed;
            }

            const bool saved =
                nvs_set_blob(handle, kKey, &secret, sizeof(secret)) == ESP_OK && nvs_commit(handle) == ESP_OK;
            nvs_close(handle);
            if (!saved)
            {
                return LoginResult::Failed;
            }

            secret_ = secret;
            hasSecret_ = true;
            ESP_LOGI(TAG, "Mot de passe de la page choisi");
        }

        uint8_t bytes[kTokenSize];
        esp_fill_random(bytes, sizeof(bytes));
        token = HexText(bytes, sizeof(bytes));
        if (sessions_.size() >= kMaxSessions)
        {
            sessions_.erase(sessions_.begin());   // la plus ancienne cède sa place
        }
        sessions_.push_back(token);
        ESP_LOGI(TAG, "Session ouverte (%d ms)", static_cast<int>(NowMs() - start));
        return LoginResult::Ok;
    }

    bool Access::IsValidToken(const std::string& token) const
    {
        std::lock_guard<std::mutex> lock(lock_);
        bool found = false;
        for (const std::string& session : sessions_)
        {
            found |= session.size() == token.size() &&
                     SameBytes(reinterpret_cast<const uint8_t*>(session.data()),
                               reinterpret_cast<const uint8_t*>(token.data()), token.size());
        }

        return found;
    }

    void Access::Forget()
    {
        std::lock_guard<std::mutex> lock(lock_);
        nvs_handle_t handle = 0;
        if (nvs_open(kNamespace, NVS_READWRITE, &handle) == ESP_OK)
        {
            nvs_erase_key(handle, kKey);
            nvs_commit(handle);
            nvs_close(handle);
        }

        hasSecret_ = false;
        secret_ = {};
        sessions_.clear();
    }

} // namespace lumi::access
