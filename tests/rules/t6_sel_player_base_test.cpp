// t6-sel-player-base: a Player / You / Opponent base handed to a card selector.
//
// The tag of a reason (`valid:`, `trigger-valid:`) used to hide which parameter sent the selector. These tests pin
// the parameter in the reason, and the player forms the readers can really judge:
//  - TargetSpec reads player terms through the shared player reader (PlayerSpec) and keeps the restrictions it
//    enforces when the target is picked (base, whose turn, more lands than you).
//  - A ChangeZone whose ValidTgts$ names players only is judged by the zone family, not by a blanket reason.
//  - A damage trigger reads `Player.TriggeredDefendingPlayer` (combat damage to a player goes to the defending one).
// Scripts are made-up cards.

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{

/// The reasons the support checker gives one effect line.
QStringList reasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr, {}, false);
}

} // namespace

TEST(T6SelPlayerBase, TargetSpecNamesTheParameter)
{
    // A player form the target reader can't enforce is blamed on the parameter that sent it, not on the bare
    // selector: the same property groups with every other `ValidTgts$` row.
    // `Player.!CardOwner` is read now (another player than the source's owner), so it is not in this list.
    EXPECT_TRUE(TargetSpec::parse("Player.!CardOwner").isSupported());
    for (const char *valid :
         {"Player.EnchantedBy", "Player.OpponentOf TriggeredPlayer+withMoreCreaturesThanYou",
          "Player.wasDealtDamageThisTurn", "Any.wasDealtDamageThisTurn", "Any.attacking"}) {
        const TargetSpec spec = TargetSpec::parse(QString::fromLatin1(valid));
        EXPECT_FALSE(spec.isSupported()) << valid;
        EXPECT_EQ(spec.unsupported, QStringList{QStringLiteral("ValidTgts.") + QString::fromLatin1(valid)}) << valid;
    }
}

TEST(T6SelPlayerBase, TargetSpecRoutesPlayerTermsThroughPlayerSpec)
{
    // The base and the restrictions the picker enforces are read for every spelling the player reader knows.
    for (const char *form : {"Player", "Opponent", "Player.Opponent", "Player.Other"}) {
        EXPECT_TRUE(TargetSpec::parse(QString::fromLatin1(form)).isSupported()) << form;
    }
    EXPECT_EQ(TargetSpec::parse("Player").players, TargetSpec::Any);
    EXPECT_EQ(TargetSpec::parse("Opponent").players, TargetSpec::OpponentsOnly);

    const TargetSpec active = TargetSpec::parse("Player.Opponent+Active");
    EXPECT_TRUE(active.isSupported());
    EXPECT_TRUE(active.activeOnly);
    EXPECT_EQ(active.players, TargetSpec::OpponentsOnly);

    const TargetSpec opponentActive = TargetSpec::parse("Opponent.ActivePlayer");
    EXPECT_TRUE(opponentActive.isSupported());
    EXPECT_TRUE(opponentActive.activeOnly);
    EXPECT_EQ(opponentActive.players, TargetSpec::OpponentsOnly);

    const TargetSpec anyActive = TargetSpec::parse("Player.ActivePlayer");
    EXPECT_TRUE(anyActive.isSupported());
    EXPECT_TRUE(anyActive.activeOnly);
    EXPECT_EQ(anyActive.players, TargetSpec::Any);

    // `Player.Opponent+withMoreLandsThanYou` is the opponent form written with the Player base.
    const TargetSpec more = TargetSpec::parse("Player.Opponent+withMoreLandsThanYou");
    EXPECT_TRUE(more.isSupported());
    EXPECT_TRUE(more.moreLandsThanYou);
    EXPECT_EQ(more.players, TargetSpec::OpponentsOnly);
    EXPECT_TRUE(TargetSpec::parse("Player.withMoreLandsThanYou").moreLandsThanYou);
    EXPECT_EQ(TargetSpec::parse("Player.withMoreLandsThanYou").players, TargetSpec::Any);
}

TEST(T6SelPlayerBase, ChangeZonePlayerTargetIsJudgedByTheZoneFamily)
{
    // "Target player searches their library": the zone family reads the chooser, so the blanket reason is not
    // repeated. It still reports its own precise ones.
    const QStringList search =
        reasons("DB$ ChangeZone | ValidTgts$ Player | Origin$ Library | Destination$ Battlefield | "
                "ChangeType$ Land.Basic | Chooser$ Targeted");
    EXPECT_FALSE(search.contains(QStringLiteral("valid:Player"))) << search.join(',').toStdString();

    // Destroy has no player-target reader: the refusal stays.
    EXPECT_TRUE(reasons("DB$ Destroy | ValidTgts$ Player | NoRegen$ True").contains(QStringLiteral("valid:Player")));

    // A mixed target is a card or a player: the zone family only reads the players-only form.
    EXPECT_TRUE(reasons("DB$ ChangeZone | ValidTgts$ Creature,Player | Origin$ Graveyard | Destination$ Hand")
                    .contains(QStringLiteral("valid:Player")));
}
