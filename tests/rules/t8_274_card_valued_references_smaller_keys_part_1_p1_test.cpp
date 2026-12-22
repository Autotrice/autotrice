// T8-274 (part 1): card-valued references read through the one Defined$ reader.
// AlterAttribute reads every Defined$ form the shared reader resolves (a trigger's card, the card a
// ChooseCard link chose...), instead of keeping its own list of spellings: the handler resolves them
// all through definedresolver. A form the shared reader does not know stays manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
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

const char *kEnters =
    "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Trig";
const char *kDies = "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                    "Execute$ Trig";
const char *kCombatDamage = "Mode$ DamageDone | CombatDamage$ True | ValidSource$ Card.Self | ValidTarget$ Creature | "
                            "TriggerZones$ Battlefield | Execute$ Trig";

} // namespace

// Kolodin, Triumph Caster: "Whenever a Mount you control enters, it becomes saddled until end of turn."
TEST(T8_274CardValuedReferencesPart1, AlterAttributeReadsTheTriggeredCard)
{
    const AbilitySupport s = check(kEnters, "DB$ AlterAttribute | Defined$ TriggeredCard | Attributes$ Saddled");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
}

// Presumed Dead: the creature dies, comes back and is suspected: the event card as its new object.
TEST(T8_274CardValuedReferencesPart1, AlterAttributeReadsTheTriggeredNewCard)
{
    const AbilitySupport s =
        check(kDies, "DB$ AlterAttribute | Attributes$ Suspected | Defined$ TriggeredNewCardLKICopy");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
}

// Snarlfang Vermin: "Whenever CARDNAME deals combat damage to a creature, if that creature is still on the
// battlefield, suspect that creature."
TEST(T8_274CardValuedReferencesPart1, AlterAttributeReadsTheTriggeredTarget)
{
    const AbilitySupport s =
        check(kCombatDamage,
              "DB$ AlterAttribute | Defined$ TriggeredTargetLKICopy | ConditionDefined$ TriggeredTargetLKICopy | "
              "ConditionPresent$ Card.inZoneBattlefield | Attributes$ Suspected");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
}

// Frantic Scapegoat: the card an earlier ChooseCard link chose is suspected, then the source absolves itself.
TEST(T8_274CardValuedReferencesPart1, AlterAttributeReadsTheChosenCard)
{
    const AbilitySupport s =
        check(kEnters, "DB$ AlterAttribute | Defined$ ChosenCard | Attributes$ Suspected | RememberAltered$ True");
    EXPECT_TRUE(s.supported) << joined(s).toStdString();
}

// The reader, not the API, decides: a form it cannot name stays manual with the API's reason.
TEST(T8_274CardValuedReferencesPart1, AlterAttributeKeepsAnUnknownFormManual)
{
    const AbilitySupport s = check(kEnters, "DB$ AlterAttribute | Defined$ ImprintedController | Attributes$ Suspected");
    EXPECT_FALSE(s.supported);
    EXPECT_TRUE(s.reasons.contains(QStringLiteral("defined:AlterAttribute.ImprintedController")))
        << joined(s).toStdString();
}
