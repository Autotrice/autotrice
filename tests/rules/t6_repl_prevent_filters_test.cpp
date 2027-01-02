/** @file t6_repl_prevent_filters_test.cpp
 *  @brief t6-repl-prevent-filters: the holder's chosen type / colour as a `ValidSource$` filter on a
 *         `Event$ DamageDone | Prevent$ True` line (the second pass over t5b's prevention filters). Made-up scripts
 *         only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
EffectStaticSpec parseEffect(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}

ReplacementSpec parseLine(const QString &line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    return ReplacementSpec::parse(face, ScriptAbility::parse(line));
}
} // namespace

// AURI-1: `Card.ChosenColor` is the holder's own colour choice, which the damage check passes on the holder's
// facts: an Effect's line can read it against the card whose script holds it (Avacyn, Guardian Angel).
TEST(TrainT6ReplPreventFilters, ChosenColorSourceIsSupported)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | Prevent$ True | ValidTarget$ Card | ValidSource$ Card.ChosenColor");
    EXPECT_TRUE(spec.prevention().supported()) << spec.prevention().reasons.join(",").toStdString();
}

// CIRCLE-1: `Card.ChosenType+inZoneBattlefield` reads the holder's chosen creature type and that the source is on
// the battlefield (Circle of Solace).
TEST(TrainT6ReplPreventFilters, ChosenTypeSourceIsSupported)
{
    const ReplacementSpec spec = parseLine(
        "Event$ DamageDone | Prevent$ True | ValidSource$ Card.ChosenType+inZoneBattlefield | ValidTarget$ You");
    EXPECT_TRUE(spec.prevention().supported()) << spec.prevention().reasons.join(",").toStdString();
}

// The reason is reported by the Effect path, which is where these lines live.
TEST(TrainT6ReplPreventFilters, ChosenColorSourceOnAnEffectStaticIsSupported)
{
    const EffectStaticSpec spec =
        parseEffect("DB$ Effect | ReplacementEffects$ RP",
                    {{"RP", "Event$ DamageDone | Prevent$ True | ActiveZones$ Command | ValidTarget$ Card | "
                            "ValidSource$ Card.ChosenColor"}});
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

// Circle of Solace's line: a once-only shield whose body only exiles the Effect (RX1 keeps it as a plain
// prevention).
TEST(TrainT6ReplPreventFilters, ChosenTypeSourceOnAnEffectStaticIsSupported)
{
    const EffectStaticSpec spec = parseEffect(
        "DB$ Effect | ReplacementEffects$ RP",
        {{"RP", "Event$ DamageDone | ValidSource$ Card.ChosenType+inZoneBattlefield | ValidTarget$ You | ReplaceWith$ "
                "ExileEffect | PreventionEffect$ True"},
         {"ExileEffect", "DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"}});
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

// A chosen card outside the chosen-source shield route is still not read: the shield is a different mechanism
// (parsePreventionNextFromChosen) and a plain prevention line has no source card to judge it against.
TEST(TrainT6ReplPreventFilters, ChosenCardOutsideTheShieldRouteStaysManual)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | Prevent$ True | ValidSource$ Card.ChosenCardStrict+RedSource,Creature");
    EXPECT_FALSE(spec.prevention().supported());
    EXPECT_TRUE(spec.prevention().reasons.contains(QStringLiteral("prevent:ValidSource")))
        << spec.prevention().reasons.join(",").toStdString();
}

// `ChosenCtrl` names the controller a ChoosePlayer link picked: not a property of the holder's own choice.
TEST(TrainT6ReplPreventFilters, ChosenCtrlSourceStaysManual)
{
    const ReplacementSpec spec = parseLine("Event$ DamageDone | Prevent$ True | ValidSource$ Creature.ChosenCtrl");
    EXPECT_FALSE(spec.prevention().supported());
    EXPECT_TRUE(spec.prevention().reasons.contains(QStringLiteral("prevent:ValidSource")))
        << spec.prevention().reasons.join(",").toStdString();
}

// The chosen-source shield route is unchanged: the source is the ChooseSource pick, not a filter.
TEST(TrainT6ReplPreventFilters, ChosenSourceShieldStillParses)
{
    const ReplacementSpec spec = parseLine(
        "Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ValidTarget$ You | Prevent$ True");
    EXPECT_TRUE(spec.prevention().present);
    EXPECT_TRUE(spec.prevention().chosenSource);
    EXPECT_TRUE(spec.prevention().supported()) << spec.prevention().reasons.join(",").toStdString();
}
