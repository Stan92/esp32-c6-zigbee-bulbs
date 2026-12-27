// Test sur PC de DeviceTable.h : voir host_test/run.sh.
#include "Check.h"
#include "DeviceTable.h"

using namespace lumi::zigbee;
using lumi::test::Check;

int main()
{
    // L'adresse est rangée à l'envers par la pile Zigbee.
    const uint8_t ieee[8] = {0xd4, 0xc3, 0xb2, 0xe1, 0xf0, 0x38, 0xc1, 0xa4};
    Check(IeeeText(ieee) == "a4c138f0e1b2c3d4", "adresse IEEE ecrite a l'endroit");

    DeviceTable table;
    Check(table.All().empty(), "table vide au depart");
    Check(!table.Find("a4c138f0e1b2c3d4").has_value(), "ampoule inconnue");

    Check(table.Put({"a4c138f0e1b2c3d4", 0x1234, 1, ""}), "une nouvelle ampoule change la table");
    Check(!table.Put({"a4c138f0e1b2c3d4", 0x1234, 1, ""}), "la meme ampoule ne change rien");
    Check(table.All().size() == 1, "une ampoule n'est rangee qu'une fois");

    Check(table.Put({"a4c138f0e1b2c3d4", 0x5678, 1, ""}), "une nouvelle adresse courte change la table");
    const auto found = table.Find("a4c138f0e1b2c3d4");
    Check(found.has_value() && found->shortAddress == 0x5678, "l'adresse courte est mise a jour");
    Check(table.All().size() == 1, "toujours une seule ampoule");

    Check(table.Put({"00124b0000000001", 0x0002, 11, ""}), "une seconde ampoule");
    Check(table.All().size() == 2, "deux ampoules");
    Check(table.Find("00124b0000000001")->endpoint == 11, "chacune garde son endpoint");
    Check(table.FindByShort(0x5678)->id == "a4c138f0e1b2c3d4", "ampoule retrouvee par son adresse courte");
    Check(!table.FindByShort(0x1234).has_value(), "l'ancienne adresse courte n'est plus connue");

    // Aller et retour par le texte gardé en mémoire permanente.
    const std::string text = table.ToText();
    Check(text == "a4c138f0e1b2c3d4,5678,1,\n00124b0000000001,0002,11,\n", "table ecrite en texte");
    const DeviceTable read = DeviceTable::FromText(text);
    Check(read.All() == table.All(), "table relue a l'identique");

    Check(DeviceTable::FromText("").All().empty(), "texte vide = table vide");
    const DeviceTable damaged = DeviceTable::FromText("n'importe quoi\na4c138f0e1b2c3d4,5678,1\nabc,1,1\n00124b0000000001,0002,0\n");
    Check(damaged.All().size() == 1, "les lignes illisibles sont ignorees");
    Check(damaged.Find("a4c138f0e1b2c3d4").has_value(), "la ligne juste est gardee");
    Check(DeviceTable::FromText("a4c138f0e1b2c3d4,5678,1").All().size() == 1, "derniere ligne sans retour");

    // Les noms.
    {
        DeviceTable named;
        named.Put({"a4c138f0e1b2c3d4", 0x1234, 1, ""});
        Check(named.Rename("a4c138f0e1b2c3d4", "  Salon, cote fenetre \n"), "une ampoule connue se renomme");
        Check(named.Find("a4c138f0e1b2c3d4")->name == "Salon, cote fenetre", "le nom est nettoye");
        Check(!named.Rename("ffffffffffffffff", "Cave"), "ampoule inconnue : refuse");

        Check(named.Put({"a4c138f0e1b2c3d4", 0x9999, 1, ""}), "elle revient avec une autre adresse courte");
        Check(named.Find("a4c138f0e1b2c3d4")->name == "Salon, cote fenetre", "elle garde son nom");
        Check(!named.Put({"a4c138f0e1b2c3d4", 0x9999, 1, "Autre"}), "Put ne change pas le nom");

        const std::string kept = named.ToText();
        Check(kept == "a4c138f0e1b2c3d4,9999,1,Salon, cote fenetre\n", "le nom est ecrit en fin de ligne, virgule comprise");
        Check(DeviceTable::FromText(kept).All() == named.All(), "table nommee relue a l'identique");

        const DeviceTable old = DeviceTable::FromText("a4c138f0e1b2c3d4,5678,1\n");
        Check(old.All().size() == 1 && old.All()[0].name.empty(), "une ligne d'avant les noms reste lisible");

        Check(named.Rename("a4c138f0e1b2c3d4", ""), "un nom vide est accepte");
        Check(named.Find("a4c138f0e1b2c3d4")->name.empty(), "et retire le nom");
    }

    // Du texte aux octets, et retour.
    {
        uint8_t bytes[8] = {};
        Check(IeeeFromText("a4c138f0e1b2c3d4", bytes) && bytes[0] == 0xd4 && bytes[7] == 0xa4, "adresse lue, rangee a l'envers");
        Check(IeeeText(bytes) == "a4c138f0e1b2c3d4", "aller et retour");
        bytes[0] = 0x55;
        Check(!IeeeFromText("a4c138f0e1b2c3d", bytes) && !IeeeFromText("a4c138f0e1b2c3dz", bytes)
              && !IeeeFromText("A4C138F0E1B2C3D4", bytes) && bytes[0] == 0x55, "texte refuse : rien n'est ecrit");
    }

    // Le retrait.
    {
        DeviceTable two;
        two.Put({"a4c138f0e1b2c3d4", 0x1234, 1, ""});
        two.Put({"00124b0000000001", 0x0002, 11, ""});
        two.Rename("00124b0000000001", "Cave");
        Check(two.Remove("a4c138f0e1b2c3d4"), "une ampoule connue se retire");
        Check(two.All().size() == 1 && two.All()[0].name == "Cave", "l'autre reste, avec son nom");
        Check(!two.Remove("a4c138f0e1b2c3d4"), "deja retiree : refuse");
        Check(two.ToText() == "00124b0000000001,0002,11,Cave\n", "elle n'est plus ecrite en memoire");
    }

    return lumi::test::Finish("DeviceTableTest");
}
