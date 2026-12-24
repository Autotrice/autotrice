// T5-DEFPLAYER-TRIGGERED: the Triggered* player words a trigger's event record supplies
// (TriggeredTargetController, TriggeredCardOpponent, NonTriggeredCardController/Owner, TriggeredAttackerOwner,
// TriggeredDefender, AttackingPlayer, TriggeredSourcesController/TriggeredSourceSAController) and the
// `X & You` combinations of them, parsed once by PlayerSpec and judged against the trigger's TriggerScope.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;
using Kind = rules::PlayerSpec::Kind;

namespace
{

const char *kDamage = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ Trig";
const char *kDamageCard = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature | Execute$ Trig";
const char *kAttacks = "Mode$ Attacks | ValidCard$ Card.Self | Execute$ Trig";
const char *kAttackersDeclared = "Mode$ AttackersDeclared | AttackingPlayer$ Player | Execute$ Trig";
const char *kSpellCast = "Mode$ SpellCast | ValidCard$ Card | Execute$ Trig";
const char *kDies = "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                    "Execute$ Trig";
const char *kBecomesTarget = "Mode$ BecomesTarget | ValidSource$ SpellAbility.OppCtrl | ValidTarget$ Card.Self | "
                             "Execute$ Trig";
const char *kAttached = "Mode$ Attached | ValidSource$ Aura | ValidTarget$ Card.Self | Execute$ Trig";
const char *kBlockedBy =
    "Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocker$ Creature | Execute$ Trig";

AbilitySupport check(const char *trigger, const char *link)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(QString::fromLatin1(trigger)));
    face.svars.insert("Trig", QString::fromLatin1(link));
    return checkSupport(face).abilities[0];
}

QString joined(const AbilitySupport &s)
{
    return s.reasons.join(QStringLiteral(", "));
}

bool refusedWith(const AbilitySupport &s, const char *reason)
{
    return s.reasons.contains(QString::fromLatin1(reason));
}

} // namespace

TEST(DefPlayerTriggered, PlayerSpecReadsTheTriggeredForms)
{
    EXPECT_EQ(PlayerSpec::parse("TriggeredTargetController").kind, Kind::TriggeredTargetController);
    EXPECT_EQ(PlayerSpec::parse("TriggeredCardOpponent").kind, Kind::TriggeredCardOpponent);
    EXPECT_EQ(PlayerSpec::parse("NonTriggeredCardController").kind, Kind::NonTriggeredCardController);
    EXPECT_EQ(PlayerSpec::parse("NonTriggeredCardOwner").kind, Kind::NonTriggeredCardOwner);
    EXPECT_EQ(PlayerSpec::parse("TriggeredAttackerOwner").kind, Kind::TriggeredAttackerOwner);
    // Spellings of forms an earlier slice already read.
    EXPECT_EQ(PlayerSpec::parse("TriggeredDefender").kind, Kind::TriggeredDefendingPlayer);
    EXPECT_EQ(PlayerSpec::parse("AttackingPlayer").kind, Kind::TriggeredAttackerController);
    EXPECT_EQ(PlayerSpec::parse("TriggeredAttackingPlayer").kind, Kind::TriggeredAttackerController);
    EXPECT_EQ(PlayerSpec::parse("TriggeredSourcesController").kind, Kind::TriggeredSourceController);
    EXPECT_EQ(PlayerSpec::parse("TriggeredSourceSAController").kind, Kind::TriggeredSourceController);
}

TEST(DefPlayerTriggered, CombinedPartsAreEveryPlayerTheyName)
{
    const PlayerSpec both = PlayerSpec::parse("You & TriggeredTarget");
    EXPECT_EQ(both.kind, Kind::Combined);
    ASSERT_EQ(both.parts.size(), 2);
    EXPECT_EQ(both.parts[0].kind, Kind::You);
    EXPECT_EQ(both.parts[1].kind, Kind::TriggeredTarget);
    EXPECT_TRUE(both.usesTriggered());
    // A combination with a form no reader knows is not a combination the server can name.
    EXPECT_EQ(PlayerSpec::parse("You & Mystery").kind, Kind::Unsupported);
}

TEST(DefPlayerTriggered, TheRecordSuppliesEachFormWhereItsTriggerFillsIt)
{
    // The controller of the thing the trigger's effect was aimed at: a damaged player or permanent, a host.
    EXPECT_TRUE(check(kDamage, "DB$ DealDamage | Defined$ TriggeredTargetController | NumDmg$ 1").supported);
    EXPECT_TRUE(check(kDamageCard, "DB$ LoseLife | Defined$ TriggeredTargetController | LifeAmount$ 1").supported);
    EXPECT_TRUE(
        check(kAttached, "DB$ Token | TokenOwner$ TriggeredTargetController | TokenScript$ g_1_1_saproling").supported);
    // Opponents of the triggering card's controller, and every player but it.
    EXPECT_TRUE(check(kSpellCast, "DB$ Draw | Defined$ TriggeredCardOpponent | NumCards$ 1").supported);
    EXPECT_TRUE(check(kSpellCast, "DB$ Draw | Defined$ NonTriggeredCardController | NumCards$ 1").supported);
    EXPECT_TRUE(check(kDies, "DB$ LoseLife | Defined$ NonTriggeredCardOwner | LifeAmount$ 1").supported);
    // The owner of the attacking creature.
    EXPECT_TRUE(check(kAttacks, "DB$ LoseLife | Defined$ TriggeredAttackerOwner | LifeAmount$ 1").supported);
    // Spellings of the defending player and the attacking player.
    EXPECT_TRUE(check(kAttacks, "DB$ LoseLife | Defined$ TriggeredDefender | LifeAmount$ 1").supported);
    EXPECT_TRUE(check(kAttacks, "DB$ Draw | Defined$ TriggeredAttackingPlayer | NumCards$ 1").supported);
    EXPECT_TRUE(check(kAttackersDeclared, "DB$ Draw | Defined$ TriggeredAttackingPlayer | NumCards$ 1").supported);
    EXPECT_TRUE(check(kBlockedBy, "DB$ LoseLife | Defined$ TriggeredBlockerController | LifeAmount$ 1").supported);
    EXPECT_TRUE(check(kSpellCast, "DB$ Draw | Defined$ You & TriggeredActivator | NumCards$ 1").supported);
    EXPECT_TRUE(check(kSpellCast, "DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 1").supported);
    // The controller of the source spell or ability a BecomesTarget trigger is about.
    EXPECT_TRUE(check(kBecomesTarget, "DB$ DealDamage | Defined$ TriggeredSourceSAController | NumDmg$ 1").supported);
    // `X & You`: both players the parts name.
    EXPECT_TRUE(check(kDamage, "DB$ Draw | Defined$ You & TriggeredTarget | NumCards$ 1").supported);
    EXPECT_TRUE(check(kDamage, "DB$ Draw | Defined$ TriggeredSourcesController & You | NumCards$ 1").supported);
    EXPECT_TRUE(check(kAttacks, "DB$ Draw | Defined$ TriggeredAttackingPlayer & You | NumCards$ 1").supported);
}

TEST(DefPlayerTriggered, WrongTriggerKeepsTheReason)
{
    // A form is only as good as the record field its trigger fills.
    EXPECT_TRUE(refusedWith(check(kDamage, "DB$ Draw | Defined$ TriggeredActivator | NumCards$ 1"),
                            "defined:Draw.TriggeredActivator"));
    EXPECT_TRUE(refusedWith(check(kSpellCast, "DB$ LoseLife | Defined$ TriggeredBlockerController | LifeAmount$ 1"),
                            "defined:LoseLife.TriggeredBlockerController"));
    EXPECT_TRUE(refusedWith(check(kDies, "DB$ Draw | Defined$ TriggeredAttackingPlayer | NumCards$ 1"),
                            "defined:Draw.TriggeredAttackingPlayer"));
    EXPECT_TRUE(refusedWith(check(kDamage, "DB$ Draw | Defined$ You & TriggeredActivator | NumCards$ 1"),
                            "defined:Draw.You & TriggeredActivator"));
    // No record field names the cause's controller yet: the form stays manual instead of guessing.
    EXPECT_TRUE(refusedWith(check(kDies, "DB$ LoseLife | Defined$ TriggeredCauseController | LifeAmount$ 1"),
                            "defined:LoseLife.TriggeredCauseController"));
}

TEST(DefPlayerTriggered, UnreadFormsStayUnsupported)
{
    // The chain-target player words are not a trigger form; the `& You` reader is for the trigger words.
    EXPECT_EQ(PlayerSpec::parse("Targeted & You").kind, Kind::Unsupported);
}
