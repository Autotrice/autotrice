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
    for (const char *who : {"Opponent", "Player", "Remembered"}) {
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

TEST(PlayLinksSpecTest, ControllerWithACopyCastsTheCopyAsThatPlayer)
{
    EXPECT_TRUE(clean("A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBDig\n"
                      "SVar:DBDig:DB$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | "
                      "RememberChanged$ True | SubAbility$ DBPlay\n"
                      "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ ChosenPlayer | CopyCard$ True | "
                      "WithoutManaCost$ True\n"));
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

TEST(PlayLinksSpecTest, ValidIsImprintedNeedsAZone)
{
    EXPECT_TRUE(refused(
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDig\n"
        "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True | "
        "SubAbility$ DBPlay\n"
        "SVar:DBPlay:DB$ Play | Valid$ Card.IsImprinted | ValidSA$ Spell | WithoutManaCost$ True\n",
        "param:Play.Valid")); // no ValidZone$
}

TEST(PlayLinksSpecTest, ValidIsImprintedWithExiledWithSourceReadsTheSameStore)
{
    // Isochron Scepter / Panoptic Mirror: the imprinted cards are the ones exiled with the source.
    EXPECT_TRUE(clean("A:AB$ Play | Cost$ 2 T | Valid$ Card.IsImprinted+ExiledWithSource | ValidZone$ Exile | "
                      "Amount$ All | WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | CopyCard$ True\n"));
    // A negated ExiledWithSource is not the imprinted store.
    EXPECT_TRUE(refused("A:AB$ Play | Cost$ 2 T | Valid$ Card.IsImprinted+!ExiledWithSource | ValidZone$ Exile | "
                        "Amount$ All | WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | CopyCard$ True\n",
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

// --- Controller$: the owner/controller of the remembered cards, and targeted casters (R3b2 rest) ----------------

TEST(PlayLinksSpecTest, RememberedOwnerAndControllerCastTheRememberedCards)
{
    for (const char *who : {"RememberedOwner", "RememberedController"}) {
        const QString text =
            QStringLiteral("A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                           "SubAbility$ DBPlay\n"
                           "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ ") +
            QString::fromLatin1(who) + QStringLiteral(" | WithoutManaCost$ True\n");
        EXPECT_TRUE(clean(text.toLatin1().constData())) << who;
    }
}

TEST(PlayLinksSpecTest, RememberedOwnerNeedsARememberingParent)
{
    EXPECT_TRUE(refused("A:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | SubAbility$ DBPlay\n"
                        "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ RememberedOwner | "
                        "WithoutManaCost$ True\n",
                        "param:Play.Controller"));
}

TEST(PlayLinksSpecTest, TargetedControllerAndTargetedCastTheCardAParentTargeted)
{
    for (const char *who : {"TargetedController", "Targeted"}) {
        const QString text =
            QStringLiteral("A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                           "RememberChanged$ True | SubAbility$ DBPlay\n"
                           "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ ") +
            QString::fromLatin1(who) + QStringLiteral(" | WithoutManaCost$ True\n");
        EXPECT_TRUE(clean(text.toLatin1().constData())) << who;
    }
}

TEST(PlayLinksSpecTest, TargetedControllerNeedsAParentTarget)
{
    EXPECT_TRUE(refused("A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                        "SubAbility$ DBPlay\n"
                        "SVar:DBPlay:DB$ Play | Defined$ Remembered | Controller$ TargetedController | "
                        "WithoutManaCost$ True\n",
                        "param:Play.Controller"));
}

TEST(PlayLinksSpecTest, ImprintedPoolWithAControllerIsAccepted)
{
    EXPECT_TRUE(
        clean("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ TrigDig\n"
              "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
              "Imprint$ True | SubAbility$ DBPlay\n"
              "SVar:DBPlay:DB$ Play | Valid$ Card.IsImprinted+!IsRemembered+nonLand | ValidSA$ Spell | "
              "ValidZone$ Exile | Controller$ TriggeredCardController | WithoutManaCost$ True | Amount$ All\n"));
}

TEST(PlayLinksSpecTest, CopyCastByAnotherPlayerIsAccepted)
{
    EXPECT_TRUE(clean("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                      "Execute$ TrigDig\n"
                      "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                      "Imprint$ True | SubAbility$ DBPlay\n"
                      "SVar:DBPlay:DB$ Play | Valid$ Card.IsImprinted | ValidSA$ Spell | ValidZone$ Exile | "
                      "Controller$ TriggeredCardController | CopyCard$ True | WithoutManaCost$ True\n"));
}

// --- Valid$ pools: other zones and other players (R3b2 rest) -------------------------------------------------------

TEST(PlayLinksSpecTest, CommandZonePoolIsAccepted)
{
    EXPECT_TRUE(clean("T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                      "Execute$ TrigPlay | TriggerZones$ Battlefield | TriggerDescription$ x\n"
                      "SVar:TrigPlay:DB$ Play | Valid$ Card.IsCommander+YouOwn | ValidZone$ Command | "
                      "WithoutManaCost$ True | Optional$ True\n"));
}

TEST(PlayLinksSpecTest, SelfPoolInExileMayNameTheBattlefieldAsDestination)
{
    EXPECT_TRUE(clean("T:Mode$ CounterRemoved | ValidCard$ Card.Self | CounterType$ TIME | TriggerZones$ Exile | "
                      "Execute$ DBPlay | TriggerDescription$ x\n"
                      "SVar:DBPlay:DB$ Play | Valid$ Card.Self | ValidSA$ Spell | ValidZone$ Exile | "
                      "Destination$ Battlefield | WithoutManaCost$ True | Optional$ True\n"));
}

TEST(PlayLinksSpecTest, PoolOfATriggeredPlayersCardsIsAccepted)
{
    EXPECT_TRUE(clean("T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ TrigPlay | "
                      "TriggerZones$ Battlefield | TriggerDescription$ x\n"
                      "SVar:TrigPlay:DB$ Play | Valid$ Card.ControlledBy TriggeredTarget | ValidZone$ Hand | "
                      "ValidSA$ Spell | Controller$ TriggeredTarget | WithoutManaCost$ True | Optional$ True\n"));
}

TEST(PlayLinksSpecTest, TargetedPlayerPoolWithTargetedControllerIsAccepted)
{
    EXPECT_TRUE(clean("A:SP$ Play | ValidTgts$ Player.Opponent | Valid$ Card.ControlledBy Targeted | "
                      "ValidZone$ Hand | ValidSA$ Spell | Controller$ Targeted | WithoutManaCost$ True | "
                      "Amount$ All\n"));
}

TEST(PlayLinksSpecTest, RememberedExiledWithSourceCastsOnlyThoseCards)
{
    EXPECT_TRUE(clean("A:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | RememberChanged$ True | "
                      "SubAbility$ DBPlay\n"
                      "SVar:DBPlay:DB$ Play | Defined$ Remembered.ExiledWithSource | Controller$ RememberedOwner | "
                      "ValidSA$ Spell | WithoutManaCost$ True\n"));
}

TEST(PlayLinksSpecTest, SpellCastTriggerNamesTheTriggeredCardsController)
{
    EXPECT_TRUE(clean("T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player | Execute$ TrigPlay | "
                      "TriggerZones$ Battlefield | TriggerDescription$ x\n"
                      "SVar:TrigPlay:DB$ Play | Valid$ Card.IsImprinted | ValidZone$ Exile | "
                      "Controller$ TriggeredCardController | WithoutManaCost$ True | Amount$ All\n"));
}

TEST(PlayLinksSpecTest, ExileOnlyPoolWithoutAnOwnershipTermIsAccepted)
{
    EXPECT_TRUE(clean("A:AB$ Play | Valid$ Card.counters_GE1_PAGE | ValidZone$ Exile | WithoutManaCost$ True | "
                      "ValidSA$ Spell\n"));
}

// --- Defined$ Remembered.<filter> (#2620) --------------------------------------------------------------------------

TEST(PlayLinksSpecTest, AnUnreadRememberedFilterStaysRefused)
{
    const QByteArray chain = QByteArray(kDig) + "SVar:DBPlay:DB$ Play | Defined$ Remembered.!Bogus | "
                                                "WithoutManaCost$ True\n";
    EXPECT_FALSE(reasonsOf(chain.constData()).isEmpty());
}

TEST(PlayLinksSpecTest, ARememberedUnionStaysRefused)
{
    const QByteArray chain = QByteArray(kDig) + "SVar:DBPlay:DB$ Play | Defined$ Remembered & Imprinted | "
                                                "WithoutManaCost$ True\n";
    EXPECT_TRUE(refused(chain.constData(), "defined:Play.Remembered & Imprinted"))
        << reasonsOf(chain.constData()).join(QStringLiteral(", ")).toStdString();
}
