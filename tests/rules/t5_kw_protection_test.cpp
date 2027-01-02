/** @file t5_kw_protection_test.cpp
 *  @brief ProtectionSpec reads the qualities a Forge Protection line names (a colour word,
 *         ProtectionColor, a defined quality, the Spell base, player qualities), keeps a quality it can't evaluate
 *         Unknown rather than wrong, and a trailing exception exempts only the source it names.
 *  @ingroup Tests
 */

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts sourceOf(const QStringList &colors)
{
    CardFacts facts;
    facts.colorsKnown = true;
    facts.colors = colors;
    return facts;
}

bool supported(const char *keyword)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nK:%1\n").arg(QString::fromLatin1(keyword));
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.keywordLines.size() == 1 && support.keywordLines[0].recognised &&
           support.keywordLines[0].reasons.isEmpty();
}
} // namespace

TEST(ProtectionKeyword, ColourWordMatchesOnlyThatColour)
{
    const ProtectionSpec red = ProtectionSpec::parse("Protection from red");
    ASSERT_TRUE(red.present);
    EXPECT_EQ(red.matches(sourceOf({QStringLiteral("Red")})), Match::Yes);
    EXPECT_EQ(red.matches(sourceOf({QStringLiteral("Green")})), Match::No);
    EXPECT_EQ(red.matches(sourceOf({})), Match::No);
}

TEST(ProtectionKeyword, ProtectionColorIsProtectionFromEachColor)
{
    // Escaped Shapeshifter: "protection from any color" is protection from each color.
    const ProtectionSpec spec = ProtectionSpec::parse("ProtectionColor");
    ASSERT_TRUE(spec.present);
    EXPECT_TRUE(spec.eachColor);
    EXPECT_EQ(spec.matches(sourceOf({QStringLiteral("Blue")})), Match::Yes);
    EXPECT_EQ(spec.matches(sourceOf({})), Match::No); // a colorless source
}

TEST(ProtectionKeyword, ChosenNameIsReadAsTheStoredName)
{
    const ProtectionSpec halo = ProtectionSpec::parse("Protection:ChosenName");
    ASSERT_TRUE(halo.present);
    ASSERT_TRUE(halo.selector.isSupported()) << halo.selector.unsupported.join(',').toStdString();
    CardFacts source;
    source.nameKnown = true;
    source.sourceChosenKnown = true;
    source.mutableCold().sourceChosenName = QStringLiteral("Goblin Guide");
    source.name = QStringLiteral("Goblin Guide");
    EXPECT_EQ(halo.matches(source), Match::Yes);
    source.name = QStringLiteral("Lightning Bolt");
    EXPECT_EQ(halo.matches(source), Match::No);
    source.mutableCold().sourceChosenName.clear();
    EXPECT_EQ(halo.matches(source), Match::No);
}

TEST(ProtectionKeyword, DefinedQualitiesStayUnknownNeverATypeTest)
{
    // A defined quality is not a card type: read as a bare word it would be a type test, answering No for a source
    // with known types instead of Unknown.
    for (const char *text : {"Protection from EachCMCAmongDefined", "Protection from NotCommanderColorID",
                             "Protection:EachCMCAmongDefined", "Protection:NotCommanderColorID"}) {
        const QList<ProtectionSpec> specs = ProtectionSpec::allIn({QString::fromLatin1(text)});
        ASSERT_EQ(specs.size(), 1) << text;
        CardFacts source;
        source.typesKnown = true;
        source.types = {QStringLiteral("Creature"), QStringLiteral("Shapeshifter")};
        EXPECT_EQ(specs[0].matches(source), Match::Unknown) << text;
    }
}

TEST(ProtectionKeyword, SpellQualitiesAreRead)
{
    for (const char *keyword : {"Protection:Spell", "Protection:Spell.nonColorless:colored spells"}) {
        const ProtectionSpec spec = ProtectionSpec::parse(QString::fromLatin1(keyword));
        EXPECT_TRUE(spec.present) << keyword;
        EXPECT_TRUE(spec.selector.isSupported())
            << keyword << ": " << spec.selector.unsupported.join(',').toStdString();
    }
}

TEST(ProtectionKeyword, PlayerQualitiesNameTheSourcesController)
{
    const ProtectionSpec opponents = ProtectionSpec::parse("Protection:Player.Opponent:each of your opponents");
    ASSERT_TRUE(opponents.present);
    ASSERT_TRUE(opponents.selector.isSupported()) << opponents.selector.unsupported.join(',').toStdString();
    CardFacts mine = sourceOf({});
    mine.youControl = true;
    EXPECT_EQ(opponents.matches(mine), Match::No);
    CardFacts theirs = sourceOf({});
    theirs.youControl = false;
    EXPECT_EQ(opponents.matches(theirs), Match::Yes);

    const ProtectionSpec chosen = ProtectionSpec::parse("Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName");
    ASSERT_TRUE(chosen.present);
    ASSERT_TRUE(chosen.selector.isSupported()) << chosen.selector.unsupported.join(',').toStdString();
    CardFacts facts;
    facts.chosenPlayerKnown = true;
    facts.controlledByChosenPlayer = true;
    EXPECT_EQ(chosen.matches(facts), Match::Yes);
    facts.controlledByChosenPlayer = false;
    EXPECT_EQ(chosen.matches(facts), Match::No);
}

TEST(ProtectionKeyword, TrailingExceptionExemptsOnlyTheNamedSource)
{
    const ProtectionSpec host = ProtectionSpec::parse("Protection:Card.Red:red:Card.CardUID_HostCardUID");
    ASSERT_TRUE(host.present);
    EXPECT_TRUE(host.hostException);
    CardFacts aura = sourceOf({QStringLiteral("Red")});
    EXPECT_EQ(host.matches(aura), Match::Yes);
    aura.isSource = true;
    EXPECT_EQ(host.matches(aura), Match::No);
}

TEST(ProtectionKeyword, HostControllerExceptionIsReadFromTheFacts)
{
    // Benevolent Blessing: the Aura granting the protection is controlled by the host's controller, so it is
    // exempt; another Aura of the protected colour is still stopped.
    const ProtectionSpec spec =
        ProtectionSpec::parse("Protection:Card.Red:red:Aura.ControlledBy Player.PlayerUID_HostCardControllerUID");
    ASSERT_TRUE(spec.present);
    EXPECT_FALSE(spec.exceptionUnreadable);
    CardFacts aura = sourceOf({QStringLiteral("Red")});
    aura.typesKnown = true;
    aura.types = {QStringLiteral("Aura")};
    aura.sourceKnown = true;
    aura.controllerId = 5;
    aura.mutableCold().sourceHostControllerId = 5;
    EXPECT_EQ(spec.matches(aura), Match::No);
    aura.controllerId = 6;
    EXPECT_EQ(spec.matches(aura), Match::Yes);
}

TEST(ProtectionKeyword, EveryUndecidableQualityIsUnknownNeverAWrongAnswer)
{
    for (const char *text : {"Protection from cardColors", "Protection from colorsYouCtrl",
                             "Protection:Creature.NotedType", "Protection:Card.cmcChosenEvenOdd"}) {
        const QList<ProtectionSpec> specs = ProtectionSpec::allIn({QString::fromLatin1(text)});
        ASSERT_EQ(specs.size(), 1) << text;
        EXPECT_EQ(specs[0].matches(sourceOf({QStringLiteral("Red")})), Match::Unknown) << text;
    }
}

TEST(ProtectionKeyword, BareProtectionIsUnknown)
{
    const QList<ProtectionSpec> specs = ProtectionSpec::allIn({QStringLiteral("Protection"), QStringLiteral("Flying")});
    ASSERT_EQ(specs.size(), 1);
    EXPECT_EQ(specs[0].matches(sourceOf({QStringLiteral("Red")})), Match::Unknown);
}

TEST(ProtectionKeyword, BareProtectionInASharedKeywordLineIsUnderstood)
{
    // Cairn Wanderer / Wretched Bonemass: "Protection" stands for whatever protection the shared card has; the
    // grant is understood and the protected card's targeting stays with the players.
    const KeywordGrant grant = KeywordGrant::parse(
        ScriptAbility::parse("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying & Protection | "
                             "SharedKeywordsZone$ Graveyard | SharedRestrictions$ Creature"),
        {}, true);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
}

TEST(ProtectionKeyword, EachCMCAmongDefinedIsStillNotGrantable)
{
    // It has no reader: granting it would make the protected card's answers wrong, so the static stays vetoed.
    const KeywordGrant grant = KeywordGrant::parse(
        ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Protection from "
                             "EachCMCAmongDefined"),
        {}, true);
    EXPECT_FALSE(grant.supported());
    EXPECT_TRUE(grant.unsupported.join(',').contains(QLatin1String("keyword:Protection from EachCMCAmongDefined")))
        << grant.unsupported.join(',').toStdString();
}

TEST(ProtectionKeyword, KeywordLinesReportProtectionColor)
{
    for (const char *keyword : {"ProtectionColor", "Protection:Spell"}) {
        const CardScript script = CardScript::parse(
            QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nK:%1\n").arg(QString::fromLatin1(keyword)));
        const FaceSupport support = checkSupport(script.faces[0]);
        ASSERT_EQ(support.keywordLines.size(), 1) << keyword;
        EXPECT_EQ(support.keywordLines[0].family, QStringLiteral("Protection")) << keyword;
        EXPECT_TRUE(support.keywordLines[0].recognised) << keyword;
        EXPECT_TRUE(support.keywordLines[0].reasons.isEmpty())
            << keyword << ": " << support.keywordLines[0].reasons.join(',').toStdString();
    }
    EXPECT_TRUE(supported("Protection from red"));
}
