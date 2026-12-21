// TRAIN-T6-EFFECT-REMEMBER-OBJECTS-B: the TargetOnly link keeps its own targets as imprinted, so a later link of the
// same resolve reads them as `Defined$ Imprinted`. Only the forms the server can keep are read; a player target or an
// unread form stays manual with the link's own reason. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (s.abilities.size() != 1) {
        return {QStringLiteral("ability-count:%1").arg(s.abilities.size())};
    }
    return s.abilities[0].reasons;
}

bool supported(const char *ability, const char *extra = "")
{
    return reasons(ability, extra).isEmpty();
}
} // namespace

TEST(T6EffectRememberObjectsBTest, TargetOnlyImprintsItsOwnTargets)
{
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Creature | ImprintCards$ Targeted"));
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Artifact | ImprintCards$ ThisTargetedCard"));
}

TEST(T6EffectRememberObjectsBTest, ImprintedCardsFeedTheNextLink)
{
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Creature | ImprintCards$ Targeted | SubAbility$ DBMove",
                          "SVar:DBMove:DB$ ChangeZone | Defined$ Imprinted | Origin$ Battlefield | Destination$ "
                          "Exile\n"));
}

TEST(T6EffectRememberObjectsBTest, ACardTargetOnlyLinkMayImprintWhatItNamed)
{
    // No ValidTgts$: the link names the card with Defined$, and that is the card it keeps as imprinted.
    EXPECT_TRUE(supported("TargetOnly | Defined$ Self | ImprintCards$ Targeted"));
    EXPECT_TRUE(supported("TargetOnly | Defined$ TriggeredCard | ImprintCards$ ThisTargetedCard"));
}

TEST(T6EffectRememberObjectsBTest, FormsTheServerDoesNotKeepStayManual)
{
    // Only this link's own targets are kept: another set's form, a player target and a bare `You` have no card.
    EXPECT_TRUE(reasons("TargetOnly | ValidTgts$ Creature | ImprintCards$ Remembered")
                    .contains(QStringLiteral("param:TargetOnly.ImprintCards")));
    EXPECT_TRUE(reasons("TargetOnly | ValidTgts$ Opponent | ImprintCards$ Targeted")
                    .contains(QStringLiteral("param:TargetOnly.ImprintCards")));
    EXPECT_TRUE(reasons("TargetOnly | Defined$ You | ImprintCards$ Targeted")
                    .contains(QStringLiteral("param:TargetOnly.ImprintCards")));
}
