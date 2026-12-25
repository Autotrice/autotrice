// T8-171: `AllValid$` on Phases is a ValidSelector over the battlefield (mass phase-out), not two hard-coded shapes.
// Scripts are made-up cards; the selectors are the ones the coverage dump named.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + ability + QLatin1Char('\n');
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all;
}
} // namespace

TEST(AllValidPhases, SelectorFormsAreSupported)
{
    for (const char *selector :
         {"Creature", "Creature.!token", "Artifact.!token", "Land.!token", "Enchantment.nonAura+!token"}) {
        const QStringList reasons =
            reasonsOf(QStringLiteral("SP$ Phases | AllValid$ %1 | Cost$ 1").arg(QString::fromLatin1(selector)));
        EXPECT_FALSE(reasons.contains(QStringLiteral("param:Phases.AllValid"))) << selector;
    }
}

TEST(AllValidPhases, SelectorsNeedingSourceKeywordOrRememberedContextStayManual)
{
    // planMass supplies no source permanent, keyword facts or remembered cards, so these are refused, not misjudged.
    for (const char *selector : {"Permanent.Other+!IsRemembered", "Creature.Other", "Creature.Self",
                                 "Creature.withFlying", "Creature.hasKeywordPhasing", "Creature.IsRemembered"}) {
        const QStringList reasons =
            reasonsOf(QStringLiteral("SP$ Phases | AllValid$ %1 | Cost$ 1").arg(QString::fromLatin1(selector)));
        EXPECT_TRUE(reasons.contains(QStringLiteral("param:Phases.AllValid"))) << selector;
    }
}

TEST(AllValidPhases, ExistingShapesStillSupported)
{
    EXPECT_TRUE(
        reasonsOf(QStringLiteral("SP$ Phases | ValidTgts$ Player | AllValid$ Creature.TargetedPlayerCtrl | Cost$ 1"))
            .isEmpty());
    EXPECT_FALSE(reasonsOf(QStringLiteral("SP$ Phases | AllValid$ Creature.hasKeywordPhasing,Card.phasedOutCreature | "
                                          "PhaseInOrOut$ True | Cost$ 1"))
                     .contains(QStringLiteral("param:Phases.AllValid")));
}

TEST(AllValidPhases, UnparsableSelectorStaysManual)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ Phases | AllValid$ Creature.bogusTermXyz | Cost$ 1"))
                    .contains(QStringLiteral("param:Phases.AllValid")));
}
