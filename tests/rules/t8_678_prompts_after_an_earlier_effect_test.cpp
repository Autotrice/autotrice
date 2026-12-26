// t8-678: a Charm that opens the chain is spliced out for the modes the caster chose, so a pick in a later mode
// pauses after the earlier mode ran (Lorehold Command, Kolaghan's Command, Rankle and Torbran, Depth Defiler).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList charmReasons(const char *spellLine, const char *svars)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Instant\nA:SP$ ") +
                         QString::fromLatin1(spellLine) + QLatin1Char('\n') + QString::fromLatin1(svars);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

const char *kCharm = "Charm | Choices$ DBA,DBB | CharmNum$ 2";
} // namespace

TEST(PromptsAfterAnEarlierEffect, ASacrificeModeAfterATokenModeIsAsked)
{
    EXPECT_TRUE(charmReasons(kCharm, "SVar:DBA:DB$ Token | TokenScript$ w_1_1_spirit | TokenOwner$ You\n"
                                     "SVar:DBB:DB$ Sacrifice | Defined$ You | SacValid$ Permanent\n")
                    .isEmpty());
}

TEST(PromptsAfterAnEarlierEffect, ADiscardModeAfterAMoveModeIsAsked)
{
    EXPECT_TRUE(charmReasons(kCharm, "SVar:DBA:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                     "ValidTgts$ Creature.YouCtrl\n"
                                     "SVar:DBB:DB$ Discard | ValidTgts$ Player | NumCards$ 1 | Mode$ TgtChoose\n")
                    .isEmpty());
}

TEST(PromptsAfterAnEarlierEffect, APickBehindAModeThatDoesNotRunStraightStaysManual)
{
    EXPECT_FALSE(charmReasons(kCharm, "SVar:DBA:DB$ FlipACoin | Defined$ You\n"
                                      "SVar:DBB:DB$ Sacrifice | Defined$ You | SacValid$ Permanent\n")
                     .isEmpty());
}

TEST(PromptsAfterAnEarlierEffect, ACharmAfterAnEarlierLinkStillRefusesThePick)
{
    // The resolver pauses only a chain it can follow from its first link, so a Charm in the middle is not spliced.
    EXPECT_TRUE(charmReasons("Draw | NumCards$ 1 | SubAbility$ DBC\n",
                             "SVar:DBC:DB$ Charm | Choices$ DBA,DBB | CharmNum$ 2\n"
                             "SVar:DBA:DB$ Token | TokenScript$ w_1_1_spirit | TokenOwner$ You\n"
                             "SVar:DBB:DB$ Sacrifice | Defined$ You | SacValid$ Permanent\n")
                    .contains(QStringLiteral("prompt:after-token")));
}

TEST(PromptsAfterAnEarlierEffect, AnOptionalPickAfterATokenStaysManual)
{
    EXPECT_TRUE(charmReasons("Token | TokenScript$ c_a_treasure_sac | SubAbility$ DBS\n",
                             "SVar:DBS:DB$ Sacrifice | SacValid$ Artifact.nonCreature | Optional$ True\n")
                    .contains(QStringLiteral("prompt:after-token")));
}
