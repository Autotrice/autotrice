// M2-3: player keywords from statics with You/Player subjects: `You,Creature.YouCtrl` hexproof/shroud/protection and
// `AddKeyword$ UntapAdjust:<sel>:<n>` on players. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *lines)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + QString::fromLatin1(lines) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList reasonsOf(const char *lines)
{
    return supportOf(lines).vetoReasons;
}
} // namespace

TEST(PlayerStaticsSpecTest, MixedYouAndPermanentsHexproofIsSupported)
{
    for (const char *line :
         {"S:Mode$ Continuous | Affected$ You,Creature.YouCtrl | AddKeyword$ Hexproof | Description$ x",
          "S:Mode$ Continuous | Affected$ You,Permanent.YouCtrl | AddKeyword$ Shroud | Description$ x",
          "S:Mode$ Continuous | Affected$ You,Permanent.YouCtrl | AddKeyword$ Protection:Card.Red:red | Description$ x",
          "S:Mode$ Continuous | Affected$ You,Card.Self | AddKeyword$ Hexproof | Condition$ PlayerTurn | "
          "Description$ x"}) {
        const FaceSupport s = supportOf(line);
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << line << ": " << s.vetoReasons.join(',').toStdString();
        EXPECT_FALSE(s.vetoed) << line;
    }
}

TEST(PlayerStaticsSpecTest, MixedLineStillGrantsThePermanentPart)
{
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ You,Creature.YouCtrl | AddKeyword$ Hexproof"));
    EXPECT_TRUE(PlayerKeywordStatic::parse(line).supported());
    const KeywordGrant grant = KeywordGrant::parse(line, {}, true);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
}

TEST(PlayerStaticsSpecTest, MixedLinesThatAreNotPlayerKeywordsStayManual)
{
    // A player can't hold flying: the `You` part stays refused.
    EXPECT_TRUE(reasonsOf("S:Mode$ Continuous | Affected$ You,Creature.YouCtrl | AddKeyword$ Flying | Description$ x")
                    .contains(QStringLiteral("valid:You")));
    // An unreadable permanent selector is still refused.
    EXPECT_FALSE(reasonsOf("S:Mode$ Continuous | Affected$ You,Creature.Bogus$ | AddKeyword$ Hexproof | "
                           "Description$ x")
                     .isEmpty());
    // A condition the server can't read.
    EXPECT_FALSE(reasonsOf("S:Mode$ Continuous | Affected$ You,Creature.YouCtrl | AddKeyword$ Hexproof | "
                           "CheckSVar$ Nope | Description$ x")
                     .isEmpty());
}

TEST(PlayerStaticsSpecTest, UntapAdjustParses)
{
    const PlayerUntapAdjust all = PlayerUntapAdjust::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Artifact:1")));
    ASSERT_TRUE(all.supported()) << all.reasons.join(',').toStdString();
    EXPECT_EQ(all.limit, 1);
    EXPECT_TRUE(all.appliesTo(true));
    EXPECT_TRUE(all.appliesTo(false));

    const PlayerUntapAdjust opp = PlayerUntapAdjust::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Player.Opponent | AddKeyword$ UntapAdjust:Permanent:2")));
    ASSERT_TRUE(opp.supported());
    EXPECT_EQ(opp.limit, 2);
    EXPECT_FALSE(opp.appliesTo(true));
    EXPECT_TRUE(opp.appliesTo(false));

    const PlayerUntapAdjust you = PlayerUntapAdjust::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ You | AddKeyword$ UntapAdjust:Land:1")));
    ASSERT_TRUE(you.supported());
    EXPECT_TRUE(you.appliesTo(true));
    EXPECT_FALSE(you.appliesTo(false));

    const PlayerUntapAdjust gated = PlayerUntapAdjust::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Player | AddKeyword$ "
                                            "UntapAdjust:Land.nonBasic:1 | IsPresent$ Card.Self+untapped")));
    EXPECT_TRUE(gated.supported()) << gated.reasons.join(',').toStdString();
    EXPECT_TRUE(gated.condition.conditional);
}

TEST(PlayerStaticsSpecTest, UntapAdjustRefusesWhatItCannotRead)
{
    for (const char *line :
         {"Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Land",
          "Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Land:X",
          "Mode$ Continuous | Affected$ Creature | AddKeyword$ UntapAdjust:Land:1",
          "Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Land:1 | AddPower$ 1",
          "Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Land:1 | EffectZone$ Graveyard"}) {
        EXPECT_FALSE(PlayerUntapAdjust::parse(ScriptAbility::parse(QString::fromLatin1(line))).supported()) << line;
    }
}

TEST(PlayerStaticsSpecTest, UntapAdjustStaticIsSupported)
{
    for (const char *line :
         {"S:Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Artifact:1 | Description$ x",
          "S:Mode$ Continuous | Affected$ You | AddKeyword$ UntapAdjust:Land:1 | Description$ x",
          "S:Mode$ Continuous | Affected$ Player.Opponent | AddKeyword$ UntapAdjust:Permanent:2 | "
          "Description$ x",
          "S:Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Permanent:2 | "
          "IsPresent$ Card.Self+untapped | Description$ x"}) {
        const FaceSupport s = supportOf(line);
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << line << ": " << s.vetoReasons.join(',').toStdString();
        EXPECT_FALSE(s.vetoed) << line;
    }
    EXPECT_FALSE(
        reasonsOf("S:Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Land | Description$ x").isEmpty());
}
