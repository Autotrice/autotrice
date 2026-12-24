// t8-632: AddOrRemoveCounter names who decides with DefinedPlayer$ (Lavabrink Floodgates: the triggered player).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &script)
{
    const FaceSupport s = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    out.append(s.vetoReasons);
    out.removeDuplicates();
    return out;
}

QString doomCard(const QString &definedPlayer)
{
    return QStringLiteral("Name:Doom Test\nManaCost:2\nTypes:Artifact\n"
                          "T:Mode$ Phase | Phase$ Upkeep | TriggerZones$ Battlefield | Execute$ TrigDoom\n"
                          "SVar:TrigDoom:DB$ AddOrRemoveCounter | Defined$ Self | DefinedPlayer$ ") +
           definedPlayer + QStringLiteral(" | CounterType$ DOOM | CounterNum$ 1 | Optional$ True\n");
}
} // namespace

TEST(T8_632PlayerFilters, AddOrRemoveCounterDefinedPlayerTriggeredPlayerIsRead)
{
    const QStringList reasons = reasonsOf(doomCard(QStringLiteral("TriggeredPlayer")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:AddOrRemoveCounter.DefinedPlayer")))
        << reasons.join(",").toStdString();
}

TEST(T8_632PlayerFilters, AddOrRemoveCounterOtherDefinedPlayerStaysManual)
{
    const QStringList reasons = reasonsOf(doomCard(QStringLiteral("Remembered")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:AddOrRemoveCounter.DefinedPlayer")))
        << reasons.join(",").toStdString();
}

TEST(T8_632PlayerFilters, AddOrRemoveCounterTriggeredPlayerNeedsAPlayerNamingTrigger)
{
    // A spell has no triggering player, so DefinedPlayer$ TriggeredPlayer must stay manual there.
    const QStringList reasons = reasonsOf(QStringLiteral(
        "Name:Doom Spell\nManaCost:2\nTypes:Sorcery\n"
        "A:SP$ AddOrRemoveCounter | Defined$ Self | DefinedPlayer$ TriggeredPlayer | CounterType$ DOOM | "
        "CounterNum$ 1\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:AddOrRemoveCounter.DefinedPlayer")))
        << reasons.join(",").toStdString();
}
