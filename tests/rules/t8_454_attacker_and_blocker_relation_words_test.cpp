// T8-454 attacker and blocker relation words: the selector words that say who a creature attacks or
// what blocks or is blocked by the source. Each test takes one card's own script line; the cards are not
// copied. The keyword walk and the target reader carry the combat facts these words read.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}

/// An attacker whose attack is recorded: who it attacks, and who controls it.
CardFacts attacker(bool attacking, bool defenderKnown, int defenderId, int sourceControllerId)
{
    CardFacts f = creature();
    f.attacking = attacking;
    f.combat.attackingDefenderKnown = defenderKnown;
    f.combat.attackingDefenderId = defenderId;
    f.sourceControllerId = sourceControllerId;
    return f;
}

/// The veto reasons of one Continuous static line, with the face's SVars after it.
QStringList staticReasons(const QString &line, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nS:") + line + QLatin1Char('\n') + extra;
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

QStringList triggerReasons(const QString &line, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nT:") + line + QLatin1Char('\n') + extra;
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

KeywordGrant grant(const QString &line)
{
    return KeywordGrant::parse(ScriptAbility::parse(line), {}, true);
}

} // namespace

// Surveillance Phantasm: "As long as you've scried or surveilled this turn, this creature can attack as though it
// didn't have defender." The attack rule reads Count$YouScryThisTurn/Plus.Y with SVar:Y:Count$YouSurveilThisTurn,
// both measured from the turn history.
TEST(T8_454AttackerAndBlockerRelationWords, CanAttackDefenderReadsScriedOrSurveilledThisTurn)
{
    const QStringList reasons =
        staticReasons(QStringLiteral("Mode$ CanAttackDefender | ValidCard$ Card.Self | CheckSVar$ X"),
                      QStringLiteral("SVar:X:Count$YouScryThisTurn/Plus.Y\nSVar:Y:Count$YouSurveilThisTurn\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// Weathered Sentinels is the same mode with `ValidAttacked$ Player.attackedYouTheirLastTurn`: the defence is
// per defender, which the combat restriction reader has no judge for. It stays manual (named in the PR).

// Oviya, Automech Artisan / Blast-Furnace Hellkite: "Each creature that's attacking one of your opponents has
// trample / double strike." The keyword walk reads the attack's recorded defender against the source's controller.
TEST(T8_454AttackerAndBlockerRelationWords, KeywordGrantAttackingOpponentReadsTheRecordedDefender)
{
    const QString line = QStringLiteral("Mode$ Continuous | Affected$ Creature.attacking Opponent | "
                                        "AddKeyword$ Trample");
    const QStringList reasons = staticReasons(line);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
    const KeywordGrant g = grant(line);
    EXPECT_TRUE(g.supported()) << g.unsupported.join(", ").toStdString();
    EXPECT_EQ(g.affected.matches(attacker(true, true, 2, 1)), Match::Yes);
    EXPECT_EQ(g.affected.matches(attacker(true, true, 1, 1)), Match::No);
    EXPECT_EQ(g.affected.matches(attacker(true, false, -1, 1)), Match::Unknown);
    EXPECT_EQ(g.affected.matches(attacker(false, true, 2, 1)), Match::No);
}

// Curse of Hospitality: "Creatures attacking enchanted player have trample." The enchanted player is read from the
// source the Aura is attached to; the attack's defender must be that player.
TEST(T8_454AttackerAndBlockerRelationWords, KeywordGrantAttackingEnchantedPlayerReadsTheAurasPlayer)
{
    const QString line = QStringLiteral("Mode$ Continuous | Affected$ Creature.attacking EnchantedPlayer | "
                                        "AddKeyword$ Trample");
    const QStringList reasons = staticReasons(line);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
    const KeywordGrant g = grant(line);
    EXPECT_TRUE(g.supported()) << g.unsupported.join(", ").toStdString();
    CardFacts f = attacker(true, true, 3, 1);
    f.sourceEnchantedPlayerId = 3;
    EXPECT_EQ(g.affected.matches(f), Match::Yes);
    f.sourceEnchantedPlayerId = 2;
    EXPECT_EQ(g.affected.matches(f), Match::No);
    f.sourceEnchantedPlayerId = -1;
    EXPECT_EQ(g.affected.matches(f), Match::Unknown);
}

// Alms Beast: "Creatures blocking or blocked by CARDNAME have lifelink." Both source-relative combat words are read
// from the keyword walk's board, which carries the source's combat entry.
TEST(T8_454AttackerAndBlockerRelationWords, KeywordGrantReadsBlockingAndBlockedByTheSource)
{
    const QString line = QStringLiteral("Mode$ Continuous | Affected$ Creature.blockedBySource,Creature.blockingSource "
                                        "| AddKeyword$ Lifelink");
    const QStringList reasons = staticReasons(line);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
    const KeywordGrant g = grant(line);
    EXPECT_TRUE(g.supported()) << g.unsupported.join(", ").toStdString();

    CardFacts blocker = creature();
    blocker.blockingSourceKnown = true;
    blocker.blockingSource = true;
    EXPECT_EQ(g.affected.matches(blocker), Match::Yes);

    CardFacts blocked = creature();
    blocked.blockedBySourceKnown = true;
    blocked.blockedBySource = true;
    EXPECT_EQ(g.affected.matches(blocked), Match::Yes);

    // Blocks not settled: unknown, never a grant.
    EXPECT_EQ(g.affected.matches(creature()), Match::Unknown);
}

// Baneclaw Marauder: a PumpAll on the source's blockers and a dies trigger watching them. The trigger's ValidCard$
// and the effect's ValidCards$ read the source's combat relations.
TEST(T8_454AttackerAndBlockerRelationWords, SourceBlockerEffectsAndTriggersAreSupported)
{
    const QString pump = QStringLiteral("DB$ PumpAll | ValidCards$ Creature.blockingSource | NumAtt$ -1 | NumDef$ -1");
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(pump), false, nullptr).isEmpty());

    const QStringList reasons = triggerReasons(
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                       "ValidCard$ Creature.blockingSource | Execute$ TrigLoseLife | TriggerZones$ Battlefield"),
        QStringLiteral("SVar:TrigLoseLife:DB$ LoseLife | Defined$ TriggeredCardController | LifeAmount$ 1\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// Seifer, Balamb Rival: "Whenever a creature attacking one of your opponents becomes blocked by two or more
// creatures, that attacking creature gains deathtouch." The attack is read from the attacker's recorded defender
// and ValidBlockerAmount$ is a literal compare.
TEST(T8_454AttackerAndBlockerRelationWords, AttackerBlockedTriggerReadsAttackingOpponentAndBlockerAmount)
{
    const QStringList reasons = triggerReasons(
        QStringLiteral("Mode$ AttackerBlocked | ValidCard$ Creature.attacking Opponent | ValidBlocker$ Creature | "
                       "Execute$ TrigPump | ValidBlockerAmount$ GE2 | TriggerZones$ Battlefield"),
        QStringLiteral("SVar:TrigPump:DB$ Pump | Defined$ TriggeredAttacker | KW$ Deathtouch\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// Echoing Assault's `ValidTgts$ Creature.!token+attacking TriggeredAttackedTarget` is the CopyPermanent reader's
// (copy_spec.cpp is another slice's file); its `TokenAttacking$ TriggeredAttackedTarget` still needs the token
// entering the attack on the trigger's player. Named in the PR.

// Dread Wight: `RememberObjects$ Valid Creature.blockedBySource,Creature.blockingSource` is read by the Effect
// static handler, whose resolve has no combat fill. Named in the PR.
