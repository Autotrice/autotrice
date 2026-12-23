// T8-193 selector terms follow-up: blocking and blocked-by the source.
// The battlefield keyword walk carries the source's combat relations, so an AddKeyword$ static may name
// `Creature.blockingSource` / `Creature.blockedBySource` in its Affected$. A target that sacrifices its own
// source still has no combat entry at resolve and keeps the manual reason. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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

QStringList staticReasons(const QString &line)
{
    CardFace face;
    face.statics.append(ScriptAbility::parse(line));
    return checkSupport(face).vetoReasons;
}

QStringList linkReasons(const QString &ability)
{
    return checkAbilityLink(ScriptAbility::parse(ability), false, nullptr);
}

const char *kKeywordAffected =
    "Mode$ Continuous | Affected$ Creature.blockedBySource,Creature.blockingSource | AddKeyword$ Lifelink";

} // namespace

// The Affected$ of a battlefield keyword grant is read with the source's combat entry, so both references parse.
TEST(T8_193BlockingAndBlockedByTheSource, KeywordGrantAffectedReadsCombatReferences)
{
    const KeywordGrant grant = KeywordGrant::parse(ScriptAbility::parse(kKeywordAffected), {}, true);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(", ").toStdString();
    EXPECT_TRUE(grant.affected.isSupported());
    EXPECT_EQ(grant.keywords, QStringList{"Lifelink"});
}

// The whole Continuous line is supported: neither the grant nor the generic Affected$ loop reports the references.
TEST(T8_193BlockingAndBlockedByTheSource, ContinuousKeywordGrantIsSupported)
{
    EXPECT_TRUE(staticReasons(QString::fromLatin1(kKeywordAffected)).isEmpty())
        << staticReasons(QString::fromLatin1(kKeywordAffected)).join(", ").toStdString();
}

// Matching still refuses to guess: the selector is only Yes when the combat facts say so.
TEST(T8_193BlockingAndBlockedByTheSource, AffectedMatchesOnlyTheSourcesCombatCounterparts)
{
    const KeywordGrant grant = KeywordGrant::parse(ScriptAbility::parse(kKeywordAffected), {}, true);
    CardFacts blocker = creature();
    blocker.blockingSourceKnown = true;
    blocker.blockingSource = true;
    EXPECT_EQ(grant.affected.matches(blocker), Match::Yes);

    CardFacts blocked = creature();
    blocked.blockedBySourceKnown = true;
    blocked.blockedBySource = true;
    EXPECT_EQ(grant.affected.matches(blocked), Match::Yes);

    CardFacts bystander = creature();
    bystander.blockingSourceKnown = true;
    bystander.blockedBySourceKnown = true;
    EXPECT_EQ(grant.affected.matches(bystander), Match::No);

    // Blocks not settled, or no source: unknown, never a grant.
    EXPECT_EQ(grant.affected.matches(creature()), Match::Unknown);
}

// A zone grant is not read by the battlefield walk (its facts carry no combat relations), so it stays manual.
TEST(T8_193BlockingAndBlockedByTheSource, ZoneKeywordGrantKeepsTheCombatReferencesManual)
{
    const QString line = QStringLiteral("Mode$ Continuous | Affected$ Creature.blockingSource | "
                                        "AffectedZone$ Hand | AddKeyword$ Cycling:2");
    CardFace face;
    face.statics.append(ScriptAbility::parse(line));
    EXPECT_FALSE(checkSupport(face).vetoReasons.isEmpty());
}

// Baneclaw Marauder's shapes: a PumpAll on the source's blockers and a dies trigger watching them.
TEST(T8_193BlockingAndBlockedByTheSource, BlockingSourceEffectsAndTriggersAreSupported)
{
    EXPECT_TRUE(linkReasons(QStringLiteral(
                                "DB$ PumpAll | ValidCards$ Creature.blockingSource | NumAtt$ -1 | NumDef$ -1"))
                    .isEmpty());

    CardFace face;
    face.triggers.append(ScriptAbility::parse("Mode$ AttackerBlocked | ValidCard$ Card.Self | "
                                              "TriggerZones$ Battlefield | Execute$ TrigPump"));
    face.svars.insert("TrigPump", "DB$ PumpAll | ValidCards$ Creature.blockingSource | NumAtt$ -1 | NumDef$ -1");
    face.triggers.append(ScriptAbility::parse("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                              "ValidCard$ Creature.blockingSource | Execute$ TrigLoseLife | "
                                              "TriggerZones$ Battlefield"));
    face.svars.insert("TrigLoseLife", "DB$ LoseLife | Defined$ TriggeredCardController | LifeAmount$ 1");
    const FaceSupport support = checkSupport(face);
    for (const AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(", ").toStdString();
    }
}

// Tinder Wall / Urborg Panther / Wall of Corpses: the cost sacrifices the source, so at resolve there is no
// combat entry to read and the last-known-information forms stay manual.
TEST(T8_193BlockingAndBlockedByTheSource, SacrificingTheSourceKeepsTheLkiFormsManual)
{
    EXPECT_FALSE(
        linkReasons(QStringLiteral(
                        "AB$ DealDamage | Cost$ R Sac<1/CARDNAME> | ValidTgts$ Creature.blockedBySourceLKI | NumDmg$ 2"))
            .isEmpty());
    EXPECT_FALSE(linkReasons(QStringLiteral(
                                 "AB$ Destroy | Cost$ B Sac<1/CARDNAME> | ValidTgts$ Creature.blockingSource"))
                     .isEmpty());
}
