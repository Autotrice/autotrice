// t8-228 part 3: trigger parameters that name a player or decide a may, continued: OptionalDecider$,
// ValidPlayer$, TriggerController$ and CheckDefinedPlayer$ on the modes whose cards still raise them.
// Each line is the shape a real card raises; a form the server does not run yet is pinned to its exact reason so
// the gap cannot change silently.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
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

// ---------------------------------------------------------------- OptionalDecider (Apathy, Peace in Our Time, Pardic
// Dragon, Snowfall)
// The decider is recorded by the shared reader (eventparams::readOptionalDecider). The offer itself is already a
// "may" (resolve it, or move it away), so the mode only has to know the player the word names.

TEST(T8_228TriggerPlayers, PhaseOptionalDeciderReadsTheTurnPlayer)
{
    // Apathy, Peace in Our Time: "the player whose upkeep it is may ...".
    const QString line = QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedController | "
                                        "TriggerZones$ Battlefield | OptionalDecider$ TriggeredPlayer | "
                                        "Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, TriggerSpec::TriggerPlayer::TriggeredPlayer);
}

TEST(T8_228TriggerPlayers, PhaseOptionalDeciderOfAnUnknownPlayerStaysManual)
{
    const QString line = QStringLiteral("Mode$ Phase | Phase$ Upkeep | OptionalDecider$ Opponent | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:Phase.OptionalDecider"});
}

TEST(T8_228TriggerPlayers, SpellCastOptionalDeciderReadsTheCaster)
{
    // Pardic Dragon: "that player may put a time counter on CARDNAME", the player who cast the spell.
    const QString line = QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent | "
                                        "OptionalDecider$ TriggeredActivator | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, TriggerSpec::TriggerPlayer::TriggeredActivator);
}

TEST(T8_228TriggerPlayers, SpellCastOptionalDeciderOfAnUnknownPlayerStaysManual)
{
    const QString line =
        QStringLiteral("Mode$ SpellCast | ValidCard$ Card | OptionalDecider$ Opponent | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:SpellCast.OptionalDecider"});
}

TEST(T8_228TriggerPlayers, TapsForManaOptionalDeciderReadsTheTappedCardsController)
{
    // Snowfall: "Whenever an Island is tapped for mana, its controller may add an additional {U}."
    const QString line = QStringLiteral("Mode$ TapsForMana | ValidCard$ Island | OptionalDecider$ "
                                        "TriggeredCardController | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, TriggerSpec::TriggerPlayer::TriggeredCardController);
}

// ---------------------------------------------------------------- ValidPlayer (Hold the Perimeter, Noctis, Heir
// Apparent)
// A qualifier is read only by a caller that can judge it: no fact is ever guessed.

TEST(T8_228TriggerPlayers, PhaseValidPlayerReadsNotRemembered)
{
    // Hold the Perimeter: "at the beginning of each other player's first upkeep" - the bookkeeping remembers a
    // player once their first upkeep passed.
    const QString line = QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Other+!IsRemembered | "
                                        "Execute$ TrigDraw | EffectZone$ Command");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_TRUE(spec.playerNotRemembered);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.phase = 1;
    EXPECT_TRUE(rule->matches(spec, context));
    context.turnPlayerIsRemembered = true;
    EXPECT_FALSE(rule->matches(spec, context));
}

TEST(T8_228TriggerPlayers, PhaseValidPlayerReadsTheCardOwner)
{
    // Noctis, Heir Apparent: a delayed trigger waits for the next declare attackers step of the exiled card's
    // owner.
    const QString line = QStringLiteral("Mode$ Phase | Phase$ Declare Attackers | ValidPlayer$ Player.CardOwner | "
                                        "Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::CardOwner);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.phase = 5;
    EXPECT_FALSE(rule->matches(spec, context)); // no owner known: never a guess
    context.turnPlayerIsCardOwner = true;
    EXPECT_TRUE(rule->matches(spec, context));
}

// ---------------------------------------------------------------- TriggerController (Power Struggle, Khârn the
// Betrayer)

TEST(T8_228TriggerPlayers, PhaseTriggerControllerReadsTheTurnPlayer)
{
    // Power Struggle: "that player exchanges control ...", the player whose upkeep it is.
    const QString line = QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ "
                                        "Battlefield | TriggerController$ TriggeredPlayer | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse(line)).triggerController,
              TriggerSpec::TriggerPlayer::TriggeredPlayer);
}

TEST(T8_228TriggerPlayers, PhaseTriggerControllerOtherWordsStayManual)
{
    const QString line =
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | TriggerController$ Opponent | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:Phase.TriggerController"});
}

TEST(T8_228TriggerPlayers, ChangesControllerTriggerControllerReadsTheOriginalController)
{
    // Khârn the Betrayer: "When you lose control of CARDNAME, draw two cards" - the trigger belongs to the
    // controller that lost it.
    const QString line = QStringLiteral("Mode$ ChangesController | ValidCard$ Card.Self | TriggerZones$ "
                                        "Battlefield | TriggerController$ TriggeredOriginalController | "
                                        "Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse(line)).triggerController,
              TriggerSpec::TriggerPlayer::TriggeredOriginalController);
}

// ---------------------------------------------------------------- CheckDefinedPlayer (Thoughtbound Primoc, Wild
// Mammoth, Scourge of the Throne)

TEST(T8_228TriggerPlayers, PhaseCheckDefinedPlayerReadsMostType)
{
    // "if a player controls more Wizards than each other player": a unique maximum of a type count.
    const QString line = QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ "
                                        "Battlefield | CheckDefinedPlayer$ Player.withMostTypeWizardOnly | "
                                        "Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.designation, TriggerSpec::DesignationCondition::PlayerWithMostType);
    EXPECT_EQ(spec.designationType, QStringLiteral("Wizard"));
}

TEST(T8_228TriggerPlayers, AttacksCheckDefinedPlayerReadsDefenderMostLife)
{
    // Scourge of the Throne: "if it's attacking the player with the most life".
    const QString line = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | FirstAttack$ True | "
                                        "CheckDefinedPlayer$ TriggeredDefender.withMostLife | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse(line)).designation,
              TriggerSpec::DesignationCondition::DefenderHasMostLife);
}

TEST(T8_228TriggerPlayers, PhaseCheckDefinedPlayerOtherConditionsStayManual)
{
    const QString line = QStringLiteral("Mode$ Phase | Phase$ Upkeep | CheckDefinedPlayer$ "
                                        "Player.IsRemembered+counters_EQ0_Contract | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:Phase.CheckDefinedPlayer"});
}

// ---------------------------------------------------------------- Carried reasons that stay manual
// Each is documented in the PR's Still manual section with the exact thing that is missing.

TEST(T8_228TriggerPlayers, BecomeMonarchValidPlayerOfRememberedPlayerStaysManual)
{
    // Palace Jailer: "until an opponent becomes the monarch", an opponent of the remembered player. The event
    // knows who became monarch, not who the effect remembers.
    const QString line =
        QStringLiteral("Mode$ BecomeMonarch | ValidPlayer$ Player.OpponentOf Remembered | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:BecomeMonarch.ValidPlayer"});
}

TEST(T8_228TriggerPlayers, CounterAddedOnceValidPlayerStaysManualForPlayerCounters)
{
    // Brotherhood Scribe, Fabrication Module, Territorial Gorger: {E} counters go on the player, and the
    // CounterAddedOnce event is only noted for card counters, so accepting ValidPlayer$ You here would count a
    // trigger that never fires.
    const QString line =
        QStringLiteral("Mode$ CounterAddedOnce | ValidPlayer$ You | CounterType$ ENERGY | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:CounterAddedOnce.ValidPlayer"});
}
