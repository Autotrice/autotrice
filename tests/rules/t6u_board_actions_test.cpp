// t6u-board-actions: damage, destroy, sacrifice, life, tap and control params.
// Sacrifice reads ValidCard$ as its card set and ChangeNum$ as its amount, and accepts Mode$ TgtChoose (the pick
// the arm already asks); UntapAll reads ControllerUntaps$ on a player target. Made-up lines, plus the real Forge
// cards when FORGE_CARDSFOLDER is set.

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList check(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromUtf8(line)));
}

QStringList reasonsOf(const QString &cardText)
{
    QStringList out;
    const FaceSupport support = checkSupport(CardScript::parse(cardText).faces.value(0));
    for (const AbilitySupport &ability : support.abilities) {
        out += ability.reasons;
    }
    return out;
}

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

bool hasReason(const QStringList &reasons, const char *reason)
{
    for (const QString &each : reasons) {
        if (each.startsWith(QLatin1String(reason))) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(T6uBoardActions, SacrificeReadsValidCardAsItsSet)
{
    EXPECT_EQ(check("SP$ Sacrifice | ValidCard$ Card.Self"), QStringList{});
    EXPECT_EQ(check("SP$ Sacrifice | ValidCard$ Creature"), QStringList{});
    // Two card sets: the arm reads SacValid$ and would ignore the other.
    EXPECT_TRUE(check("SP$ Sacrifice | SacValid$ Land | ValidCard$ Creature").contains("param:Sacrifice.ValidCard"));
    // A selector the engine can't read keeps its own reason (X is not bound here).
    EXPECT_FALSE(check("SP$ Sacrifice | ValidCard$ Creature.cmcEQX").isEmpty());
}

TEST(T6uBoardActions, SacrificeReadsChangeNumAsTheAmount)
{
    EXPECT_EQ(check("SP$ Sacrifice | SacValid$ Land | ChangeNum$ 1"), QStringList{});
    EXPECT_EQ(check("SP$ Sacrifice | SacValid$ Land | ChangeNum$ 2"), QStringList{});
    EXPECT_TRUE(check("SP$ Sacrifice | SacValid$ Land | Amount$ 1 | ChangeNum$ 1")
                    .contains("param:Sacrifice.ChangeNum"));
    EXPECT_TRUE(check("SP$ Sacrifice | SacValid$ Land | ChangeNum$ -1").contains("param:Sacrifice.ChangeNum"));
    EXPECT_TRUE(check("SP$ Sacrifice | SacValid$ Land | ChangeNum$ X").contains("param:Sacrifice.ChangeNum"));
}

TEST(T6uBoardActions, SacrificeModeTgtChooseIsTheDefaultPick)
{
    EXPECT_EQ(check("SP$ Sacrifice | SacValid$ Creature | Mode$ TgtChoose"), QStringList{});
    EXPECT_TRUE(check("SP$ Sacrifice | SacValid$ Creature | Mode$ Defined").contains("param:Sacrifice.Mode"));
}

TEST(T6uBoardActions, UntapAllControllerUntapsReadsAPlayerTarget)
{
    EXPECT_EQ(check("SP$ UntapAll | ControllerUntaps$ True | ValidTgts$ Player | ValidCards$ Land.Basic"),
              QStringList{});
    EXPECT_TRUE(hasReason(check("SP$ UntapAll | ControllerUntaps$ True | ValidCards$ Land.Basic"),
                          "param:UntapAll.ControllerUntaps"));
    EXPECT_TRUE(hasReason(
        check("SP$ UntapAll | ControllerUntaps$ False | ValidTgts$ Player | ValidCards$ Land.Basic"),
        "param:UntapAll.ControllerUntaps"));
    EXPECT_TRUE(hasReason(check("SP$ TapAll | ControllerUntaps$ True | ValidTgts$ Player | ValidCards$ Land"),
                          "param:TapAll.ControllerUntaps"));
}

TEST(T6uBoardActions, GainControlGrantsKeywordsUntilEndOfTurn)
{
    EXPECT_EQ(check("SP$ GainControl | ValidTgts$ Creature | AddKWs$ Haste"), QStringList{});
    EXPECT_EQ(check("SP$ GainControl | ValidTgts$ Creature | AddKWs$ Haste & Flying | LoseControl$ LeavesPlay"),
              QStringList{});
    // The mass take still applies keywords only with an end-of-turn control change.
    EXPECT_TRUE(check("SP$ GainControl | AllValid$ Creature | AddKWs$ Haste").contains("param:GainControl.AddKWs"));
}

TEST(T6uBoardActions, RealCards)
{
    const QString root = cardsFolder();
    if (root.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    const QList<QPair<const char *, const char *>> cards = {
        // Sacrifice.ValidCard
        {"d/departed_deckhand", "param:Sacrifice.ValidCard"},
        {"d/dream_strix", "param:Sacrifice.ValidCard"},
        // Sacrifice.ChangeNum
        {"d/destructive_urge", "param:Sacrifice.ChangeNum"},
        {"f/foul_spirit", "param:Sacrifice.ChangeNum"},
        {"g/glacial_chasm", "param:Sacrifice.ChangeNum"},
        {"l/lava_runner", "param:Sacrifice.ChangeNum"},
        {"t/thresher_beast", "param:Sacrifice.ChangeNum"},
        // Sacrifice.Mode
        {"g/gluttonous_hellkite", "param:Sacrifice.Mode"},
        {"l/lord_xander_the_collector", "param:Sacrifice.Mode"},
        // UntapAll.ControllerUntaps
        {"e/early_harvest", "param:UntapAll.ControllerUntaps"},
        // GainControl.AddKWs
        {"e/evils_thrall", "param:GainControl.AddKWs"},
        {"m/momos_heist", "param:GainControl.AddKWs"},
        {"s/slave_of_bolas", "param:GainControl.AddKWs"},
        {"s/spinal_embrace", "param:GainControl.AddKWs"},
    };
    for (const auto &[path, reason] : cards) {
        QFile file(QStringLiteral("%1/%2.txt").arg(root, QString::fromLatin1(path)));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        const QStringList reasons = reasonsOf(QString::fromUtf8(file.readAll()));
        EXPECT_FALSE(hasReason(reasons, reason)) << path << ": " << reasons.join(QLatin1Char(',')).toStdString();
    }
}
