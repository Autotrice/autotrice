// R:Event$ Counter ... on a permanent or a spell: counter shields, read with the condition and the countering spell
// they name. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parseReplacement(const char *line, CardFace &face)
{
    face.replacements.append(ScriptAbility::parse(QString::fromLatin1(line)));
    return ReplacementSpec::parse(face, face.replacements.last());
}
} // namespace

TEST(ReplacementCounterGrantedSpecTest, ValidSaFormIsApplied)
{
    for (const char *line : {"Event$ Counter | ValidSA$ Spell.Creature+YouCtrl | Layer$ CantHappen | ActiveZones$ "
                             "Battlefield | Description$ Creature spells you control can't be countered.",
                             "Event$ Counter | ValidSA$ Spell.YouCtrl,Spell.Elf | Layer$ CantHappen | ActiveZones$ "
                             "Battlefield",
                             "Event$ Counter | ValidCard$ Card.nonCreature+YouCtrl | ValidSA$ Spell | Layer$ "
                             "CantHappen | ActiveZones$ Battlefield"}) {
        CardFace face;
        const ReplacementSpec spec = parseReplacement(line, face);
        EXPECT_EQ(spec.kind, ReplacementSpec::GrantedCantBeCountered) << line;
        EXPECT_TRUE(spec.isApplied()) << line;
        EXPECT_EQ(spec.events, ReplacementSpec::CounterEvent) << line;
        EXPECT_FALSE(checkSupport(face).vetoedByReplacement) << line;
    }
}

TEST(ReplacementCounterGrantedSpecTest, SelectorsAreKept)
{
    CardFace face;
    const ReplacementSpec spec = parseReplacement(
        "Event$ Counter | ValidSA$ Spell.Creature+YouCtrl,Spell.Elf | Layer$ CantHappen | ActiveZones$ Battlefield",
        face);
    EXPECT_EQ(spec.counterGrant().spells.size(), 2);
    EXPECT_FALSE(spec.counterGrant().hasValidCard);
}

TEST(ReplacementCounterGrantedSpecTest, ValidCauseOnTheCounteringSpellIsKept)
{
    CardFace face;
    const ReplacementSpec spec = parseReplacement(
        "Event$ Counter | ValidSA$ Spell.YouCtrl | ValidCause$ Spell.Blue,Spell.Black | Layer$ CantHappen", face);
    EXPECT_EQ(spec.kind, ReplacementSpec::GrantedCantBeCountered);
    EXPECT_TRUE(spec.counterGrant().hasValidCause);
    EXPECT_TRUE(spec.counterGrant().cause.isSupported());
    EXPECT_FALSE(spec.counterGrant().condition.conditional);
    EXPECT_FALSE(checkSupport(face).vetoedByReplacement);
}

TEST(ReplacementCounterGrantedSpecTest, SelfConditionIsReadAndJudgedLater)
{
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$xPaid"));
    const ReplacementSpec spec =
        parseReplacement("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | CheckSVar$ X | "
                         "SVarCompare$ GE5 | Secondary$ True",
                         face);
    EXPECT_EQ(spec.kind, ReplacementSpec::SelfCantBeCountered);
    EXPECT_TRUE(spec.counterGrant().condition.conditional);
    EXPECT_TRUE(spec.counterGrant().condition.isSupported());
    EXPECT_EQ(spec.counterGrant().condition.svarName, QStringLiteral("X"));
    EXPECT_FALSE(checkSupport(face).vetoedByReplacement);
}

TEST(ReplacementCounterGrantedSpecTest, SelfPresenceConditionIsRead)
{
    CardFace face;
    const ReplacementSpec spec =
        parseReplacement("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | IsPresent$ "
                         "Instant.YouOwn,Sorcery.YouOwn | PresentZone$ Graveyard | PresentCompare$ GE2",
                         face);
    EXPECT_EQ(spec.kind, ReplacementSpec::SelfCantBeCountered);
    EXPECT_TRUE(spec.counterGrant().condition.hasPresence);
    EXPECT_TRUE(spec.counterGrant().condition.isSupported());
}

TEST(ReplacementCounterGrantedSpecTest, SecondaryAndNoActiveZonesAreRead)
{
    CardFace face;
    const ReplacementSpec spec = parseReplacement(
        "Event$ Counter | ValidSA$ Spell.hasKeywordFlash+wasCastByYou | Layer$ CantHappen | Secondary$ True", face);
    EXPECT_EQ(spec.kind, ReplacementSpec::GrantedCantBeCountered);
    EXPECT_FALSE(spec.counterGrant().hasValidCard);
    EXPECT_FALSE(checkSupport(face).vetoedByReplacement);
}

TEST(ReplacementCounterGrantedSpecTest, EffectHostedRememberedFormIsRead)
{
    // Insist / Overmaster style: the Effect remembers the spell it shields.
    CardFace face;
    const ReplacementSpec spec =
        parseReplacement("Event$ Counter | ValidCard$ Card.IsRemembered | ValidSA$ Spell | Layer$ CantHappen", face);
    EXPECT_EQ(spec.kind, ReplacementSpec::GrantedCantBeCountered);
    EXPECT_TRUE(spec.counterGrant().hasValidCard);
    EXPECT_TRUE(spec.counterGrant().validCard.isSupported());
}

TEST(ReplacementCounterGrantedSpecTest, SelfFormWithActiveZonesIsRead)
{
    CardFace face;
    const ReplacementSpec spec = parseReplacement(
        "Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | ActiveZones$ Battlefield", face);
    EXPECT_EQ(spec.kind, ReplacementSpec::SelfCantBeCountered);
}

TEST(ReplacementCounterGrantedSpecTest, OutOfScopeFormsStayUnsupported)
{
    for (const char *line :
         {// A cause that is an ability, not a spell.
          "Event$ Counter | ValidSA$ Spell.YouCtrl | ValidCause$ SpellAbility.YouCtrl | Layer$ CantHappen | "
          "ActiveZones$ Battlefield",
          // An ability kind in ValidSA$ together with a cause (without one, t8_637 reads it).
          "Event$ Counter | ValidSA$ Activated | ValidCause$ Spell.YouCtrl | Layer$ CantHappen | "
          "ActiveZones$ Battlefield",
          // No Layer$ CantHappen.
          "Event$ Counter | ValidSA$ Spell.YouCtrl | ActiveZones$ Battlefield",
          // A zone where the shield never is.
          "Event$ Counter | ValidSA$ Spell.YouCtrl | Layer$ CantHappen | ActiveZones$ Graveyard",
          // A body the server does not run.
          "Event$ Counter | ValidSA$ Spell | ReplaceWith$ Nothing"}) {
        CardFace face;
        EXPECT_EQ(parseReplacement(line, face).kind, ReplacementSpec::Unsupported) << line;
    }
}

TEST(ReplacementCounterGrantedSpecTest, SelfFormIsUnchanged)
{
    CardFace face;
    EXPECT_EQ(parseReplacement("Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen", face).kind,
              ReplacementSpec::SelfCantBeCountered);
}
