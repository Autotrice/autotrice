// t8-128: dynamic card/state predicates, the "count as" hidden keyword: a graveyard Continuous static adds a hidden
// keyword to its own card (`Pardic Firecat`: "CARDNAME count as Flame Burst."), and a `hasKeyword` selector reads it
// (`Flame Burst`: `Count$ValidGraveyard Card.hasKeywordCARDNAME count as Flame Burst.`). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
const char *kCountAs = "CARDNAME count as Flame Burst.";
const char *kGraveyardStatic =
    "Mode$ Continuous | Affected$ Card.Self | EffectZone$ Graveyard | AffectedZone$ Graveyard | "
    "AddHiddenKeyword$ CARDNAME count as Flame Burst. | Description$ If CARDNAME is in a graveyard, effects from "
    "spells named Flame Burst count it as a card named Flame Burst.";

CardFacts keywordCard(const QStringList &keywords, bool known = true, bool incomplete = false)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.keywordsKnown = known;
    f.keywordsIncomplete = incomplete;
    f.keywords = keywords;
    return f;
}

QStringList reasonsFor(const char *staticLine)
{
    QStringList reasons;
    statics::checkContinuous(CardFace(), ScriptAbility::parse(QString::fromLatin1(staticLine)), reasons);
    return reasons;
}

FaceSupport supportOf(const char *script)
{
    return checkSupport(CardScript::parse(QString::fromUtf8(script)).faces[0]);
}
} // namespace

// The selector reads an arbitrary hidden-keyword text, not only a printed keyword name.
TEST(T8128DynamicPredicatesTest, HasKeywordReadsAHiddenKeywordText)
{
    const ValidSelector s = ValidSelector::parse(QStringLiteral("Card.hasKeyword") + QString::fromLatin1(kCountAs));
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(',').toStdString();
    EXPECT_EQ(s.matches(keywordCard({QString::fromLatin1(kCountAs)})), Match::Yes);
    EXPECT_EQ(s.matches(keywordCard({QStringLiteral("Flying")})), Match::No);
    // No keyword list at all, or one that may miss a keyword: Unknown, never No.
    EXPECT_EQ(s.matches(keywordCard({QStringLiteral("Flying")}, false)), Match::Unknown);
    EXPECT_EQ(s.matches(keywordCard({QStringLiteral("Flying")}, true, true)), Match::Unknown);
}

TEST(T8128DynamicPredicatesTest, NegatedHasKeywordReadsTheSameText)
{
    const ValidSelector s = ValidSelector::parse(QStringLiteral("Card.!hasKeyword") + QString::fromLatin1(kCountAs));
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(',').toStdString();
    EXPECT_EQ(s.matches(keywordCard({QString::fromLatin1(kCountAs)})), Match::No);
    EXPECT_EQ(s.matches(keywordCard({QStringLiteral("Flying")})), Match::Yes);
    EXPECT_EQ(s.matches(keywordCard({}, false)), Match::Unknown);
}

// A graveyard grant keeps the hidden keyword text, beside the alt-cast keywords it already read.
TEST(T8128DynamicPredicatesTest, GraveyardHiddenKeywordGrantIsRead)
{
    const ZoneKeywordGrant grant = ZoneKeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(kGraveyardStatic)));
    EXPECT_TRUE(grant.present);
    EXPECT_TRUE(grant.graveyard);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_EQ(grant.hiddenKeywords, QStringList{QString::fromLatin1(kCountAs)});
}

// Outside a graveyard the hidden keyword is not a card-facts keyword: the combat readers keep their own meanings.
TEST(T8128DynamicPredicatesTest, HiddenKeywordOutsideAGraveyardIsNotAGrant)
{
    const ZoneKeywordGrant grant = ZoneKeywordGrant::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Creature | AddHiddenKeyword$ CARDNAME count as Flame Burst.")));
    EXPECT_FALSE(grant.present);
}

TEST(T8128DynamicPredicatesTest, CheckContinuousAcceptsTheGraveyardCountAsStatic)
{
    const QStringList reasons = reasonsFor(kGraveyardStatic);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    // The same hidden keyword on the battlefield stays refused: no reader runs it there.
    EXPECT_FALSE(reasonsFor("Mode$ Continuous | Affected$ Creature | AddHiddenKeyword$ CARDNAME count as Flame Burst.")
                     .isEmpty());
}

// `copiedSpell`: a copy of a spell, read as a card fact.
TEST(T8128DynamicPredicatesTest, CopiedSpellReadsTheFact)
{
    for (const char *form : {"Card.copiedSpell", "Card.!copiedSpell", "Card.!token+!copiedSpell"}) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(form));
        EXPECT_TRUE(s.isSupported()) << form << ": " << s.unsupported.join(',').toStdString();
    }
    CardFacts f = keywordCard({});
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.copiedSpell")).matches(f), Match::Unknown);
    f.copiedSpellKnown = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.copiedSpell")).matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!copiedSpell")).matches(f), Match::Yes);
    f.copiedSpell = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.copiedSpell")).matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!copiedSpell")).matches(f), Match::No);
}

// The whole spell: a count over a graveyard selector that reads the hidden keyword is automated.
TEST(T8128DynamicPredicatesTest, CountAsCardScriptIsAutomated)
{
    const FaceSupport support = supportOf(
        "Name:Test Count As\n"
        "ManaCost:1 R\n"
        "Types:Instant\n"
        "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ X | SpellDescription$ CARDNAME deals X damage to any target.\n"
        "SVar:X:Count$ValidGraveyard Card.hasKeywordCARDNAME count as Flame Burst./Plus.2\n");
    EXPECT_FALSE(support.vetoed);
    QStringList why = support.vetoReasons;
    for (const AbilitySupport &a : support.abilities) {
        why += a.reasons;
    }
    EXPECT_FALSE(why.join(',').contains(QLatin1String("hasKeyword"))) << why.join(',').toStdString();
}
