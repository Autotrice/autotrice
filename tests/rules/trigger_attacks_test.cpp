#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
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

TEST(TriggerAttacks, SelfAttackTriggerParsesAndIsSupported)
{
    const TriggerSpec spec = specOf("Mode$ Attacks | ValidCard$ Card.Self | OptionalDecider$ You | Execute$ TrigX | "
                                    "TriggerDescription$ Whenever this attacks, you may do a thing.");
    EXPECT_EQ(spec.event, TriggerSpec::Event::Attacks);
    EXPECT_TRUE(spec.selfOnly);
    EXPECT_TRUE(spec.attacks.selfOnly);
    EXPECT_TRUE(spec.attacks.optional);
    EXPECT_FALSE(spec.attacks.declaredBatch);
    EXPECT_EQ(spec.attacks.execute, QStringLiteral("TrigX"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << "Mode$ Attacks is offered by the server";
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Attacks));
    EXPECT_TRUE(spec.attacks.unsupported.isEmpty());
}

TEST(TriggerAttacks, WatcherSelectorIsJudgedAgainstTheAttacker)
{
    const TriggerSpec spec =
        specOf("Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigX");
    EXPECT_FALSE(spec.selfOnly);
    EXPECT_TRUE(spec.attacks.unsupported.isEmpty());
    EXPECT_EQ(spec.attacks.attackers.matches(creature(true, false)), Match::Yes);
    EXPECT_EQ(spec.attacks.attackers.matches(creature(false, false)), Match::No);
    EXPECT_EQ(
        specOf("Mode$ Attacks | ValidCard$ Creature.Self | Execute$ X").attacks.attackers.matches(creature(true, true)),
        Match::Yes);
}

TEST(TriggerAttacks, AttackedAndAloneAreParsed)
{
    const TriggerSpec spec = specOf("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ You,Planeswalker.YouCtrl | "
                                    "Alone$ True | Execute$ X");
    EXPECT_TRUE(spec.attacks.unsupported.isEmpty());
    EXPECT_TRUE(spec.attacks.alone);
    using Kind = AttackTargets::Kind;
    EXPECT_TRUE(spec.attacks.attacked.accepts(Kind::Player, true));
    EXPECT_FALSE(spec.attacks.attacked.accepts(Kind::Player, false));
    EXPECT_TRUE(spec.attacks.attacked.accepts(Kind::Planeswalker, true));
    EXPECT_FALSE(spec.attacks.attacked.accepts(Kind::Planeswalker, false));

    const TriggerSpec opp = specOf("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player.Opponent | Execute$ X");
    EXPECT_TRUE(opp.attacks.unsupported.isEmpty());
    EXPECT_TRUE(opp.attacks.attacked.accepts(AttackTargets::Kind::Player, false));
    EXPECT_FALSE(opp.attacks.attacked.accepts(AttackTargets::Kind::Player, true));
    EXPECT_FALSE(opp.attacks.attacked.accepts(AttackTargets::Kind::Planeswalker, false));

    const TriggerSpec any = specOf("Mode$ Attacks | ValidCard$ Card.Self | Execute$ X");
    EXPECT_TRUE(any.attacks.attacked.accepts(AttackTargets::Kind::Planeswalker, false));
    EXPECT_FALSE(any.attacks.alone);

    const TriggerSpec anyPlayer = specOf("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player | Execute$ X");
    EXPECT_TRUE(anyPlayer.attacks.attacked.accepts(AttackTargets::Kind::Player, true));
    EXPECT_FALSE(anyPlayer.attacks.attacked.accepts(AttackTargets::Kind::Planeswalker, true));
}

TEST(TriggerAttacks, AttackersDeclaredBatch)
{
    const TriggerSpec spec =
        specOf("Mode$ AttackersDeclared | AttackingPlayer$ You | ValidAttackers$ Creature.YouCtrl | "
               "AttackedTarget$ Opponent,Planeswalker.OppCtrl | Execute$ X");
    EXPECT_EQ(spec.event, TriggerSpec::Event::AttackersDeclared);
    EXPECT_TRUE(spec.attacks.declaredBatch);
    EXPECT_TRUE(spec.attacks.unsupported.isEmpty());
    EXPECT_EQ(spec.attacks.attackingPlayer, AttacksSpec::Who::You);
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.attacks.attacked.accepts(AttackTargets::Kind::Player, false));
    EXPECT_TRUE(spec.attacks.attacked.accepts(AttackTargets::Kind::Planeswalker, false));
    EXPECT_FALSE(spec.attacks.attacked.accepts(AttackTargets::Kind::Planeswalker, true));

    const TriggerSpec bare = specOf("Mode$ AttackersDeclared | AttackingPlayer$ Player.Opponent | Execute$ X");
    EXPECT_TRUE(bare.attacks.unsupported.isEmpty()) << "no ValidAttackers means any attacker";
    EXPECT_EQ(bare.attacks.attackingPlayer, AttacksSpec::Who::Opponent);
    EXPECT_EQ(bare.attacks.attackers.matches(creature(false, false)), Match::Yes);
}

TEST(TriggerAttacks, UnsupportedShapesNameTheirReason)
{
    auto reasons = [](const QString &line) { return specOf(line).attacks.unsupported; };
    // TRIGGER-VALID-SADDLE: IsSaddled is judged for Mode$ Attacks. A batch or a multi-alternative selector reads it as
    // the generic saddled-this-turn card fact (automated by #1975).
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Card.Self+IsSaddled | Execute$ X").isEmpty());
    EXPECT_TRUE(reasons("Mode$ AttackersDeclared | ValidAttackers$ Card.Self+IsSaddled | Execute$ X").isEmpty());
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Card.Self+IsSaddled,Creature.YouCtrl | Execute$ X").isEmpty());
    // ATTACHED-BY-VALID: EquippedBy is judged now.
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Card.EquippedBy | Execute$ X").isEmpty());
    EXPECT_EQ(reasons("Mode$ Attacks | Execute$ X"), QStringList{"valid:(none)"});
    EXPECT_EQ(reasons("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player.controlsLand_GE8 | Execute$ X"),
              QStringList{"trigger-param:Attacks.Attacked"});
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Battle | Execute$ X").isEmpty());
    EXPECT_EQ(reasons("Mode$ Attacks | ValidCard$ Card.Self | IsPresent$ Creature | Execute$ X"),
              QStringList{"trigger-param:Attacks.IsPresent"});
    EXPECT_EQ(reasons("Mode$ Attacks | ValidCard$ Card.Self | CheckSVar$ X | SVarCompare$ GE3 | Execute$ X"),
              (QStringList{"trigger-param:Attacks.CheckSVar", "trigger-param:Attacks.SVarCompare"}));
    EXPECT_EQ(reasons("Mode$ Attacks | ValidCard$ Card.Self | Alone$ False | Execute$ X"),
              QStringList{"trigger-param:Attacks.Alone"});
    EXPECT_EQ(reasons("Mode$ Attacks | ValidCard$ Card.Self | OptionalDecider$ TriggeredAttackingPlayer | Execute$ X"),
              QStringList{"trigger-param:Attacks.OptionalDecider"});
    // A watcher may sit in exile too (TriggerZones$ Exile), or in the hand (#2721); the ante zone stays manual.
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Exile | Execute$ X").isEmpty());
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Hand | Execute$ X").isEmpty());
    EXPECT_EQ(reasons("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Ante | Execute$ X"),
              QStringList{"trigger-zone:TriggerZones.Ante"});
    EXPECT_TRUE(
        reasons("Mode$ Attacks | ValidCard$ Card.IsCommander+YouOwn | TriggerZones$ Graveyard | Execute$ X").isEmpty());
    EXPECT_EQ(reasons("Mode$ AttackersDeclared | ValidAttackers$ Creature | ValidAttackersAmount$ Many | Execute$ X"),
              QStringList{"trigger-param:AttackersDeclared.ValidAttackersAmount"});
    EXPECT_TRUE(reasons("Mode$ AttackersDeclared | ValidAttackers$ Creature | ValidAttackersAmount$ GE3 | Execute$ X")
                    .isEmpty());
    EXPECT_EQ(reasons("Mode$ AttackersDeclared | AttackingPlayer$ Creature.YouCtrl | Execute$ X"),
              QStringList{"trigger-param:AttackersDeclared.AttackingPlayer"});
    // t8-947 (#4342): an AttackedTarget$ life comparison against an SVar is answered by the server; EQ stays manual.
    EXPECT_TRUE(reasons("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX | Execute$ X").isEmpty());
    EXPECT_EQ(reasons("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeEQX | Execute$ X"),
              QStringList{"trigger-param:AttackersDeclaredOneTarget.AttackedTarget"});
}

TEST(TriggerAttacks, BattleTargetIsAcceptedOnlyWhenListed)
{
    using Kind = AttackTargets::Kind;
    const TriggerSpec battle = specOf("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Battle | Execute$ X");
    EXPECT_TRUE(battle.attacks.attacked.accepts(Kind::Battle, false));
    EXPECT_FALSE(battle.attacks.attacked.accepts(Kind::Player, true));
    EXPECT_FALSE(battle.attacks.attacked.accepts(Kind::Planeswalker, true));
    const TriggerSpec player = specOf("Mode$ Attacks | ValidCard$ Card.Self | Attacked$ Player | Execute$ X");
    EXPECT_FALSE(player.attacks.attacked.accepts(Kind::Battle, false));
    const TriggerSpec mixed = specOf("Mode$ AttackersDeclared | AttackedTarget$ You,Battle | Execute$ X");
    EXPECT_TRUE(mixed.attacks.unsupported.isEmpty());
    EXPECT_TRUE(mixed.attacks.attacked.accepts(Kind::Battle, false));
}

TEST(TriggerAttacks, OtherAttackModesStayUnsupported)
{
    EXPECT_TRUE(specOf("Mode$ AttackersDeclaredOneTarget | Execute$ X").unsupported.isEmpty());
    EXPECT_EQ(specOf("Mode$ AttackersDeclaredOneTarget | Execute$ X").event,
              TriggerSpec::Event::AttackersDeclaredOneTarget);
    EXPECT_EQ(specOf("Mode$ Attacks | ValidCard$ Card.Self | Execute$ X").event, TriggerSpec::Event::Attacks);
}

TEST(TriggerAttacks, SaddledAttackerNeedsTheSaddledMarker)
{
    const TriggerSpec spec = specOf("Mode$ Attacks | ValidCard$ Card.Self+IsSaddled | Execute$ X");
    EXPECT_TRUE(spec.selfOnly);
    EXPECT_TRUE(spec.attacks.selfState.saddled);
    EXPECT_FALSE(spec.attacks.selfState.castByYou);
    CardFacts facts = creature(true, true);
    EXPECT_FALSE(spec.attacks.selfState.matches(facts));
    facts.keywords.append(TriggerSelfState::saddledMarker());
    EXPECT_TRUE(spec.attacks.selfState.matches(facts));
}

TEST(TriggerAttacks, SelfStateIsLiftedOutOfASingleAlternative)
{
    TriggerSelfState state;
    EXPECT_EQ(TriggerSelfState::strip("Card.Self+wasCastByYou", state), QStringLiteral("Card.Self"));
    EXPECT_TRUE(state.castByYou);
    EXPECT_EQ(TriggerSelfState::strip("Creature.IsSaddled+YouCtrl", state), QStringLiteral("Creature.YouCtrl"));
    EXPECT_TRUE(state.saddled);
    EXPECT_EQ(TriggerSelfState::strip("Card.Self", state), QStringLiteral("Card.Self"));
    EXPECT_FALSE(state.any());
    EXPECT_EQ(TriggerSelfState::strip("Card.Self+wasCastByYou,Creature.YouCtrl", state),
              QStringLiteral("Card.Self+wasCastByYou,Creature.YouCtrl"));
    EXPECT_FALSE(state.any()) << "alternatives are left to ValidSelector, which refuses the term";
    CardFacts facts = creature(true, true);
    TriggerSelfState cast;
    cast.castByYou = true;
    EXPECT_FALSE(cast.matches(facts));
    facts.keywords.append(TriggerSelfState::castMarker());
    EXPECT_TRUE(cast.matches(facts));
    facts.youControl = false;
    EXPECT_FALSE(cast.matches(facts));
}

// G2: every life comparison reads through LifeComparison. The general reader takes all six operators and any operand;
// AttackedTarget$ keeps today's narrower set (an ordering against an SVar name), and the server's answer compares the
// attacked player's life the same way the count tests do.
TEST(TriggerAttacks, LifeComparisonIsOneSharedReader)
{
    const std::optional<LifeComparison> gt = LifeComparison::parse(QStringLiteral("lifeGTX"));
    ASSERT_TRUE(gt.has_value());
    EXPECT_EQ(gt->op, QStringLiteral("GT"));
    EXPECT_EQ(gt->operand, QStringLiteral("X"));
    const std::optional<LifeComparison> eq = LifeComparison::parse(QStringLiteral("lifeEQ13"));
    ASSERT_TRUE(eq.has_value());
    EXPECT_EQ(eq->op, QStringLiteral("EQ"));
    EXPECT_EQ(eq->operand, QStringLiteral("13"));
    EXPECT_FALSE(LifeComparison::parse(QStringLiteral("lifeGT")).has_value());
    EXPECT_FALSE(LifeComparison::parse(QStringLiteral("lifeXX3")).has_value());
    EXPECT_FALSE(LifeComparison::parse(QStringLiteral("isMonarch")).has_value());

    const auto holds = [](const char *op, int life, int against) {
        return LifeComparison{QString::fromLatin1(op), QStringLiteral("X")}.holds(life, against);
    };
    EXPECT_TRUE(holds("GT", 11, 10));
    EXPECT_FALSE(holds("GT", 10, 10));
    EXPECT_TRUE(holds("GE", 10, 10));
    EXPECT_FALSE(holds("GE", 9, 10));
    EXPECT_TRUE(holds("LT", 9, 10));
    EXPECT_FALSE(holds("LT", 10, 10));
    EXPECT_TRUE(holds("LE", 10, 10));
    EXPECT_FALSE(holds("LE", 11, 10));
    EXPECT_TRUE(holds("EQ", 10, 10));
    EXPECT_FALSE(holds("EQ", 9, 10));
    EXPECT_TRUE(holds("NE", 9, 10));
    EXPECT_FALSE(holds("NE", 10, 10));

    // Today's AttackedTarget$ set, pinned: the orderings against an SVar name, nothing else.
    for (const char *prop : {"lifeGTX", "lifeGEX", "lifeLTX", "lifeLEX", "lifeGT_Low2"}) {
        EXPECT_TRUE(AttackTargets::isLifeProp(QString::fromLatin1(prop))) << prop;
    }
    for (const char *prop : {"lifeEQX", "lifeNEX", "lifeGT3", "lifeLE3", "lifeGTCount$YourLifeTotal", "lifeGT"}) {
        EXPECT_FALSE(AttackTargets::isLifeProp(QString::fromLatin1(prop))) << prop;
    }
    EXPECT_EQ(specOf("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeGTX | Execute$ X")
                  .attacks.attacked.lifeProps(),
              QStringList{QStringLiteral("lifeGTX")});
    EXPECT_FALSE(specOf("Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent.lifeEQX | Execute$ X")
                     .attacks.unsupported.isEmpty());
}
