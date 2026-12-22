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

FaceSupport checkFace(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

FaceSupport checkCard(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}

QString reasonsOf(const FaceSupport &support)
{
    if (support.abilities.isEmpty()) {
        return QStringLiteral("<no ability>");
    }
    return support.abilities[0].reasons.join(QLatin1Char(','));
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
    EXPECT_TRUE(s.reasons.contains(QStringLiteral("defined:AlterAttribute"))) << joined(s).toStdString();
}

// Grenzo, Dungeon Warden: "{2}: Put the bottom card of your library into your graveyard."
TEST(T8_274CardValuedReferencesPart1, ChangeZoneReadsTheBottomOfLibrary)
{
    const FaceSupport support = checkFace(
        QStringLiteral("ChangeZone | Defined$ BottomOfLibrary | Origin$ Library | Destination$ Graveyard | "
                       "RememberChanged$ True"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// The named card is the library's bottom: without a library origin the reader has nothing to name.
TEST(T8_274CardValuedReferencesPart1, BottomOfLibraryNeedsALibraryOrigin)
{
    const FaceSupport support =
        checkFace(QStringLiteral("ChangeZone | Defined$ BottomOfLibrary | Origin$ Graveyard | Destination$ Hand"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("defined:ChangeZone.BottomOfLibrary")))
        << reasonsOf(support).toStdString();
}

// Only ChangeZone reads the bottom card: another API keeps the form as its reason.
TEST(T8_274CardValuedReferencesPart1, BottomOfLibraryIsAChangeZoneWord)
{
    const DefinedSpec spec = DefinedSpec::parse(QStringLiteral("BottomOfLibrary"));
    EXPECT_EQ(spec.kind, DefinedSpec::BottomOfLibrary);
    EXPECT_TRUE(spec.reasons(QStringLiteral("ChangeZone"), false).isEmpty());
    EXPECT_EQ(spec.reasons(QStringLiteral("Draw"), false).join(QLatin1Char(',')).toStdString(),
              "defined:Draw.BottomOfLibrary");
}

// AttachedTo with a named host reads that host's attachments, filtered: the host is a card the chain names.
TEST(T8_274CardValuedReferencesPart1, AttachedToNamesTheAttachmentsOfANamedHost)
{
    const DefinedSpec spec = DefinedSpec::parse(QStringLiteral("AttachedTo Targeted.Aura,Equipment"));
    EXPECT_EQ(spec.kind, DefinedSpec::AttachedTo);
    EXPECT_TRUE(spec.needsTarget());
    EXPECT_TRUE(spec.selectorErrors.isEmpty()) << spec.selectorErrors.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(spec.isSupported());
    // The plain form still names the source's own host.
    const DefinedSpec plain = DefinedSpec::parse(QStringLiteral("AttachedTo"));
    EXPECT_EQ(plain.kind, DefinedSpec::AttachedTo);
    EXPECT_FALSE(plain.needsTarget());
}

// Murderous Spoils: destroy target nonblack creature, then take the Equipment attached to it.
TEST(T8_274CardValuedReferencesPart1, GainControlTakesTheEquipmentAttachedToTheTarget)
{
    const FaceSupport support = checkCard("Name:Test Spoils\nManaCost:5 B\nTypes:Instant\n"
                                          "A:SP$ Destroy | ValidTgts$ Creature.nonBlack | SubAbility$ StealEquip\n"
                                          "SVar:StealEquip:DB$ GainControl | Defined$ AttachedTo Targeted.Equipment\n");
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// Fumble: return target creature to its owner's hand, take its Auras and Equipment, and attach them elsewhere.
TEST(T8_274CardValuedReferencesPart1, FumbleTakesAndReattachesTheAttachedPermanents)
{
    const FaceSupport support =
        checkCard("Name:Test Fumble\nManaCost:1 U\nTypes:Instant\n"
                  "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
                  "SubAbility$ GainControl\n"
                  "SVar:GainControl:DB$ GainControl | Defined$ AttachedTo Targeted.Aura,Equipment | "
                  "NewController$ You | SubAbility$ DBAttach\n"
                  "SVar:DBAttach:DB$ Attach | Object$ AttachedTo Targeted.Aura,Equipment | Choices$ Creature\n");
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << reasonsOf(support).toStdString();
}

// The named host is a real reference: with no target of its own the link has nothing to read.
TEST(T8_274CardValuedReferencesPart1, AttachedToTargetedNeedsATarget)
{
    const FaceSupport support = checkFace(QStringLiteral("GainControl | Defined$ AttachedTo Targeted.Equipment"));
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.join(QLatin1Char(',')).contains(QLatin1String("without-target")))
        << reasonsOf(support).toStdString();
}
