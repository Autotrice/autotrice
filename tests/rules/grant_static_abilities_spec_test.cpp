// Animate staticAbilities$: a Continuous static that gives the animated permanent itself keywords is taken as
// Keywords$; AG2: a combat-mode or CantRegenerate line is kept by name (AnimateSpec::statics); every other granted
// static stays manual as grants:staticAbilities[.<Mode>]. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>

using namespace rules;

namespace
{
AnimateSpec parse(const char *line, const QMap<QString, QString> &svars = {})
{
    return AnimateSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)), svars);
}

const char *kAnimate = "AB$ Animate | Defined$ Self | Types$ Creature | staticAbilities$ St";
} // namespace

TEST(GrantStaticAbilitiesSpecTest, KeywordStaticOnSelfIsGranted)
{
    const AnimateSpec s = parse(kAnimate, {{"St", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying"}});
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.keywords, QStringList{"Flying"});
    const AnimateSpec d = parse(kAnimate, {{"St", "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Haste | "
                                                  "Description$ It has haste."}});
    EXPECT_TRUE(d.isSupported()) << d.unsupported.join(",").toStdString();
    EXPECT_EQ(d.keywords, QStringList{"Haste"});
}

TEST(GrantStaticAbilitiesSpecTest, SeveralStaticsAndKeywordsMerge)
{
    const AnimateSpec s = parse("AB$ Animate | Defined$ Self | staticAbilities$ A, B | Keywords$ Flying",
                                {{"A", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Haste"},
                                 {"B", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying & Trample"}});
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.keywords.contains("Haste"));
    EXPECT_TRUE(s.keywords.contains("Trample"));
    EXPECT_EQ(s.keywords.count("Flying"), 1);
}

TEST(GrantStaticAbilitiesSpecTest, OtherStaticsStayManual)
{
    // Not just keywords for itself.
    for (const char *line : {"Mode$ Continuous | Affected$ Card.Self | AddPower$ 2",
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying",
                             "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying | Condition$ NotPlayerTurn",
                             "Mode$ Continuous | Affected$ Card.Self | AddPower$ 2 | Condition$ PlayerTurn",
                             "Mode$ Continuous | AddKeyword$ Flying"}) {
        const AnimateSpec s = parse(kAnimate, {{"St", QString::fromUtf8(line)}});
        EXPECT_TRUE(s.unsupported.contains("grants:staticAbilities")) << line;
    }
    EXPECT_TRUE(parse(kAnimate).unsupported.contains("svar-missing:St"));
    // An unsupported keyword is refused with the keyword's own reason.
    EXPECT_FALSE(parse(kAnimate, {{"St", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Ward:PayLife<2>"}})
                     .isSupported());
}

TEST(GrantStaticAbilitiesSpecTest, KeywordOnYourTurnIsKeptApart)
{
    // Restless Spire, read since #4055: the keyword holds on its controller's turn only, so it is not a plain grant.
    const AnimateSpec s = parse(
        kAnimate, {{"St", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying | Condition$ PlayerTurn"}});
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.controllerTurnKeywords, QStringList{"Flying"});
    EXPECT_FALSE(s.keywords.contains("Flying"));
}

TEST(GrantStaticAbilitiesSpecTest, CombatStaticIsGranted)
{
    for (const char *line :
         {"Mode$ MustAttack | ValidCreature$ Card.Self | Description$ Attacks each combat if able.",
          "Mode$ CantBlockBy | ValidAttacker$ Creature.Self | ValidBlocker$ Creature.nonBlack",
          "Mode$ CantBlock | ValidCard$ Card.Self", "Mode$ CantAttack | ValidCard$ Card.Self",
          "Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ controlsIsland",
          "Mode$ CantAttackUnless | ValidCard$ Card.Self | Cost$ 2",
          "Mode$ MinMaxBlocker | ValidCard$ Card.Self | Max$ 1", "Mode$ CanAttackDefender | ValidCard$ Card.Self",
          "Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True"}) {
        const AnimateSpec s = parse(kAnimate, {{"St", QString::fromUtf8(line)}});
        EXPECT_TRUE(s.isSupported()) << line << " " << s.unsupported.join(",").toStdString();
        EXPECT_EQ(s.statics, QStringList{"St"}) << line;
        EXPECT_TRUE(s.keywords.isEmpty()) << line;
    }
    // Beside a keyword static and the animation's own keywords, and on an AnimateAll or another receiver.
    const AnimateSpec both = parse("AB$ Animate | Defined$ Self | staticAbilities$ A, B | Keywords$ Flying",
                                   {{"A", "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Haste"},
                                    {"B", "Mode$ MustAttack | ValidCreature$ Card.Self"}});
    EXPECT_TRUE(both.isSupported()) << both.unsupported.join(",").toStdString();
    EXPECT_EQ(both.statics, QStringList{"B"});
    EXPECT_TRUE(both.keywords.contains("Haste"));
    for (const char *ability : {"DB$ AnimateAll | ValidCards$ Creature.YouCtrl | staticAbilities$ St",
                                "DB$ Animate | Defined$ Remembered | Duration$ Permanent | staticAbilities$ St"}) {
        const AnimateSpec s = parse(ability, {{"St", "Mode$ MinMaxBlocker | ValidCard$ Card.Self | Max$ 1"}});
        EXPECT_TRUE(s.isSupported()) << ability << " " << s.unsupported.join(",").toStdString();
        EXPECT_EQ(s.statics, QStringList{"St"});
    }
}

TEST(GrantStaticAbilitiesSpecTest, AdjustLandPlaysIsGranted)
{
    for (const char *line :
         {"Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1",
          "Mode$ Continuous | Affected$ You | AdjustLandPlays$ Unlimited | EffectZone$ Battlefield"}) {
        const AnimateSpec s = parse(kAnimate, {{"St", QString::fromUtf8(line)}});
        EXPECT_TRUE(s.isSupported()) << line << " " << s.unsupported.join(",").toStdString();
        EXPECT_EQ(s.statics, QStringList{"St"}) << line;
    }
    // A gate, an off-battlefield line or a mode the server can't read stays manual and names the mode.
    EXPECT_TRUE(
        parse(kAnimate, {{"St", "Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1 | Condition$ PlayerTurn"}})
            .isSupported());
    for (const char *line : {"Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1 | EffectZone$ Graveyard",
                             "Mode$ Continuous | Affected$ Card.Self | AdjustLandPlays$ 1"}) {
        const AnimateSpec s = parse(kAnimate, {{"St", QString::fromUtf8(line)}});
        EXPECT_FALSE(s.isSupported()) << line;
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("grants:staticAbilities.AdjustLandPlays"))) << line;
    }
}

TEST(GrantStaticAbilitiesSpecTest, CantRegenerateIsGranted)
{
    const AnimateSpec s = parse(kAnimate, {{"St", "Mode$ CantRegenerate | ValidCard$ Creature.YouCtrl"}});
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.statics, QStringList{"St"});
    // A selector the regenerate reader can't judge keeps the line manual, with the inner reason.
    const AnimateSpec damaged = parse(kAnimate, {{"St", "Mode$ CantRegenerate | ValidCard$ Creature.blockingSource"}});
    EXPECT_FALSE(damaged.isSupported());
    EXPECT_TRUE(damaged.unsupported.contains("grants:staticAbilities.CantRegenerate"));
}

TEST(GrantStaticAbilitiesSpecTest, OtherReceiverWithSvarIsRefused)
{
    const QMap<QString, QString> svars{{"St", "Mode$ CantAttack | ValidCard$ Creature.powerGTX"},
                                       {"X", "Count$ValidHand Card.YouOwn"}};
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | staticAbilities$ St", svars).isSupported());
    for (const char *ability : {"AB$ Animate | ValidTgts$ Creature | staticAbilities$ St",
                                "DB$ Animate | Defined$ Remembered | staticAbilities$ St",
                                "DB$ AnimateAll | ValidCards$ Creature.YouCtrl | staticAbilities$ St"}) {
        const AnimateSpec s = parse(ability, svars);
        EXPECT_TRUE(s.unsupported.contains("grants:staticAbilities.svars")) << ability;
    }
}

TEST(GrantStaticAbilitiesSpecTest, UnreadModeNamesTheMode)
{
    for (const char *mode : {"MayPlay", "CantTransform", "NoCleanupDamage", "CantBlockBy+x"}) {
        const AnimateSpec s = parse(kAnimate, {{"St", QStringLiteral("Mode$ %1 | ValidCard$ Card.Self").arg(mode)}});
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("grants:staticAbilities.") + mode)) << mode;
    }
}

TEST(GrantStaticAbilitiesSpecTest, CombatStaticsOnAContinuousGrantRun)
{
    const auto grant = [](const char *line, const char *inner) {
        CardFace face;
        face.svars.insert("St", QString::fromUtf8(inner));
        return AbilityGrant::parse(ScriptAbility::parse(QString::fromUtf8(line)), face);
    };
    const AbilityGrant ok = grant("Mode$ Continuous | Affected$ Creature.YouCtrl+withTrample | AddStaticAbility$ St",
                                  "Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True");
    EXPECT_TRUE(ok.unsupported.isEmpty()) << ok.unsupported.join(",").toStdString();
    EXPECT_TRUE(ok.combatStatics);
    EXPECT_TRUE(ok.runs);
    EXPECT_FALSE(ok.otherStatics);
    EXPECT_FALSE(ok.costStatics);
    // A keyword static is not a combat one, and a mode outside the list stays refused.
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ St",
                       "Mode$ Continuous | Affected$ Card.Self | AddKeyword$ Flying")
                     .combatStatics);
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ St",
                       "Mode$ MayPlay | ValidCard$ Card.Self")
                     .combatStatics);
}
