// t8-519: Four one-card loop and choice pieces.
// Damping Engine: a `Continuous,CantPlayLand,CantBeCast` combined static, whose player word is
// `Player.withMostPermanentInPlay`. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/land_play_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
// Damping Engine's static line, with a made-up card name and without its payment to ignore it.
const char *kDampingLine = "Mode$ Continuous,CantPlayLand,CantBeCast | Affected$ Player.withMostPermanentInPlay | "
                           "ValidCard$ Artifact,Creature,Enchantment,Land | Caster$ Player.withMostPermanentInPlay | "
                           "Player$ Player.withMostPermanentInPlay | Description$ x";

LandPlayStatic landOf(const char *line)
{
    return LandPlayStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

CastRestrictionStatic castOf(const char *line)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

FaceSupport faceOf(const QString &staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + staticLine + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(T8519FourOneCardLoopAndChoicePiecesTest, MostPermanentsPlayerWordIsRead)
{
    const ValidSelector::PlayerTerm term =
        ValidSelector::parsePlayerTerm(QStringLiteral("Player.withMostPermanentInPlay"));
    EXPECT_TRUE(term.isSupported());
    EXPECT_TRUE(term.mostPermanents);
    EXPECT_TRUE(term.allows(true));
    EXPECT_TRUE(term.allows(false)); // any player, narrowed by the board
    // The board decides: unreadable is Unknown (never restricts), a tie or a non-leader is No.
    EXPECT_EQ(term.mostPermanentsMatch(std::nullopt), Match::Unknown);
    EXPECT_EQ(term.mostPermanentsMatch(true), Match::Yes);
    EXPECT_EQ(term.mostPermanentsMatch(false), Match::No);
    // A plain player word does not ask for the board.
    EXPECT_EQ(ValidSelector::parsePlayerTerm(QStringLiteral("Opponent")).mostPermanentsMatch(std::nullopt), Match::Yes);
}

TEST(T8519FourOneCardLoopAndChoicePiecesTest, DampingEngineCombinedStaticIsSupported)
{
    const LandPlayStatic land = landOf(kDampingLine);
    EXPECT_TRUE(land.present);
    EXPECT_TRUE(land.forbids);
    EXPECT_TRUE(land.isSupported()) << land.reasons.join(",").toStdString();

    const CastRestrictionStatic cast = castOf(kDampingLine);
    EXPECT_TRUE(cast.present());
    EXPECT_TRUE(cast.isSupported()) << cast.reasons.join(",").toStdString();

    const FaceSupport support = faceOf(QStringLiteral("S:") + QString::fromLatin1(kDampingLine));
    EXPECT_FALSE(support.vetoedByStatic) << support.vetoReasons.join(",").toStdString();
}

TEST(T8519FourOneCardLoopAndChoicePiecesTest, APaymentToIgnoreTheLockKeepsItManual)
{
    const QByteArray line = QByteArray(kDampingLine) + " | IgnoreEffectCost$ Sac<1/Permanent>";
    EXPECT_FALSE(landOf(line.constData()).isSupported());
    EXPECT_FALSE(castOf(line.constData()).isSupported());
}

TEST(T8519FourOneCardLoopAndChoicePiecesTest, DampingEngineMostPermanentsNarrowsBothParts)
{
    const LandPlayStatic land = landOf(kDampingLine);
    EXPECT_TRUE(land.affects(true, std::nullopt, false, false, true));
    EXPECT_FALSE(land.affects(true, std::nullopt, false, false, false));        // not the leader: not affected
    EXPECT_FALSE(land.affects(true, std::nullopt, false, false, std::nullopt)); // unreadable: never restricts

    const CastRestrictionStatic cast = castOf(kDampingLine);
    EXPECT_TRUE(cast.casterMostPermanents);
    EXPECT_TRUE(cast.affectsCaster(true, true));
}

TEST(T8519FourOneCardLoopAndChoicePiecesTest, ValidCardThatMayNotCoverALandStaysManual)
{
    // A set or a chosen name cannot be checked against a played land, so the line keeps its reason.
    for (const char *card : {"Card.setARN", "Card.NamedCard"}) {
        const QString line = QStringLiteral("Mode$ CantPlayLand | ValidCard$ %1").arg(QString::fromLatin1(card));
        const LandPlayStatic spec = landOf(line.toLatin1());
        EXPECT_TRUE(spec.present) << card;
        EXPECT_FALSE(spec.isSupported()) << card;
        EXPECT_FALSE(spec.reasons.isEmpty()) << card;
    }
}
