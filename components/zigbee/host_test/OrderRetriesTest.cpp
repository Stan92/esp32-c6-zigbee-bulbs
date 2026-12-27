// Test sur PC de OrderRetries.h : voir host_test/run.sh.
#include "Check.h"
#include "OrderRetries.h"

using namespace lumi::zigbee;
using lumi::test::Check;

int main()
{
    const std::string a = "a4c138f0e1b2c3d4";
    const std::string b = "00124b0000000001";

    // --- Un ordre qui arrive du premier coup ---
    {
        OrderRetries<int> orders;   // ici, la « demande » est un simple nombre
        orders.Put(a, OrderKind::OnOff, 1, 1000);
        const auto due = orders.TakeDue(1000);
        Check(due.size() == 1 && due[0].id == a && due[0].kind == OrderKind::OnOff && due[0].request == 1,
              "un ordre neuf part tout de suite");
        Check(orders.TakeDue(1050).empty(), "en vol : pas envoye deux fois");
        orders.Sent(a, OrderKind::OnOff, 42);
        Check(!orders.Failed(41, 1100).has_value(), "un ticket inconnu ne concerne aucun ordre");
        orders.Departed(42, 7);
        Check(orders.Count() == 1, "parti : on attend encore la reponse de l'ampoule");
        const auto outcome = orders.Answered(a, OrderKind::OnOff, 7);
        Check(outcome.has_value() && outcome->id == a && outcome->delivered && !outcome->abandoned, "arrive : c'est fini");
        Check(orders.Count() == 0, "plus rien en attente");
        Check(!orders.Answered(a, OrderKind::OnOff, 7).has_value(), "une reponse en double est ignoree");
    }

    // --- Un ordre qui echoue : nouveaux essais de plus en plus espaces ---
    {
        OrderRetries<int> orders;
        orders.Put(a, OrderKind::Level, 40, 0);
        orders.TakeDue(0);
        orders.Sent(a, OrderKind::Level, 1);
        const auto failed = orders.Failed(1, 100);
        Check(failed.has_value() && !failed->delivered && !failed->abandoned, "echec : ni arrive ni abandonne");
        Check(orders.TakeDue(100 + kFirstRetryMs - 1).empty(), "pas de nouvel essai avant 1 seconde");
        const auto second = orders.TakeDue(100 + kFirstRetryMs);
        Check(second.size() == 1 && second[0].attempt == 2, "nouvel essai apres 1 seconde, compte comme le deuxieme envoi");
        orders.Sent(a, OrderKind::Level, 2);
        orders.Failed(2, 2000);
        Check(orders.TakeDue(2000 + 1999).empty() && orders.TakeDue(2000 + 2000).size() == 1, "puis apres 2 secondes");
        orders.Sent(a, OrderKind::Level, 3);
        const auto arrived = orders.Answered(a, OrderKind::Level, 3);
        Check(arrived.has_value() && arrived->delivered && orders.Count() == 0, "le troisieme envoi arrive");
    }

    // --- Tous les essais echouent : on renonce, apres plus d'une minute ---
    {
        OrderRetries<int> orders;
        orders.Put(a, OrderKind::Color, 7, 0);
        int64_t now = 0;
        int sends = 0;
        bool abandoned = false;
        for (int guard = 0; guard < 2000 && !abandoned; guard++, now += 100)
        {
            for (const auto& due : orders.TakeDue(now))
            {
                sends++;
                orders.Sent(due.id, due.kind, static_cast<uint8_t>(sends));
                const auto outcome = orders.Failed(static_cast<uint8_t>(sends), now);
                abandoned = outcome.has_value() && outcome->abandoned;
            }
        }
        Check(sends == kMaxAttempts, "neuf envois en tout");
        Check(abandoned && orders.Count() == 0, "puis l'ordre est abandonne");
        Check(now > 70'000 && now < 80'000, "au bout de 75 secondes environ");
    }

    // --- Le dernier ordre gagne ---
    {
        OrderRetries<int> orders;
        orders.Put(a, OrderKind::OnOff, 1, 0);          // allumer
        orders.TakeDue(0);
        orders.Sent(a, OrderKind::OnOff, 10);
        orders.Failed(10, 100);                  // echec : nouvel essai prevu
        orders.Put(a, OrderKind::OnOff, 0, 200);        // l'utilisateur eteint entre-temps
        const auto due = orders.TakeDue(200);
        Check(due.size() == 1 && due[0].request == 0, "le nouvel ordre remplace l'ancien et part tout de suite");
        Check(orders.Count() == 1, "un seul ordre de cette sorte par ampoule");
        orders.Sent(a, OrderKind::OnOff, 11);
        Check(!orders.Failed(10, 300).has_value(), "le resultat de l'ordre remplace est ignore");
        orders.Answered(a, OrderKind::OnOff, 11);
        Check(orders.TakeDue(100'000).empty(), "l'ancien ordre ne revient jamais");
    }

    // --- Un ordre remplace pendant qu'il est en vol ---
    {
        OrderRetries<int> orders;
        orders.Put(a, OrderKind::Level, 10, 0);
        orders.TakeDue(0);
        orders.Sent(a, OrderKind::Level, 20);
        orders.Departed(20, 100);
        orders.Put(a, OrderKind::Level, 90, 50);        // le curseur a encore bouge
        Check(!orders.Failed(20, 60).has_value(), "l'echec du premier ne touche pas au second");
        Check(!orders.Answered(a, OrderKind::Level, 100).has_value(), "la reponse au premier non plus : le second n'est pas parti");
        const auto due = orders.TakeDue(60);
        Check(due.size() == 1 && due[0].request == 90, "le second part a son tour");
        orders.Sent(a, OrderKind::Level, 21);
        orders.Departed(21, 101);
        Check(!orders.Answered(a, OrderKind::Level, 100).has_value() && orders.Count() == 1,
              "meme une fois le second parti, la reponse au premier ne le termine pas");
        const auto done = orders.Answered(a, OrderKind::Level, 101);
        Check(done.has_value() && done->request == 90, "sa propre reponse le termine");
    }

    // --- Des sortes et des ampoules differentes ne se remplacent pas ---
    {
        OrderRetries<int> orders;
        orders.Put(a, OrderKind::OnOff, 1, 0);
        orders.Put(a, OrderKind::Level, 50, 0);
        orders.Put(b, OrderKind::OnOff, 0, 0);
        Check(orders.TakeDue(0).size() == 3, "trois ordres distincts partent");
        orders.Forget(a);
        Check(orders.Count() == 1, "ampoule retiree : ses ordres disparaissent, pas ceux des autres");
    }

    // --- L'ampoule accuse reception mais ne repond pas (vu une fois sur 64) ---
    {
        OrderRetries<int> orders;
        orders.Put(a, OrderKind::OnOff, 1, 0);
        orders.TakeDue(0);
        orders.Sent(a, OrderKind::OnOff, 5);
        orders.Departed(5, 61);
        Check(orders.TakeDue(kFirstAnswerWaitMs - 1).empty() && orders.Count() == 1, "on attend sa reponse une demi-seconde");
        const auto again = orders.TakeDue(kFirstAnswerWaitMs);
        Check(again.size() == 1 && again[0].attempt == 2, "sans reponse : l'ordre est renvoye aussitot");
        orders.Sent(a, OrderKind::OnOff, 6);
        Check(!orders.Failed(5, kFirstAnswerWaitMs + 10).has_value(), "le verdict tardif du premier envoi est ignore");
        orders.Departed(6, 62);
        Check(orders.TakeDue(kFirstAnswerWaitMs + kAnswerWaitMs - 1).empty(), "au deuxieme envoi, on attend deux secondes");
        Check(orders.Answered(a, OrderKind::OnOff, 62).has_value(), "la reponse au second envoi termine l'ordre");
    }

    // --- Une reponse lente, ou qui devance la pile ---
    {
        OrderRetries<int> orders;
        orders.Put(a, OrderKind::Level, 40, 0);
        orders.TakeDue(0);
        orders.Sent(a, OrderKind::Level, 1);
        orders.TakeDue(kFirstAnswerWaitMs);   // deuxieme envoi
        orders.Sent(a, OrderKind::Level, 2);
        orders.Departed(2, 9);
        const int64_t lost = kFirstAnswerWaitMs + kAnswerWaitMs;
        Check(orders.TakeDue(lost).empty() && orders.TakeDue(lost + 2 * kFirstRetryMs - 1).empty(),
              "tenu pour perdu : troisieme envoi prevu deux secondes plus tard");
        Check(orders.Answered(a, OrderKind::Level, 9).has_value() && orders.Count() == 0,
              "une reponse lente evite le nouvel essai");

        orders.Put(a, OrderKind::Level, 50, 5000);
        orders.TakeDue(5000);
        orders.Sent(a, OrderKind::Level, 3);
        Check(!orders.Answered(a, OrderKind::OnOff, 10).has_value(), "la reponse a une autre sorte d'ordre ne compte pas");
        Check(orders.Answered(a, OrderKind::Level, 10).has_value(), "numero encore inconnu : la reponse est acceptee");
    }

    // --- Ce que deviennent les ordres : de quoi prevenir celui qui attend la suite ---
    {
        OrderRetries<int> orders;
        Check(!orders.Put(a, OrderKind::Level, 10, 0).has_value(), "premier ordre : rien n'est remplace");
        const auto replaced = orders.Put(a, OrderKind::Level, 90, 50);
        Check(replaced.has_value() && *replaced == 10, "l'ordre remplace est rendu");

        orders.TakeDue(50);
        orders.Sent(a, OrderKind::Level, 1);
        const auto arrived = orders.Answered(a, OrderKind::Level, 1);
        Check(arrived.has_value() && arrived->request == 90, "l'ordre arrive est rendu avec son resultat");

        orders.Put(a, OrderKind::OnOff, 1, 0);
        orders.Put(a, OrderKind::Color, 7, 0);
        orders.Put(b, OrderKind::OnOff, 0, 0);
        const auto forgotten = orders.Forget(a);
        Check(forgotten.size() == 2 && orders.Count() == 1, "ampoule retiree : ses ordres sont rendus");
    }

    // --- 80 secondes apres l'ordre, on renonce, quoi qu'il arrive ---
    {
        OrderRetries<int> orders;
        orders.Put(a, OrderKind::OnOff, 1, 0);
        // L'ampoule ne repond jamais : chaque envoi attend sa reponse, puis est renvoye.
        std::vector<OrderRetries<int>::Outcome> abandoned;
        int64_t now = 0;
        for (; now < 200'000 && abandoned.empty(); now += 100)
        {
            orders.TakeDue(now, &abandoned);
        }
        Check(abandoned.size() == 1 && abandoned[0].abandoned && abandoned[0].request == 1 && abandoned[0].id == a,
              "l'ordre abandonne est rendu par TakeDue");
        Check(now >= kGiveUpMs && now <= kGiveUpMs + 200 && orders.Count() == 0, "a 80 secondes, pas plus tard");
    }

    return lumi::test::Finish("OrderRetriesTest");
}
