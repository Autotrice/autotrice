// R3b2: Play effect Controller$, Valid$ IsImprinted and Defined$ Remembered + Valid$ forms.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(abilities);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool refused(const char *abilities, const char *reason)
{
    return reasonsOf(abilities).contains(QString::fromLatin1(reason));
}

::testing::AssertionResult clean(const char *abilities)
{
    const QStringList r = reasonsOf(abilities);
    return r.isEmpty() ? ::testing::AssertionSuccess()
                       : ::testing::AssertionFailure() << r.join(QStringLiteral(", ")).toStdString();
}

const char *kDig = "A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                   "SubAbility$ DBPlay\n";
} // namespace

// --- Controller$ ---------------------------------------------------------------------------------------------------

TEST(PlayLinksSpecTest, ChosenPlayerCastsTheRememberedCardsAfterAChoosePlayer)
{
    EXPECT_TRUE(clean("A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBDig\n"
                      "SVar:DBDig:DB$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | "
                      "RememberChanged$ True | SubAbility$ DBPlay\n"
                      "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ ChosenPlayer | "
                      "WithoutManaCost$ True | Optional$ True\n"));
}

TEST(PlayLinksSpecTest, ChosenPlayerWithoutAChoosePlayerStaysRefused)
{
    EXPECT_TRUE(refused("A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                        "SubAbility$ DBPlay\n"
                        "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ ChosenPlayer | "
                        "WithoutManaCost$ True\n",
                        "param:Play.Controller"));
}

TEST(PlayLinksSpecTest, TriggeredPlayerNeedsATriggerThatNamesOne)
{
    const char *trigger = "T:Mode$ Phase | Phase$ Draw | ValidPlayer$ Player | Execute$ TrigDig | TriggerZones$ "
                          "Battlefield | TriggerDescription$ x\n"
                          "SVar:TrigDig:DB$ Dig | Defined$ TriggeredPlayer | DigNum$ 1 | ChangeNum$ All | "
                          "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBPlay\n"
                          "SVar:DBPlay:DB$ Play | ValidZone$ Exile | Controller$ TriggeredPlayer | "
                          "Valid$ Card.IsRemembered | ValidSA$ Spell | WithoutManaCost$ True\n";
    EXPECT_FALSE(refused(trigger, "param:Play.Controller"));
    // A spell has no triggered player.
    EXPECT_TRUE(refused("A:SP$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                        "SubAbility$ DBPlay\n"
                        "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ TriggeredPlayer | "
                        "WithoutManaCost$ True\n",
                        "param:Play.Controller"));
}

TEST(PlayLinksSpecTest, OtherControllerFormsStayRefused)
{
    for (const char *who : {"RememberedOwner", "Targeted", "TargetedController", "Opponent"}) {
        const QString text = QStringLiteral("A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | "
                                            "RememberChanged$ True | SubAbility$ DBPlay\n"
                                            "SVar:DBPlay:DB$ Play | Defined$ Remembered | WithoutManaCost$ True | "
                                            "Controller$ ") +
                             QString::fromLatin1(who) + QLatin1Char('\n');
        EXPECT_TRUE(refused(text.toLatin1().constData(), "param:Play.Controller")) << who;
    }
}

TEST(PlayLinksSpecTest, ControllerYouIsStillFine)
{
    EXPECT_TRUE(clean("A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                      "SubAbility$ DBPlay\n"
                      "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ You | WithoutManaCost$ True\n"));
}

TEST(PlayLinksSpecTest, ControllerWithACopyStaysRefused)
{
    EXPECT_TRUE(refused("A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBDig\n"
                        "SVar:DBDig:DB$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | "
                        "RememberChanged$ True | SubAbility$ DBPlay\n"
                        "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ ChosenPlayer | CopyCard$ True | "
                        "WithoutManaCost$ True\n",
                        "param:Play.Controller"));
}

// --- Valid$ IsImprinted --------------------------------------------------------------------------------------------

TEST(PlayLinksSpecTest, ValidIsImprintedCastsTheImprintedCardsFromExile)
{
    EXPECT_TRUE(clean(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDig\n"
        "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True | "
        "SubAbility$ DBPlay\n"
        "SVar:DBPlay:DB$ Play | Valid$ Card.IsImprinted | ValidSA$ Spell | ValidZone$ Exile | "
        "WithoutManaCost$ True | Optional$ True | Amount$ All\n"));
}

TEST(PlayLinksSpecTest, ValidIsImprintedNeedsAZoneAndNoExiledWithSource)
{
    EXPECT_TRUE(refused(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDig\n"
        "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True | "
        "SubAbility$ DBPlay\n"
        "SVar:DBPlay:DB$ Play | Valid$ Card.IsImprinted | ValidSA$ Spell | WithoutManaCost$ True\n",
        "param:Play.Valid")); // no ValidZone$
    EXPECT_TRUE(refused(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDig\n"
        "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True | "
        "SubAbility$ DBPlay\n"
        "SVar:DBPlay:DB$ Play | Valid$ Card.IsImprinted+ExiledWithSource | ValidSA$ Spell | "
        "ValidZone$ Exile | WithoutManaCost$ True\n",
        "param:Play.Valid"));
}

// --- Defined$ Remembered with a Valid$ filter ----------------------------------------------------------------------

TEST(PlayLinksSpecTest, RememberedWithAValidFilterCastsTheMatchingRememberedCards)
{
    EXPECT_TRUE(clean("A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                      "SubAbility$ DBPlay\n"
                      "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidZone$ Exile | "
                      "Valid$ Card.nonLand+IsRemembered | ValidSA$ Spell | WithoutManaCost$ True | Optional$ True\n"));
}

TEST(PlayLinksSpecTest, RememberedWithAFilterThatIgnoresRememberingStaysRefused)
{
    EXPECT_TRUE(refused("A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                        "SubAbility$ DBPlay\n"
                        "SVar:DBPlay:DB$ Play | Defined$ Remembered | Valid$ Card.nonLand | WithoutManaCost$ True\n",
                        "param:Play.source"));
}
