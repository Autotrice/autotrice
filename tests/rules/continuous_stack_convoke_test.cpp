// Continuous AffectedZone$ Stack granting Convoke: the keyword is read; Improvise and other keywords stay manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList vetoOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}
} // namespace

TEST(ContinuousStackConvokeTest, ConvokeOnSpellsYouCastIsRead)
{
    const char *line = "Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke";
    const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(line)));
    EXPECT_TRUE(g.supported());
    EXPECT_TRUE(g.stack);
    EXPECT_EQ(g.keywords, QStringList({"Convoke"}));
    EXPECT_TRUE(vetoOf(line).isEmpty()) << vetoOf(line).join(',').toStdString();
}

TEST(ContinuousStackConvokeTest, ImproviseAndOtherKeywordsStayManual)
{
    for (const char *keyword : {"Improvise", "Storm", "Rebound", "Dredge", "Delve", "Flash", "Ninjutsu"}) {
        const QString line =
            QStringLiteral("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ ") +
            QString::fromLatin1(keyword);
        const QStringList veto = vetoOf(line.toLatin1().constData());
        EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:") + QString::fromLatin1(keyword)))
            << keyword << ": " << veto.join(',').toStdString();
    }
}

TEST(ContinuousStackConvokeTest, GatesAndOtherZonesStayManual)
{
    EXPECT_FALSE(vetoOf("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke | "
                        "EffectZone$ Command")
                     .isEmpty());
    EXPECT_FALSE(vetoOf("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke | "
                        "AddPower$ 1")
                     .isEmpty());
    EXPECT_FALSE(
        vetoOf("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Graveyard | AddKeyword$ Convoke").isEmpty());
}
