// ============================================================================
// OrderRetries.h — Les ordres à envoyer aux ampoules, et leurs nouveaux essais
// ============================================================================
//
// Un ordre envoyé à une ampoule peut ne pas arriver, ou arriver sans être suivi. Ce
// qui prouve qu'il est passé, c'est la RÉPONSE de l'ampoule (« commande reçue, voici
// ce que j'en ai fait »), et elle seule. L'accusé de réception de la radio ne suffit
// pas : mesuré le 27/12/2026, une P3Z accuse réception d'environ un message sur 64
// sans jamais y répondre. Un ordre sans réponse est donc renvoyé : une première fois au
// bout d'une demi-seconde, puis de plus en plus espacé, pendant environ une minute. Dans tous les cas, on
// renonce 80 secondes après l'ordre : qui attend la suite (Kiwibi, dont les ordres
// valent 90 secondes) doit l'apprendre à temps.
//
// Chaque envoi porte deux numéros :
//   - le TICKET : le nôtre, choisi avant l'envoi. La pile Zigbee nous le rend quand
//     elle nous dit si l'envoi est parti ;
//   - le NUMÉRO DE MESSAGE : celui de la pile, que l'ampoule recopie dans sa réponse.
//     La pile ne nous l'apprend qu'une fois le message parti. Il évite de prendre la
//     réponse à un ordre remplacé pour celle de l'ordre actuel.
//
// Deux règles évitent les mauvaises surprises :
//   - le dernier ordre gagne : un nouvel ordre de la même sorte pour la même
//     ampoule remplace celui qui attendait. On ne rallumera jamais une ampoule
//     que l'utilisateur vient d'éteindre ;
//   - tous nos ordres disent un état voulu (« allumée », « 40 % », « bleu »), jamais
//     un changement (« inverse »). Renvoyer un ordre déjà arrivé est donc sans effet.
//
// Cette classe ne fait que tenir les comptes : elle ne connaît ni la pile Zigbee ni
// l'horloge (l'heure lui est donnée, ce qui la rend testable sur PC). "Request" est
// ce qu'il faut pour envoyer l'ordre ; ici, une fonction. « template » ≈ une classe
// générique en C# : OrderRetries<Request> ≈ OrderRetries<TRequest>.
//
// Elle n'est pas protégée contre les accès simultanés : ZigbeeGateway le fait.
// ============================================================================
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace lumi::zigbee {

    // Les sortes d'ordres. Deux ordres de la même sorte se remplacent ; deux ordres
    // de sortes différentes s'ajoutent (allumer ET régler la luminosité).
    enum class OrderKind { OnOff, Level, Color };

    constexpr int kMaxAttempts = 9;               // envois au plus : le premier, puis 8 nouveaux essais
    constexpr int64_t kFirstRetryMs = 1000;       // délai avant le premier nouvel essai, doublé ensuite…
    constexpr int64_t kMaxRetryMs = 15'000;       // …sans dépasser celui-ci (1, 2, 4, 8, 15, 15, 15, 15 s : 75 s)
    // Sans réponse de l'ampoule après ce délai, l'envoi est tenu pour perdu. Le premier
    // est court, et suivi d'un nouvel envoi immédiat : avec le Wi-Fi, 5 à 7 % des ordres
    // se perdent, et tous sont passés au deuxième envoi (371 ordres, 27/12/2026).
    // L'utilisateur ne voit alors presque rien. Ensuite, l'ampoule est sans doute
    // vraiment gênée : on lui laisse plus de temps.
    constexpr int64_t kFirstAnswerWaitMs = 500;
    constexpr int64_t kAnswerWaitMs = 2'000;
    constexpr int64_t kGiveUpMs = 80'000;         // âge auquel un ordre est abandonné, quoi qu'il arrive
    // (Mesuré le 27/12/2026 : l'ampoule répond en 40 ms d'habitude, moins de 300 ms sauf exception.)

    template <typename Request>
    class OrderRetries
    {
    public:
        // Un ordre à envoyer, rendu par TakeDue.
        struct Due
        {
            std::string id;
            OrderKind kind;
            Request request;
            int attempt = 1;   // 1 : premier envoi ; 2 et plus : nouvel essai
        };

        // Ce qu'un ordre est devenu.
        struct Outcome
        {
            std::string id;           // l'ampoule concernée
            bool delivered = false;   // l'ampoule y a répondu
            bool abandoned = false;   // tous les essais ont échoué : on renonce
            Request request{};        // l'ordre lui-même, quand il est arrivé ou abandonné
        };

        // Un nouvel ordre : il remplace celui de la même sorte qui attendait, et
        // part dès le prochain TakeDue. Rend l'ordre remplacé, s'il y en avait un.
        std::optional<Request> Put(const std::string& id, OrderKind kind, Request request, int64_t nowMs)
        {
            std::optional<Request> replaced;
            const Key key{id, kind};
            if (const auto it = entries_.find(key); it != entries_.end())
            {
                replaced = std::move(it->second.request);
            }

            Entry entry;
            entry.request = std::move(request);
            entry.putMs = nowMs;
            entry.dueMs = nowMs;
            entries_[key] = std::move(entry);
            return replaced;
        }

        // Les ordres dont le moment est venu. Chacun est alors « en vol » : il faut
        // appeler Sent avec son ticket, puis l'envoyer.
        // "abandoned" reçoit les ordres auxquels on renonce ici : trop vieux, ou
        // restés sans réponse à leur dernier essai. (Un pointeur, et non
        // une référence : qui n'en a pas besoin n'en donne pas.)
        std::vector<Due> TakeDue(int64_t nowMs, std::vector<Outcome>* abandoned = nullptr)
        {
            std::vector<Due> due;
            for (auto it = entries_.begin(); it != entries_.end();)
            {
                Entry& entry = it->second;
                const bool tooOld = nowMs - entry.putMs >= kGiveUpMs;
                if (tooOld || (Silent(entry, nowMs) && !Retry(entry, nowMs, /* now */ entry.attempts == 1)))
                {
                    if (abandoned != nullptr)
                    {
                        abandoned->push_back(Outcome{it->first.first, false, true, std::move(entry.request)});
                    }
                    it = entries_.erase(it);
                    continue;
                }
                if (!entry.flying && nowMs >= entry.dueMs)
                {
                    entry.flying = true;
                    entry.sentMs = nowMs;
                    entry.attempts++;
                    entry.message.reset();   // le numéro de ce nouvel envoi n'est pas encore connu
                    due.push_back(Due{it->first.first, it->first.second, entry.request, entry.attempts});
                }
                ++it;
            }
            return due;
        }

        // L'ordre part vers la pile, avec ce ticket.
        void Sent(const std::string& id, OrderKind kind, uint8_t ticket)
        {
            const auto it = entries_.find(Key{id, kind});
            if (it != entries_.end() && it->second.flying)
            {
                it->second.ticket = ticket;
            }
        }

        // La pile a bien fait partir l'envoi qui portait ce ticket, sous ce numéro de
        // message. Rien n'est fini pour autant : on attend la réponse de l'ampoule.
        void Departed(uint8_t ticket, uint8_t message)
        {
            if (const auto it = FindFlying(ticket); it != entries_.end())
            {
                it->second.message = message;
            }
        }

        // La pile n'a pas pu remettre l'envoi qui portait ce ticket : il sera renvoyé.
        // Rien n'est rendu si ce ticket n'est pas celui d'un de nos ordres en vol (un
        // ordre remplacé ou renvoyé depuis).
        std::optional<Outcome> Failed(uint8_t ticket, int64_t nowMs)
        {
            const auto it = FindFlying(ticket);
            if (it == entries_.end())
            {
                return std::nullopt;
            }
            Outcome outcome;
            outcome.id = it->first.first;
            if (!Retry(it->second, nowMs))
            {
                outcome.abandoned = true;
                outcome.request = std::move(it->second.request);
                entries_.erase(it);
            }
            return outcome;
        }

        // L'ampoule a répondu à un ordre de cette sorte, sous ce numéro de message :
        // l'ordre est arrivé. Une réponse un peu lente, reçue alors qu'un nouvel essai
        // est déjà prévu, compte aussi. Rien n'est rendu si elle ne concerne pas
        // l'ordre actuel.
        std::optional<Outcome> Answered(const std::string& id, OrderKind kind, uint8_t message)
        {
            const auto it = entries_.find(Key{id, kind});
            if (it == entries_.end() || it->second.attempts == 0)
            {
                return std::nullopt;   // aucun ordre, ou un ordre pas encore envoyé
            }
            // Numéro inconnu : la réponse a devancé la pile, on la prend pour la bonne.
            if (it->second.message && *it->second.message != message)
            {
                return std::nullopt;   // la réponse à un envoi plus ancien
            }
            Outcome outcome;
            outcome.id = id;
            outcome.delivered = true;
            outcome.request = std::move(it->second.request);
            entries_.erase(it);
            return outcome;
        }

        // L'ampoule est retirée : ses ordres en attente n'ont plus lieu d'être.
        // Ils sont rendus, pour que ceux qui attendaient leur suite soient prévenus.
        std::vector<Request> Forget(const std::string& id)
        {
            std::vector<Request> forgotten;
            for (auto it = entries_.begin(); it != entries_.end();)
            {
                if (it->first.first != id)
                {
                    ++it;
                    continue;
                }
                forgotten.push_back(std::move(it->second.request));
                it = entries_.erase(it);
            }
            return forgotten;
        }

        // Le nombre d'ordres en attente ou en vol (pour les tests).
        size_t Count() const { return entries_.size(); }

    private:
        using Key = std::pair<std::string, OrderKind>;   // une ampoule et une sorte d'ordre

        struct Entry
        {
            Request request{};
            int64_t putMs = 0;        // moment où l'ordre a été donné
            int attempts = 0;         // envois déjà faits
            int64_t dueMs = 0;        // moment du prochain envoi (quand il n'est pas en vol)
            bool flying = false;      // remis à la pile, réponse attendue
            int64_t sentMs = 0;       // moment de cet envoi
            std::optional<uint8_t> ticket;    // notre numéro pour le dernier envoi
            std::optional<uint8_t> message;   // celui de la pile, dès qu'on le connaît
        };

        // L'ordre en vol qui porte ce ticket, ou entries_.end().
        typename std::map<Key, Entry>::iterator FindFlying(uint8_t ticket)
        {
            return std::find_if(entries_.begin(), entries_.end(), [ticket](const auto& pair) {
                return pair.second.flying && pair.second.ticket == ticket;
            });
        }

        // L'ampoule aurait déjà dû répondre au dernier envoi.
        static bool Silent(const Entry& entry, int64_t nowMs)
        {
            const int64_t wait = entry.attempts == 1 ? kFirstAnswerWaitMs : kAnswerWaitMs;
            return entry.flying && nowMs - entry.sentMs >= wait;
        }

        // Prévoit un nouvel essai : tout de suite ("now"), ou 1 s plus tard, puis le
        // double à chaque échec. false : tous les essais sont faits, il faut renoncer.
        static bool Retry(Entry& entry, int64_t nowMs, bool now = false)
        {
            if (entry.attempts >= kMaxAttempts)
            {
                return false;
            }
            entry.flying = false;
            entry.dueMs = now ? nowMs : nowMs + std::min(kFirstRetryMs << (entry.attempts - 1), kMaxRetryMs);
            return true;
        }

        std::map<Key, Entry> entries_;
    };

} // namespace lumi::zigbee
