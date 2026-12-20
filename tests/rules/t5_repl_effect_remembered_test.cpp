/** @file t5_repl_effect_remembered_test.cpp
 *  @brief An Effect keeps its remembered/imprinted sets for the replacement lines it hosts: a Moved, Untap or
 *         DamageDone line may read them as `IsRemembered` / `IsImprinted`, and a set the link keeps is not reported
 *         as unread just because the line stays manual for another reason. Made-up SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
EffectStaticSpec parse(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}
} // namespace

// A Moved line reads the Effect's remembered cards: `ValidLKI$ Card.IsRemembered` is the set the link keeps, so the
// set itself is not a second blocker. The graveyard redirect body is applied by the server.
TEST(EffectReplacementRemembered, MovedLineReadsTheRememberedSet)
{
    const QMap<QString, QString> svars{
        {"RExile", "Event$ Moved | ValidLKI$ Card.IsRemembered | Destination$ Graveyard | ReplaceWith$ DBExile"},
        {"DBExile", "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile"}};
    const EffectStaticSpec spec =
        parse("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ReplacementEffects$ RExile", svars);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

// The same line with no remembered set stays manual: nothing was stored to read.
TEST(EffectReplacementRemembered, MovedLineWithoutARememberedSetStaysManual)
{
    const QMap<QString, QString> svars{
        {"RExile", "Event$ Moved | ValidLKI$ Card.IsRemembered | Destination$ Graveyard | ReplaceWith$ DBExile"},
        {"DBExile", "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile"}};
    const EffectStaticSpec spec = parse("DB$ Effect | ReplacementEffects$ RExile", svars);
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("replacement:remembered")))
        << spec.reasons.join(",").toStdString();
}

// A damage redirect to the remembered card is a read of the set even when its body is judged unsupported: the body
// keeps its own reason, the held set must not add `replacement:remembered` on top.
TEST(EffectReplacementRemembered, DamageRedirectToRememberedDoesNotDoubleBlock)
{
    const QMap<QString, QString> svars{
        {"RDmg", "Event$ DamageDone | ValidTarget$ Creature.EffectSource | ReplaceWith$ Dmg | DamageTarget$ "
                 "Remembered"}};
    const EffectStaticSpec spec =
        parse("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ReplacementEffects$ RDmg", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("replacement:remembered")))
        << spec.reasons.join(",").toStdString();
}

// Without a remembered set the same redirect can never find its destination: still manual.
TEST(EffectReplacementRemembered, DamageRedirectWithoutARememberedSetStaysManual)
{
    const QMap<QString, QString> svars{
        {"RDmg", "Event$ DamageDone | ValidTarget$ Creature.EffectSource | ReplaceWith$ Dmg | DamageTarget$ "
                 "Remembered"}};
    const EffectStaticSpec spec = parse("DB$ Effect | ReplacementEffects$ RDmg", svars);
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("replacement:remembered")))
        << spec.reasons.join(",").toStdString();
}

// A set the link keeps may serve the effect's trigger, static, lifetime (ExileOnMoved) or an earlier link: a
// replacement line that does not name it is no reason to refuse.
TEST(EffectReplacementRemembered, UnreadRememberedSetDoesNotBlock)
{
    const QMap<QString, QString> svars{
        {"RBack", "Event$ Moved | Origin$ Stack | ValidCard$ Card.EffectSource | Destination$ Battlefield | "
                  "ReplacementResult$ Updated | ReplaceWith$ ETB"},
        {"ETB", "DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1"}};
    const EffectStaticSpec spec = parse("DB$ Effect | RememberObjects$ Remembered | ReplacementEffects$ RBack", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("replacement:remembered")))
        << spec.reasons.join(",").toStdString();
}

// An Untap line holds the remembered cards (C4): the set is kept and read, so no held-set reason.
TEST(EffectReplacementRemembered, UntapLineReadsTheRememberedSet)
{
    const QMap<QString, QString> svars{
        {"RHold", "Event$ Untap | ValidCard$ Creature.IsRemembered | Layer$ CantHappen"}};
    const EffectStaticSpec spec =
        parse("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ReplacementEffects$ RHold", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("replacement:remembered")))
        << spec.reasons.join(",").toStdString();
}

// An Untap line holds the remembered player's step (S5c): the player set is the one the link made.
TEST(EffectReplacementRemembered, UntapLineReadsTheRememberedPlayer)
{
    const QMap<QString, QString> svars{
        {"RHold", "Event$ Untap | ValidCard$ Creature | ValidStepTurnToController$ Player.IsRemembered | Layer$ "
                  "CantHappen"}};
    const EffectStaticSpec spec =
        parse("DB$ Effect | ValidTgts$ Player | RememberObjects$ Targeted | ReplacementEffects$ RHold", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("replacement:remembered")))
        << spec.reasons.join(",").toStdString();
}

// The imprinted set is read the same way in the positions the server matches: a damage line's
// `ValidSource$ ...IsImprinted` (stripped, checked against the Effect's imprinted set).
TEST(EffectReplacementRemembered, DamageLineReadsTheImprintedSet)
{
    const QMap<QString, QString> svars{{"RDmg", "Event$ DamageDone | ValidSource$ Card.IsImprinted | Prevent$ True"}};
    const EffectStaticSpec spec = parse("DB$ Effect | ImprintCards$ Targeted | ReplacementEffects$ RDmg", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("replacement:imprinted")))
        << spec.reasons.join(",").toStdString();
}

// A Moved line reading `IsImprinted` stays manual: the move path matches only the remembered set, so accepting it
// would silently never apply.
TEST(EffectReplacementRemembered, MovedLineReadingImprintedStaysManual)
{
    const QMap<QString, QString> svars{
        {"RExile", "Event$ Moved | ValidLKI$ Card.IsImprinted | Destination$ Graveyard | ReplaceWith$ DBExile"},
        {"DBExile", "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile"}};
    const EffectStaticSpec spec = parse("DB$ Effect | ImprintCards$ Targeted | ReplacementEffects$ RExile", svars);
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("replacement:imprinted"))) << spec.reasons.join(",").toStdString();
}

// A damage redirect to the imprinted set stays manual: the server has no imprinted redirect, and reading it as the
// holder would send the damage to the wrong card.
TEST(EffectReplacementRemembered, DamageRedirectToImprintedStaysManual)
{
    const QMap<QString, QString> svars{
        {"RDmg", "Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ Dmg | DamageTarget$ "
                 "Imprinted"}};
    const EffectStaticSpec spec =
        parse("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ImprintCards$ Targeted | "
              "ReplacementEffects$ RDmg",
              svars);
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("replacement:imprinted"))) << spec.reasons.join(",").toStdString();
}
