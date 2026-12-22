// t8-226 part 1: trigger parameters that name a player (OptionalDecider$, TriggerController$) and the
// CheckDefinedPlayer$ designations the shared gate can judge. Each line is the shape a real card raises; a form the
// server does not run yet is pinned to its exact reason so the gap cannot change silently.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const QString &trigger, const QString &svar = QStringLiteral("DB$ Draw | NumCards$ 1"))
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(trigger));
    face.svars.insert(QStringLiteral("TrigDraw"), svar);
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

bool supported(const QString &trigger)
{
    return reasonsOf(trigger).isEmpty();
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

} // namespace

// ---------------------------------------------------------------- TriggerController (Form of the Squirrel, Fungal
// Fortitude)
// The trigger belongs to the controller of the card that changed zone, so the offer goes on their stack whatever
// card selector the line names. The server does that for an ordinary offer too (server_trigger_offers.cpp).

TEST(T8_226TriggerPlayers, TriggerControllerReadsTheMovedCardsController)
{
    const QString line = QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                        "ValidCard$ Creature.OppCtrl | TriggerController$ TriggeredCardController | "
                                        "Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse(line)).triggerController,
              TriggerSpec::TriggerPlayer::TriggeredCardController);
}

TEST(T8_226TriggerPlayers, TriggerControllerOtherWordsStayManual)
{
    // Only the moved card's controller is read: another word names a player the offer cannot be given to.
    const QString line = QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                        "ValidCard$ Card.Self | TriggerController$ You | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:ChangesZone.TriggerController"});
}

// ---------------------------------------------------------------- OptionalDecider (Death Match, Fecundity, Lost
// Auramancers, Pandemonium)
// The decider is recorded (spec.optionalDecider) for the controller of the moved card. The offer's accept/decline is
// the may, and it goes to the watcher's controller, so the line is supported only when the moved card is provably
// theirs (`Card.Self`, `YouCtrl`); for any creature another player decides and it stays manual (#2503).

TEST(T8_226TriggerPlayers, OptionalDeciderReadsTheMovedCardsController)
{
    const QString line = QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                        "ValidCard$ Creature.YouCtrl | Execute$ TrigDraw | "
                                        "OptionalDecider$ TriggeredCardController");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.optionalDecider, TriggerSpec::TriggerPlayer::TriggeredCardController);
    EXPECT_TRUE(spec.optional);

    // Fecundity / Pandemonium: any creature's controller decides, but the watcher's controller gets the offer.
    const QString anyCreature = QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                               "ValidCard$ Creature | Execute$ TrigDraw | "
                                               "OptionalDecider$ TriggeredCardController");
    EXPECT_EQ(reasonsOf(anyCreature), QStringList{"trigger-param:ChangesZone.OptionalDecider"});
}

TEST(T8_226TriggerPlayers, OptionalDeciderOtherPlayersStayManual)
{
    const QString line = QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                        "ValidCard$ Creature | Execute$ TrigDraw | OptionalDecider$ Opponent");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:ChangesZone.OptionalDecider"});
}

// ---------------------------------------------------------------- CheckDefinedPlayer (Preacher of the Schism,
// Scourge of the Throne)
// A designation is judged beside the gate by serverrules::phaseGateHolds from the watcher's controller's side.

TEST(T8_226TriggerPlayers, AttacksCheckDefinedPlayerReadsMostLife)
{
    const QString line = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | CheckDefinedPlayer$ You.withMostLife | "
                                        "Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse(line)).designation,
              TriggerSpec::DesignationCondition::YouHaveMostLife);
}

TEST(T8_226TriggerPlayers, AttacksCheckDefinedPlayerDefenderMostLifeStaysManual)
{
    // "if it's attacking the player with the most life": the gate is judged for the watcher's controller, and the
    // attacked player is not in it yet.
    const QString line =
        QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | CheckDefinedPlayer$ TriggeredDefender.withMostLife | "
                       "Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:Attacks.CheckDefinedPlayer"});
}
