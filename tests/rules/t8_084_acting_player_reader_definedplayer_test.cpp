#include <QDebug>
#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(T8084Probe, Cards)
{
    const char *cards[] = {"a/auditore_ambush", "e/earwig_squad", "g/grinning_totem", "i/invasion_of_gobakhan_lightshield_array",
                           "l/lavabrink_floodgates", "p/parallax_nexus", "p/praetors_grasp", "s/seek", "t/teferis_puzzle_box",
                           "u/unexplained_absence", "u/unidentified_hovership", "s/strategic_betrayal", "t/thought_prison", "v/vendilion_clique", "o/oath_of_lieges"};
    for (const char *c : cards) {
        QFile f(QStringLiteral("C:/Users/Dan/projects/forge-cards/forge-gui/res/cardsfolder/") + QString::fromLatin1(c) + ".txt");
        if (!f.open(QIODevice::ReadOnly)) { fprintf(stderr, "PROBE %s missing\n", c); continue; }
        const CardScript s = CardScript::parse(QString::fromUtf8(f.readAll()));
        for (const auto &face : s.faces) {
            const FaceSupport fs = checkSupport(face);
             for (const auto &a : fs.abilities)
                if (!a.reasons.isEmpty()) { FILE *o = fopen("C:/Users/Dan/projects/cockatrice-train-t8-084-ac-57b749/probe84.txt", "a"); fprintf(o, "%s: %s\n", c, a.reasons.join(",").toLatin1().constData()); fclose(o); }
        }
    }
}

TEST(T8084Probe, Variants)
{
    const char *v[] = {
        "A:SP$ ChangeZone | ValidTgts$ Player | Origin$ Library | OriginAlternative$ Graveyard | Destination$ Hand | ChangeType$ Card.namedFoo | Optional$ True | ChangeNum$ 1 | Chooser$ Targeted",
        "A:SP$ ChangeZone | ValidTgts$ Player | Origin$ Library | Destination$ Hand | ChangeType$ Card.namedFoo | ChangeNum$ 1 | Chooser$ Targeted",
        "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | Chooser$ You | RememberChanged$ True",
        "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | RememberChanged$ True",
        "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 3 | DefinedPlayer$ Targeted | Chooser$ You | Mandatory$ True",
        "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | Imprint$ True | Chooser$ Targeted | Mandatory$ True | Hidden$ True",
    };
    for (const char *a : v) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(a) + "\n";
        const FaceSupport fs = checkSupport(CardScript::parse(text).faces[0]);
        { FILE *o = fopen("C:/Users/Dan/projects/cockatrice-train-t8-084-ac-57b749/probe84.txt", "a"); fprintf(o, "%s\n",  fs.abilities.isEmpty() ? "none" : fs.abilities[0].reasons.join(",").toLatin1().constData()); fclose(o); }
    }
}
