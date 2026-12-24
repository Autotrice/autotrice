// T5A-GATE-LINKGATE-CONDITION: the shared Condition* family on a chain link is the generic LinkGate's
// (link_condition.h), so every API that can carry it is judged once. Lines are made-up Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList check(const char *text)
{
    return checkAbilityLink(ScriptAbility::parse(text));
}

LinkGate gate(const char *text)
{
    return LinkGate::parse(ScriptAbility::parse(text));
}
} // namespace

TEST(LinkGateConditionTest, NamedConditionIsReadAsTheStaticGate)
{
    const LinkGate g = gate("DB$ GainLife | LifeAmount$ 2 | Condition$ Metalcraft");
    EXPECT_TRUE(g.present);
    EXPECT_EQ(g.named.named, QStringLiteral("Metalcraft"));
    EXPECT_TRUE(g.isSupported());
    EXPECT_TRUE(check("DB$ GainLife | LifeAmount$ 2 | Condition$ Metalcraft").isEmpty());
    // The resolver owns the key: the effect is judged without it.
    EXPECT_FALSE(LinkGate::without(ScriptAbility::parse("DB$ GainLife | LifeAmount$ 2 | Condition$ Metalcraft"))
                     .has(QStringLiteral("Condition")));
}

TEST(LinkGateConditionTest, AnUnreadableNamedConditionKeepsItsOwnReason)
{
    // KW-BARGAIN: the bargain cost is paid by hand, so the server asks the caster and the gate reads the answer.
    const LinkGate g = gate("DB$ GainLife | LifeAmount$ 2 | Condition$ Bargain");
    EXPECT_TRUE(g.isSupported()) << g.reasons.join(' ').toStdString();
    EXPECT_EQ(g.named.named, QStringLiteral("Bargain"));
}

TEST(LinkGateConditionTest, KickedAndOptionalCostAreTheCastTimes)
{
    // alt_cast_spec reads them from how the spell was paid; the gate leaves them alone.
    EXPECT_FALSE(gate("DB$ Draw | NumCards$ 1 | Condition$ Kicked").present);
    EXPECT_FALSE(gate("DB$ Draw | NumCards$ 1 | Condition$ OptionalCost").present);
    EXPECT_TRUE(LinkGate::without(ScriptAbility::parse("DB$ Draw | NumCards$ 1 | Condition$ Kicked"))
                    .has(QStringLiteral("Condition")));
}

TEST(LinkGateConditionTest, ConditionPhasesHoldsInTheNamedPhases)
{
    const LinkGate g = gate("DB$ GainLife | LifeAmount$ 2 | ConditionPhases$ Main1,Main2");
    EXPECT_TRUE(g.present);
    EXPECT_EQ(g.phases, (QList<int>{3, 9}));
    EXPECT_TRUE(g.isSupported());
    // A range from beginning of combat through end of combat.
    EXPECT_EQ(gate("DB$ GainLife | LifeAmount$ 2 | ConditionPhases$ BeginCombat->EndCombat").phases,
              (QList<int>{4, 5, 6, 7, 8}));
    EXPECT_TRUE(check("DB$ GainLife | LifeAmount$ 2 | ConditionPhases$ Main1,Bogus")
                    .contains(QStringLiteral("param:GainLife.ConditionPhases")));
}

TEST(LinkGateConditionTest, ConditionNotPresentIsAZeroCount)
{
    const LinkGate g = gate("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ConditionDefined$ Remembered | "
                            "ConditionNotPresent$ Card");
    EXPECT_TRUE(g.present);
    EXPECT_EQ(g.compare.op, ConditionCompare::EQ);
    EXPECT_EQ(g.compare.value, 0);
    EXPECT_EQ(g.defined.kind, DefinedSpec::Remembered);
    EXPECT_TRUE(g.isSupported());
    // Its selector is judged like any other.
    EXPECT_FALSE(
        gate("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ConditionNotPresent$ Creature.bogus").isSupported());
}

TEST(LinkGateConditionTest, ConditionPresent2AddsASecondCount)
{
    const LinkGate g = gate("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ConditionPresent$ Artifact.YouCtrl | "
                            "ConditionPresent2$ Enchantment.YouCtrl");
    EXPECT_TRUE(g.hasSecondPresence);
    EXPECT_TRUE(g.isSupported());
    // Forge reads the second count only beside the first.
    EXPECT_TRUE(check("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ConditionPresent2$ Enchantment.YouCtrl")
                    .contains(QStringLiteral("param:PutCounter.ConditionPresent2")));
}

TEST(LinkGateConditionTest, PlayerConditionReadsBothSides)
{
    const LinkGate g = gate("DB$ Tap | Defined$ Self | ConditionPlayerDefined$ TargetedController | "
                            "ConditionPlayerContains$ Player.Chosen");
    EXPECT_TRUE(g.present);
    EXPECT_EQ(g.playerDefined, QStringLiteral("TargetedController"));
    EXPECT_EQ(g.playerContains, QStringLiteral("Player.Chosen"));
    EXPECT_TRUE(g.isSupported());
    // The players this resolve remembered are read from its remembered set (#2684).
    EXPECT_TRUE(gate("DB$ Tap | Defined$ Self | ConditionPlayerDefined$ Remembered | ConditionPlayerContains$ You")
                    .isSupported());
    // A player form nothing resolves stays manual.
    EXPECT_FALSE(gate("DB$ Tap | Defined$ Self | ConditionPlayerDefined$ NoSuchPlayer | ConditionPlayerContains$ You")
                     .isSupported());
}

TEST(LinkGateConditionTest, LifeConditionComparesTheNamedPlayersLife)
{
    const LinkGate g =
        gate("DB$ ChangeZone | Origin$ Stack | Destination$ Hand | ConditionLifeTotal$ You | ConditionLifeAmount$ LTX");
    EXPECT_TRUE(g.present);
    EXPECT_EQ(g.lifeTotal, QStringLiteral("You"));
    EXPECT_EQ(g.lifeAmount.op, ConditionCompare::LT);
    EXPECT_EQ(g.lifeAmount.operandSVar, QStringLiteral("X"));
    EXPECT_TRUE(g.isSupported());
    EXPECT_TRUE(check("DB$ ChangeZone | Origin$ Stack | Destination$ Hand | ConditionLifeTotal$ You | "
                      "ConditionLifeAmount$ XX1")
                    .contains(QStringLiteral("param:ChangeZone.ConditionLifeAmount")));
}

TEST(LinkGateConditionTest, ManaNotSpentIsTheNegatedColourCheck)
{
    const LinkGate g = gate("DB$ Sacrifice | SacValid$ Self | ConditionManaNotSpent$ U");
    EXPECT_TRUE(g.present);
    EXPECT_EQ(g.manaNotNeeded, (QList<int>{0, 1, 0, 0, 0})); // W U B R G
    EXPECT_TRUE(g.isSupported());
    EXPECT_TRUE(check("DB$ Sacrifice | SacValid$ Self | ConditionManaNotSpent$ Q")
                    .contains(QStringLiteral("param:Sacrifice.ConditionManaNotSpent")));
}

TEST(LinkGateConditionTest, NoDifferentColorsNamesTheCards)
{
    const LinkGate g = gate("DB$ Destroy | Defined$ Targeted | ConditionNoDifferentColors$ Targeted | "
                            "ConditionDefined$ Targeted | ConditionPresent$ Card");
    EXPECT_TRUE(g.present);
    EXPECT_EQ(g.noDifferentColors.kind, DefinedSpec::Targeted);
    EXPECT_TRUE(g.isSupported());
    EXPECT_FALSE(gate("DB$ Destroy | Defined$ Targeted | ConditionNoDifferentColors$ Bogus").isSupported());
}

TEST(LinkGateConditionTest, TurnCombatAndZoneFamilies)
{
    EXPECT_TRUE(gate("DB$ AddPhase | ExtraPhase$ Combat | ConditionFirstCombat$ True").firstCombat);
    EXPECT_TRUE(check("DB$ AddPhase | ExtraPhase$ Combat | ConditionFirstCombat$ True").isEmpty());
    EXPECT_TRUE(gate("DB$ DealDamage | NumDmg$ 2 | ConditionOpponentTurn$ True").opponentTurn);
    // ConditionZone beside ConditionDefined is the defined read, not a zone count (Forge ignores the zone).
    const LinkGate zone = gate("DB$ Pump | Defined$ Self | ConditionDefined$ Targeted | ConditionPresent$ "
                               "Spell.Creature | ConditionZone$ Stack");
    EXPECT_TRUE(zone.isSupported());
    EXPECT_TRUE(zone.zone.isEmpty());
}

TEST(LinkGateConditionTest, WithoutStripsTheWholeFamily)
{
    const ScriptAbility link = ScriptAbility::parse(
        "DB$ GainLife | LifeAmount$ 2 | Condition$ Metalcraft | ConditionPhases$ Main1 | ConditionOpponentTurn$ True | "
        "ConditionManaNotSpent$ U | ConditionLifeTotal$ You | ConditionLifeAmount$ LTX | "
        "ConditionPlayerDefined$ You | ConditionPlayerContains$ You");
    const ScriptAbility rest = LinkGate::without(link);
    for (const QString &key : {QStringLiteral("Condition"), QStringLiteral("ConditionPhases"),
                               QStringLiteral("ConditionOpponentTurn"), QStringLiteral("ConditionManaNotSpent"),
                               QStringLiteral("ConditionLifeTotal"), QStringLiteral("ConditionLifeAmount"),
                               QStringLiteral("ConditionPlayerDefined"), QStringLiteral("ConditionPlayerContains")}) {
        EXPECT_FALSE(rest.has(key)) << key.toStdString();
    }
}

// #1911: one count can't stand for two gates. With both spellings the Condition* gate is measured but nothing
// reads the Forge keys, so the link stays manual naming them instead of silently dropping the second condition.
TEST(LinkGateConditionTest, BothPresenceSpellingsNameTheForgeKeyAndStayManual)
{
    const ScriptAbility link = ScriptAbility::parse(
        QStringLiteral("DB$ Draw | NumCards$ 1 | ConditionPresent$ Card.YouCtrl | IsPresent$ Card.YouCtrl"));
    const LinkGate g = LinkGate::parse(link);
    EXPECT_TRUE(g.present);
    EXPECT_FALSE(g.isSupported());
    EXPECT_TRUE(g.reasons.contains(QStringLiteral("param:Draw.IsPresent"))) << g.reasons.join(' ').toStdString();
    // The ConditionPresent$ gate is stripped; the Forge key stays on the link for its own parser.
    const ScriptAbility rest = LinkGate::without(link);
    EXPECT_FALSE(rest.has(QStringLiteral("ConditionPresent")));
    EXPECT_TRUE(rest.has(QStringLiteral("IsPresent")));
}

TEST(LinkGateConditionTest, ForgeCompanionKeysBesideConditionPresentAreNamed)
{
    for (const char *key : {"PresentCompare$ GE1", "PresentZone$ Graveyard", "PresentDefined$ Self"}) {
        const QString text = QStringLiteral("DB$ Draw | NumCards$ 1 | ConditionPresent$ Card.YouCtrl | %1")
                                 .arg(QString::fromLatin1(key));
        const LinkGate g = LinkGate::parse(ScriptAbility::parse(text));
        const QString name = QString::fromLatin1(key).section(QLatin1Char('$'), 0, 0).trimmed();
        EXPECT_FALSE(g.isSupported()) << key;
        EXPECT_TRUE(g.reasons.contains(QStringLiteral("param:Draw.") + name)) << g.reasons.join(' ').toStdString();
        EXPECT_TRUE(LinkGate::without(ScriptAbility::parse(text)).has(name)) << key;
    }
}

TEST(LinkGateConditionTest, ForgePresenceAloneIsMeasuredAndStripped)
{
    const ScriptAbility link =
        ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ 1 | IsPresent$ Card.YouCtrl | PresentCompare$ GE1"));
    const LinkGate g = LinkGate::parse(link);
    EXPECT_TRUE(g.present);
    EXPECT_TRUE(g.isSupported()) << g.reasons.join(' ').toStdString();
    const ScriptAbility rest = LinkGate::without(link);
    EXPECT_FALSE(rest.has(QStringLiteral("IsPresent")));
    EXPECT_FALSE(rest.has(QStringLiteral("PresentCompare")));
}

// #1924: a second compare with no second count used to be dropped at the early return (and stripped by without()),
// so the link ran as if the compare were not there.
TEST(LinkGateConditionTest, Compare2AloneStaysManualWithItsKeyNamed)
{
    const ScriptAbility link = ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ 1 | ConditionCompare2$ GE1"));
    const LinkGate g = LinkGate::parse(link);
    EXPECT_TRUE(g.present);
    EXPECT_FALSE(g.isSupported());
    EXPECT_FALSE(g.hasSecondPresence);
    EXPECT_TRUE(g.reasons.contains(QStringLiteral("param:Draw.ConditionCompare2")))
        << g.reasons.join(' ').toStdString();
    EXPECT_FALSE(LinkGate::without(link).has(QStringLiteral("ConditionCompare2")));
    // Beside a second count it is read, as before.
    EXPECT_TRUE(gate("DB$ Draw | NumCards$ 1 | ConditionPresent$ Card.YouCtrl | ConditionPresent2$ Card.YouCtrl | "
                     "ConditionCompare2$ GE1")
                    .isSupported());
}

// #1924: the set that must contain the named players is required; the empty defined form names nobody.
TEST(LinkGateConditionTest, PlayerContainsRequiresTheDefinedSet)
{
    const LinkGate g = gate("DB$ Tap | Defined$ Self | ConditionPlayerContains$ You");
    EXPECT_TRUE(g.present);
    EXPECT_FALSE(g.isSupported());
    EXPECT_EQ(g.playerContains, QStringLiteral("You"));
    EXPECT_TRUE(g.reasons.contains(QStringLiteral("param:Tap.ConditionPlayerDefined")))
        << g.reasons.join(' ').toStdString();
    EXPECT_TRUE(
        gate("DB$ Tap | Defined$ Self | ConditionPlayerDefined$ You | ConditionPlayerContains$ You").isSupported());
}

// #1924: two cards with the same colours in a different order are not "different colours": the colours are a set.
TEST(LinkGateConditionTest, ColourListsCompareAsSets)
{
    EXPECT_TRUE(LinkGate::sameColors({QStringLiteral("White"), QStringLiteral("Blue")},
                                     {QStringLiteral("Blue"), QStringLiteral("White")}));
    EXPECT_TRUE(LinkGate::sameColors({QStringLiteral("White"), QStringLiteral("White")}, {QStringLiteral("White")}));
    EXPECT_TRUE(LinkGate::sameColors({}, {}));
    EXPECT_FALSE(LinkGate::sameColors({QStringLiteral("White")}, {QStringLiteral("White"), QStringLiteral("Blue")}));
    EXPECT_FALSE(LinkGate::sameColors({QStringLiteral("White")}, {QStringLiteral("Blue")}));
}

// #1924: ConditionFirstCombat$ is the turn's first combat only: not before it, not in the main phase after it, and
// not an extra combat.
TEST(LinkGateConditionTest, FirstCombatIsJudgedFromTheCombatCount)
{
    EXPECT_FALSE(LinkGate::firstCombatHolds(0, 3)); // main phase before combat
    EXPECT_TRUE(LinkGate::firstCombatHolds(1, 4));  // beginning of combat
    EXPECT_TRUE(LinkGate::firstCombatHolds(1, 8));  // end of combat
    EXPECT_FALSE(LinkGate::firstCombatHolds(1, 9)); // main phase after it
    EXPECT_FALSE(LinkGate::firstCombatHolds(2, 5)); // a second combat
}

// #1924: the turn gates read the team relation. No team formats are modelled here, so a player's team is them.
TEST(LinkGateConditionTest, TheTurnGatesUseTheTeamRelation)
{
    EXPECT_TRUE(LinkGate::sameTeam(1, 1));
    EXPECT_FALSE(LinkGate::sameTeam(1, 2));
}

// #1974: IsPresent$ on a spell line is Forge's "Cast this spell only if ..." restriction, read by castTimingRefusal
// when the spell is cast. The resolve gate must not own it (or a board change in response skips the effect), while a
// sub-ability's presence keys are still the resolve gate's.
TEST(LinkGateConditionTest, ASpellLinesForgePresenceBelongsToTheCastReader)
{
    const ScriptAbility spell =
        ScriptAbility::parse("SP$ GainLife | LifeAmount$ 2 | IsPresent$ Creature.YouCtrl | PresentCompare$ GE1");
    EXPECT_FALSE(LinkGate::ownsForgePresence(spell));
    EXPECT_FALSE(LinkGate::parse(spell).present);
    // Nothing strips it from the link the effect runs: the cast reader is the only judge.
    EXPECT_TRUE(LinkGate::without(spell).has(QStringLiteral("IsPresent")));
    EXPECT_TRUE(LinkGate::without(spell).has(QStringLiteral("PresentCompare")));

    const ScriptAbility sub = ScriptAbility::parse("DB$ GainLife | LifeAmount$ 2 | IsPresent$ Creature.YouCtrl");
    EXPECT_TRUE(LinkGate::ownsForgePresence(sub));
    EXPECT_TRUE(LinkGate::parse(sub).present);
    EXPECT_FALSE(LinkGate::without(sub).has(QStringLiteral("IsPresent")));
}

// #1974: with both spellings on a spell line the cast reader keeps IsPresent$ and the resolve gate measures
// ConditionPresent$; neither is dropped and the link isn't refused for carrying both.
TEST(LinkGateConditionTest, ASpellLineKeepsBothPresenceSpellingsApart)
{
    const ScriptAbility link = ScriptAbility::parse(
        "SP$ GainLife | LifeAmount$ 2 | IsPresent$ Creature.YouCtrl | ConditionPresent$ Artifact.YouCtrl");
    const LinkGate gate = LinkGate::parse(link);
    EXPECT_TRUE(gate.present);
    EXPECT_TRUE(gate.isSupported()) << gate.reasons.join(' ').toStdString();
    const ScriptAbility rest = LinkGate::without(link);
    EXPECT_TRUE(rest.has(QStringLiteral("IsPresent")));
    EXPECT_FALSE(rest.has(QStringLiteral("ConditionPresent")));
}
