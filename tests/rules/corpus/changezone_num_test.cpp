// CHANGEZONE-NUM: ChangeNum$ amounts that look inside the caster's hand or compare land counts between players.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFacts card(const QStringList &types, bool mine)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.youControl = mine;
    f.ownerKnown = true;
    f.youOwn = mine;
    return f;
}

std::optional<int> eval(const QString &text, const QMap<QString, QString> &svars, const BoardView &board)
{
    const CountExpr expr = CountExpr::parseAmount(text, svars);
    if (!expr.isSupported()) {
        return std::nullopt;
    }
    return expr.evaluate(board);
}
} // namespace

TEST(ChangeZoneNum, HandSelectorCountsMatchingCardsOfYourHand)
{
    const QMap<QString, QString> svars = {{"Y", "Count$ValidHand Creature.YouCtrl"}};
    BoardView board;
    EXPECT_EQ(eval("Y", svars, board), std::nullopt); // hand not listed: manual
    board.yourHand = QList<CardFacts>{card({"Creature"}, true), card({"Land"}, true), card({"Creature", "Elf"}, true)};
    EXPECT_EQ(eval("Y", svars, board), 2);
}

TEST(ChangeZoneNum, PlayersWithMoreLandsThanYou)
{
    const QMap<QString, QString> svars = {{"X", "PlayerCountPropertywithAtLeast1MoreLandsThanYou$Amount"}};
    BoardView board;
    EXPECT_EQ(eval("X", svars, board), std::nullopt);
    board.allOpponentIds = {2, 3, 4};
    for (int i = 0; i < 2; ++i) { // you: 2 lands
        board.battlefield.append(card({"Land"}, true));
        board.battlefieldControllers.append(1);
    }
    board.battlefield.append(card({"Creature"}, true)); // not a land
    board.battlefieldControllers.append(1);
    for (int i = 0; i < 3; ++i) { // player 2: 3 lands
        board.battlefield.append(card({"Land"}, false));
        board.battlefieldControllers.append(2);
    }
    for (int i = 0; i < 2; ++i) { // player 3: 2 lands, not more
        board.battlefield.append(card({"Land"}, false));
        board.battlefieldControllers.append(3);
    }
    EXPECT_EQ(eval("X", svars, board), 1);
}

TEST(ChangeZoneNum, SupportCheckAcceptsTheAmountsAndStillRefusesUnknownOnes)
{
    const QMap<QString, QString> svars = {{"Y", "Count$ValidHand Creature.YouCtrl"},
                                          {"X", "PlayerCountPropertywithAtLeast1MoreLandsThanYou$Amount"},
                                          {"Z", "Count$ValidHand Creature.YouCtrl$Foo"}};
    for (const char *amount : {"Y", "X"}) {
        const ScriptAbility ability = ScriptAbility::parse(
            QStringLiteral("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ %1")
                .arg(QString::fromUtf8(amount)));
        EXPECT_TRUE(checkChangeNum(ability, &svars).isEmpty()) << amount;
    }
    const ScriptAbility bad = ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeNum$ Z");
    EXPECT_FALSE(checkChangeNum(bad, &svars).isEmpty());
}

/// Real scripts: the hand-count and land-comparison amounts no longer block these cards with `expr:ChangeZone.ChangeNum`.
TEST(ChangeZoneNum, RealCardsLoseTheChangeNumBlocker)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to read real scripts";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    int checked = 0;
    for (const char *nameLiteral : {"Last March of the Ents", "Ghalta, Stampede Tyrant", "Oreskos Explorer"}) {
        const QString name = QString::fromUtf8(nameLiteral);
        const auto lookup = library.find(name);
        ASSERT_TRUE(lookup) << name.toStdString();
        const FaceSupport support = checkSupport(lookup.script->faces[lookup.face]);
        for (const AbilitySupport &a : support.abilities) {
            EXPECT_FALSE(a.reasons.contains(QStringLiteral("expr:ChangeZone.ChangeNum"))) << name.toStdString() << " " << a.source.toStdString();
            if (a.api == QLatin1String("ChangeZone")) {
                EXPECT_TRUE(a.supported) << name.toStdString() << ": " << a.reasons.join(',').toStdString();
            }
        }
        ++checked;
    }
    EXPECT_EQ(checked, 3);
}
