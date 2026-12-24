/** @file triggered_player_defined_test.cpp
 *  @brief TRIGGERED-PLAYER-DEFINED: Poison, RevealHand, Reveal and SkipPhase accept `Defined$ TriggeredTarget`,
 *         `TriggeredDefendingPlayer` and `TriggeredCardController` where the trigger names that player.
 *  @ingroup Tests
 */

#include <QDir>
#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kDamage = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                      "Execute$ Trig";
const char *kUnblocked = "Mode$ AttackerUnblocked | ValidCard$ Card.Self | Execute$ Trig";
const char *kTaps = "Mode$ Taps | ValidCard$ Card.AttachedBy | Execute$ Trig";
const char *kBlocked = "Mode$ AttackerBlocked | ValidCard$ Card.Self | Execute$ Trig";
const char *kEtb = "Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Trig";

AbilitySupport check(const char *trigger, const char *link)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(QString::fromLatin1(trigger)));
    face.svars.insert("Trig", QString::fromLatin1(link));
    return checkSupport(face).abilities[0];
}

AbilitySupport checkActivated(const char *link)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(QString::fromLatin1(link)));
    return checkSupport(face).abilities[0];
}
} // namespace

TEST(TriggeredPlayerDefined, SupportedWhereTheTriggerNamesThePlayer)
{
    EXPECT_TRUE(check(kDamage, "DB$ Poison | Defined$ TriggeredTarget | Num$ 2").supported);
    EXPECT_TRUE(check(kUnblocked, "DB$ Poison | Defined$ TriggeredDefendingPlayer | Num$ 1").supported);
    EXPECT_TRUE(check(kTaps, "DB$ Poison | Defined$ TriggeredCardController | Num$ 1").supported);
    EXPECT_TRUE(check(kDamage, "DB$ RevealHand | Defined$ TriggeredTarget | Look$ True").supported);
    EXPECT_TRUE(check(kBlocked, "DB$ RevealHand | Defined$ TriggeredDefendingPlayer | Look$ True").supported);
    EXPECT_TRUE(check(kDamage, "DB$ SkipPhase | Defined$ TriggeredTarget | Phase$ BeginCombat").supported);
    EXPECT_FALSE(
        check(kDamage, "DB$ Reveal | Defined$ TriggeredTarget").reasons.contains("defined:Reveal.TriggeredTarget"));
}

TEST(TriggeredPlayerDefined, WrongTriggerKeepsTheReason)
{
    EXPECT_EQ(check(kEtb, "DB$ Poison | Defined$ TriggeredTarget | Num$ 1").reasons,
              QStringList{"defined:Poison.TriggeredTarget"});
    EXPECT_EQ(check(kEtb, "DB$ Poison | Defined$ TriggeredDefendingPlayer | Num$ 1").reasons,
              QStringList{"defined:Poison.TriggeredDefendingPlayer"});
    // #2522: a DamageDone record carries the damaged player as its defending player, so this one is read.
    EXPECT_EQ(check(kDamage, "DB$ Poison | Defined$ TriggeredDefendingPlayer | Num$ 1").reasons, QStringList{});
    EXPECT_EQ(check(kEtb, "DB$ RevealHand | Defined$ TriggeredTarget").reasons,
              QStringList{"defined:RevealHand.TriggeredTarget"});
    EXPECT_EQ(check(kEtb, "DB$ SkipPhase | Defined$ TriggeredTarget | Phase$ BeginCombat").reasons,
              QStringList{"defined:SkipPhase.TriggeredTarget"});
    EXPECT_TRUE(
        check(kEtb, "DB$ Reveal | Defined$ TriggeredTarget").reasons.contains("defined:Reveal.TriggeredTarget"));
}

TEST(TriggeredPlayerDefined, TargetOfAnyThingIsNotAPlayer)
{
    // ValidTarget$ Card (or any thing) can hit a permanent: TriggeredTarget then names no player.
    const char *anyThing = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Card | Execute$ Trig";
    EXPECT_EQ(check(anyThing, "DB$ Poison | Defined$ TriggeredTarget | Num$ 1").reasons,
              QStringList{"defined:Poison.TriggeredTarget"});
}

TEST(TriggeredPlayerDefined, ActivatedAbilityKeepsTheReason)
{
    EXPECT_EQ(checkActivated("AB$ Poison | Cost$ T | Defined$ TriggeredTarget | Num$ 1").reasons,
              QStringList{"defined:Poison.TriggeredTarget"});
    EXPECT_EQ(checkActivated("SP$ RevealHand | Defined$ TriggeredDefendingPlayer").reasons,
              QStringList{"defined:RevealHand.TriggeredDefendingPlayer"});
    EXPECT_EQ(checkActivated("AB$ SkipPhase | Cost$ T | Defined$ TriggeredTarget | Phase$ BeginCombat").reasons,
              QStringList{"defined:SkipPhase.TriggeredTarget"});
}

TEST(TriggeredPlayerDefined, OppNonTriggeredTargetStaysManual)
{
    for (const char *api : {"Poison | Num$ 1", "RevealHand", "SkipPhase | Phase$ BeginCombat"}) {
        const QString link = QStringLiteral("DB$ %1 | Defined$ OppNonTriggeredTarget").arg(QLatin1String(api));
        // A damage trigger that names the damaged player reads the other opponents (automated by #1871).
        EXPECT_TRUE(check(kDamage, link.toUtf8().constData()).supported) << qPrintable(link);
        // A trigger with no damaged player still stays manual.
        const AbilitySupport s = check(kEtb, link.toUtf8().constData());
        EXPECT_FALSE(s.supported) << qPrintable(link);
        EXPECT_FALSE(s.reasons.isEmpty()) << qPrintable(link);
    }
}

TEST(TriggeredPlayerDefined, ValidTgtsLinkActsOnItsOwnTarget)
{
    // The link's own target is the subject and Defined$ is not read beside it, as in Forge (automated by #1871).
    const AbilitySupport poison = check(kDamage, "DB$ Poison | ValidTgts$ Player | Defined$ TriggeredTarget | Num$ 1");
    EXPECT_TRUE(poison.supported);
    const AbilitySupport hand = check(kDamage, "DB$ RevealHand | ValidTgts$ Player | Defined$ TriggeredTarget");
    EXPECT_TRUE(hand.supported);
}

/// The real sample scripts (read from FORGE_CARDSFOLDER; skipped when it is unset).
TEST(TriggeredPlayerDefined, RealScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to read real scripts";
    }
    const auto supported = [&](const QString &file) {
        QFile f(QDir(folder).filePath(file));
        EXPECT_TRUE(f.open(QIODevice::ReadOnly)) << qPrintable(file);
        const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
        const FaceSupport support = checkSupport(script.faces.value(0));
        for (const AbilitySupport &a : support.abilities) {
            EXPECT_TRUE(a.supported) << qPrintable(file + ": " + a.reasons.join(","));
        }
        return !support.abilities.isEmpty();
    };
    for (const char *file :
         {"f/fynn_the_fangbearer.txt", "m/marsh_viper.txt", "c/crypt_cobra.txt", "r/relic_putrescence.txt",
          "w/walker_of_secret_ways.txt", "p/port_inspector.txt", "m/merfolk_spy.txt", "b/blinding_angel.txt"}) {
        EXPECT_TRUE(supported(QString::fromLatin1(file))) << file;
    }
}
