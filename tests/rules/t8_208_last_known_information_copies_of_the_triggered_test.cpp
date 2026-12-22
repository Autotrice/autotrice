// t8-208: `Defined$ AttachedBy <card>` names the permanent that card is attached to (Forge's spelling, the same
// relation `Card.AttachedBy` reads as a selector). Only the trigger-subject forms are read: the offer's record keeps
// the host of the card that set the trigger off, so a card that left the battlefield still names its host.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : s.abilities) {
        for (const QString &reason : ability.reasons) {
            reasons.append(ability.source + QLatin1Char(':') + reason);
        }
    }
    for (const QString &reason : s.vetoReasons) {
        reasons.append(QStringLiteral("veto:") + reason);
    }
    return reasons;
}

/// A creature with one trigger line (mode and parameters in @p trigger) whose Execute$ runs @p execute.
QStringList triggered(const char *trigger, const char *execute)
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                                    "T:Mode$ %1 | Execute$ Trig | TriggerZones$ Battlefield\n"
                                    "SVar:Trig:DB$ %2\n")
                         .arg(QString::fromLatin1(trigger), QString::fromLatin1(execute)));
}

/// A spell line, with no trigger to supply a triggered card.
QStringList spell(const char *ability)
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ %1\n")
                         .arg(QString::fromLatin1(ability)));
}
} // namespace

// The inner card form is the shared Defined reader; a form it doesn't know keeps the whole value unsupported.
TEST(T8_208LastKnownInformationCopiesOfTheTriggered, ParseKeepsTheCardForm)
{
    const DefinedSpec host = DefinedSpec::parse(QStringLiteral("AttachedBy TriggeredCardLKICopy"));
    EXPECT_EQ(host.kind, DefinedSpec::AttachedBy);
    ASSERT_EQ(host.parts.size(), 1);
    EXPECT_EQ(host.parts[0].kind, DefinedSpec::Triggered);
    EXPECT_TRUE(host.parts[0].lkiCopy);
    EXPECT_TRUE(host.usesTriggered());

    const DefinedSpec plain = DefinedSpec::parse(QStringLiteral("AttachedBy TriggeredCard"));
    EXPECT_EQ(plain.kind, DefinedSpec::AttachedBy);
    EXPECT_FALSE(plain.parts[0].lkiCopy);

    // A form the card reader doesn't know, and no card at all, stay unsupported.
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("AttachedBy Bogus")).kind, DefinedSpec::Unsupported);
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("AttachedBy")).kind, DefinedSpec::Unsupported);
    // `AttachedBy Self` in a continuous line is read by the static path, not as a Defined$ card.
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("AttachedBy Self")).kind, DefinedSpec::Unsupported);
}

// The two effects that name the host of a leaving Aura read it: Destroy and SacrificeAll.
TEST(T8_208LastKnownInformationCopiesOfTheTriggered, LeavingTriggerHostIsReadable)
{
    const char *leaves = "ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self";
    EXPECT_TRUE(triggered(leaves, "Destroy | Defined$ AttachedBy TriggeredCardLKICopy | NoRegen$ True").isEmpty());
    EXPECT_TRUE(triggered(leaves, "SacrificeAll | Defined$ AttachedBy TriggeredCardLKICopy").isEmpty());
}

// Without an event that supplies the triggering card, the host can't be named.
TEST(T8_208LastKnownInformationCopiesOfTheTriggered, NeedsATriggerThatSuppliesTheCard)
{
    EXPECT_FALSE(triggered("LifeGained | ValidPlayer$ You", "Destroy | Defined$ AttachedBy TriggeredCardLKICopy")
                     .isEmpty());
    EXPECT_FALSE(spell("Destroy | Defined$ AttachedBy TriggeredCardLKICopy").isEmpty());
}
