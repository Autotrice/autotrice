// Ability lines are made up in Forge syntax; no real card is copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>

using namespace rules;

namespace
{
AnimateSpec parse(const char *line, const QMap<QString, QString> &svars = {})
{
    return AnimateSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)), svars);
}
} // namespace

TEST(AnimateSpec, NotAnimateIsNotPresent)
{
    EXPECT_FALSE(parse("AB$ Draw | Cost$ T | NumCards$ 1").present);
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Card.Self").present);
}

TEST(AnimateSpec, SelfUntilEndOfTurn)
{
    const AnimateSpec s =
        parse("AB$ Animate | Cost$ 2 | Defined$ Self | Power$ 3 | Toughness$ 2 | Types$ Artifact,Creature,Golem | "
              "Keywords$ Flying & Haste | SpellDescription$ Becomes a creature.");
    EXPECT_TRUE(s.isSupported());
    EXPECT_FALSE(s.all);
    EXPECT_TRUE(s.defineSelf);
    EXPECT_TRUE(s.hasPower);
    EXPECT_EQ(s.power, 3);
    EXPECT_EQ(s.toughness, 2);
    EXPECT_EQ(s.types, (QStringList{"Artifact", "Creature"}));
    EXPECT_EQ(s.subTypes, (QStringList{"Golem"}));
    EXPECT_EQ(s.keywords, (QStringList{"Flying", "Haste"}));
    EXPECT_EQ(s.duration, AnimateSpec::EndOfTurn);
}

TEST(AnimateSpec, TargetedWithSelector)
{
    const AnimateSpec s =
        parse("AB$ Animate | Cost$ T | ValidTgts$ Land.YouCtrl | Power$ 4 | Toughness$ 4 | Types$ Creature,Elemental | "
              "Duration$ UntilEndOfTurn | TgtPrompt$ Select a land");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.hasTargets);
    EXPECT_FALSE(s.defineSelf);
    EXPECT_EQ(s.duration, AnimateSpec::EndOfTurn);
}

TEST(AnimateSpec, PermanentAndHostLeavesPlay)
{
    EXPECT_EQ(
        parse("SP$ Animate | ValidTgts$ Creature | Duration$ Permanent | Colors$ Blue,Red | OverwriteColors$ True")
            .duration,
        AnimateSpec::Permanent);
    const AnimateSpec s =
        parse("DB$ Animate | Defined$ Self | Power$ 1 | Toughness$ 1 | Duration$ UntilHostLeavesPlay");
    EXPECT_EQ(s.duration, AnimateSpec::UntilHostLeavesPlay);
    EXPECT_TRUE(s.isSupported());
}

TEST(AnimateSpec, ColorsAndRemovals)
{
    const AnimateSpec s =
        parse("AB$ Animate | Defined$ Self | Colors$ Colorless | OverwriteColors$ True | RemoveCardTypes$ True | "
              "RemoveCreatureTypes$ True | Duration$ Permanent");
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.colors, (QStringList{"Colorless"}));
    EXPECT_TRUE(s.overwriteColors);
    EXPECT_TRUE(s.removeCardTypes);
    EXPECT_TRUE(s.removeCreatureTypes);
    EXPECT_FALSE(s.removeSubTypes);
    EXPECT_FALSE(s.hasPower);
}

TEST(AnimateSpec, PowerFromSVar)
{
    const AnimateSpec s = parse("AB$ Animate | Defined$ Self | Power$ X | Toughness$ X | Types$ Creature",
                                {{"X", "Count$Valid Creature.YouCtrl"}});
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.powerIsExpr);
    EXPECT_TRUE(s.toughnessIsExpr);
    EXPECT_TRUE(s.powerExpr.isSupported());
}

TEST(AnimateSpec, UnknownSVarIsUnsupported)
{
    const AnimateSpec s = parse("AB$ Animate | Defined$ Self | Power$ X | Toughness$ 1");
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.unsupported.contains("svar-missing:X"));
}

TEST(AnimateSpec, AnimateAll)
{
    const AnimateSpec s = parse(
        "SP$ AnimateAll | ValidCards$ Land.YouCtrl | Power$ 2 | Toughness$ 2 | Types$ Creature | Duration$ Permanent");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.all);
    EXPECT_EQ(s.duration, AnimateSpec::Permanent);
    EXPECT_FALSE(parse("SP$ AnimateAll | Power$ 2 | Toughness$ 2").isSupported());
    EXPECT_FALSE(parse("SP$ AnimateAll | ValidCards$ Land | Defined$ Self | Power$ 2 | Toughness$ 2").isSupported());
}

TEST(AnimateSpec, AnimateAllOfATargetedPlayersPermanents)
{
    const AnimateSpec s =
        parse("AB$ AnimateAll | ValidTgts$ Player | ValidCards$ Land | Power$ 3 | Toughness$ 3 | Types$ Creature");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.all);
    EXPECT_TRUE(s.hasTargets);
    EXPECT_NE(s.targets.players, TargetSpec::None);
    EXPECT_FALSE(s.targets.hasCards);
    EXPECT_FALSE(
        parse("AB$ AnimateAll | ValidTgts$ Creature | ValidCards$ Land | Power$ 3 | Toughness$ 3").isSupported());
    EXPECT_FALSE(parse("AB$ AnimateAll | ValidTgts$ Any | ValidCards$ Land | Power$ 3 | Toughness$ 3").isSupported());
    EXPECT_FALSE(parse("AB$ AnimateAll | ValidTgts$ Player | TargetMax$ X | ValidCards$ Land | Power$ 3 | "
                       "Toughness$ 3")
                     .isSupported());
}

TEST(AnimateSpec, GrantedAbilitiesAreUnsupported)
{
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Abilities$ ABDraw | Types$ Creature")
                    .unsupported.contains("svar-missing:ABDraw"));
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | staticAbilities$ Foo | Types$ Creature")
                    .unsupported.contains("svar-missing:Foo"));
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Triggers$ TrigDmg | Types$ Creature")
                    .unsupported.contains("svar-missing:TrigDmg"));
    const AnimateSpec granted =
        parse("AB$ Animate | Defined$ Self | Triggers$ TrigDmg",
              {{"TrigDmg", "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                           "TriggerZones$ Battlefield | Execute$ TrigDraw"},
               {"TrigDraw", "DB$ Draw"}});
    EXPECT_TRUE(granted.isSupported()) << granted.unsupported.join(",").toStdString();
    EXPECT_EQ(granted.triggers, QStringList{"TrigDmg"});
    // A "when this dies" trigger of the permanent itself is granted; others dying stay manual.
    const AnimateSpec dies = parse("AB$ Animate | Defined$ Self | Triggers$ TrigDies",
                                   {{"TrigDies", "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                                 "ValidCard$ Card.Self | Execute$ TrigDraw"},
                                    {"TrigDraw", "DB$ Draw"}});
    EXPECT_TRUE(dies.isSupported()) << dies.unsupported.join(",").toStdString();
    const AnimateSpec others = parse("AB$ Animate | Defined$ Self | Triggers$ TrigDies",
                                     {{"TrigDies", "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                                   "ValidCard$ Creature.Other | Execute$ TrigDraw"},
                                      {"TrigDraw", "DB$ Draw"}});
    EXPECT_TRUE(others.unsupported.contains("grants:Triggers.leaves"));
    // A granted trigger whose body targets is supported: the target is chosen when the offer resolves.
    const AnimateSpec targeted =
        parse("AB$ Animate | Defined$ Self | Triggers$ TrigPump",
              {{"TrigPump", "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                            "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ Pump"},
               {"Pump", "DB$ Pump | ValidTgts$ Creature | KW$ Flying"}});
    EXPECT_TRUE(targeted.isSupported()) << targeted.unsupported.join(",").toStdString();
    EXPECT_FALSE(targeted.unsupported.contains("grants:Triggers.targeted"));
}

TEST(AnimateSpec, UnsupportedShapes)
{
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Duration$ Perpetual | Types$ Creature")
                    .unsupported.contains("duration:Perpetual"));
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Imprinted | Types$ Creature").isSupported());
    EXPECT_TRUE(
        parse("AB$ Animate | Defined$ Self | Types$ RememberedType").unsupported.contains("types:RememberedType"));
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Colors$ ChosenColor").chosenColor);
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Colors$ ChosenColor").isSupported());
    EXPECT_TRUE(
        parse("AB$ Animate | Defined$ Self | Colors$ ChosenColorX").unsupported.contains("colors:ChosenColorX"));
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Keywords$ Ward:2").isSupported());
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Keywords$ Ward:PayLife<2>").isSupported());
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | RemoveAllAbilities$ True").isSupported());
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | RemoveAllAbilities$ False")
                    .unsupported.contains("param:Animate.RemoveAllAbilities"));
    // ANIMATE-ATEOT: the duty rides any duration; only the actions an end step runs (#2409 added Hand; Library
    // stays manual).
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | AtEOT$ Sacrifice | Types$ Creature").isSupported());
    EXPECT_TRUE(
        parse("AB$ Animate | Defined$ Self | Types$ Creature | Duration$ Permanent | AtEOT$ Sacrifice").isSupported());
    EXPECT_EQ(parse("AB$ Animate | Defined$ Self | Types$ Creature | AtEOT$ Exile | Duration$ Permanent").atEot,
              TokenEffect::EndStep::Exile);
    EXPECT_TRUE(
        parse("AB$ Animate | Defined$ Self | Types$ Creature | Duration$ Permanent | AtEOT$ Hand").isSupported());
    EXPECT_EQ(parse("AB$ Animate | Defined$ Self | Types$ Creature | Duration$ Permanent | AtEOT$ Hand").atEot,
              TokenEffect::EndStep::ReturnToHand);
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Types$ Creature | Duration$ Permanent | AtEOT$ Library")
                    .unsupported.contains("param:Animate.AtEOT"));
    EXPECT_TRUE(parse("AB$ Animate | Defined$ Self | Types$ Creature | LeaveBattlefield$ Exile").isSupported());
    EXPECT_TRUE(parse("AB$ Animate | Types$ Creature").defineSelf); // no Defined$: the host card
    EXPECT_FALSE(parse("AB$ Animate | Defined$ Self | ValidTgts$ Creature | Types$ Creature").isSupported());
}

TEST(AnimateSpec, DefinedParentTargetIsTheChainTarget)
{
    const AnimateSpec s = parse("DB$ Animate | Defined$ ParentTarget | Power$ 1 | Toughness$ 1 | Types$ Creature");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.defineTargeted);
    EXPECT_FALSE(
        parse("DB$ Animate | Defined$ ParentTarget | ValidTgts$ Creature | Power$ 1 | Toughness$ 1").isSupported());
}

TEST(AnimateSpec, DefinedTargetedFromChain)
{
    const AnimateSpec s = parse("DB$ Animate | Defined$ Targeted | Power$ 1 | Toughness$ 1 | Types$ Creature");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.defineTargeted);
}

TEST(AnimateSpec, R1SharedDurations)
{
    const AnimateSpec next =
        parse("DB$ Animate | Defined$ Self | Power$ 1 | Toughness$ 1 | Duration$ UntilTheEndOfYourNextTurn");
    EXPECT_EQ(next.duration, AnimateSpec::UntilEndOfYourNextTurn);
    EXPECT_TRUE(next.isSupported());
    EXPECT_FALSE(next.tiedToSource());

    const AnimateSpec upkeep =
        parse("SP$ Animate | ValidTgts$ Creature | Types$ Artifact | Duration$ UntilYourNextUpkeep");
    EXPECT_EQ(upkeep.duration, AnimateSpec::UntilYourNextUpkeep);
    EXPECT_TRUE(upkeep.isSupported());

    const AnimateSpec combat = parse("SP$ Animate | ValidTgts$ Creature | Power$ 4 | Duration$ UntilEndOfCombat");
    EXPECT_EQ(combat.duration, AnimateSpec::UntilEndOfCombat);
    EXPECT_TRUE(combat.isSupported());

    const AnimateSpec host =
        parse("DB$ Animate | Defined$ Self | Power$ 1 | Toughness$ 1 | Duration$ UntilHostLeavesPlay");
    EXPECT_TRUE(host.tiedToSource());
}
