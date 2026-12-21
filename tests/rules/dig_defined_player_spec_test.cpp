// W22-13 Dig/DigUntil Defined$ players: Triggered/Remembered/Target/Enchanted player Defined$ forms on DigUntil and Dig
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport abilityOf(const char *line, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(line) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces.value(0)).abilities.value(0);
}

AbilitySupport triggerOf(const char *trigger, const char *subLine, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nT:") + QString::fromLatin1(trigger) +
                         QStringLiteral("\nSVar:Trig:") + QString::fromLatin1(subLine) + QLatin1Char('\n') +
                         QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces.value(0)).abilities.value(0);
}
} // namespace

TEST(DigDefinedPlayerSpecTest, UnscopedPlayerFormsSupportedOnDigUntilAndDig)
{
    for (const char *who :
         {"You", "Player", "Opponent", "Player.Opponent", "Player.Other", "EnchantedPlayer", "Player.EnchantedBy",
          "EnchantedController", "EnchantedOwner", "EquippedController", "EquippedOwner"}) {
        const QString digUntil = QStringLiteral("SP$ DigUntil | Defined$ %1 | Valid$ Card.Land").arg(who);
        EXPECT_TRUE(abilityOf(digUntil.toUtf8().constData()).supported) << who;

        const QString dig =
            QStringLiteral("SP$ Dig | Defined$ %1 | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Hand").arg(who);
        EXPECT_TRUE(abilityOf(dig.toUtf8().constData()).supported) << who;
    }
}

TEST(DigDefinedPlayerSpecTest, ChosenPlayerSupportedOnlyAfterChoosePlayer)
{
    EXPECT_FALSE(abilityOf("SP$ DigUntil | Defined$ ChosenPlayer | Valid$ Card.Land").supported);
    EXPECT_FALSE(abilityOf("SP$ Dig | Defined$ ChosenPlayer | DigNum$ 3 | ChangeNum$ 1").supported);

    const AbilitySupport chosenUntil =
        abilityOf("SP$ ChoosePlayer | Choices$ Opponent | SubAbility$ DBDig",
                  "SVar:DBDig:DB$ DigUntil | Defined$ ChosenPlayer | Valid$ Card.Land | RevealedDestination$ Library");
    EXPECT_TRUE(chosenUntil.supported) << chosenUntil.reasons.join(",").toStdString();

    const AbilitySupport chosenDig = abilityOf("SP$ ChoosePlayer | Choices$ Opponent | SubAbility$ DBDig",
                                               "SVar:DBDig:DB$ Dig | Defined$ ChosenPlayer | DigNum$ 3 | ChangeNum$ 1");
    EXPECT_TRUE(chosenDig.supported) << chosenDig.reasons.join(",").toStdString();
}

TEST(DigDefinedPlayerSpecTest, RepeatEachPlayerAndRememberedControllerSupported)
{
    const AbilitySupport repeatPlayersUntil = abilityOf(
        "SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBDig",
        "SVar:DBDig:DB$ DigUntil | Defined$ Player.IsRemembered | Valid$ Card.Land | RevealRandomOrder$ True");
    EXPECT_TRUE(repeatPlayersUntil.supported) << repeatPlayersUntil.reasons.join(",").toStdString();

    const AbilitySupport repeatCardsUntil = abilityOf(
        "SP$ RepeatEach | RepeatCards$ Creature | Zone$ Battlefield | RepeatSubAbility$ DBDig",
        "SVar:DBDig:DB$ DigUntil | Defined$ RememberedController | Valid$ Card.Land | RevealRandomOrder$ True");
    EXPECT_TRUE(repeatCardsUntil.supported) << repeatCardsUntil.reasons.join(",").toStdString();

    const AbilitySupport repeatPlayersDig =
        abilityOf("SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBDig",
                  "SVar:DBDig:DB$ Dig | Defined$ Player.IsRemembered | DigNum$ 2 | ChangeNum$ 1");
    EXPECT_TRUE(repeatPlayersDig.supported) << repeatPlayersDig.reasons.join(",").toStdString();

    const AbilitySupport repeatCardsDig =
        abilityOf("SP$ RepeatEach | RepeatCards$ Creature | Zone$ Battlefield | RepeatSubAbility$ DBDig",
                  "SVar:DBDig:DB$ Dig | Defined$ RememberedController | DigNum$ 2 | ChangeNum$ 1");
    EXPECT_TRUE(repeatCardsDig.supported) << repeatCardsDig.reasons.join(",").toStdString();

    // Outside RepeatEach, RememberedPlayer and RememberedController stay manual.
    const AbilitySupport bareRemPlayer = abilityOf("SP$ DigUntil | Defined$ RememberedPlayer | Valid$ Card.Land");
    EXPECT_FALSE(bareRemPlayer.supported);
    EXPECT_TRUE(bareRemPlayer.reasons.contains(QStringLiteral("dig:player")));
    EXPECT_FALSE(abilityOf("SP$ DigUntil | Defined$ RememberedController | Valid$ Card.Land").supported);
    EXPECT_FALSE(abilityOf("SP$ Dig | Defined$ RememberedPlayer | DigNum$ 2 | ChangeNum$ 1").supported);
    EXPECT_FALSE(abilityOf("SP$ Dig | Defined$ RememberedController | DigNum$ 2 | ChangeNum$ 1").supported);
}

TEST(DigDefinedPlayerSpecTest, ChainedTargetPlayerFormsSupportedOnlyWithEarlierTarget)
{
    for (const char *who :
         {"Targeted", "TargetedPlayer", "TargetedController", "TargetedOwner", "TargetedOrController"}) {
        const QString untilSub = QStringLiteral("SVar:DBDig:DB$ DigUntil | Defined$ %1 | Valid$ Card.Land").arg(who);
        const AbilitySupport untilSup =
            abilityOf("SP$ TargetOnly | ValidTgts$ Permanent", untilSub.toUtf8().constData());
        // Check with SubAbility$ wired to DBDig.
        const AbilitySupport wiredUntil =
            abilityOf("SP$ TargetOnly | ValidTgts$ Permanent | SubAbility$ DBDig", untilSub.toUtf8().constData());
        EXPECT_TRUE(wiredUntil.supported) << who << ": " << wiredUntil.reasons.join(",").toStdString();
        Q_UNUSED(untilSup)

        const QString digSub =
            QStringLiteral("SVar:DBDig:DB$ Dig | Defined$ %1 | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Hand")
                .arg(who);
        const AbilitySupport wiredDig =
            abilityOf("SP$ TargetOnly | ValidTgts$ Permanent | SubAbility$ DBDig", digSub.toUtf8().constData());
        EXPECT_TRUE(wiredDig.supported) << who << ": " << wiredDig.reasons.join(",").toStdString();

        // Standalone without an earlier targeted link stays refused.
        EXPECT_FALSE(
            abilityOf(QStringLiteral("SP$ DigUntil | Defined$ %1 | Valid$ Card.Land").arg(who).toUtf8().constData())
                .supported)
            << who;
        EXPECT_FALSE(
            abilityOf(QStringLiteral("SP$ Dig | Defined$ %1 | DigNum$ 3 | ChangeNum$ 1").arg(who).toUtf8().constData())
                .supported)
            << who;
    }
}

TEST(DigDefinedPlayerSpecTest, TriggeredPlayerFormsFollowTriggerScope)
{
    const char *drawn = "Mode$ Drawn | ValidCard$ Card | Execute$ Trig";
    const char *taps = "Mode$ Taps | ValidCard$ Creature | Execute$ Trig";
    const char *attacks = "Mode$ Attacks | ValidCard$ Creature | Execute$ Trig";
    const char *blocked = "Mode$ AttackerBlockedByCreature | ValidCard$ Creature | Execute$ Trig";
    const char *dmgPlayer = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ Trig";
    const char *dmgCard = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Card | Execute$ Trig";
    const char *spellCast = "Mode$ SpellCast | ValidCard$ Card | Execute$ Trig";
    const char *dies =
        "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | Execute$ Trig";

    struct Case
    {
        const char *trigger;
        const char *who;
    };
    for (const Case &c : {
             Case{drawn, "TriggeredPlayer"},
             Case{taps, "TriggeredCardController"},
             Case{attacks, "TriggeredAttackingPlayer"},
             Case{attacks, "TriggeredAttackerController"},
             Case{attacks, "TriggeredDefendingPlayer"},
             Case{attacks, "TriggeredAttackedTarget"},
             Case{blocked, "TriggeredBlockerController"},
             Case{dmgPlayer, "TriggeredTarget"},
             Case{dmgPlayer, "OppNonTriggeredTarget"},
             Case{spellCast, "TriggeredActivator"},
             Case{dies, "TriggeredCardOwner"},
         }) {
        const QString until = QStringLiteral("DB$ DigUntil | Defined$ %1 | Valid$ Card.Land").arg(c.who);
        const AbilitySupport untilSup = triggerOf(c.trigger, until.toUtf8().constData());
        EXPECT_TRUE(untilSup.supported) << c.who << ": " << untilSup.reasons.join(",").toStdString();

        const QString dig =
            QStringLiteral("DB$ Dig | Defined$ %1 | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Hand").arg(c.who);
        const AbilitySupport digSup = triggerOf(c.trigger, dig.toUtf8().constData());
        EXPECT_TRUE(digSup.supported) << c.who << ": " << digSup.reasons.join(",").toStdString();
    }

    // Wrong trigger scopes stay manual.
    EXPECT_FALSE(triggerOf(dies, "DB$ DigUntil | Defined$ TriggeredPlayer | Valid$ Card.Land").supported);
    EXPECT_FALSE(triggerOf(dies, "DB$ Dig | Defined$ TriggeredAttackingPlayer | DigNum$ 3 | ChangeNum$ 1").supported);
    EXPECT_FALSE(triggerOf(dmgCard, "DB$ DigUntil | Defined$ TriggeredTarget | Valid$ Card.Land").supported);
    EXPECT_FALSE(triggerOf(dmgCard, "DB$ Dig | Defined$ TriggeredTarget | DigNum$ 3 | ChangeNum$ 1").supported);
    EXPECT_FALSE(triggerOf(attacks, "DB$ DigUntil | Defined$ TriggeredBlockerController | Valid$ Card.Land").supported);
}

TEST(DigDefinedPlayerSpecTest, UnsupportedPlayerFormsStayManual)
{
    for (const char *bad : {"TriggeredController", "NonTriggeredCardController", "NextOpponentToYourLeft",
                            "Player.Active", "BogusPlayer"}) {
        const AbilitySupport untilSup =
            abilityOf(QStringLiteral("SP$ DigUntil | Defined$ %1 | Valid$ Card.Land").arg(bad).toUtf8().constData());
        EXPECT_FALSE(untilSup.supported) << bad;
        EXPECT_TRUE(untilSup.reasons.contains(QStringLiteral("dig:player"))) << bad;

        const AbilitySupport digSup =
            abilityOf(QStringLiteral("SP$ Dig | Defined$ %1 | DigNum$ 3 | ChangeNum$ 1").arg(bad).toUtf8().constData());
        EXPECT_FALSE(digSup.supported) << bad;
        EXPECT_TRUE(digSup.reasons.contains(QStringLiteral("defined:Dig.%1").arg(bad))) << bad;
    }
}

// DR2f: the reveal family and Dig read the player an earlier targeting link chose, by the same player-API table as the
// other player effects.
TEST(DigDefinedPlayerSpecTest, RevealFamilyReadsTheChainsTargetedPlayer)
{
    const char *parent = "SP$ TargetOnly | ValidTgts$ Permanent | SubAbility$ DBR";
    for (const char *who : {"Targeted", "ParentTarget", "TargetedController"}) {
        for (const char *sub : {"DB$ RevealHand | Defined$ %1", "DB$ Reveal | Defined$ %1 | RevealValid$ Card",
                                "DB$ PeekAndReveal | Defined$ %1 | PeekAmount$ 1 | NoPeek$ True",
                                "DB$ Dig | Defined$ %1 | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Hand"}) {
            const QString link = QString::fromLatin1(sub).arg(QString::fromLatin1(who));
            if (QLatin1String(who) == QLatin1String("ParentTarget") && link.contains(QLatin1String("DB$ Dig"))) {
                continue; // no card reads Dig that way, so it is not built
            }
            const QString svar = QStringLiteral("SVar:DBR:") + link;
            const AbilitySupport chained = abilityOf(parent, svar.toUtf8().constData());
            EXPECT_TRUE(chained.supported) << link.toStdString() << ": " << chained.reasons.join(",").toStdString();

            // Without an earlier targeting link there is no player to read.
            const QString alone = QStringLiteral("SP$ ") + link.mid(4);
            EXPECT_FALSE(abilityOf(alone.toUtf8().constData()).supported) << link.toStdString();
        }
    }
}

TEST(DigDefinedPlayerSpecTest, RevealFamilyReadsTheLatestTargetedLink)
{
    // ParentTarget is the latest targeted link, so a targeting link two steps back still names it.
    EXPECT_TRUE(abilityOf("SP$ TargetOnly | ValidTgts$ Permanent | SubAbility$ DBMid",
                          "SVar:DBMid:DB$ Draw | NumCards$ 1 | SubAbility$ DBR\n"
                          "SVar:DBR:DB$ RevealHand | Defined$ ParentTarget")
                    .supported);
    // A link's own ValidTgts$ supplies Defined$ Targeted too (the target is the player it names).
    EXPECT_TRUE(abilityOf("SP$ TargetOnly | ValidTgts$ Permanent | SubAbility$ DBR",
                          "SVar:DBR:DB$ Reveal | ValidTgts$ Player | Defined$ Targeted | RevealValid$ Card")
                    .supported);
    // A player target of the link itself still works as before.
    EXPECT_TRUE(abilityOf("SP$ RevealHand | ValidTgts$ Opponent").supported);
}
