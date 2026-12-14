// W21-16: Player, emblem, and multi-kicked valid selectors.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Instant\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

CardFacts makeCard(const QStringList &types, bool youControl = true)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.youControl = youControl;
    return f;
}

CardFacts makeEmblem(bool youControl = true)
{
    CardFacts f;
    f.isEmblem = true;
    f.youControl = youControl;
    return f;
}
} // namespace

TEST(ValidSelectorPlayerEmblemTest, EmblemSelectorParsingAndMatching)
{
    const ValidSelector emblemOnly = ValidSelector::parse(QStringLiteral("Emblem"));
    EXPECT_TRUE(emblemOnly.isSupported());

    const ValidSelector cardOrEmblem = ValidSelector::parse(QStringLiteral("Card,Emblem"));
    EXPECT_TRUE(cardOrEmblem.isSupported());

    const ValidSelector emblemYouCtrl = ValidSelector::parse(QStringLiteral("Emblem.YouCtrl"));
    EXPECT_TRUE(emblemYouCtrl.isSupported());

    const CardFacts card = makeCard({QStringLiteral("Creature"), QStringLiteral("Bear")}, true);
    const CardFacts yourEmblem = makeEmblem(true);
    const CardFacts oppEmblem = makeEmblem(false);

    EXPECT_EQ(emblemOnly.matches(card), Match::No);
    EXPECT_EQ(emblemOnly.matches(yourEmblem), Match::Yes);

    EXPECT_EQ(cardOrEmblem.matches(card), Match::Yes);
    EXPECT_EQ(cardOrEmblem.matches(yourEmblem), Match::Yes);

    EXPECT_EQ(emblemYouCtrl.matches(yourEmblem), Match::Yes);
    EXPECT_EQ(emblemYouCtrl.matches(oppEmblem), Match::No);
    EXPECT_EQ(emblemYouCtrl.matches(card), Match::No);

    // CR 114.5: an emblem is neither a card nor a permanent, even with unknown types on a token.
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card")).matches(yourEmblem), Match::No);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Permanent")).matches(yourEmblem), Match::No);

    CardFacts unknownToken;
    unknownToken.youControl = false;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.YouCtrl,Emblem.YouCtrl")).matches(unknownToken), Match::No);
    EXPECT_EQ(emblemOnly.matches(unknownToken), Match::No);

    // `Emblem` is a base object kind, not a card type property.
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Card.Emblem")).isSupported());
}

TEST(ValidSelectorPlayerEmblemTest, CounterCardEmblemIsSupported)
{
    EXPECT_TRUE(supported("Counter | TargetType$ Activated,Triggered | ValidTgts$ Card,Emblem"));
    EXPECT_TRUE(supported("Counter | TargetType$ Spell,Activated,Triggered | ValidTgts$ Card,Emblem"));
}

TEST(ValidSelectorPlayerEmblemTest, KickedAndNotKickedMatchWhileIndexedKickerStaysManual)
{
    const ValidSelector kicked = ValidSelector::parse(QStringLiteral("Card.Self+kicked"));
    const ValidSelector notKicked = ValidSelector::parse(QStringLiteral("Card.Self+!kicked"));
    ASSERT_TRUE(kicked.isSupported());
    ASSERT_TRUE(notKicked.isSupported());

    CardFacts card = makeCard({QStringLiteral("Creature")});
    card.isSource = true;
    EXPECT_EQ(kicked.matches(card), Match::Unknown);
    EXPECT_EQ(notKicked.matches(card), Match::Unknown);

    card.kickedKnown = true;
    card.kicked = true;
    EXPECT_EQ(kicked.matches(card), Match::Yes);
    EXPECT_EQ(notKicked.matches(card), Match::No);

    card.kicked = false;
    EXPECT_EQ(kicked.matches(card), Match::No);
    EXPECT_EQ(notKicked.matches(card), Match::Yes);

    // Indexed dual-kicker (`kicked 1`, `kicked 2`) and player nouns in card selectors stay manual.
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Card.Self+kicked 1")).isSupported());
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Card.Self+kicked 2")).isSupported());
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Player")).isSupported());
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Player.Opponent")).isSupported());
}
