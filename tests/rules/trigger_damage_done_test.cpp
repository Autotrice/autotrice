#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

CardFacts creature(bool youControl, bool isSource)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    facts.youControl = youControl;
    facts.isSource = isSource;
    return facts;
}

} // namespace

TEST(TriggerDamageDone, RegisteredForBothModesAndListensForDamage)
{
    const TriggerMode *mode = TriggerModeRegistry::instance().find("DamageDone");
    ASSERT_NE(mode, nullptr);
    EXPECT_EQ(TriggerModeRegistry::instance().find("DamageDoneOnce"), mode);
    EXPECT_EQ(mode->events.size(), 1);
    EXPECT_EQ(mode->events[0].event, TriggerSpec::Event::DamageDone);
}

TEST(TriggerDamageDone, SelfDealsCombatDamageToAPlayer)
{
    const TriggerSpec spec = specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                    "CombatDamage$ True | Execute$ TrigDraw | TriggerDescription$ x");
    EXPECT_TRUE(spec.supported());
    EXPECT_EQ(spec.unsupported, QStringList()) << "every parameter is understood";
    const DamageDoneSpec &dd = spec.damageDone;
    EXPECT_FALSE(dd.once);
    EXPECT_TRUE(dd.source.selfOnly);
    EXPECT_EQ(dd.source.card.matches(creature(true, true)), Match::Yes);
    EXPECT_EQ(dd.source.card.matches(creature(true, false)), Match::No);
    EXPECT_TRUE(dd.target.anyPlayer);
    EXPECT_FALSE(dd.target.cards);
    EXPECT_TRUE(dd.target.acceptsPlayer(true));
    EXPECT_TRUE(dd.target.acceptsPlayer(false));
    EXPECT_EQ(dd.combat, DamageDoneSpec::Combat::Only);
    EXPECT_EQ(dd.execute, QStringLiteral("TrigDraw"));
    EXPECT_EQ(spec.execute, QStringLiteral("TrigDraw"));
}

TEST(TriggerDamageDone, OpponentAndYouTargets)
{
    const DamageDoneSpec opp =
        specOf("Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Opponent | Execute$ X").damageDone;
    EXPECT_TRUE(opp.target.acceptsPlayer(false));
    EXPECT_FALSE(opp.target.acceptsPlayer(true));
    EXPECT_EQ(opp.source.card.matches(creature(true, false)), Match::Yes);
    EXPECT_EQ(opp.source.card.matches(creature(false, false)), Match::No);
    EXPECT_EQ(opp.combat, DamageDoneSpec::Combat::Any);

    const DamageDoneSpec alt =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player.Opponent | Execute$ X").damageDone;
    EXPECT_TRUE(alt.target.opponent);

    const DamageDoneSpec you = specOf("Mode$ DamageDone | ValidTarget$ You | Execute$ X").damageDone;
    EXPECT_TRUE(you.target.acceptsPlayer(true));
    EXPECT_FALSE(you.target.acceptsPlayer(false));
    EXPECT_TRUE(you.source.any) << "no ValidSource$: any source";
}

TEST(TriggerDamageDone, PlayerAndCardTargetAlternatives)
{
    const TriggerSpec spec =
        specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player,Planeswalker | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.damageDone.target.anyPlayer);
    EXPECT_TRUE(spec.damageDone.target.cards);
    EXPECT_FALSE(spec.damageDone.target.selfOnly);

    const DamageDoneSpec selfTarget =
        specOf("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Card.Self | Execute$ X").damageDone;
    EXPECT_TRUE(selfTarget.target.selfOnly);
    EXPECT_FALSE(selfTarget.target.acceptsPlayer(true));
}

TEST(TriggerDamageDone, NonCombatAndOptionalAndZones)
{
    const TriggerSpec spec =
        specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature | "
               "CombatDamage$ False | OptionalDecider$ You | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_EQ(spec.damageDone.combat, DamageDoneSpec::Combat::NonCombat);
    // #2541: OptionalDecider$ is read by the shared trigger-level reader into the TriggerSpec (the decider is the
    // watcher's controller), no longer into DamageDoneSpec.
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, TriggerSpec::TriggerPlayer::Watcher);

    // #2721 watches the hand; the ante zone has no watcher.
    EXPECT_TRUE(
        specOf("Mode$ DamageDone | ValidTarget$ Player | TriggerZones$ Hand | Execute$ X").unsupported.isEmpty());
    EXPECT_EQ(specOf("Mode$ DamageDone | ValidTarget$ Player | TriggerZones$ Ante | Execute$ X").unsupported,
              (QStringList{"trigger-zone:TriggerZones.Ante"}));
}

TEST(TriggerDamageDone, OnceVariantIsMarkedAndKeepsItsOwnGate)
{
    const TriggerSpec spec = specOf("Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | "
                                    "CombatDamage$ True | Execute$ X");
    EXPECT_TRUE(spec.damageDone.once);
    EXPECT_EQ(spec.mode, QStringLiteral("DamageDoneOnce"));
    EXPECT_TRUE(spec.unsupported.isEmpty());
}

TEST(TriggerDamageDone, DealtOnceIsMarkedReadsTurnAndRefusesUnknownParams)
{
    EXPECT_NE(TriggerModeRegistry::instance().find("DamageDealtOnce"), nullptr);
    const TriggerSpec spec = specOf("Mode$ DamageDealtOnce | ValidSource$ Creature.YouCtrl | CombatDamage$ True | "
                                    "PlayerTurn$ True | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(spec.damageDone.dealtOnce);
    EXPECT_FALSE(spec.damageDone.once);
    EXPECT_EQ(spec.turn, TriggerSpec::TurnFilter::YourTurn);
    EXPECT_TRUE(spec.unsupported.isEmpty());
    // #2944: AtLeastOneInstance$ is compared with each hit. A value that isn't a number, or another mode, is refused.
    const TriggerSpec instance =
        specOf("Mode$ DamageDealtOnce | ValidSource$ Card.Self | AtLeastOneInstance$ EQ2 | Execute$ X");
    EXPECT_TRUE(instance.unsupported.isEmpty()) << instance.unsupported.join(' ').toStdString();
    EXPECT_EQ(instance.damageDone.amountCompare, QStringLiteral("EQ"));
    EXPECT_EQ(instance.damageDone.amountOperand, 2);
    EXPECT_EQ(
        specOf("Mode$ DamageDealtOnce | ValidSource$ Card.Self | AtLeastOneInstance$ EQX | Execute$ X").unsupported,
        (QStringList{"trigger-param:DamageDealtOnce.AtLeastOneInstance"}));
    EXPECT_EQ(
        specOf("Mode$ DamageDoneOnce | ValidSource$ Card.Self | AtLeastOneInstance$ EQ2 | Execute$ X").unsupported,
        (QStringList{"trigger-param:DamageDoneOnce.AtLeastOneInstance"}));
    EXPECT_EQ(specOf("Mode$ DamageDealtOnce | ValidSource$ Card.Self | PlayerTurn$ False | Execute$ X").unsupported,
              (QStringList{"trigger-param:DamageDealtOnce.Turn"}));
}

TEST(TriggerDamageDone, ShapesTheServerCannotJudgeNameTheirReason)
{
    // ATTACHED-BY-VALID: EquippedBy is judged now.
    EXPECT_TRUE(specOf("Mode$ DamageDone | ValidSource$ Creature.EquippedBy | ValidTarget$ Player | Execute$ X")
                    .unsupported.isEmpty());
    // Emblems are not modelled: the alternative matches nothing and the card one still reads.
    EXPECT_TRUE(specOf("Mode$ DamageDone | ValidSource$ Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Player | Execute$ X")
                    .unsupported.isEmpty());
    // The defending player is the one combat damage to a player is dealt to, so it is read.
    const TriggerSpec defending =
        specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player.TriggeredDefendingPlayer | "
               "Execute$ X");
    EXPECT_TRUE(defending.unsupported.isEmpty());
    EXPECT_TRUE(defending.damageDone.target.triggeredDefendingPlayer);
    EXPECT_TRUE(defending.damageDone.target.acceptsPlayer(false, true));
    EXPECT_FALSE(defending.damageDone.target.acceptsPlayer(false, false));
    // Another player property stays manual, and the reason names the parameter that sent it.
    EXPECT_EQ(specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player.SomeUnreadProp | Execute$ X")
                  .unsupported,
              (QStringList{"trigger-valid:ValidTarget.Player.SomeUnreadProp"}));
    const auto atLeast = specOf("Mode$ DamageDone | ValidSource$ Card.Self | DamageAmount$ GE3 | Execute$ X");
    EXPECT_TRUE(atLeast.unsupported.isEmpty());
    EXPECT_FALSE(atLeast.damageDone.amountMatches(2));
    EXPECT_TRUE(atLeast.damageDone.amountMatches(3));
    EXPECT_EQ(specOf("Mode$ DamageDealtOnce | ValidSource$ Card.Self | DamageAmount$ GE3 | Execute$ X").unsupported,
              (QStringList{"trigger-param:DamageDealtOnce.DamageAmount"}));
    // IsPresent$ alone is the shared intervening-if gate since TRIG-COND (#282). A gate it cannot judge (PresentZone$
    // Hand) keeps the trigger manual and names each gate parameter.
    EXPECT_TRUE(
        specOf("Mode$ DamageDoneOnce | ValidTarget$ Player | IsPresent$ Creature | Execute$ X").unsupported.isEmpty());
    EXPECT_EQ(
        specOf("Mode$ DamageDoneOnce | ValidTarget$ Player | IsPresent$ Creature | PresentZone$ Hand | Execute$ X")
            .unsupported,
        (QStringList{"trigger-param:DamageDoneOnce.IsPresent", "trigger-param:DamageDoneOnce.PresentZone"}));
    EXPECT_EQ(specOf("Mode$ DamageDone | ValidTarget$ Player | CombatDamage$ Maybe | Execute$ X").unsupported,
              (QStringList{"trigger-param:DamageDone.CombatDamage"}));
    EXPECT_EQ(specOf("Mode$ DamageDone | ValidTarget$ Player | OptionalDecider$ Opponent | Execute$ X").unsupported,
              (QStringList{"trigger-param:DamageDone.OptionalDecider"}));
}

TEST(TriggerDamageDone, EveryParsedShapeListensForDamage)
{
    for (const char *line :
         {"Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ X",
          "Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Opponent | Execute$ X",
          "Mode$ DamageDone | ValidTarget$ You | Execute$ X"}) {
        const TriggerSpec spec = specOf(QString::fromLatin1(line));
        EXPECT_TRUE(spec.supported()) << line;
        EXPECT_FALSE(spec.matches(TriggerSpec::Event::Entered)) << line;
        EXPECT_TRUE(spec.matches(TriggerSpec::Event::DamageDone)) << line;
    }
}
