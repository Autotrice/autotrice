// A2: Counter.Defined and Counter.TargetType: `Defined$ TriggeredSpellAbility` and the dotted TargetType forms.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{
FaceSupport check(const char *face)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(face)).faces[0]);
}

bool spellSupported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList spellReasons(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

/// A permanent with a SpellCast trigger running @p execute.
bool triggerSupported(const char *execute,
                      const char *trigger = "Mode$ SpellCast | ValidCard$ Card | "
                                            "TriggerZones$ Battlefield | Execute$ TrigCounter")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nT:") + QString::fromLatin1(trigger) +
                         QStringLiteral("\nSVar:TrigCounter:") + QString::fromLatin1(execute) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}
} // namespace

TEST(CounterDefinedTargetSpecTest, DefinedTriggeredSpellAbilityInSpellCastTrigger)
{
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ TriggeredSpellAbility"));
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ TriggeredSpellAbility | Destination$ Exile"));
}

TEST(CounterDefinedTargetSpecTest, DefinedNeedsASpellCastTrigger)
{
    // Entered gives no triggering spell.
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ TriggeredSpellAbility",
                                  "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card | "
                                  "Execute$ TrigCounter"));
}

TEST(CounterDefinedTargetSpecTest, OtherDefinedFormsStayManual)
{
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ Targeted"));
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ Remembered"));
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ Parent"));
}

// STACK-OBJECTS: the triggering spell ability is read from the event that set the trigger off.
TEST(CounterDefinedTargetSpecTest, TriggeredSourceSAReadsTheTriggeringAbility)
{
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ TriggeredSourceSA"));
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ TriggeredSourceSA",
                                 "Mode$ BecomesTarget | ValidTarget$ Card.Self | TriggerZones$ Battlefield | "
                                 "Execute$ TrigCounter"));
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ TriggeredSourceSA",
                                  "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card | "
                                  "Execute$ TrigCounter"));
}

TEST(CounterDefinedTargetSpecTest, ValidStackScansTheStacks)
{
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ ValidStack Spell.Other"));
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ ValidStack Spell.sharesNameWith ExiledWithSource"));
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ ValidStack Spell.Other | ValidTgts$ Card"));
}

TEST(CounterDefinedTargetSpecTest, DefinedWithTargetingOrUnlessStaysManual)
{
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ TriggeredSpellAbility | ValidTgts$ Card"));
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ TriggeredSpellAbility | TargetType$ Spell"));
    // The default payer of a Counter is the target's controller; with no target it must be named.
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ TriggeredSpellAbility | UnlessCost$ 2"));
    EXPECT_TRUE(triggerSupported(
        "DB$ Counter | Defined$ TriggeredSpellAbility | UnlessCost$ 2 | UnlessPayer$ TriggeredCardController"));
}

TEST(CounterDefinedTargetSpecTest, CounterWithoutDefinedOrTargetsStillRefused)
{
    EXPECT_FALSE(spellSupported("Counter"));
    EXPECT_TRUE(spellReasons("Counter").contains(QStringLiteral("targets:none")));
}

TEST(CounterDefinedTargetSpecTest, DottedTargetTypeForms)
{
    for (const char *type : {"Spell.nonCreature", "Spell.Legendary", "Spell.Colorless", "Spell.Instant,Spell.Sorcery",
                             "Activated.YouDontCtrl,Triggered.YouDontCtrl", "Activated.YouCtrl",
                             "Activated,Triggered,Spell.nonCreature", "Spell.OppCtrl", "Spell.YouCtrl+nonCreature"}) {
        const QString ability = QStringLiteral("Counter | TargetType$ %1 | ValidTgts$ Card").arg(QLatin1String(type));
        EXPECT_TRUE(CounterKinds::parse(QLatin1String(type)).isSupported() || QString(type).contains(QLatin1Char('+')))
            << type;
        if (!QString(type).contains(QLatin1Char('+'))) {
            EXPECT_TRUE(spellSupported(ability.toLatin1().constData())) << type;
        }
    }
}

TEST(CounterDefinedTargetSpecTest, UnreadableDottedFormsStayManual)
{
    // #2170 reads a bare card word as a spell of that type (`TargetType$ Instant,Sorcery,Triggered`); one with a
    // word the selector can't read stays manual.
    EXPECT_TRUE(CounterKinds::parse(QStringLiteral("Instant")).isSupported());
    for (const char *type : {"Spell.bogusWord", "Activated.nonCreature", "Triggered.YouCtrl.YouDontCtrl",
                             "Instant.bogusWord", "Spell.", "SpellAbility"}) {
        EXPECT_FALSE(CounterKinds::parse(QLatin1String(type)).isSupported()) << type;
        const QString ability = QStringLiteral("Counter | TargetType$ %1 | ValidTgts$ Card").arg(QLatin1String(type));
        EXPECT_FALSE(spellSupported(ability.toLatin1().constData())) << type;
    }
}

TEST(CounterDefinedTargetSpecTest, KindsKeepTheirTerms)
{
    const CounterKinds kinds = CounterKinds::parse(QStringLiteral("Activated.YouDontCtrl,Spell.nonCreature,Triggered"));
    ASSERT_TRUE(kinds.isSupported());
    ASSERT_EQ(kinds.terms.size(), 3);
    EXPECT_EQ(kinds.terms[0].kind, CounterKinds::Kind::Activated);
    EXPECT_EQ(kinds.terms[0].ctrl, CounterKinds::Ctrl::NotYou);
    EXPECT_EQ(kinds.terms[1].kind, CounterKinds::Kind::Spell);
    EXPECT_TRUE(kinds.terms[1].hasSelector);
    EXPECT_EQ(kinds.terms[2].ctrl, CounterKinds::Ctrl::Any);
    EXPECT_TRUE(kinds.spell && kinds.activated && kinds.triggered);
}
