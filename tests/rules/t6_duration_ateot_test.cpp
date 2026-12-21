// t6-duration-ateot: AtEOT duties on ChangeZone and CopyPermanent, StaticEffect animations on
// ChangeZone moves, LeaveBattlefield$ Exile on an entering permanent, and ReplaceDyingDefined forms.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}

bool supported(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}
} // namespace

TEST(T6DurationAtEot, CopyPermanentEndStepDutyNames)
{
    // The duty names Token/Animate/Pump share, not only Exile/Sacrifice/Destroy.
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AtEOT$ Exile"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AtEOT$ Sacrifice"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AtEOT$ ExileCombat"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AtEOT$ SacrificeCombat"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AtEOT$ YourSacrificeUpkeep"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AtEOT$ YourSacrifice"));
    // Nothing at the end step returns a permanent to hand.
    EXPECT_FALSE(supported("CopyPermanent | ValidTgts$ Creature | AtEOT$ Hand"));
    EXPECT_TRUE(reasons("CopyPermanent | ValidTgts$ Creature | AtEOT$ Hand").contains("param:CopyPermanent.AtEOT"));
}

TEST(T6DurationAtEot, ChangeZoneEndStepDuty)
{
    // A reanimation that leaves a duty on the returned permanent ("sacrifice it at the beginning of the next end
    // step").
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ Remembered | "
                          "GainControl$ True | AtEOT$ YourSacrifice"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                          "AtEOT$ Exile"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ Remembered | "
                           "AtEOT$ Hand"));
    EXPECT_TRUE(reasons("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ Remembered | "
                        "AtEOT$ Hand")
                    .contains("param:ChangeZone.AtEOT"));
    // Only a card that arrives on the battlefield leaves a permanent behind.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Battlefield | Destination$ Graveyard | Defined$ Remembered | "
                           "AtEOT$ Exile"));
}

TEST(T6DurationAtEot, ChangeZoneLeaveBattlefield)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                          "GainControl$ True | WithCountersType$ P1P1 | LeaveBattlefield$ Exile"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                           "LeaveBattlefield$ Hand"));
}

TEST(T6DurationAtEot, ChangeZoneDurationUntilHostLeaves)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                          "ValidTgts$ Permanent | Duration$ UntilHostLeavesPlay"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Hand | Destination$ Exile | ValidTgts$ Opponent | Chooser$ You | "
                          "ChangeType$ Card.nonLand | ChangeNum$ 1 | Duration$ UntilHostLeavesPlay"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Graveyard | Destination$ Hand | Defined$ Remembered | "
                           "Duration$ UntilHostLeavesPlay"));
}

TEST(T6DurationAtEot, ChangeZoneStaticEffect)
{
    // A permanent animation applied to the moved card: a type and a colour.
    EXPECT_TRUE(supported("ChangeZone | Defined$ ChosenCard | Origin$ Graveyard | Destination$ Battlefield | "
                          "GainControl$ True | StaticEffect$ Animate",
                          "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Vampire | "
                          "AddColor$ Black\n"));
    // Losing all abilities is an animation the spec reads.
    EXPECT_TRUE(supported("ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Graveyard | "
                          "Destination$ Battlefield | StaticEffect$ Animate",
                          "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Skeleton | "
                          "RemoveAllAbilities$ True\n"));
    // #2268: the imprinted or remembered card from a graveyard gets it too (planCards on the server).
    EXPECT_TRUE(supported("ChangeZone | Defined$ Imprinted | Origin$ Graveyard | Destination$ Battlefield | "
                          "StaticEffect$ Animate",
                          "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Zombie\n"));
    // (A lone Remembered link has no producer of its own; only the StaticEffect$ reason matters here.)
    EXPECT_FALSE(reasons("ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Battlefield | "
                         "StaticEffect$ Animate",
                         "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Zombie\n")
                     .contains("param:ChangeZone.StaticEffect"));
    // From the battlefield the server refuses those forms, so they stay manual.
    for (const char *defined : {"Remembered", "Imprinted", "ChosenCard"}) {
        const QByteArray ability = QByteArray("ChangeZone | Defined$ ") + defined +
                                   " | Origin$ Battlefield | Destination$ Battlefield | StaticEffect$ Animate";
        EXPECT_TRUE(reasons(ability.constData(),
                            "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Zombie\n")
                        .contains("param:ChangeZone.StaticEffect"))
            << defined;
    }
    // A granted static ability is not an animation the server applies.
    EXPECT_FALSE(supported("ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Graveyard | "
                           "Destination$ Battlefield | StaticEffect$ Animate",
                           "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | "
                           "AddStaticAbility$ STAura\n"));
}

TEST(T6DurationAtEot, DealDamageReplaceDyingDefined)
{
    // A Valid$ suffix on the target form names the creatures among the targets.
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Any | NumDmg$ 3 | ReplaceDyingDefined$ ThisTargetedCard.Creature"));
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Creature | NumDmg$ 3 | ReplaceDyingDefined$ Targeted"));
}
