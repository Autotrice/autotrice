// t5a-defcard-target-interplay: `Defined$` target forms next to `ValidTgts$`, `Targeted`/`ParentTarget` read from the
// chain, and filtered target lists (`Targeted.<selector>`, `ParentTarget.<selector>`). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("<no ability>")} : s.abilities[0].reasons;
}

bool supported(const QString &text)
{
    return reasons(text).isEmpty();
}

QString card(const QString &first, const QString &sub = QString())
{
    QString text =
        QStringLiteral("Name:Test Interplay\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ") + first + QLatin1Char('\n');
    if (!sub.isEmpty()) {
        text += sub + QLatin1Char('\n');
    }
    return text;
}
} // namespace

TEST(DefcardTargetInterplay, ParsesFilteredTargetForms)
{
    const DefinedSpec targeted = DefinedSpec::parse(QStringLiteral("Targeted.Creature"));
    EXPECT_EQ(targeted.kind, DefinedSpec::Targeted);
    EXPECT_FALSE(targeted.usesParentTarget());
    EXPECT_EQ(targeted.selector.source, QStringLiteral("Creature"));
    EXPECT_TRUE(targeted.isSupported());

    const DefinedSpec parent = DefinedSpec::parse(QStringLiteral("ParentTarget.Artifact"));
    EXPECT_EQ(parent.kind, DefinedSpec::Targeted);
    EXPECT_TRUE(parent.usesParentTarget());
    EXPECT_EQ(parent.selectorErrors, QStringList{});
    EXPECT_TRUE(parent.isSupported());

    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("TargetedCard")).kind, DefinedSpec::Targeted);
    EXPECT_TRUE(DefinedSpec::parse(QStringLiteral("ThisTargetedCard.Creature")).isSupported());

    const DefinedSpec unreadable = DefinedSpec::parse(QStringLiteral("Targeted.Creature.Unreadable"));
    EXPECT_EQ(unreadable.kind, DefinedSpec::Targeted);
    EXPECT_FALSE(unreadable.isSupported());
    EXPECT_EQ(unreadable.reasons(QStringLiteral("Pump"), true), QStringList{QStringLiteral("valid:Unreadable")});
}

TEST(DefcardTargetInterplay, AValidTgtsSuppliesTheDefinedTarget)
{
    // The link's own arrow is what `Defined$ Targeted` reads.
    EXPECT_TRUE(supported(card(QStringLiteral("Pump | ValidTgts$ Creature | Defined$ Targeted | NumAtt$ 1"))))
        << reasons(card(QStringLiteral("Pump | ValidTgts$ Creature | Defined$ Targeted | NumAtt$ 1")))
               .join(QStringLiteral(", "))
               .toStdString();
    // #2563: PutCounter acts on the other parts of a combined form too (resolved in a game by DealDamageDefinedTest's
    // SelfAndTargetEachGetTheCounter); another API's target path ignores them, and a filtered form names other cards.
    EXPECT_EQ(reasons(card(QStringLiteral("PutCounter | ValidTgts$ Creature | Defined$ Self & Targeted | "
                                          "CounterType$ P1P1 | CounterNum$ 1"))),
              QStringList{});
    EXPECT_TRUE(reasons(card(QStringLiteral("Pump | ValidTgts$ Creature | Defined$ Self & Targeted | NumAtt$ 1")))
                    .contains(QStringLiteral("defined:Pump.with-ValidTgts")));
    // Counters of several kinds or a divided total go through handlers that read the arrows alone.
    for (const char *amount : {"CounterType$ P1P1,LIFELINK | CounterNum$ 1", "CounterType$ Any | CounterNum$ 1",
                               "CounterType$ P1P1 | CounterNum$ 2 | DividedAsYouChoose$ 2"}) {
        EXPECT_TRUE(reasons(card(QStringLiteral("PutCounter | ValidTgts$ Creature | Defined$ Self & Targeted | ") +
                                 QLatin1String(amount)))
                        .contains(QStringLiteral("defined:PutCounter.with-ValidTgts")))
            << amount;
    }
    EXPECT_TRUE(reasons(card(QStringLiteral("PutCounter | ValidTgts$ Creature | Defined$ Self & Targeted.Goblin | "
                                            "CounterType$ P1P1 | CounterNum$ 1")))
                    .contains(QStringLiteral("defined:PutCounter.with-ValidTgts")));
    // A form that names something other than the target still names two subjects next to ValidTgts$.
    EXPECT_EQ(reasons(card(QStringLiteral("Pump | ValidTgts$ Creature | Defined$ Self | NumAtt$ 1"))),
              QStringList{QStringLiteral("defined:Pump.with-ValidTgts")});
    // A player-only target names no card, so a card-valued Defined$ stays manual.
    EXPECT_TRUE(reasons(card(QStringLiteral("Pump | ValidTgts$ Player | Defined$ Targeted | NumAtt$ 1")))
                    .contains(QStringLiteral("defined:Pump.with-ValidTgts")));
}

TEST(DefcardTargetInterplay, AnEarlierLinkSuppliesTheTarget)
{
    EXPECT_TRUE(supported(card(QStringLiteral("TargetOnly | ValidTgts$ Creature | SubAbility$ DBPump"),
                               QStringLiteral("SVar:DBPump:DB$ Pump | Defined$ Targeted | NumAtt$ 2"))));
    EXPECT_EQ(reasons(card(QStringLiteral("Pump | Defined$ Targeted | NumAtt$ 1"))),
              QStringList{QStringLiteral("defined:Pump.Targeted-without-target")});
}

TEST(DefcardTargetInterplay, ParentTargetNeedsTheTargetedParent)
{
    EXPECT_TRUE(supported(card(QStringLiteral("TargetOnly | ValidTgts$ Creature | SubAbility$ DBPut"),
                               QStringLiteral("SVar:DBPut:DB$ PutCounter | Defined$ ParentTarget.Creature | "
                                              "CounterType$ P1P1 | CounterNum$ 1"))));
    EXPECT_EQ(reasons(card(QStringLiteral("PutCounter | Defined$ ParentTarget.Creature | CounterType$ P1P1 | "
                                          "CounterNum$ 1"))),
              QStringList{QStringLiteral("defined:PutCounter.ParentTarget.Creature-without-target")});
}

TEST(DefcardTargetInterplay, FiltersMustBeReadable)
{
    EXPECT_TRUE(supported(card(QStringLiteral("TargetOnly | ValidTgts$ Creature | SubAbility$ DBPump"),
                               QStringLiteral("SVar:DBPump:DB$ Pump | Defined$ Targeted.Creature | NumAtt$ 2"))));
    EXPECT_TRUE(reasons(card(QStringLiteral("TargetOnly | ValidTgts$ Creature | SubAbility$ DBPump"),
                             QStringLiteral("SVar:DBPump:DB$ Pump | Defined$ Targeted.Creature.Unreadable | "
                                            "NumAtt$ 2")))
                    .contains(QStringLiteral("valid:Unreadable")));
}
