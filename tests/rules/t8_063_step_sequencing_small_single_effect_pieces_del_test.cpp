// t8-063: small step-sequencing pieces with no shared reader: delayed triggers set up from an A: line (also when the
// line is granted by another card), a delayed ChangesZone from Origin$ Any, a link whose gate uses Forge's bare
// CheckSVar$ / SVarCompare$ spelling, a Repeat with no fixed count, and RepeatEach over spells/abilities.
// Scripts are made-up cards in Forge's syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

CardFace faceOf(const QString &lines)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines).faces[0];
}

/// Every reason one made-up face raises, comma joined: the abilities' own and the static/replacement vetoes.
QString faceReasons(const QString &lines)
{
    const FaceSupport support = checkSupport(faceOf(lines));
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons.join(QStringLiteral(","));
}

QString linkReasons(const QString &ability, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(ScriptAbility::parse(ability), false, svars).join(QStringLiteral(","));
}

/// The reasons of one DelayedTrigger link of a face, with the face's SVars.
QString delayedReasons(const QString &lines, int index = 0)
{
    const CardFace face = faceOf(lines);
    return DelayedTriggerSpec::parse(face.abilities[index], face.svars).reasons.join(QStringLiteral(","));
}

} // namespace

// DELAYED-ABILITY-LINE: an A: line's delayed trigger is read back from the synthetic SVar CardScript::parse stores.

TEST(T8StepSequencingPieces, DelayedTriggerFromAChainSvarIsSupported)
{
    // The shape of a spell that exiles a creature and returns it at end of turn (Parting Gust).
    const QString reasons = faceReasons(
        "A:SP$ ChangeZone | ValidTgts$ Creature.!token | Origin$ Battlefield | Destination$ Exile | "
        "RememberChanged$ True | SubAbility$ DelTrig\n"
        "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn | "
        "RememberObjects$ RememberedLKI | ConditionZone$ Stack | ConditionPresent$ Card.Self+PromisedGift | "
        "ConditionCompare$ EQ0 | TriggerDescription$ Return exiled card. | SubAbility$ DBCleanup\n"
        "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Exile | "
        "Destination$ Battlefield | WithCountersType$ P1P1\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_FALSE(reasons.contains(QStringLiteral("delayed:ability-line"))) << reasons.toStdString();
}

TEST(T8StepSequencingPieces, DelayedTriggerFromAGiftSpellIsSupported)
{
    // The gift gate is measured by the resolver and stripped before the link is judged, while the stored SVar keeps
    // it: the two still name the same trigger.
    const QString reasons = faceReasons(
        "K:Gift\n"
        "SVar:GiftAbility:DB$ Token | TokenScript$ u_1_1_fish | TokenTapped$ True | TokenOwner$ Promised | "
        "LockTokenScript$ True | GiftDescription$ a tapped Fish\n"
        "A:SP$ ChangeZone | ValidTgts$ Creature.!token | Origin$ Battlefield | Destination$ Exile | "
        "TgtPrompt$ Select target nontoken creature | RememberChanged$ True | SubAbility$ DelTrig\n"
        "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn | "
        "RememberObjects$ RememberedLKI | ConditionZone$ Stack | ConditionPresent$ Card.Self+PromisedGift | "
        "ConditionCompare$ EQ0 | TriggerDescription$ Return exiled card. | SubAbility$ DBCleanup\n"
        "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Exile | "
        "Destination$ Battlefield | WithCountersType$ P1P1\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_FALSE(reasons.contains(QStringLiteral("delayed:ability-line"))) << reasons.toStdString();
}

TEST(T8StepSequencingPieces, GrantedDelayedTriggerLineIsSupported)
{
    // A continuous static grants `AB$ DelayedTrigger` to another card (Najal, the Storm Runner's shape).
    const QString reasons =
        faceReasons("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ DelTrig | "
                    "Description$ Creatures you control have the copy ability.\n"
                    "SVar:DelTrig:AB$ DelayedTrigger | Cost$ 1 | Mode$ SpellCast | ValidCard$ Instant | "
                    "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ TrigCopy\n"
                    "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility\n");
    EXPECT_FALSE(reasons.contains(QStringLiteral("granted:delayed:ability-line"))) << reasons.toStdString();
}

TEST(T8StepSequencingPieces, DelayedChangesZoneFromOriginAnyIsSupported)
{
    // The shape of "when that permanent enters, ..." (Jailbreak): the remembered card may come from any zone, and the
    // offer names it at either end of the move.
    const QString reasons = faceReasons(
        "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Permanent.OppOwn | "
        "SubAbility$ DBDelayedTrigger\n"
        "SVar:DBDelayedTrigger:DB$ DelayedTrigger | RememberObjects$ Targeted | Mode$ ChangesZone | Origin$ Any | "
        "Destination$ Battlefield | ValidCard$ Card.IsTriggerRemembered | Execute$ TrigReturn\n"
        "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | "
        "TargetMax$ 1 | ValidTgts$ Permanent.YouOwn\n");
    EXPECT_FALSE(reasons.contains(QStringLiteral("delayed:ChangesZone.Origin"))) << reasons.toStdString();
}

// REG-COND-SVAR: Forge writes the resolver gate without the Condition prefix on links.

TEST(T8StepSequencingPieces, ABareCheckSVarGateOnADrawIsRead)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("2")}};
    EXPECT_EQ(linkReasons("AB$ Draw | Cost$ T | CheckSVar$ X | SVarCompare$ GE4", &svars), QString());
}

TEST(T8StepSequencingPieces, ABareSVarCompareWithNoCountStaysManual)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("2")}};
    EXPECT_TRUE(
        linkReasons("AB$ Draw | Cost$ T | SVarCompare$ GE4", &svars).contains(QStringLiteral("param:Draw.SVarCompare")))
        << linkReasons("AB$ Draw | Cost$ T | SVarCompare$ GE4", &svars).toStdString();
}

TEST(T8StepSequencingPieces, EnergyCountersRemovedCountStaysManual)
{
    // The Izzet Generatorium shape: the gate itself is read, but its count (`Count$CountersRemovedThisTurn ENERGY
    // You`) has no board reader yet, so the link stays manual with that reason.
    const QMap<QString, QString> svars{
        {QStringLiteral("X"), QStringLiteral("Count$CountersRemovedThisTurn ENERGY You")}};
    EXPECT_TRUE(linkReasons("AB$ Draw | Cost$ T | CheckSVar$ X | SVarCompare$ GE4", &svars)
                    .contains(QStringLiteral("param:Draw.SVarCompare")));
}

// REPEAT: a Repeat with no fixed count is an optional loop, which the resolver cannot ask yet.

TEST(T8StepSequencingPieces, RepeatWithNoFixedCountStaysManual)
{
    const QString reasons = faceReasons("A:SP$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
                                        "SVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Hand\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Repeat.RepeatOptional"))) << reasons.toStdString();
}

// REPEAT-EACH: RepeatEach over spells and abilities has no iteration yet.

TEST(T8StepSequencingPieces, RepeatEachOverSpellAbilitiesStaysManual)
{
    const QString reasons = faceReasons(
        "A:SP$ RepeatEach | RepeatSpellAbilities$ Spell.OppCtrl,Activated.OppCtrl,Triggered.OppCtrl | "
        "RepeatSubAbility$ DBCounterUnless\n"
        "SVar:DBCounterUnless:DB$ Counter | Defined$ Remembered | UnlessCost$ 4 | UnlessPayer$ RememberedController\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:RepeatEach.RepeatSpellAbilities"))) << reasons.toStdString();
}
