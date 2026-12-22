// T8-206: triggered targets and spell abilities.
// A Triggered* form reads the offer's event record: the damaged player for a player effect (a rad counter, a Dig
// from their library), the cause's controller for a life loss, and the triggering spell's targets for a stack
// effect (gain control, change targets). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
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

const char *kSpellCast = "Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | Execute$ Trig";
const char *kSpellCastTargets =
    "Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TargetsValid$ Permanent.inZoneBattlefield | "
    "Execute$ Trig";
const char *kSpellCastSingleTarget =
    "Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | IsSingleTarget$ True | "
    "TargetsValid$ Creature.inZoneBattlefield | Execute$ Trig";
const char *kDamagePlayer = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ Trig";
const char *kDiscardedByOpponent =
    "Mode$ Discarded | ValidCard$ Card.Self | ValidCause$ SpellAbility.OppCtrl | Execute$ Trig";
const char *kBecomesTarget = "Mode$ BecomesTargetOnce | ValidTarget$ Creature | TriggerZones$ Battlefield | Execute$ Trig";
const char *kDies = "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                    "Execute$ Trig";
} // namespace

// Dack Fayden's emblem: whenever you cast a spell that targets one or more permanents, gain control of them.
TEST(T8_206TriggeredTargetsAndSpellAbilities, GainControlTakesTheTriggeringSpellsTargets)
{
    const AbilitySupport s = check(kSpellCastTargets, "DB$ GainControl | Defined$ TriggeredSpellAbilityTargets");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
    // The form needs a trigger that put the spell's arrows in the record.
    EXPECT_FALSE(check(kDies, "DB$ GainControl | Defined$ TriggeredSpellAbilityTargets").supported);
}

// Loki, God of Lies: gain control of the single creature the spell targets, untap it and give it haste on your turn.
TEST(T8_206TriggeredTargetsAndSpellAbilities, LokiReadsTheOneTargetOfTheSpell)
{
    const AbilitySupport gain =
        check(kSpellCastSingleTarget, "DB$ GainControl | Defined$ TriggeredSpellAbilityTargets | LoseControl$ EOT");
    EXPECT_TRUE(gain.supported) << joined(gain).toStdString();
    const AbilitySupport untap = check(
        kSpellCastSingleTarget, "DB$ Untap | Defined$ TriggeredSpellAbilityTargets | ConditionPlayerTurn$ True");
    EXPECT_TRUE(untap.supported) << joined(untap).toStdString();
    const AbilitySupport pump =
        check(kSpellCastSingleTarget,
              "DB$ Pump | Defined$ TriggeredSpellAbilityTargets | ConditionPlayerTurn$ True | KW$ Haste");
    EXPECT_TRUE(pump.supported) << joined(pump).toStdString();
}

// Glowing One / Infesting Radroach: the damaged player gets rad counters (Radiation is a PutCounter on a player).
TEST(T8_206TriggeredTargetsAndSpellAbilities, PlayerCounterGoesOnTheDamagedPlayer)
{
    const AbilitySupport s =
        check(kDamagePlayer, "DB$ PutCounter | Defined$ TriggeredTarget | CounterType$ Radiation | CounterNum$ 4");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
    // The Radiation alias is the same link.
    const AbilitySupport alias = check(kDamagePlayer, "DB$ Radiation | Defined$ TriggeredTarget | Num$ 4");
    EXPECT_TRUE(alias.supported) << joined(alias).toStdString();
    // A card counter still needs a damaged permanent: damage to a player names none.
    EXPECT_FALSE(check(kDamagePlayer, "DB$ PutCounter | Defined$ TriggeredTarget | CounterType$ P1P1").supported);
}

// The player-counter form is read only in the trigger that supplies the player: without one it stays manual.
TEST(T8_206TriggeredTargetsAndSpellAbilities, PlayerCounterNeedsTheTrigger)
{
    const ScriptAbility link =
        ScriptAbility::parse("DB$ PutCounter | Defined$ TriggeredTarget | CounterType$ Radiation | CounterNum$ 4");
    const TriggerScope scope = triggerScopeFor(ScriptAbility::parse(QString::fromLatin1(kDamagePlayer)));
    EXPECT_TRUE(checkAbilityLink(link, false, nullptr, scope, false).isEmpty());
    EXPECT_FALSE(checkAbilityLink(link).isEmpty());
}

// Vexing Radgull: the rad counters read the damaged player.
TEST(T8_206TriggeredTargetsAndSpellAbilities, RadgullCountersTheDamagedPlayer)
{
    const AbilitySupport rad = check(kDamagePlayer, "DB$ Radiation | Defined$ TriggeredTarget | Num$ 2");
    EXPECT_TRUE(rad.supported) << joined(rad).toStdString();
}

// Scalpelexis: the damaged player exiles the top four cards of their library.
TEST(T8_206TriggeredTargetsAndSpellAbilities, DigExilesFromTheDamagedPlayersLibrary)
{
    const AbilitySupport s =
        check(kDamagePlayer, "DB$ Dig | Defined$ TriggeredTarget | DigNum$ 4 | ChangeNum$ All | DestinationZone$ Exile | "
                             "RememberChanged$ True");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
    // The same Dig inside a Repeat$ (Scalpelexis repeats while two of the exiled cards share a name) still reads
    // the damaged player: the trigger scope reaches the repeated sub-chain.
    CardFace face;
    face.triggers.append(ScriptAbility::parse(QString::fromLatin1(kDamagePlayer)));
    face.svars.insert("Trig", "DB$ Repeat | RepeatSubAbility$ DBExileCleanup | RepeatCheckSVar$ X | RepeatSVarCompare$ "
                              "LTY | SubAbility$ DBCleanup");
    face.svars.insert("DBExileCleanup", "DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBExile");
    face.svars.insert("DBExile", "DB$ Dig | Defined$ TriggeredTarget | DigNum$ 4 | ChangeNum$ All | "
                                "DestinationZone$ Exile | RememberChanged$ True");
    face.svars.insert("DBCleanup", "DB$ Cleanup | ClearRemembered$ True");
    face.svars.insert("X", "Remembered$DifferentCardNames");
    face.svars.insert("Y", "Count$RememberedSize");
    for (const AbilitySupport &each : checkSupport(face).abilities) {
        EXPECT_FALSE(refusedWith(each, "defined:Dig.TriggeredTarget")) << each.source.toStdString();
    }
}

// Psychic Purge: when an opponent's spell or ability makes you discard it, that player loses 5 life.
TEST(T8_206TriggeredTargetsAndSpellAbilities, LoseLifeByTheCauseController)
{
    const AbilitySupport s =
        check(kDiscardedByOpponent, "DB$ LoseLife | Defined$ TriggeredCauseController | LifeAmount$ 5");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
    // A trigger with no cause controller recorded stays manual.
    EXPECT_FALSE(check(kDies, "DB$ LoseLife | Defined$ TriggeredCauseController | LifeAmount$ 5").supported);
}

// Psychic Battle changes the target of the spell or ability that targeted.
TEST(T8_206TriggeredTargetsAndSpellAbilities, ChangeTargetsReadsTheTriggeredSourceSA)
{
    const AbilitySupport s = check(kBecomesTarget, "DB$ ChangeTargets | Defined$ TriggeredSourceSA");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
}

// Orvar / Shiko: a condition on the triggering spell.
TEST(T8_206TriggeredTargetsAndSpellAbilities, ConditionDefinedReadsTheTriggeredSpellAbility)
{
    const AbilitySupport s = check(kSpellCast, "DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | "
                                               "ConditionDefined$ TriggeredSpellAbility | ConditionPresent$ Spell");
    EXPECT_FALSE(refusedWith(s, "defined:TriggeredSpellAbility")) << joined(s).toStdString();
}
