// t8-435: re-bucketed leftovers: memory cleared, numbers and reflected mana. An Effect's chosen number is read
// back by a trigger the Effect hosts, a triggered card's Converge is a computable amount, and a RepeatEach may
// clear the remembered set it iterates. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/repeat_each.h>

using namespace rules;

namespace
{
QStringList effectReasons(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars).reasons;
}

bool hasReason(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}
} // namespace

TEST(T8_435_MemoryNumbers, EffectTriggerHostedReaderCountsChosenNumber)
{
    // Dragonborn Immolator / Mephit's Enthusiasm: the boon's trigger pumps the triggering spell by
    // `Count$ChosenNumber`, so the number the Effect stamped has a reader the server can run.
    const QMap<QString, QString> svars = {
        {QStringLiteral("NotedPower"), QStringLiteral("Number$0")},
        {QStringLiteral("SpellCast"),
         QStringLiteral("Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | TriggerZones$ Command | "
                        "Execute$ TrigEffect")},
        {QStringLiteral("TrigEffect"),
         QStringLiteral("DB$ Pump | PumpZone$ Stack | Defined$ TriggeredCard | NumAtt$ +Count$ChosenNumber | "
                        "Duration$ Perpetual")}};
    const QStringList reasons = effectReasons(
        QStringLiteral("DB$ Effect | Boon$ True | Duration$ Permanent | Triggers$ SpellCast | SetChosenNumber$ "
                       "NotedPower"),
        svars);
    EXPECT_FALSE(hasReason(reasons, "param:Effect.SetChosenNumber.reader")) << reasons.join(',').toStdString();
}

TEST(T8_435_MemoryNumbers, EffectTriggerHostedReaderFollowsSVarChain)
{
    // Molten Impact: the trigger's damage names `X`, and `X` is the chosen number.
    const QMap<QString, QString> svars = {
        {QStringLiteral("NextSpell"),
         QStringLiteral("Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
                        "Execute$ TrigDamage")},
        {QStringLiteral("TrigDamage"), QStringLiteral("DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ X")},
        {QStringLiteral("X"), QStringLiteral("Count$ChosenNumber")}};
    const QStringList reasons = effectReasons(
        QStringLiteral("DB$ Effect | SetChosenNumber$ Excess | Triggers$ NextSpell | Duration$ Permanent"), svars);
    EXPECT_FALSE(hasReason(reasons, "param:Effect.SetChosenNumber.reader")) << reasons.join(',').toStdString();
}

TEST(T8_435_MemoryNumbers, EffectTriggerHostedWithoutReaderStaysManual)
{
    // A trigger that never reads the number is not a reader: the Effect's number would do nothing.
    const QMap<QString, QString> svars = {
        {QStringLiteral("SpellCast"), QStringLiteral("Mode$ SpellCast | ValidCard$ Creature | Execute$ TrigDraw")},
        {QStringLiteral("TrigDraw"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | Triggers$ SpellCast | SetChosenNumber$ X"), svars);
    EXPECT_TRUE(hasReason(reasons, "param:Effect.SetChosenNumber.reader")) << reasons.join(',').toStdString();
}

TEST(T8_435_MemoryNumbers, TriggeredCardConvergeIsAComputableAmount)
{
    // Wildgrowth Archaic: `Y:TriggeredCard$Converge`, the colours of mana spent on the triggering spell.
    const QMap<QString, QString> svars = {{QStringLiteral("Y"), QStringLiteral("TriggeredCard$Converge")}};
    const QStringList reasons = effectReasons(QStringLiteral("DB$ Effect | SetChosenNumber$ Y"), svars);
    EXPECT_FALSE(hasReason(reasons, "param:Effect.SetChosenNumber.amount")) << reasons.join(',').toStdString();

    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("Y"), svars);
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.triggeredSpellManaColors = 3;
    EXPECT_EQ(expr.evaluate(board), 3);
    BoardView unknown;
    EXPECT_FALSE(expr.evaluate(unknown).has_value()); // no record of the cast: stays unknown
}

TEST(T8_435_MemoryNumbers, ReflectedManaFromExiledWithIsRead)
{
    // Pit of Offerings: add one mana of any of the exiled cards' colours.
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test\nTypes:Land\n"
                                         "A:AB$ ManaReflected | Cost$ T | Valid$ Defined.ExiledWith | "
                                         "ColorOrType$ Color | ReflectProperty$ Is\n"))
            .faces[0];
    const QList<ManaAbility> abilities = manaAbilities(face);
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_TRUE(abilities[0].reflectExiledWith);
    EXPECT_TRUE(abilities[0].isSupported()) << abilities[0].unsupported.join(',').toStdString();
}

TEST(T8_435_MemoryNumbers, ReflectedManaFromSacrificedStaysManual)
{
    // Squandered Resources: the sacrificed land's last-known mana abilities are not kept, so it stays manual.
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test\nTypes:Enchantment\n"
                                         "A:AB$ ManaReflected | Cost$ Sac<1/Land> | Valid$ Defined.Sacrificed | "
                                         "ColorOrType$ Type | ReflectProperty$ Produce\n"))
            .faces[0];
    const QList<ManaAbility> abilities = manaAbilities(face);
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_FALSE(abilities[0].isSupported());
    EXPECT_TRUE(abilities[0].unsupported.contains(QStringLiteral("reflect-valid:Defined.Sacrificed")))
        << abilities[0].unsupported.join(',').toStdString();
}

TEST(T8_435_MemoryNumbers, RepeatEachClearRememberedOnMemoryLoopIsPlanned)
{
    // Mohiam, Imperial Truthsayer: the loop is over the remembered cards, and each pass sees only its own card.
    const QMap<QString, QString> svars = {
        {QStringLiteral("Body"), QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                                "Destination$ Graveyard")}};
    const RepeatEachPlan plan = RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | RepeatCards$ Card.IsRemembered+nonLand | Zone$ Exile | "
                                            "ClearRemembered$ True | RepeatSubAbility$ Body")),
        svars);
    EXPECT_TRUE(plan.clearRemembered);
    EXPECT_FALSE(hasReason(plan.reasons, "param:RepeatEach.ClearRemembered")) << plan.reasons.join(',').toStdString();
}

TEST(T8_435_MemoryNumbers, RepeatEachClearRememberedOffMemoryIsClearedBeforeThePasses)
{
    // A plain card loop: Forge clears the set once before the passes, so the loop's own Remember writes
    // accumulate across them (Starlight Spectacular).
    const QMap<QString, QString> svars = {{QStringLiteral("Body"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    const RepeatEachPlan plan =
        RepeatEachPlan::parse(ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | RepeatCards$ Creature | "
                                                                  "ClearRemembered$ True | RepeatSubAbility$ Body")),
                              svars);
    EXPECT_FALSE(plan.clearRemembered) << "the per-pass clear is only for a loop over memory";
    EXPECT_TRUE(plan.clearRememberedBeforePasses);
    EXPECT_FALSE(hasReason(plan.reasons, "param:RepeatEach.ClearRemembered")) << plan.reasons.join(',').toStdString();
}

TEST(T8_435_MemoryNumbers, RepeatEachClearRememberedOnAPlayerLoopStaysManual)
{
    // Not a card loop: the pass frames a player, so clearing the cards would leave later links with stale or
    // missing ones, and it stays refused.
    const QMap<QString, QString> svars = {{QStringLiteral("Body"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    const RepeatEachPlan plan =
        RepeatEachPlan::parse(ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | "
                                                                  "ClearRemembered$ True | RepeatSubAbility$ Body")),
                              svars);
    EXPECT_FALSE(plan.clearRemembered);
    EXPECT_FALSE(plan.clearRememberedBeforePasses);
    EXPECT_TRUE(hasReason(plan.reasons, "param:RepeatEach.ClearRemembered")) << plan.reasons.join(',').toStdString();
}
