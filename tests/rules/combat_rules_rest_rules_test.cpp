// Combat statics as they appear on Forge `S:` lines: hidden must-be-blocked keywords, CantBlockUnless, BlockRestrict
// and costs counted from the board.

#include <gtest/gtest.h>
#include <libcockatrice/rules/block_restrict.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using R = CombatRestriction;

R parse(const char *line)
{
    return R::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

/// Whether a creature with these lines is a card the coverage report counts as fully automated.
bool supported(const QString &lines)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact Creature Golem\nPT:1/1\n") + lines + QLatin1Char('\n'));
    return !script.faces.isEmpty() && !checkSupport(script.faces.first()).vetoed;
}
} // namespace

TEST(CombatRulesRest, HiddenMustBeBlockedTexts)
{
    const R lure = parse("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddHiddenKeyword$ All "
                         "creatures able to block CARDNAME do so. | Description$ x");
    EXPECT_EQ(lure.kind, R::AllMustBlock);
    EXPECT_TRUE(lure.isSupported()) << lure.reasons.join(",").toStdString();
    const R one = parse("Mode$ Continuous | Affected$ Card.Self | AddHiddenKeyword$ CARDNAME must be blocked if able.");
    EXPECT_EQ(one.kind, R::MustBeBlocked);
    EXPECT_TRUE(one.isSupported());
    const R gated = parse("Mode$ Continuous | AffectedDefined$ Self | AddHiddenKeyword$ All creatures able to block "
                          "CARDNAME do so. | Condition$ Threshold");
    EXPECT_TRUE(gated.isSupported()) << gated.reasons.join(",").toStdString();
    EXPECT_TRUE(gated.condition.conditional);
}

TEST(CombatRulesRest, HiddenTextsThatStayRefused)
{
    // Another effect on the same line (here a base-P/T set) belongs to the Continuous readers.
    EXPECT_EQ(parse("Mode$ Continuous | Affected$ Card.Self | SetPower$ 1 | AddHiddenKeyword$ CARDNAME must be "
                    "blocked if able.")
                  .kind,
              R::None);
    EXPECT_FALSE(parse("Mode$ Continuous | AffectedDefined$ Remembered | AddHiddenKeyword$ CARDNAME can't block.")
                     .isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | AddHiddenKeyword$ CARDNAME can't block.").isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Creature | AddHiddenKeyword$ CARDNAME can't block. | Condition$ "
                       "Nonsense")
                     .isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Creature | AddHiddenKeyword$ CARDNAME can't block. | IsPresent$ "
                       "Creature.DefenderCtrl")
                     .isSupported());
}

TEST(CombatRulesRest, CantBlockUnless)
{
    const R rays = parse("Mode$ CantBlockUnless | ValidCard$ Creature.AttachedBy | Cost$ 3");
    EXPECT_EQ(rays.kind, R::BlockCost);
    EXPECT_TRUE(rays.isSupported());
    EXPECT_TRUE(parse("Mode$ CantBlockUnless | ValidCard$ Creature.nonBlue | Attacker$ Creature.YouCtrl | Cost$ "
                      "PayLife<1>")
                    .isSupported());
    EXPECT_TRUE(
        parse("Mode$ CantBlockUnless | IsPresent$ Card.Self+attacking | ValidCard$ Creature | Cost$ 1").isSupported());
    EXPECT_FALSE(parse("Mode$ CantBlockUnless | ValidCard$ Creature").isSupported()) << "no cost";
    EXPECT_FALSE(parse("Mode$ CantBlockUnless | ValidCard$ Creature | Cost$ 1 | UnknownKey$ You").isSupported());
    EXPECT_FALSE(parse("Mode$ CantBlockUnless | ValidCard$ Creature | Cost$ 1 | IsPresent$ Creature.DefenderCtrl")
                     .isSupported());
}

TEST(CombatRulesRest, CountedCostNeedsAReadableCount)
{
    const QString lines = QStringLiteral("S:Mode$ CantAttackUnless | ValidCard$ Card.Self | Cost$ Y | Description$ x\n"
                                         "S:Mode$ CantBlockUnless | ValidCard$ Card.Self | Cost$ Y\n");
    EXPECT_TRUE(supported(lines + QStringLiteral("SVar:Y:Count$CardCounters.P1P1")));
    EXPECT_TRUE(supported(lines + QStringLiteral("SVar:Y:Count$ValidHand Card.YouOwn")));
    EXPECT_FALSE(supported(lines + QStringLiteral("SVar:Y:Count$ValidHand Creature.YouOwn"))) << "hidden cards";
    EXPECT_FALSE(supported(lines + QStringLiteral("SVar:Y:Count$xPaid")));
    EXPECT_FALSE(supported(lines + QStringLiteral("SVar:Y:Count$ChosenNumber")));
    EXPECT_FALSE(supported(lines)) << "no such SVar";
}

TEST(CombatRulesRest, AnEffectWithAnAnnouncedBlockCostStaysManual)
{
    const QMap<QString, QString> svars = {
        {"Cadence", "Mode$ CantBlockUnless | EffectZone$ Command | ValidCard$ Creature | Cost$ X"},
        {"X", "Count$ChosenNumber"}};
    EXPECT_FALSE(
        EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | StaticAbilities$ Cadence"), svars).supported());
}

TEST(CombatRulesRest, BlockRestrict)
{
    const auto cap = [](const char *line) { return BlockRestrict::parse(ScriptAbility::parse(line)); };
    EXPECT_TRUE(cap("Mode$ BlockRestrict | MaxBlockers$ 2 | Description$ x").isSupported());
    EXPECT_EQ(cap("Mode$ BlockRestrict | MaxBlockers$ 2").max, 2);
    EXPECT_FALSE(cap("Mode$ BlockRestrict").isSupported());
    EXPECT_FALSE(cap("Mode$ BlockRestrict | MaxBlockers$ X").isSupported());
    EXPECT_TRUE(cap("Mode$ BlockRestrict | MaxBlockers$ 1 | ValidDefender$ You").isSupported());
    EXPECT_TRUE(cap("Mode$ BlockRestrict | MaxBlockers$ 1 | ValidDefender$ Opponent").isSupported());
    EXPECT_FALSE(cap("Mode$ BlockRestrict | MaxBlockers$ 1 | ValidDefender$ Card.Other").isSupported());
    EXPECT_TRUE(supported(QStringLiteral("S:Mode$ BlockRestrict | MaxBlockers$ 1 | Description$ x")));
    EXPECT_FALSE(supported(QStringLiteral("S:Mode$ BlockRestrict | MaxBlockers$ 1 | IsPresent$ Card.Self+attacking")));
}
