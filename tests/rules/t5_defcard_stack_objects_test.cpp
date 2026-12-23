// STACK-OBJECTS: Defined$ names a spell or ability on a stack (TriggeredSpellAbility, TriggeredSourceSA, Parent,
// ValidStack <selector>, Targeted) for Counter and CopySpellAbility. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool linkSupported(const QString &line, const QString &extra = {})
{
    const QString text =
        QStringLiteral("Name:T\nManaCost:1 U\nTypes:Instant\nA:SP$ ") + line + QLatin1Char('\n') + extra;
    const FaceSupport s = check(text);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList linkReasons(const QString &line, const QString &extra = {})
{
    const QString text =
        QStringLiteral("Name:T\nManaCost:1 U\nTypes:Instant\nA:SP$ ") + line + QLatin1Char('\n') + extra;
    const FaceSupport s = check(text);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

/// A permanent with a trigger running @p execute.
bool triggerSupported(const char *execute, const char *trigger)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nT:") + QString::fromLatin1(trigger) +
                         QStringLiteral("\nSVar:TrigCounter:") + QString::fromLatin1(execute) + QLatin1Char('\n');
    const FaceSupport s = check(text);
    return !s.abilities.isEmpty() && s.abilities[0].supported;
}

const char *kSpellCast = "Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigCounter";
const char *kEnters = "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card | "
                      "Execute$ TrigCounter";
const char *kBecomesTarget =
    "Mode$ BecomesTarget | ValidTarget$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigCounter";
} // namespace

TEST(T5DefcardStackObjectsTest, ParsesTheStackForms)
{
    for (const char *form : {"TriggeredSpellAbility", "TriggeredSourceSA", "Parent"}) {
        const DefinedSpec spec = DefinedSpec::parse(QLatin1String(form));
        EXPECT_EQ(spec.kind, DefinedSpec::StackObject) << form;
        EXPECT_FALSE(spec.isSupported()) << "only the stack APIs judge it: " << form;
    }
    const DefinedSpec triggered = DefinedSpec::parse(QStringLiteral("TriggeredSourceSA"));
    EXPECT_EQ(triggered.stackRef, DefinedSpec::StackRef::TriggeredSourceSA);
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("Parent")).stackRef, DefinedSpec::StackRef::Parent);

    const DefinedSpec valid = DefinedSpec::parse(QStringLiteral("ValidStack Spell.Other"));
    EXPECT_EQ(valid.kind, DefinedSpec::StackObject);
    EXPECT_EQ(valid.stackRef, DefinedSpec::StackRef::ValidStack);
    EXPECT_TRUE(valid.selectorErrors.isEmpty());
    EXPECT_FALSE(DefinedSpec::parse(QStringLiteral("ValidStack Spell.bogusWord")).selectorErrors.isEmpty());
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("ValidStack")).kind, DefinedSpec::Unsupported);
}

TEST(T5DefcardStackObjectsTest, ReasonsGateTheStackFormsByApi)
{
    EXPECT_TRUE(
        DefinedSpec::parse(QStringLiteral("TriggeredSourceSA")).reasons(QStringLiteral("Counter"), false).isEmpty());
    EXPECT_TRUE(DefinedSpec::parse(QStringLiteral("TriggeredSpellAbility"))
                    .reasons(QStringLiteral("CopySpellAbility"), false)
                    .isEmpty());
    // Other APIs read cards in a zone, not stack objects.
    EXPECT_FALSE(
        DefinedSpec::parse(QStringLiteral("TriggeredSourceSA")).reasons(QStringLiteral("DealDamage"), false).isEmpty());
    // Parent names the spawning ability, which only a copy follows.
    EXPECT_FALSE(DefinedSpec::parse(QStringLiteral("Parent")).reasons(QStringLiteral("Counter"), false).isEmpty());
}

TEST(T5DefcardStackObjectsTest, CounterReadsTheTriggeringSourceSA)
{
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ TriggeredSourceSA", kSpellCast));
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ TriggeredSourceSA", kBecomesTarget));
    // A trigger whose event has no source spell ability supplies none.
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ TriggeredSourceSA", kEnters));
}

TEST(T5DefcardStackObjectsTest, CounterReadsTheTriggeringSpell)
{
    EXPECT_TRUE(triggerSupported("DB$ Counter | Defined$ TriggeredSpellAbility", kSpellCast));
    // BecomesTarget names the source SA, not the triggering spell.
    EXPECT_FALSE(triggerSupported("DB$ Counter | Defined$ TriggeredSpellAbility", kBecomesTarget));
}

TEST(T5DefcardStackObjectsTest, CounterReadsItsOwnOrAnEarlierTarget)
{
    EXPECT_EQ(linkReasons("Counter | ValidTgts$ Card | TargetType$ Spell | Defined$ Targeted").join(",").toStdString(),
              "");
    EXPECT_EQ(linkReasons("Counter | ValidTgts$ Card | TargetType$ Spell | SubAbility$ DB2",
                          "SVar:DB2:DB$ Counter | Defined$ Targeted")
                  .join(",")
                  .toStdString(),
              "");
    // With no arrow anywhere, Defined$ Targeted names nothing.
    EXPECT_FALSE(linkSupported("Counter | Defined$ Targeted"));
    EXPECT_TRUE(linkReasons("Counter | Defined$ Targeted").contains(QStringLiteral("defined:Counter.Targeted")));
}

TEST(T5DefcardStackObjectsTest, CounterScansTheStacksForValidStack)
{
    EXPECT_EQ(linkReasons("Counter | Defined$ ValidStack Spell.Other").join(",").toStdString(), "");
    EXPECT_TRUE(linkSupported("Counter | Defined$ ValidStack Spell.OppCtrl"));
    EXPECT_TRUE(linkSupported("Counter | Defined$ ValidStack Activated"));
    EXPECT_TRUE(linkSupported("Counter | Defined$ ValidStack Activated.OppCtrl"));
    EXPECT_TRUE(linkSupported("Counter | Defined$ ValidStack Triggered.OppCtrl"));
    // A selector with a part ValidSelector cannot read stays manual.
    EXPECT_FALSE(linkSupported("Counter | Defined$ ValidStack Spell.sharesNameWith NoSuchReference"));
    // `ExiledWithSource` is the `Exiled` record, which the scan supplies.
    EXPECT_TRUE(linkSupported("Counter | Defined$ ValidStack Spell.sharesNameWith ExiledWithSource"));
    // A target and a stack scan would name two subjects.
    EXPECT_FALSE(linkSupported("Counter | Defined$ ValidStack Spell.Other | ValidTgts$ Card"));
}

TEST(T5DefcardStackObjectsTest, ValidStackSelectorTellsSpellsAndAbilitiesApart)
{
    CardFacts token;
    token.onStackZone = true;
    token.abilityOnStack = true;
    token.activatedAbilityOnStack = true;
    const auto base = [](const char *word) {
        return ValidSelector::parse(QLatin1String(word), false, false, false, false, false, true);
    };
    EXPECT_EQ(base("Activated").matches(token), Match::Yes);
    EXPECT_EQ(base("Triggered").matches(token), Match::No);
    EXPECT_EQ(base("Ability").matches(token), Match::Yes);
    token.activatedAbilityOnStack = false;
    EXPECT_EQ(base("Activated").matches(token), Match::No);
    EXPECT_EQ(base("Triggered").matches(token), Match::Yes);
    CardFacts spell;
    spell.onStackZone = true;
    EXPECT_EQ(base("Ability").matches(spell), Match::No) << "a spell is not an ability";
    EXPECT_EQ(base("Spell").matches(spell), Match::Yes);
}

TEST(T5DefcardStackObjectsTest, CopySpellAbilityReadsStackObjects)
{
    EXPECT_TRUE(linkSupported("CopySpellAbility | Defined$ TriggeredSpellAbility"));
    EXPECT_TRUE(linkSupported("CopySpellAbility | Defined$ TriggeredSourceSA"));
    EXPECT_TRUE(linkSupported("CopySpellAbility | Defined$ Parent"));
    EXPECT_TRUE(linkSupported("CopySpellAbility | Defined$ ValidStack Spell.YouCtrl"));
    EXPECT_FALSE(linkSupported("CopySpellAbility | Defined$ ValidStack Spell.bogusWord"));
    // Self is still a permanent form only.
    EXPECT_FALSE(linkSupported("CopySpellAbility | Defined$ Self"));
}

TEST(T5DefcardStackObjectsTest, CopySpellAbilityRememberedMayReadStoredMemory)
{
    // A Remembered copy may read an Effect's stored memory, so no earlier producer is required at check time; the
    // resolve refuses when nothing is remembered.
    EXPECT_TRUE(linkSupported("CopySpellAbility | Defined$ Remembered"));
    EXPECT_TRUE(linkSupported("ChangeZone | ValidTgts$ Card | Origin$ Stack | Destination$ Exile | "
                              "RememberChanged$ True | SubAbility$ DBCopy",
                              "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Remembered"));
}

TEST(T5DefcardStackObjectsTest, CopySpellAbilityValidStackIsRememberedMayReadStoredMemory)
{
    EXPECT_TRUE(linkSupported("CopySpellAbility | Defined$ ValidStack Spell.IsRemembered"));
    EXPECT_TRUE(linkSupported("ChangeZone | ValidTgts$ Card | Origin$ Stack | Destination$ Exile | "
                              "RememberChanged$ True | SubAbility$ DBCopy",
                              "SVar:DBCopy:DB$ CopySpellAbility | Defined$ ValidStack Spell.IsRemembered"));
}
