// Continuous RemoveKeyword$: the affected permanents lose the named plain keywords while the static applies.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment Creature\nPT:1/1\nS:") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool vetoed(const char *staticLine)
{
    return supportOf(staticLine).vetoed;
}
} // namespace

TEST(RemovekeywordSpecTest, ParsesKeywordsAndSelector)
{
    const KeywordRemoval r = KeywordRemoval::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample & First Strike")));
    EXPECT_TRUE(r.supported()) << r.unsupported.join(',').toStdString();
    EXPECT_EQ(r.keywords, (QStringList{"Trample", "First Strike"}));
}

TEST(RemovekeywordSpecTest, PlainRemovalIsSupported)
{
    EXPECT_FALSE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample | "
                        "Description$ Creatures your opponents control lose trample."));
    EXPECT_FALSE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ First Strike"));
}

TEST(RemovekeywordSpecTest, AffectedDefinedSelfIsSupported)
{
    EXPECT_FALSE(vetoed("Mode$ Continuous | AffectedDefined$ Self | RemoveKeyword$ Flying"));
}

TEST(RemovekeywordSpecTest, ParameterisedKeywordsStayManual)
{
    // A parameterised keyword the keyword walk carries is removed like the printed one: automated by #2097.
    EXPECT_FALSE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Protection:Card.Red"));
    EXPECT_FALSE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Protection:Player.Opponent"));
    // The walk carries the chosen player by id, so the written form would match nothing: it stays manual.
    EXPECT_TRUE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ "
                       "Protection:Player.PlayerUID_ChosenPlayerUID"));
    EXPECT_TRUE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Ward:2"));
}

TEST(RemovekeywordSpecTest, UnknownKeywordStaysManual)
{
    // Banding is a known keyword since L7 (#1553).
    EXPECT_FALSE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Banding"));
}

TEST(RemovekeywordSpecTest, EmptyRemovalStaysManual)
{
    EXPECT_TRUE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ "));
}

// #3004: the keyword layer reads the removed and the granted keyword of one line.
TEST(RemovekeywordSpecTest, RemovalBesideAKeywordGrantIsRead)
{
    EXPECT_FALSE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample | AddKeyword$ Flying"));
}

TEST(RemovekeywordSpecTest, OtherFormsStayManual)
{
    // With a gate, outside the battlefield, with a selector that reads keywords, or beside a loss of all abilities.
    EXPECT_TRUE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample | "
                       "IsPresent$ Creature.YouCtrl"));
    EXPECT_TRUE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample | "
                       "AffectedZone$ Graveyard"));
    EXPECT_TRUE(vetoed("Mode$ Continuous | Affected$ Creature.withFlying | RemoveKeyword$ Trample"));
    EXPECT_TRUE(vetoed("Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample | "
                       "RemoveAllAbilities$ True"));
}
