// t8-143-selector-relations-to-the-triggered-player-opp: a ValidTgts$ player term may compare a count with the
// offered trigger's player (`Player.OpponentOf TriggeredPlayer+withMoreCreaturesThanTriggeredPlayer`). The shared
// player reader keeps the opponents-of base and the comparison, and the target picker (server_card_effects)
// enforces it; any other reference stays refused because nothing would enforce it. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{
/// The reasons of the trigger ability of a made-up card with one `T:` trigger line.
QStringList triggerReasons(const char *card)
{
    const FaceSupport support = checkSupport(CardScript::parse(QString::fromLatin1(card)).faces[0]);
    for (const AbilitySupport &ability : support.abilities) {
        if (ability.source.startsWith(QLatin1String("T:"))) {
            return ability.reasons;
        }
    }
    return {QStringLiteral("no trigger ability")};
}

QStringList reasonsFor(const char *ability, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + extra;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList() : support.abilities[0].reasons;
}
} // namespace

TEST(T8_143SelectorRelationsToTriggeredPlayer, EveryComparedCountIsRead)
{
    const struct
    {
        const char *prop;
        PlayerSpec::CompareCount count;
        bool fewer;
    } forms[] = {
        {"withMoreCreaturesThanTriggeredPlayer", PlayerSpec::CompareCount::Creatures, false},
        {"withMoreLandsThanTriggeredPlayer", PlayerSpec::CompareCount::Lands, false},
        {"hasMoreLifeThanTriggeredPlayer", PlayerSpec::CompareCount::Life, false},
        {"hasMoreCardsInHandThanTriggeredPlayer", PlayerSpec::CompareCount::CardsInHand, false},
        {"hasFewerCreaturesInYardThanTriggeredPlayer", PlayerSpec::CompareCount::CreatureCardsInYard, true},
    };
    for (const auto &form : forms) {
        const QString text = QStringLiteral("Player.OpponentOf TriggeredPlayer+") + QLatin1String(form.prop);
        const PlayerSpec who = PlayerSpec::parse(text);
        EXPECT_TRUE(who.hasPlayerCompare()) << form.prop;
        EXPECT_EQ(who.compareCount, form.count) << form.prop;
        EXPECT_EQ(who.compareFewer, form.fewer) << form.prop;
        EXPECT_EQ(who.compareToForm, QStringLiteral("TriggeredPlayer")) << form.prop;
        EXPECT_TRUE(who.opponentsOnly) << form.prop;
        // The shared target reader keeps the term: the picker enforces the comparison at resolve.
        const TargetSpec spec = TargetSpec::parse(text);
        EXPECT_TRUE(spec.isSupported()) << form.prop;
        EXPECT_NE(spec.players, TargetSpec::None) << form.prop;
    }
}

TEST(T8_143SelectorRelationsToTriggeredPlayer, OtherReferencesStayUnsupported)
{
    // Only the offered trigger's player has a reader in the target picker; another reference would be dropped.
    EXPECT_FALSE(TargetSpec::parse("Player.OpponentOf TriggeredPlayer+withMoreCreaturesThanYou").isSupported());
    EXPECT_FALSE(
        TargetSpec::parse("Player.OpponentOf TriggeredPlayer+withMoreWibblesThanTriggeredPlayer").isSupported());
}

TEST(T8_143SelectorRelationsToTriggeredPlayer, TriggerScopedTargetsAreSupported)
{
    // The Oath shape: an upkeep trigger whose target is picked by the triggered player, compared with them.
    const auto expectSupported = [](const char *card) {
        const QStringList reasons = triggerReasons(card);
        EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char('|')).toStdString();
    };
    expectSupported("Name:Test Oath\nManaCost:1 G\nTypes:Enchantment\n"
                    "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigTarget | TriggerZones$ Battlefield\n"
                    "SVar:TrigTarget:DB$ TargetOnly | TargetingPlayer$ TriggeredPlayer | "
                    "ValidTgts$ Player.OpponentOf TriggeredPlayer+withMoreCreaturesThanTriggeredPlayer\n");
    expectSupported("Name:Test Oath\nManaCost:1 R\nTypes:Enchantment\n"
                    "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigDamage | TriggerZones$ Battlefield\n"
                    "SVar:TrigDamage:DB$ DealDamage | TargetingPlayer$ TriggeredPlayer | "
                    "ValidTgts$ Player.OpponentOf TriggeredPlayer+hasMoreLifeThanTriggeredPlayer | NumDmg$ 1\n");
    // A library search has its own ChangeZone shapes: what this slice owes is only that the compared target term is
    // no longer the reason it is refused.
    const QStringList search =
        triggerReasons("Name:Test Oath\nManaCost:1 W\nTypes:Enchantment\n"
                       "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigSearch | TriggerZones$ Battlefield\n"
                       "SVar:TrigSearch:DB$ ChangeZone | TargetingPlayer$ TriggeredPlayer | "
                       "ValidTgts$ Player.OpponentOf TriggeredPlayer+withMoreLandsThanTriggeredPlayer | "
                       "DefinedPlayer$ TriggeredPlayer | Chooser$ TriggeredPlayer | Origin$ Library | "
                       "Destination$ Battlefield | ChangeType$ Land.Basic\n");
    for (const QString &reason : search) {
        EXPECT_FALSE(reason.startsWith(QLatin1String("valid:ValidTgts.Player.OpponentOf"))) << reason.toStdString();
    }
}

TEST(T8_143SelectorRelationsToTriggeredPlayer, DefinedPlayerKeepsTheComparisonManual)
{
    // The plain player resolver would name the opponents of the trigger's player and drop the count comparison, so
    // a Defined$ form carrying one is refused instead of half-read.
    EXPECT_FALSE(reasonsFor("Draw | Defined$ Player.OpponentOf TriggeredPlayer+withMoreCreaturesThanTriggeredPlayer | "
                            "NumCards$ 1")
                     .isEmpty());
    // The plain opponents-of form is still read.
    EXPECT_FALSE(PlayerSpec::parse("Player.OpponentOf TriggeredPlayer").hasPlayerCompare());
}
