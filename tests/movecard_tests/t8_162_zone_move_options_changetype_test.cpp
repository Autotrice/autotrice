// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
/** @file t8_162_zone_move_options_changetype_test.cpp
 *  @brief Zone-move options: `ChangeType$` on a Dig pick and on a battlefield pick that names a trigger's player
 *  (`ControlledBy TriggeredTarget` with `Chooser$ TriggeredTarget`). Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is referenced by the server_remote library.
RNG_Abstract *rng = nullptr;

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    // Chrome Courier's shape: look at two, take one (any card), the rest to the graveyard.
    {"dig_any",
     "Name:Test Dig Any\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | Reveal$ True | ChangeType$ Card | DestinationZone2$ Graveyard | "
     "RememberChanged$ True\n"},
    // The same Dig with a filter: only a creature may be taken.
    {"dig_creature",
     "Name:Test Dig Creature\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | Reveal$ True | ChangeType$ Creature | DestinationZone2$ Graveyard\n"},
    // Blizzard Specter's shape: the player the creature damaged chooses a permanent they control.
    {"specter", "Name:Test Specter\nManaCost:2 U B\nTypes:Creature Specter\nPT:2/3\n"
                "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                "TriggerZones$ Battlefield | Execute$ TrigBounce | TriggerDescription$ Test.\n"
                "SVar:TrigBounce:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Hidden$ True | "
                "ChangeType$ Permanent.ControlledBy TriggeredTarget | ChangeNum$ 1 | Chooser$ TriggeredTarget | "
                "Mandatory$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Zombie", "Test Plains", "Test Dig Any", "Test Dig Creature", "Test Specter"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8ZoneMoveOptionsChangetypeTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (int i = 0; i < 2; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(QString::fromLatin1(from) == QLatin1String(ZoneNames::DECK) ? i
                                                                                                 : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Places a card named @p name at the top of @p player's library and returns it.
    static Server_Card *putTop(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                if (i == 0) {
                    return cards[0];
                }
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
                return deck->getCards().value(0);
            }
        }
        return put(player, name, ZoneNames::DECK);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static QString noticesOf(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                out.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        return out.join(QLatin1Char('|'));
    }

    static QString gapsOf(Server_Game *g)
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : g->gapRecorder().snapshot().gaps) {
            out.append(gap.code + QLatin1Char(':') + gap.detail);
        }
        return out.join(QLatin1Char('|'));
    }

    /// Puts @p name on A's battlefield, declares it against B and confirms the attackers and blockers.
    Server_Card *attackPlayerTwo(const QString &name)
    {
        game->setActivePhase(5); // declare attackers
        Server_Card *card = put(players[0], name, ZoneNames::TABLE);
        EXPECT_NE(card, nullptr);
        card->setPT(QStringLiteral("2/3")); // the script's P/T is not applied to a card moved in by the test
        Command_DeclareAttacker declare;
        declare.set_card_id(card->getId());
        declare.set_defender_player_id(players[1]->getPlayerId());
        declare.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage g2;
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, g2), Response::RespOk);
        return card;
    }

    void confirmBlocks()
    {
        game->setActivePhase(6); // declare blockers
        ResponseContainer rc(0);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        EXPECT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
    }

    /// Resolves the first trigger offer on A's stack; @p asked collects the events.
    Response::ResponseCode resolveOffer(GameEventStorage &asked)
    {
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return resolve(players[0], card, asked);
            }
        }
        return Response::RespContextError;
    }
};

TEST_F(T8ZoneMoveOptionsChangetypeTest, DigTakesACardMatchingChangeTypeAndUndoes)
{
    startGame();
    Server_Card *second = putTop(players[0], "Test Zombie");
    Server_Card *top = putTop(players[0], "Test Bear");
    ASSERT_NE(top, nullptr);
    ASSERT_NE(second, nullptr);

    Server_Card *spell = put(players[0], "Test Dig Any", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_EQ(request.prompt().options_size(), 2) << "both looked-at cards are eligible";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), 0, done), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(top)) << "the first option is the top card";
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(second));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(second));
    EXPECT_FALSE(zone(players[0], ZoneNames::HAND)->getCards().contains(top));
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().value(0), top);
}

TEST_F(T8ZoneMoveOptionsChangetypeTest, DigFilterLimitsWhatMayBeTaken)
{
    startGame();
    putTop(players[0], "Test Plains");
    Server_Card *bear = putTop(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *plains = zone(players[0], ZoneNames::DECK)->getCards().value(1);

    Server_Card *spell = put(players[0], "Test Dig Creature", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0) << "one eligible card: taken without asking";
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(bear));
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(plains)) << "the rest go to DestinationZone2";
}

TEST_F(T8ZoneMoveOptionsChangetypeTest, BattlefieldPickReadsControlledByTriggeredTarget)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *theirs2 = put(players[1], "Test Zombie");
    Server_Card *mine = put(players[0], "Test Bear");
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(theirs2, nullptr);
    ASSERT_NE(mine, nullptr);

    attackPlayerTwo("Test Specter");
    confirmBlocks();
    Command_DealCombatDamage damage;
    ResponseContainer rc(0);
    GameEventStorage dealt;
    const Response::ResponseCode dealtCode = players[0]->cmdDealCombatDamage(damage, rc, dealt);
    ASSERT_EQ(dealtCode, Response::RespOk) << noticesOf(dealt).toStdString();

    GameEventStorage asked;
    QString triggers;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            triggers += card->getName() + QStringLiteral("[damaged=%1,caster=%2]")
                                              .arg(card->getOfferedEvent().damagedPlayer)
                                              .arg(players[0]->getPlayerId());
        }
    }
    ASSERT_EQ(resolveOffer(asked), Response::RespOk);
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_EQ(request.prompt().options_size(), 2)
        << "only the damaged player's permanents are offered; kind " << request.prompt().kind() << " text "
        << request.prompt().text() << " tableB " << zone(players[1], ZoneNames::TABLE)->getCards().size() << " handB "
        << zone(players[1], ZoneNames::HAND)->getCards().size() << " notices " << noticesOf(asked).toStdString()
        << " gaps " << gapsOf(game).toStdString() << " triggers " << triggers.toStdString();
    GameEventStorage refused;
    EXPECT_NE(answer(players[0], request.prompt().prompt_id(), 0, refused), Response::RespOk)
        << "the attacker does not choose";
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], request.prompt().prompt_id(), 0, done), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(mine));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
}

} // namespace
