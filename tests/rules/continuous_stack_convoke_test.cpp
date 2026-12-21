// Continuous AffectedZone$ Stack granting Convoke: the keyword is read; keywords outside the informational set
// stay manual. Scripts are made-up cards.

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

TEST(ContinuousStackConvokeTest, UnreadStackKeywordsStayManual)
{
    for (const char *keyword : {"Flash", "Foretell"}) {
        const QString line =
            QStringLiteral("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ ") +
            QString::fromLatin1(keyword);
        const QStringList veto = vetoOf(line.toLatin1().constData());
        EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:") + QString::fromLatin1(keyword)))
            << keyword << ": " << veto.join(',').toStdString();
    }
}

namespace
{
QStringList vetoOfWithSvar(const char *staticLine, const char *svar)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") +
                         QString::fromLatin1(staticLine) + QStringLiteral("\nSVar:") + QString::fromLatin1(svar) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}
} // namespace

TEST(ContinuousStackConvokeTest, AMeasurableGateOnAStackGrantIsRead)
{
    const char *gated = "Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | CheckSVar$ X | "
                        "SVarCompare$ EQ0 | AddKeyword$ Convoke";
    const char *svar = "X:Count$Valid Artifact.YouCtrl";
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + QString::fromLatin1(gated) +
                         QStringLiteral("\nSVar:") + QString::fromLatin1(svar);
    const CardFace face = CardScript::parse(text).faces[0];
    const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(gated)), face.svars);
    EXPECT_TRUE(g.supported()) << g.unsupported.join(',').toStdString();
    EXPECT_TRUE(g.condition.conditional);
    EXPECT_TRUE(vetoOfWithSvar(gated, svar).isEmpty()) << vetoOfWithSvar(gated, svar).join(',').toStdString();
    const char *turn = "Mode$ Continuous | Condition$ PlayerTurn | Affected$ Card.YouCtrl | AffectedZone$ Stack | "
                       "AddKeyword$ Cascade";
    EXPECT_TRUE(vetoOf(turn).isEmpty()) << vetoOf(turn).join(',').toStdString();
}

TEST(ContinuousStackConvokeTest, AGateTheServerCannotMeasureStaysManual)
{
    const char *gated = "Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | CheckSVar$ Missing | "
                        "SVarCompare$ EQ0 | AddKeyword$ Convoke";
    EXPECT_FALSE(vetoOf(gated).isEmpty());
    // A gate on a Hand grant is still refused: only the stack reader measures it.
    EXPECT_FALSE(vetoOfWithSvar("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Hand | CheckSVar$ X | "
                                "SVarCompare$ EQ0 | AddKeyword$ Cycling:2",
                                "X:Count$Valid Artifact.YouCtrl")
                     .isEmpty());
}

TEST(ContinuousStackConvokeTest, GatesAndOtherZonesStayManual)
{
    // EffectZone$ Command is a host zone the walk reads.
    EXPECT_TRUE(vetoOf("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke | "
                       "EffectZone$ Command")
                    .isEmpty());
    EXPECT_FALSE(vetoOf("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke | "
                        "AddPower$ 1")
                     .isEmpty());
    EXPECT_FALSE(
        vetoOf("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Graveyard | AddKeyword$ Convoke").isEmpty());
}
