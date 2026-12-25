// T8-395: Protection keyword forms (part 1). A static or Animate grant of a Protection quality that ProtectionSpec
// already reads (the controlling player, the player the granting permanent chose, a chosen name on its controller) is
// understood; qualities with no reader, or whose choice the server doesn't keep (number, parity), stay manual. Scripts
// are the real card shapes, not card names.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &body)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n") + body);
    return checkSupport(script.faces[0]).vetoReasons;
}

bool grantable(const QString &keyword)
{
    return isGrantableParamKeyword(keyword);
}
} // namespace

TEST(T8_395ProtectionP1, EachOpponentIsGrantable)
{
    EXPECT_TRUE(grantable(QStringLiteral("Protection:Player.Opponent:each of your opponents")));
    const QStringList reasons = reasonsOf(QStringLiteral(
        "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:Player.Opponent:each of your opponents\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8_395ProtectionP1, ChosenPlayerIsReadOnlyWhereTheGrantorsChoiceIsKnown)
{
    const QString keyword = QStringLiteral("Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName");
    EXPECT_TRUE(isChosenPlayerProtection(keyword));
    // A copy or an effect that hands the keyword on has no chosen player to read.
    EXPECT_FALSE(grantable(keyword));
    EXPECT_FALSE(isChosenPlayerProtection(QStringLiteral("Protection:Player.Opponent")));
}

TEST(T8_395ProtectionP1, TheNamedPlayersSourcesAreStopped)
{
    const ProtectionSpec spec = ProtectionSpec::parse(playerProtectionKeyword(2));
    CardFacts facts;
    EXPECT_EQ(spec.matches(facts), Match::Unknown) << "nobody is known to control the source";
    facts.controllerId = 2;
    EXPECT_EQ(spec.matches(facts), Match::Yes);
    facts.controllerId = 1;
    EXPECT_EQ(spec.matches(facts), Match::No);
}

TEST(T8_395ProtectionP1, ChosenNameNumberAndParityOnAPermanentStayManual)
{
    // The server doesn't keep the number or parity, so the protection would never apply.
    for (const char *k :
         {"Protection:ChosenName", "Protection:Card.cmcNEChosenNumber,Emblem:each mana value other than ChosenNumber",
          "Protection:Card.cmcNEChosenNumber",
          "Protection:Card.cmcChosenEvenOdd,Emblem.cmcChosenEvenOdd:each mana value of chosenEvenOdd."}) {
        EXPECT_FALSE(grantable(QString::fromLatin1(k))) << k;
        EXPECT_FALSE(reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ %1\n")
                                   .arg(QString::fromLatin1(k)))
                         .isEmpty())
            << k;
    }
}

TEST(T8_395ProtectionP1, ARemovedProtectionMatchesByQuality)
{
    EXPECT_TRUE(keywordRemovalMatches(QStringLiteral("Protection:Player.Opponent"),
                                      QStringLiteral("Protection:Player.Opponent:each of your opponents")));
    EXPECT_FALSE(
        keywordRemovalMatches(QStringLiteral("Protection:Player.Opponent"), QStringLiteral("Protection:Card.Red:red")));
}

TEST(T8_395ProtectionP1, NotedTypeStaysManual)
{
    EXPECT_FALSE(grantable(QStringLiteral("Protection:Creature.NotedType")));
}

TEST(T8_395ProtectionP1, UnreadQualitiesStayManual)
{
    EXPECT_FALSE(grantable(QStringLiteral("Protection:Card.ColorsYouCtrl:colorsYouCtrl:Card.CardUID_HostCardUID")));
    EXPECT_FALSE(grantable(QStringLiteral("Protection:Player.Nonsense")));
}

TEST(T8_395ProtectionP1, ChosenNameOnYouIsAPlayerProtectionTheServerReads)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:W W\nTypes:Enchantment\n"
                       "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:ChosenName | Description$ x\n"));
    ASSERT_FALSE(script.faces[0].statics.isEmpty());
    const PlayerKeywordStatic spec = PlayerKeywordStatic::parse(script.faces[0].statics[0]);
    EXPECT_TRUE(spec.supported());
    EXPECT_EQ(spec.protections.size(), 1);
    EXPECT_TRUE(reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:ChosenName\n"))
                    .isEmpty());
}

TEST(T8_395ProtectionP1, AnimateGrantsEachOpponentProtection)
{
    const QStringList reasons =
        reasonsOf(QStringLiteral("A:AB$ Animate | Cost$ 1 | Types$ Avatar | Duration$ Permanent | Keywords$ "
                                 "Protection:Player.Opponent:each of your "
                                 "opponents\n"));
    for (const QString &r : reasons) {
        EXPECT_FALSE(r.contains(QLatin1String("Protection"))) << r.toStdString();
    }
}

TEST(T8_395ProtectionP1, ASelfGrantFromTheChosenPlayerIsSupported)
{
    for (const char *affected : {"Affected$ Card.Self", "AffectedDefined$ Self"}) {
        const QStringList reasons = reasonsOf(QStringLiteral("S:Mode$ Continuous | %1 | AddKeyword$ "
                                                             "Protection:Player.PlayerUID_ChosenPlayerUID:"
                                                             "ChosenPlayerName\n")
                                                  .arg(QString::fromLatin1(affected)));
        EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
    }
    EXPECT_FALSE(
        reasonsOf(
            QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Protection:Creature.NotedType\n"))
            .isEmpty());
}
