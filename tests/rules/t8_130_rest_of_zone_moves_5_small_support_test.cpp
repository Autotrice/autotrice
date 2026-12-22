// t8-130: small support-check pieces of the zone-move family: the Discard Mode$ Reveal forms (the revealing
// player's hand, chosen by the caster or by the link's target), Mill's Mode$ TgtChoose (Forge reads no Mode on a
// mill: the top cards go), and the ChangeZone alternative destination / Destroy MaxTotalTargetCMC forms that stay
// manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/paused_pick.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList spellReasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    return out;
}

bool supported(const char *ability, const char *extra = "")
{
    return spellReasons(ability, extra).isEmpty();
}

bool hasReason(const char *ability, const char *reason, const char *extra = "")
{
    return spellReasons(ability, extra).contains(QString::fromLatin1(reason));
}
} // namespace

TEST(T8_130RestOfZoneMovesSmallSupport, DiscardModeRevealFormsAreRead)
{
    // Mode$ RevealTgtChoose: the discarding player reveals their hand and the link's target picks the card.
    EXPECT_TRUE(supported("Discard | Defined$ You | ValidTgts$ Opponent | NumCards$ 1 | Mode$ RevealTgtChoose"));
    // Mode$ RevealYouChoose: the caster picks from the revealed hand.
    EXPECT_TRUE(
        supported("Discard | ValidTgts$ Opponent | NumCards$ 1 | DiscardValid$ Creature | Mode$ RevealYouChoose"));
    // A mode the server has no reader for stays manual, and a missing mode is still refused.
    EXPECT_TRUE(hasReason("Discard | Defined$ You | NumCards$ 1 | Mode$ RevealTgtDiscard", "param:Discard.Mode"));
    EXPECT_TRUE(hasReason("Discard | Defined$ You | NumCards$ 1", "param:Discard.Mode"));
}

TEST(T8_130RestOfZoneMovesSmallSupport, RevealTgtChoosePausesAfterAnEarlierLink)
{
    // The pick is one prompt (the target chooses), so it may pause like TgtChoose / RevealYouChoose.
    const ScriptAbility tgtChoose = ScriptAbility::parse(
        QStringLiteral("DB$ Discard | Defined$ You | ValidTgts$ Opponent | NumCards$ 1 | Mode$ RevealTgtChoose"));
    EXPECT_TRUE(pausedPick(tgtChoose));
    const ScriptAbility youChoose =
        ScriptAbility::parse(QStringLiteral("DB$ Discard | Defined$ Player | NumCards$ 1 | Mode$ RevealYouChoose"));
    EXPECT_TRUE(pausedPick(youChoose));
}

TEST(T8_130RestOfZoneMovesSmallSupport, MillModeTgtChooseIsRead)
{
    // Forge's Mill reads no Mode: Mode$ TgtChoose is the form the card files carry (Vicious Rumors) and the server
    // mills the top cards either way.
    EXPECT_TRUE(supported("Mill | Defined$ Player.Opponent | NumCards$ 1 | Mode$ TgtChoose"));
    EXPECT_TRUE(hasReason("Mill | Defined$ Player.Opponent | NumCards$ 1 | Mode$ Random", "param:Mill.Mode"));
}

TEST(T8_130RestOfZoneMovesSmallSupport, ChangeZoneAlternativeDestinationStaysManual)
{
    // Destination$ Battlefield with DestinationAlternative$ Hand (Illuna): the server only resolves the library
    // top/bottom alternative, so the pick stays manual.
    EXPECT_FALSE(supported("ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                           "DestinationAlternative$ Hand"));
    // A conditional alternative (DestAltSVar$, Caravan Vigil) is read when its expression is.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library | Destination$ Hand | DestinationAlternative$ Battlefield | "
                          "DestAltSVar$ X | ChangeType$ Land.Basic",
                          "SVar:X:1\n"));
    // An expression the face can't work out is not.
    EXPECT_TRUE(hasReason("ChangeZone | Origin$ Library | Destination$ Hand | DestinationAlternative$ Battlefield | "
                          "DestAltSVar$ X | ChangeType$ Land.Basic",
                          "param:ChangeZone.DestAltSVar"));
}

TEST(T8_130RestOfZoneMovesSmallSupport, DestroyMaxTotalTargetCmcIsRead)
{
    // The Destroy arm enforces the cap when it plans the targets; X is the amount paid for the spell
    // (Rampaging Yao Guai).
    EXPECT_TRUE(supported("Destroy | ValidTgts$ Artifact,Enchantment | TargetMin$ 0 | TargetMax$ 2 | "
                          "MaxTotalTargetCMC$ X",
                          "SVar:X:Count$xPaid\n"));
    EXPECT_TRUE(supported("Destroy | ValidTgts$ Artifact | MaxTotalTargetCMC$ 3"));
    // A limit the server can't work out, or one without a targeted card move, stays manual.
    EXPECT_TRUE(
        hasReason("Destroy | ValidTgts$ Artifact | MaxTotalTargetCMC$ Missing", "param:Destroy.MaxTotalTargetCMC"));
    EXPECT_TRUE(hasReason("Destroy | Defined$ Self | MaxTotalTargetCMC$ 3", "param:Destroy.MaxTotalTargetCMC"));
}
