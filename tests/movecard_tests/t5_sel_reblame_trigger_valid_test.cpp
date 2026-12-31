/** @file t5_sel_reblame_trigger_valid_test.cpp
 *  @brief RE-BLAME: a trigger's unreadable card selector names the failing property (`valid:<prop>`), not the whole
 *         selector string, and an empty selector gets its own `valid:(none)` tag. Scripts are made-up trigger lines.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_spec.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
QStringList reasons(const QString &triggerLine)
{
    return TriggerSpec::parse(ScriptAbility::parse(triggerLine)).unsupported;
}

/// No reason keeps the old whole-selector shape: every selector failure is re-blamed.
void expectNoTriggerValid(const QStringList &out)
{
    for (const QString &reason : out) {
        EXPECT_FALSE(reason.startsWith(QLatin1String("trigger-valid:"))) << reason.toStdString();
    }
}
} // namespace

// The failing property, not `trigger-valid:<whole selector>`: the same property then groups with the `valid:` rows
// every effect parser emits.
TEST(TriggerValidReblame, NamesTheFailingProperty)
{
    const QStringList one =
        reasons(QStringLiteral("Mode$ ChangesZoneAll | ValidCards$ Creature.nonPurple | Execute$ X"));
    EXPECT_EQ(one, QStringList{QStringLiteral("valid:nonPurple")});
    expectNoTriggerValid(one);

    // One reason per failing property, in selector order, and no duplicate when two alternatives fail alike.
    EXPECT_EQ(reasons(QStringLiteral("Mode$ ChangesZoneAll | ValidCards$ Creature.nonPurple+IsGoaded | Execute$ X")),
              (QStringList{QStringLiteral("valid:nonPurple"), QStringLiteral("valid:IsGoaded")}));
    EXPECT_EQ(reasons(QStringLiteral("Mode$ ChangesZoneAll | ValidCards$ Creature.nonPurple,Land.nonPurple | "
                                     "Execute$ X")),
              QStringList{QStringLiteral("valid:nonPurple")});

    // A selector the server can judge keeps no reason.
    EXPECT_TRUE(reasons(QStringLiteral("Mode$ ChangesZoneAll | ValidCards$ Creature.YouCtrl | Execute$ X")).isEmpty());
}

TEST(TriggerValidReblame, EmptySelectorGetsItsOwnTag)
{
    // No selector was written: there is no property to blame, so the reason is the empty-selector tag.
    for (const char *line : {"Mode$ ChangesZoneAll | Execute$ X", "Mode$ Taps | Execute$ X",
                             "Mode$ ChangesZone | Destination$ Battlefield | Execute$ X",
                             "Mode$ CounterPlayerAddedAll | CounterType$ P1P1 | ValidSource$ You | Execute$ X"}) {
        const QStringList out = reasons(QString::fromLatin1(line));
        EXPECT_EQ(out, QStringList{QStringLiteral("valid:(none)")}) << line;
        expectNoTriggerValid(out);
    }
}

TEST(TriggerValidReblame, AttachedSelectorsAreReblamed)
{
    // The Spell base is read by every caller since #2170, so the source names an unreadable property of its own.
    const QStringList source = reasons(QStringLiteral("Mode$ Attached | ValidSource$ Aura.nonPurple | Execute$ X"));
    EXPECT_EQ(source, QStringList{QStringLiteral("valid:nonPurple")});
    expectNoTriggerValid(source);
    EXPECT_TRUE(reasons(QStringLiteral("Mode$ Attached | ValidSource$ Aura.YouCtrl | Execute$ X")).isEmpty());
    EXPECT_TRUE(reasons(QStringLiteral("Mode$ Attached | ValidSource$ Spell.Aura | Execute$ X")).isEmpty());

    const QStringList target = reasons(QStringLiteral("Mode$ Attached | ValidTarget$ Creature.nonPurple | Execute$ X"));
    EXPECT_EQ(target, QStringList{QStringLiteral("valid:nonPurple")});
    expectNoTriggerValid(target);
}

TEST(TriggerValidReblame, ExploresValidExploredIsReblamed)
{
    const QStringList out = reasons(QStringLiteral("Mode$ Explores | ValidExplored$ Creature.nonPurple | Execute$ X"));
    EXPECT_EQ(out, QStringList{QStringLiteral("valid:nonPurple")});
    expectNoTriggerValid(out);
}

TEST(TriggerValidReblame, AttacksSelectorIsReblamed)
{
    const QStringList empty = reasons(QStringLiteral("Mode$ Attacks | Execute$ X"));
    EXPECT_EQ(empty, QStringList{QStringLiteral("valid:(none)")});
    expectNoTriggerValid(empty);

    const QStringList goaded =
        reasons(QStringLiteral("Mode$ Attacks | ValidCard$ Creature.enlistedThisCombat | Execute$ X"));
    EXPECT_EQ(goaded, QStringList{QStringLiteral("valid:enlistedThisCombat")});
    expectNoTriggerValid(goaded);
}

TEST(TriggerValidReblame, ChangesZoneSelectorIsReblamed)
{
    const QStringList unreadable =
        reasons(QStringLiteral("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.Unreadable | "
                               "Execute$ X"));
    EXPECT_EQ(unreadable, QStringList{QStringLiteral("valid:Unreadable")});
    expectNoTriggerValid(unreadable);

    // The indexed kicker is read from the recorded kick count now, so it names no reason.
    const QStringList kicked = reasons(QStringLiteral("Mode$ ChangesZone | Destination$ Battlefield | "
                                                      "ValidCard$ Card.Self+kicked 2 | Execute$ X"));
    EXPECT_TRUE(kicked.isEmpty());
    expectNoTriggerValid(kicked);
}
