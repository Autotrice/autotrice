// Amounts that count cards in the library stay manual wherever the board is built without the library. A spell's cost
// change counts its caster's own library (#3434), never another player's.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
CostModifier mod(const char *line, const QMap<QString, QString> &svars = {})
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
}
} // namespace

TEST(LibraryCountRefusal, ReduceAndRaiseAmountsReadOnlyYourOwnLibrary)
{
    EXPECT_TRUE(mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ Count$ValidLibrary Dragon.YouOwn")
                    .isSupported());
    const QMap<QString, QString> own{{"X", "Count$ValidLibrary Dragon.YouOwn"}};
    EXPECT_TRUE(mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X", own).isSupported());
    EXPECT_TRUE(mod("Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X", own).isSupported());
    const QMap<QString, QString> svars{{"X", "Count$ValidLibrary Dragon.OppOwn"}};
    EXPECT_FALSE(mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X", svars).isSupported());
    EXPECT_FALSE(mod("Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X", svars).isSupported());
}

TEST(LibraryCountRefusal, LibrarySizeStillWorks)
{
    EXPECT_TRUE(mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ Count$ValidLibrary Card.YouOwn")
                    .isSupported());
}

TEST(LibraryCountRefusal, AbilityParamReduceCostRefuses)
{
    const QMap<QString, QString> svars{{"X", "Count$ValidLibrary Dragon.YouOwn"}};
    const CostModifier m =
        CostModifier::fromAbilityParam(ScriptAbility::parse("AB$ Draw | Cost$ 5 | ReduceCost$ X"), svars);
    EXPECT_FALSE(m.isSupported());
}

TEST(LibraryCountRefusal, StaticConditionIsUnmeasurable)
{
    const QMap<QString, QString> svars{{"X", "Count$ValidLibrary Dragon.YouOwn"}};
    const StaticCondition condition = StaticCondition::parse(ScriptAbility::parse(
        "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Hexproof | CheckSVar$ X | SVarCompare$ GE4"));
    ASSERT_TRUE(condition.isSupported());
    EXPECT_FALSE(condition.unmeasurable(svars).isEmpty());
}

TEST(LibraryCountRefusal, EtbCounterRefusesLibraryCounts)
{
    const QMap<QString, QString> svars{{"X", "Count$ValidLibrary Dragon.YouOwn"}};
    EXPECT_FALSE(EtbCounter::parse("etbCounter:P1P1:X", svars).isValid());
    EXPECT_FALSE(EtbCounter::parse("etbCounter:P1P1:1:CheckSVar$ X | SVarCompare$ GE2:desc.", svars).isValid());
}

TEST(LibraryCountRefusal, PtStaticReadsCountsOverItsControllersLibrary)
{
    const QMap<QString, QString> svars{{"X", "Count$ValidLibrary Dragon.YouOwn"}, {"Y", "Count$ValidLibrary Card.YouOwn"}};
    const PtStatic library =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ X"), svars);
    EXPECT_FALSE(library.reasons.contains("count:ValidLibrary")); // #3252
    const PtStatic size =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ Y"), svars);
    EXPECT_FALSE(size.reasons.contains("count:ValidLibrary"));
}

TEST(LibraryCountRefusal, ManaAmountRefusesLibraryCounts)
{
    const auto reasons = [](const char *amount) {
        const QString text = QStringLiteral("Name:Test Rock\nManaCost:2\nTypes:Artifact\n"
                                            "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ X | SpellDescription$ Add {C}.\n"
                                            "SVar:X:") +
                             QString::fromLatin1(amount) + QStringLiteral("\n");
        const QList<ManaAbility> abilities = manaAbilities(CardScript::parse(text).faces[0]);
        return abilities.isEmpty() ? QStringList{QStringLiteral("no-ability")} : abilities[0].unsupported;
    };
    EXPECT_EQ(reasons("Count$ValidLibrary Dragon.YouOwn"), QStringList{QStringLiteral("amount:X")});
    EXPECT_TRUE(reasons("Count$ValidLibrary Card.YouOwn").isEmpty());
}
