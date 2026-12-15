// CopyPermanent exceptions on the copy (CR 707.9): AddTypes, SetPower/SetToughness, AddKeywords, NonLegendary are
// applied to the tokens as they enter; forms that cannot be applied stay manual with `copy:exceptions`.
// Scripts are made-up cards.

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
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no-ability")};
}
bool supported(const char *ability, const char *extra = "")
{
    return reasons(ability, extra).isEmpty();
}
} // namespace

TEST(CopyExceptionsSpecTest, ExceptionsOnTargetedPermanentCopy)
{
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AddTypes$ Artifact & Legendary"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | AddKeywords$ Haste & Flying"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature | SetPower$ 1 | SetToughness$ 1"));
    EXPECT_TRUE(
        supported("CopyPermanent | ValidTgts$ Creature | NonLegendary$ True | NumCopies$ 2 | AddKeywords$ Haste"));
}

TEST(CopyExceptionsSpecTest, OrthionAndVenserShapes)
{
    EXPECT_TRUE(
        supported("CopyPermanent | ValidTgts$ Creature.Other+YouCtrl | PumpKeywords$ Haste | AtEOT$ Sacrifice | "
                  "NumCopies$ 5"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Permanent.OppCtrl | NumCopies$ 2 | PumpKeywords$ Haste | "
                          "AtEOT$ Sacrifice"));
}

TEST(CopyExceptionsSpecTest, LoneSetPowerStaysManual)
{
    const QStringList r = reasons("CopyPermanent | ValidTgts$ Creature | SetPower$ 3");
    EXPECT_TRUE(r.contains(QStringLiteral("copy:exceptions"))) << r.join(',').toStdString();
}

TEST(CopyExceptionsSpecTest, TokenTargetWithExceptionsStaysManual)
{
    const QStringList r = reasons("CopyPermanent | ValidTgts$ Creature.token+YouCtrl | AddKeywords$ Haste");
    EXPECT_TRUE(r.contains(QStringLiteral("copy:exceptions"))) << r.join(',').toStdString();
}

TEST(CopyExceptionsSpecTest, PopulateWithExceptionsStaysManual)
{
    const QStringList r = reasons("CopyPermanent | Populate$ True | AddKeywords$ Haste");
    EXPECT_TRUE(r.contains(QStringLiteral("copy:exceptions"))) << r.join(',').toStdString();
}

TEST(CopyExceptionsSpecTest, RememberedTokensReadByLaterLinkStaysManual)
{
    // Jaxis, the Troublemaker shape: the later Animate link names the tokens, which do not exist while planned.
    const QStringList r =
        reasons("CopyPermanent | ValidTgts$ Creature.Other+YouCtrl | PumpKeywords$ Haste | "
                "AtEOT$ Sacrifice | RememberTokens$ True | SubAbility$ DBAnimate",
                "SVar:DBAnimate:DB$ Animate | Defined$ Remembered | Triggers$ Dies | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:Dies:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                "ValidCard$ Card.Self | Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw");
    EXPECT_TRUE(r.contains(QStringLiteral("param:CopyPermanent.RememberTokens"))) << r.join(',').toStdString();
}
