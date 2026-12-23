// t8-393 part 2 (Shared target keys: smaller keys): ChangeZone and CopySpellAbility read the shared
// TargetValidTargeting$ filter - a player word or a card selector (with a trailing `inRealZoneBattlefield`) naming
// what the targeted spell itself targets. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const QString &abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + abilities;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    EXPECT_EQ(support.abilities.size(), 1) << abilities.toStdString();
    return support.abilities.isEmpty() ? support.vetoReasons : support.abilities[0].reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", "));
}

bool supported(const QString &abilities)
{
    return reasonsOf(abilities).isEmpty();
}

} // namespace

// A ChangeZone off the stack reads the filter on the spell it exiles: "exile target instant or sorcery spell that
// targets you" (Shell of the Last Kappa).
TEST(SharedTargetKeysSmaller, ChangeZoneFromStackReadsTargetValidTargeting)
{
    const QString shell = QStringLiteral(
        "A:AB$ ChangeZone | Cost$ 3 T | Origin$ Stack | Destination$ Exile | TargetValidTargeting$ You | "
        "TgtPrompt$ Choose target instant or sorcery spell that targets you | ValidTgts$ Card.Instant,Card.Sorcery");
    EXPECT_TRUE(supported(shell)) << joined(reasonsOf(shell)).toStdString();

    // Not a stack move: there is no targeted spell to filter.
    const QString permanent = QStringLiteral("A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | "
                                             "Destination$ Exile | TargetValidTargeting$ You");
    EXPECT_TRUE(reasonsOf(permanent).contains(QStringLiteral("param:ChangeZone.TargetValidTargeting")))
        << joined(reasonsOf(permanent)).toStdString();

    // A selector the server cannot judge is not dropped.
    const QString unreadable = QStringLiteral("A:AB$ ChangeZone | Origin$ Stack | Destination$ Exile | "
                                              "TargetValidTargeting$ Creature.Nowhere | ValidTgts$ Card");
    EXPECT_TRUE(reasonsOf(unreadable).contains(QStringLiteral("param:ChangeZone.TargetValidTargeting")))
        << joined(reasonsOf(unreadable)).toStdString();
}

// The stack move's TargetType$ folds the controller word into the stack filter: "exile target spell an opponent
// controls" (Smirking Spelljacker) is the same shape as a plain Spell, with one controller restriction.
TEST(SharedTargetKeysSmaller, ChangeZoneStackTypeReadsController)
{
    const QString opp = QStringLiteral("A:DB$ ChangeZone | TargetType$ Spell.OppCtrl | ValidTgts$ Card | "
                                       "TgtZone$ Stack | Origin$ Stack | Destination$ Exile | IsCurse$ True");
    EXPECT_TRUE(supported(opp)) << joined(reasonsOf(opp)).toStdString();

    const QString own = QStringLiteral("A:DB$ ChangeZone | TargetType$ Spell.YouCtrl | ValidTgts$ Card | "
                                       "TgtZone$ Stack | Origin$ Stack | Destination$ Exile");
    EXPECT_TRUE(supported(own)) << joined(reasonsOf(own)).toStdString();

    // A dotted form the server does not filter is not dropped.
    const QString single = QStringLiteral("A:DB$ ChangeZone | TargetType$ Spell.singleTarget | ValidTgts$ Card | "
                                          "TgtZone$ Stack | Origin$ Stack | Destination$ Exile");
    EXPECT_TRUE(reasonsOf(single).contains(QStringLiteral("targets:ChangeZone.TargetType")))
        << joined(reasonsOf(single)).toStdString();

    // TargetType$ is for a stack move only.
    const QString permanent = QStringLiteral("A:SP$ ChangeZone | TargetType$ Spell.OppCtrl | ValidTgts$ Creature | "
                                             "Origin$ Battlefield | Destination$ Exile");
    EXPECT_TRUE(reasonsOf(permanent).contains(QStringLiteral("targets:ChangeZone.TargetType")))
        << joined(reasonsOf(permanent)).toStdString();
}

TEST(SharedTargetKeysSmaller, CopySpellReadsTargetValidTargeting)
{
    const QString mirror = QStringLiteral("A:AB$ CopySpellAbility | Cost$ 1 UR UR | ValidTgts$ Instant,Sorcery | "
                                          "TargetType$ Spell | TargetValidTargeting$ You | MayChooseTarget$ True");
    EXPECT_TRUE(supported(mirror)) << joined(reasonsOf(mirror)).toStdString();

    const QString radiate =
        QStringLiteral("A:SP$ CopySpellAbility | ValidTgts$ Instant | TargetType$ Spell | "
                       "TargetValidTargeting$ Permanent.inRealZoneBattlefield,Player | Controller$ You");
    EXPECT_TRUE(supported(radiate)) << joined(reasonsOf(radiate)).toStdString();

    // A selector the server cannot judge keeps the key's reason.
    const QString unreadable = QStringLiteral("A:AB$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell "
                                              "| TargetValidTargeting$ Creature.Nowhere");
    EXPECT_TRUE(reasonsOf(unreadable).contains(QStringLiteral("param:CopySpellAbility.TargetValidTargeting")))
        << joined(reasonsOf(unreadable)).toStdString();
}
