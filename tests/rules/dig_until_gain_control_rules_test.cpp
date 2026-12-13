// DigUntil GainControl$: the found card enters under the caster's control, which only the battlefield can do.
// Made-up lines, plus the real cards when FORGE_CARDSFOLDER is set.

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kReason = QStringLiteral("param:DigUntil.GainControl");

QStringList check(const QString &rest)
{
    return checkAbilityLink(ScriptAbility::parse(QStringLiteral("SP$ DigUntil | Valid$ Land | ") + rest));
}

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}
} // namespace

TEST(DigUntilGainControlTest, AcceptedOntoTheBattlefield)
{
    EXPECT_EQ(check("FoundDestination$ Battlefield | GainControl$ True"), QStringList{});
    EXPECT_EQ(check("ValidTgts$ Opponent | IsCurse$ True | FoundDestination$ Battlefield | GainControl$ True | Tapped$ "
                    "True | RevealedDestination$ Graveyard"),
              QStringList{});
}

TEST(DigUntilGainControlTest, RefusedElsewhereAndWithOtherValues)
{
    EXPECT_TRUE(check("GainControl$ True").contains(kReason)); // the hand by default
    EXPECT_TRUE(check("FoundDestination$ Hand | GainControl$ True").contains(kReason));
    EXPECT_TRUE(check("FoundDestination$ Exile | GainControl$ True").contains(kReason));
    EXPECT_TRUE(check("FoundDestination$ Battlefield | GainControl$ False").contains(kReason));
    EXPECT_TRUE(check("FoundDestination$ Battlefield | GainControl$ Targeted").contains(kReason));
}

TEST(DigUntilGainControlTest, RealCards)
{
    const QString root = cardsFolder();
    if (root.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *path : {"j/jhoira_weatherlight_corsair", "s/smeagol_helpful_guide", "t/telemin_performance",
                             "a/atla_palani_nest_tender", "d/dreamshaper_shaman"}) {
        QFile file(QStringLiteral("%1/%2.txt").arg(root, QString::fromLatin1(path)));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        const FaceSupport support = checkSupport(CardScript::parse(QString::fromUtf8(file.readAll())).faces.value(0));
        EXPECT_FALSE(support.vetoed) << path;
        EXPECT_FALSE(support.abilities.isEmpty()) << path;
        QStringList reasons;
        for (const AbilitySupport &ability : support.abilities) {
            reasons += ability.reasons;
        }
        EXPECT_EQ(reasons, QStringList{}) << path << ": " << reasons.join(", ").toStdString();
    }
}
