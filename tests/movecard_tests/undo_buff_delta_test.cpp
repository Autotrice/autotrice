/** @file undo_buff_delta_test.cpp
 *  The families whose resolve only adds end-of-turn buffs have no undo() of their own, so the state delta has to take
 *  exactly those buffs back, also when later play added one.
 */

#include "game/effect_handler.h"
#include "game/game_state_snapshot.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;
using movecard_test::ScriptedServer;
using QuietUserInterface = movecard_test::SentEventsUserInterface;

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Spell", "main");
    deck.addCard("Test Army", "main");
    deck.addCard("Test Wall", "main");
    deck.addCard("Test Wall", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bird", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct BuffCase
{
    const char *name;
    const char *script; ///< the ability line(s) of an instant
    bool targeted;
    bool amasses = false;
    bool fights = false; ///< targets two Walls, which survive each other
    bool takesControl = false;
};

const BuffCase kCases[] = {
    {"Debuff", "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Flying", true},
    {"Detain", "A:SP$ Detain | ValidTgts$ Creature", true},
    {"Fog", "A:SP$ Fog", false},
    {"Protection", "A:SP$ Protection | ValidTgts$ Creature | Gains$ red", true},
    {"ProtectionAll", "A:SP$ ProtectionAll | ValidCards$ Creature | Gains$ red", false},
    {"Amass", "A:SP$ Amass | Type$ Orc | Num$ 1", false, true},
    {"FightExileIfDies",
     "A:SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | ReplaceDyingDefined$ Targeted", false, false,
     true},
    {"DebuffThenGainControl",
     "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Flying | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainControl | Defined$ Targeted",
     true, false, false, true},
    {"DetainThenGainControl",
     "A:SP$ Detain | ValidTgts$ Creature | SubAbility$ DBGain\nSVar:DBGain:DB$ GainControl | Defined$ Targeted", true,
     false, false, true},
};

class UndoDeltaTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    virtual QString ability() const = 0;

    void SetUp() override
    {
        server.library.addScript("spell",
                                 QStringLiteral("Name:Test Spell\nManaCost:W\nTypes:Instant\n%1\n").arg(ability()));
        server.library.addScript("bird", "Name:Test Bird\nManaCost:1 W\nTypes:Creature Bird\nPT:2/2\nK:Flying\n");
        server.library.addTokenScript("b_0_0_orc_army", "Name:Orc Army Token\nManaCost:no cost\nColors:black\n"
                                                        "Types:Creature Orc Army\nPT:0/0\n");
        server.library.addScript("army", "Name:Test Army\nManaCost:no cost\nTypes:Creature Zombie Army\nPT:1/1\n");
        server.library.addScript("wall", "Name:Test Wall\nManaCost:no cost\nTypes:Creature Wall\nPT:1/9\n");
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck(), .automate = true});
    }

    static Server_CardZone *zoneOf(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
                return player->getZones().value(zone)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void target(Server_Card *spell, Server_Card *bird)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(0);
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(bird->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(bird->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode resolve(Server_Card *spell)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    QList<EndOfTurnBuff> buffs() const
    {
        return game->buffs().getEotBuffs();
    }

    /// A buff a later action adds on a permanent of the second player's battlefield, wherever it is now.
    void addLaterBuff()
    {
        EndOfTurnBuff later;
        for (Server_Player *player : {players[0], players[1]}) {
            for (const Server_Card *card : zoneOf(player, ZoneNames::TABLE)->getCards()) {
                if (card->getName() == QStringLiteral("Test Bird")) {
                    later.targetPlayerId = player->getPlayerId();
                    later.targetCardId = card->getId();
                }
            }
        }
        later.sourceName = QStringLiteral("later play");
        later.duration = serverrules::Duration::permanent();
        later.addTypes = {QStringLiteral("Zombie")};
        effecthandlers::addBuffsRecordedByCaller(game, {later});
    }
};

class UndoBuffDeltaTest : public UndoDeltaTest, public ::testing::WithParamInterface<BuffCase>
{
protected:
    QString ability() const override
    {
        return QString::fromUtf8(GetParam().script);
    }
};

TEST_P(UndoBuffDeltaTest, UndoTakesBackItsOwnBuffsAndKeepsALaterOne)
{
    Server_Card *bird = put(players[1], "Test Bird", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(bird, nullptr);
    ASSERT_NE(spell, nullptr);
    if (GetParam().amasses) {
        // An army of another kind, so that amassing Orcs has a type to add.
        put(players[0], "Test Army", ZoneNames::TABLE);
    }
    if (GetParam().fights) {
        target(spell, put(players[0], "Test Wall", ZoneNames::TABLE));
        target(spell, put(players[1], "Test Wall", ZoneNames::TABLE));
    }
    if (GetParam().targeted) {
        target(spell, bird);
    }
    const auto before = gamestate::GameStateSnapshot::capture(game);

    ASSERT_EQ(resolve(spell), Response::RespOk);
    ASSERT_FALSE(buffs().isEmpty()) << "the resolve added no buff";
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(buffs().isEmpty());
    if (GetParam().takesControl) {
        // The creature goes back as a card with a new id, so the board cannot compare equal.
        EXPECT_EQ(zoneOf(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    } else {
        EXPECT_TRUE(gamestate::GameStateSnapshot::capture(game).sameAs(before));
    }

    spell = zoneOf(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(spell), Response::RespOk);
    addLaterBuff();
    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_EQ(buffs().size(), 1);
    EXPECT_EQ(buffs().first().sourceName, QStringLiteral("later play"));
}

class UndoUsedShieldDeltaTest : public UndoDeltaTest
{
protected:
    QString ability() const override
    {
        return QStringLiteral("A:SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                              "ReplaceDyingDefined$ Targeted");
    }
};

TEST_F(UndoUsedShieldDeltaTest, UndoRestoresAnOlderShieldTheResolveUsedAndKeepsALaterBuff)
{
    put(players[1], "Test Bird", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Wall", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Wall", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EndOfTurnBuff shield;
    shield.targetPlayerId = 0;
    shield.targetCardId = mine->getId();
    shield.sourceName = QStringLiteral("older shield");
    shield.preventAmount = 5;
    effecthandlers::addBuffsRecordedByCaller(game, {shield});
    target(spell, mine);
    target(spell, theirs);

    ASSERT_EQ(resolve(spell), Response::RespOk);
    const auto left = [this](const QString &source) {
        QList<int> amounts;
        for (const EndOfTurnBuff &buff : buffs()) {
            if (buff.sourceName == source) {
                amounts.append(buff.preventAmount);
            }
        }
        return amounts;
    };
    ASSERT_GT(buffs().size(), 1) << "the fight added no buff of its own";
    ASSERT_EQ(left(shield.sourceName), QList<int>{4}) << "the fight did not use the shield";
    addLaterBuff();
    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_EQ(buffs().size(), 2);
    EXPECT_EQ(left(shield.sourceName), QList<int>{5});
    EXPECT_EQ(left(QStringLiteral("later play")).size(), 1);
}

class UndoFogDeltaTest : public UndoDeltaTest
{
protected:
    QString ability() const override
    {
        return QStringLiteral("A:SP$ Fog");
    }

    /// A buff that no resolve here adds.
    EndOfTurnBuff unrelated(int preventAmount) const
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = players[1]->getPlayerId();
        buff.sourceName = QStringLiteral("unrelated");
        buff.preventAmount = preventAmount;
        return buff;
    }
};

TEST_F(UndoFogDeltaTest, UndoTakesBackOnlyItsOwnBatchAmongIdenticalBuffs)
{
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(spell), Response::RespOk);
    ASSERT_EQ(buffs().size(), 1);
    EndOfTurnBuff same = buffs().first();
    same.timestamp = 0; // a new stamp for each copy added below
    ASSERT_EQ(undo(), Response::RespOk);

    effecthandlers::addBuffsRecordedByCaller(game, {same});
    const quint64 earlier = buffs().last().timestamp;
    spell = zoneOf(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(spell), Response::RespOk);
    effecthandlers::addBuffsRecordedByCaller(game, {same});
    const quint64 later = buffs().last().timestamp;
    ASSERT_EQ(buffs().size(), 3);

    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_EQ(buffs().size(), 2);
    EXPECT_EQ(buffs().first().timestamp, earlier);
    EXPECT_EQ(buffs().last().timestamp, later);
}

TEST_F(UndoFogDeltaTest, UndoKeepsALaterChangeToAnUnrelatedBuff)
{
    Server_Card *spell = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    effecthandlers::addBuffsRecordedByCaller(game, {unrelated(5)});
    ASSERT_EQ(resolve(spell), Response::RespOk);
    ASSERT_EQ(buffs().size(), 2);
    game->buffs().replaceEotBuffs({buffs().first()}, {unrelated(2)});

    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_EQ(buffs().size(), 1);
    EXPECT_EQ(buffs().first().sourceName, QStringLiteral("unrelated"));
    EXPECT_EQ(buffs().first().preventAmount, 2);
}

TEST_F(UndoFogDeltaTest, DeltaRestoresABuffReplacedByAnEqualOneUnderANewStamp)
{
    effecthandlers::addBuffsRecordedByCaller(game, {unrelated(5)});
    const quint64 original = buffs().first().timestamp;
    const auto before = gamestate::GameStateSnapshot::capture(game);
    effecthandlers::addBuffsRecordedByCaller(game, {unrelated(5), unrelated(1)});
    game->buffs().removeEotBuffs({buffs().first()});
    ASSERT_EQ(buffs().size(), 2);
    ASSERT_NE(buffs().first().timestamp, original);
    const auto delta = gamestate::GameStateDelta::diff(before, gamestate::GameStateSnapshot::capture(game));

    QString reason;
    ASSERT_TRUE(delta.reconcile(game, &reason)) << reason.toStdString();
    ASSERT_EQ(buffs().size(), 1);
    EXPECT_EQ(buffs().first().preventAmount, 5);
    EXPECT_EQ(buffs().first().timestamp, original);
}

TEST_F(UndoFogDeltaTest, RemoveEotBuffsMatchesByTimestampWhenStamped)
{
    effecthandlers::addBuffsRecordedByCaller(game, {unrelated(5)});
    const EndOfTurnBuff first = buffs().first();
    effecthandlers::addBuffsRecordedByCaller(game, {unrelated(5)});
    const EndOfTurnBuff second = buffs().last();
    ASSERT_NE(first.timestamp, 0u);
    ASSERT_NE(second.timestamp, first.timestamp);
    ASSERT_EQ(first, second);

    game->buffs().removeEotBuffs({second});
    ASSERT_EQ(buffs().size(), 1);
    EXPECT_EQ(buffs().first().timestamp, first.timestamp);

    // A stamp that is already gone must not remove an older value-equal buff.
    game->buffs().removeEotBuffs({second});
    ASSERT_EQ(buffs().size(), 1);
    EXPECT_EQ(buffs().first().timestamp, first.timestamp);
}

struct DuplicateBuffCase
{
    const char *name;
    const char *script;
    bool checksDeltaPt = false;
    bool expectValueEqual = true;
};

const DuplicateBuffCase kDuplicateCases[] = {
    {"Pump", "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1", true, true},
    {"Animate", "A:SP$ Animate | ValidTgts$ Creature | Power$ 3 | Toughness$ 3", false, true},
    {"Goad", "A:SP$ Goad | ValidTgts$ Creature", false, true},
    // Separate spell objects store distinct regenFollowUpSource pointers even with no follow-up SVar.
    {"Regenerate", "A:SP$ Regenerate | ValidTgts$ Creature", false, false},
    {"PreventDamage", "A:SP$ PreventDamage | ValidTgts$ Creature | Amount$ 3", false, true},
    {"GainControl", "A:SP$ GainControl | ValidTgts$ Creature | AddKWs$ Haste | LoseControl$ EOT", false, true},
};

class UndoDuplicateBuffTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>,
                              public ::testing::WithParamInterface<DuplicateBuffCase>
{
protected:
    void SetUp() override
    {
        server.library.addScript(
            "spell", QStringLiteral("Name:Test Spell\nManaCost:W\nTypes:Instant\n%1\n").arg(GetParam().script));
        server.library.addScript("bird", "Name:Test Bird\nManaCost:1 W\nTypes:Creature Bird\nPT:2/2\nK:Flying\n");
        MoveCardTestBase::SetUp();
        DeckList deck;
        deck.addCard("Test Spell", "main");
        deck.addCard("Test Spell", "main");
        for (int i = 0; i < 30; ++i) {
            deck.addCard("Test Bird", "main");
        }
        startSeatedGame({.deck = deck.writeToString_Native().toStdString(), .automate = true});
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
                return player->getZones().value(zone)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void target(Server_Card *spell, Server_Card *bird)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(0);
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(bird->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(bird->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode resolve(Server_Card *spell)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    QList<EndOfTurnBuff> buffs() const
    {
        return game->buffs().getEotBuffs();
    }
};

TEST_P(UndoDuplicateBuffTest, UndoSecondOfTwoIdenticalBuffsKeepsTheFirst)
{
    Server_Card *bird = put(players[1], "Test Bird", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(bird, nullptr);
    ASSERT_NE(first, nullptr);
    target(first, bird);
    ASSERT_EQ(resolve(first), Response::RespOk);
    ASSERT_EQ(buffs().size(), 1);
    const quint64 firstStamp = buffs().first().timestamp;
    ASSERT_NE(firstStamp, 0u);

    Server_Card *second = put(players[0], "Test Spell", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    target(second, bird);
    ASSERT_EQ(resolve(second), Response::RespOk);
    ASSERT_EQ(buffs().size(), 2);
    EXPECT_NE(buffs().last().timestamp, firstStamp);
    if (GetParam().expectValueEqual) {
        EXPECT_EQ(buffs().first(), buffs().last());
    }
    int power = 0;
    int toughness = 0;
    if (GetParam().checksDeltaPt) {
        game->buffs().eotDeltaOf(1, bird->getId(), power, toughness);
        EXPECT_EQ(power, 2);
        EXPECT_EQ(toughness, 2);
    }

    ASSERT_EQ(undo(), Response::RespOk);
    ASSERT_EQ(buffs().size(), 1);
    EXPECT_EQ(buffs().first().timestamp, firstStamp);
    if (GetParam().checksDeltaPt) {
        power = 0;
        toughness = 0;
        game->buffs().eotDeltaOf(1, bird->getId(), power, toughness);
        EXPECT_EQ(power, 1);
        EXPECT_EQ(toughness, 1);
    }

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(buffs().isEmpty());
    if (GetParam().checksDeltaPt) {
        power = 0;
        toughness = 0;
        game->buffs().eotDeltaOf(1, bird->getId(), power, toughness);
        EXPECT_EQ(power, 0);
        EXPECT_EQ(toughness, 0);
    }
}

INSTANTIATE_TEST_SUITE_P(Families, UndoBuffDeltaTest, ::testing::ValuesIn(kCases), [](const auto &info) {
    return std::string(info.param.name);
});

INSTANTIATE_TEST_SUITE_P(Families, UndoDuplicateBuffTest, ::testing::ValuesIn(kDuplicateCases), [](const auto &info) {
    return std::string(info.param.name);
});

} // namespace
