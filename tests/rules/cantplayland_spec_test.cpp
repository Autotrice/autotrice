// CantPlayLand statics: `S:Mode$ CantPlayLand | Player$ You|Player|Opponent` is read, and so is a single `Origin$`
// zone; a card set, a chosen name and conditions stay manual with a reason.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/land_play_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
LandPlayStatic parse(const char *line)
{
    return LandPlayStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

FaceSupport faceOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(CantplaylandSpecTest, PlayerWordsAreRead)
{
    using B = ValidSelector::PlayerTerm::Base;
    const LandPlayStatic you = parse("Mode$ CantPlayLand | Player$ You | Description$ You can't play lands.");
    EXPECT_TRUE(you.isSupported());
    EXPECT_TRUE(you.forbids);
    EXPECT_TRUE(you.affects(true));
    EXPECT_FALSE(you.affects(false));
    EXPECT_EQ(parse("Mode$ CantPlayLand | Player$ Opponent").target.base, B::Opponent);
    EXPECT_TRUE(parse("Mode$ CantPlayLand | Player$ Opponent").affects(false));
    EXPECT_FALSE(parse("Mode$ CantPlayLand | Player$ Opponent").affects(true));
    // No Player$: "Players can't play lands."
    const LandPlayStatic all = parse("Mode$ CantPlayLand | Description$ Players can't play lands.");
    EXPECT_TRUE(all.isSupported());
    EXPECT_TRUE(all.affects(true));
    EXPECT_TRUE(all.affects(false));
}

TEST(CantplaylandSpecTest, MoreLandsThanYouNeedsAReadableCount)
{
    const LandPlayStatic spec = parse("Mode$ CantPlayLand | Player$ Opponent.withMoreLandsThanYou");
    EXPECT_TRUE(spec.present);
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.target.moreLandsThanYou);
    EXPECT_FALSE(spec.affects(false)); // Unknown: never restricts
    EXPECT_FALSE(spec.affects(false, false));
    EXPECT_TRUE(spec.affects(false, true));
    EXPECT_FALSE(spec.affects(true, true)); // the controller is not an opponent
}

TEST(CantplaylandSpecTest, OtherFormsStayManual)
{
    for (const char *line :
         {"Mode$ CantPlayLand | ValidCard$ Card.setARN", "Mode$ CantPlayLand | ValidCard$ Card.NamedCard",
          "Mode$ CantPlayLand | Player$ Player.IsRemembered"}) {
        const LandPlayStatic spec = parse(line);
        EXPECT_TRUE(spec.present) << line;
        EXPECT_FALSE(spec.isSupported()) << line;
        EXPECT_FALSE(spec.reasons.isEmpty()) << line;
    }
    EXPECT_FALSE(parse("Mode$ CantPlayLand | Player$ You | EffectZone$ Command").isSupported());
}

TEST(CantplaylandSpecTest, OriginIsReadAsOneZoneWord)
{
    const LandPlayStatic spec = parse("Mode$ CantPlayLand | Player$ You | Origin$ Hand");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.originZone, QStringLiteral("Hand"));
    EXPECT_TRUE(spec.appliesFrom(QStringLiteral("Hand")));
    EXPECT_FALSE(spec.appliesFrom(QStringLiteral("Graveyard")));
    EXPECT_FALSE(spec.appliesFrom(QString())); // a zone-less count does not apply it
    EXPECT_TRUE(parse("Mode$ CantPlayLand | Player$ You").appliesFrom(QString()));
    // A list of zones is not one zone word.
    EXPECT_FALSE(parse("Mode$ CantPlayLand | Player$ You | Origin$ Hand,Graveyard").isSupported());
}

TEST(CantplaylandSpecTest, GateIsCarriedAndJudgedLater)
{
    // IsPresent$ / CheckSVar$ are the shared condition reader's: the parser records them, the server measures them.
    const LandPlayStatic present = parse("Mode$ CantPlayLand | IsPresent$ Land | PresentCompare$ GE10");
    EXPECT_TRUE(present.isSupported());
    EXPECT_TRUE(present.condition.conditional);
    EXPECT_TRUE(present.condition.hasPresence);
    EXPECT_TRUE(parse("Mode$ CantPlayLand | Player$ You | CheckSVar$ X").isSupported());
    EXPECT_FALSE(parse("Mode$ CantPlayLand | Player$ You").condition.conditional);
    // A gate key the reader can't take still leaves it manual.
    EXPECT_FALSE(parse("Mode$ CantPlayLand | IsPresent$ Land | PresentZone$ Stack").isSupported());
}

TEST(CantplaylandSpecTest, AttackedWithCreaturesThisTurnIsRead)
{
    const LandPlayStatic spec = parse("Mode$ CantPlayLand | Player$ Opponent.attackedWithCreaturesThisTurn");
    EXPECT_TRUE(spec.present);
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.attackedWithCreaturesThisTurn);
    EXPECT_TRUE(spec.target.allows(false));
    EXPECT_FALSE(spec.target.allows(true));
    EXPECT_FALSE(spec.affects(false)); // did not attack with a creature: restricted
    EXPECT_TRUE(spec.affects(false, std::nullopt, false, true));
    // The same property is read from Affected$ of an AdjustLandPlays line.
    const LandPlayStatic extra =
        parse("Mode$ Continuous | Affected$ You.attackedWithCreaturesThisTurn | AdjustLandPlays$ 1");
    EXPECT_TRUE(extra.isSupported());
    EXPECT_TRUE(extra.attackedWithCreaturesThisTurn);
    EXPECT_FALSE(extra.affects(true));
    EXPECT_TRUE(extra.affects(true, std::nullopt, false, true));
}

TEST(CantplaylandSpecTest, AdjustLandPlaysIsNotAForbid)
{
    const LandPlayStatic extra = parse("Mode$ Continuous | Affected$ You | AdjustLandPlays$ 2");
    EXPECT_TRUE(extra.isSupported());
    EXPECT_FALSE(extra.forbids);
}

TEST(CantplaylandSpecTest, FaceSupportFollowsTheStatic)
{
    for (const char *line : {"S:Mode$ CantPlayLand | Player$ You | Description$ You can't play lands.",
                             "S:Mode$ CantPlayLand | Description$ Players can't play lands."}) {
        const FaceSupport s = faceOf(line);
        EXPECT_FALSE(s.vetoedByStatic) << line << ": " << s.vetoReasons.join(",").toStdString();
    }
    const FaceSupport named = faceOf("S:Mode$ CantPlayLand | ValidCard$ Card.NamedCard");
    EXPECT_TRUE(named.vetoedByStatic);
    EXPECT_TRUE(faceOf("S:Mode$ CantPlayLand | ValidCard$ Card.setARN").vetoedByStatic);
}
