/** @file cant_target_test.cpp
 *  @brief PLAYER-HEXPROOF: a player with hexproof, shroud or protection can't be targeted.
 *         Real Forge scripts when FORGE_CARDSFOLDER is set, plus one made-up player-target card.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rules/unless_spec.h>
#include "game/server_mana.h"
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>

#include <QFile>
#include <QProcessEnvironment>
#include "game/server_card_effects.h"
#include "game/server_cant_target.h"
#include <libcockatrice/rules/cant_target.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"hexproofer", "Name:Test Hexproofer\nManaCost:2\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof | Description$ You have hexproof.\n"},
    {"shrouder", "Name:Test Shrouder\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ You | AddKeyword$ Shroud | Description$ You have shroud.\n"},
    {"redward", "Name:Test Red Ward\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:Card.Red:red | Description$ x\n"},
    {"chosenward", "Name:Test Chosen Ward\nManaCost:2\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:ChosenName:x | Description$ x\n"},
    {"turnward", "Name:Test Turn Ward\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ You,Card.Self | AddKeyword$ Hexproof | Condition$ PlayerTurn | "
                 "Description$ x\n"},
    {"shieldward", "Name:Test Shield Ward\nManaCost:2\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof | IsPresent$ Card.Self+counters_GE1_SHIELD | "
                   "Description$ x\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Shock", "Shock", "Shock", "Test Hexproofer", "Test Hexproofer", "Test Shrouder", "Test Red Ward", "Test Chosen Ward", "Test Turn Ward", "Test Shield Ward", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerHexproofTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *rel : {"s/shock.txt"}) {
            QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
            ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
            server.library.addScript(rel, QString::fromUtf8(file.readAll()));
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from,
                                   const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode arrowAtPlayer(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    /// Puts a @p name spell of @p caster on its stack and points it at @p target (a card of players[1]).
    Server_Card *aim(Server_Player *caster, const QString &name, Server_Card *target)
    {
        Server_Card *spell = place(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (spell) {
            EXPECT_EQ(arrowCmd(caster, spell, players[1], target), Response::RespOk);
        }
        return spell;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }
};

TEST_F(PlayerHexproofTest, HexproofRefusesOpponentsButNotTheOwner)
{
    startGame();
    Server_Card *ward = place(players[1], "Test Hexproofer", ZoneNames::TABLE);
    ASSERT_NE(ward, nullptr);
    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[1]).isEmpty());
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[2], shock, players[1]).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[2]).isEmpty());
    Server_Card *own = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(own, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], own, players[1]).isEmpty());
    // The resolution recheck: the spell was aimed before, and now can't resolve.
    ASSERT_EQ(moveCmd(players[1], {ward}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(arrowAtPlayer(players[0], shock, players[1]), Response::RespOk);
    Server_Card *again = place(players[1], "Test Hexproofer", ZoneNames::TABLE);
    ASSERT_NE(again, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[1]).isEmpty());
    const int life = players[1]->getCounters().value(0)->getCount();
    resolveCmd(players[0], shock); // an illegal only target: the spell fizzles
    EXPECT_EQ(players[1]->getCounters().value(0)->getCount(), life);
}

TEST_F(PlayerHexproofTest, ShroudRefusesEveryoneAndEndsWhenItLeaves)
{
    startGame();
    Server_Card *ward = place(players[1], "Test Shrouder", ZoneNames::TABLE);
    ASSERT_NE(ward, nullptr);
    Server_Card *own = place(players[1], "Shock", ZoneNames::STACK);
    ASSERT_NE(own, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], own, players[1]).isEmpty());
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], own, players[1]).isEmpty());
    ASSERT_EQ(moveCmd(players[1], {ward}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], own, players[1]).isEmpty());
}

TEST_F(PlayerHexproofTest, ProtectionFromRedBlocksOnlyRedSources)
{
    startGame();
    ASSERT_NE(place(players[1], "Test Red Ward", ZoneNames::TABLE), nullptr);
    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[1]).isEmpty());
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], shock, players[1]).isEmpty())
        << "protection ignores who controls the source";
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], bear, players[1]).isEmpty());
}

TEST_F(PlayerHexproofTest, UnreadableProtectionBlocksNothing)
{
    startGame();
    ASSERT_NE(place(players[1], "Test Chosen Ward", ZoneNames::TABLE), nullptr);
    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[1]).isEmpty());
}

TEST_F(PlayerHexproofTest, ConditionalHexproofFollowsItsCondition)
{
    startGame();
    // players[0] is the active player: "During your turn" holds for them, not for players[1].
    ASSERT_NE(place(players[0], "Test Turn Ward", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[1], "Test Turn Ward", ZoneNames::TABLE), nullptr);
    Server_Card *shock = place(players[2], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[2], shock, players[0]).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[2], shock, players[1]).isEmpty());
    // No shield counter: no hexproof.
    ASSERT_NE(place(players[2], "Test Shield Ward", ZoneNames::TABLE), nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[2]).isEmpty());
}

TEST_F(PlayerHexproofTest, FaceDownPermanentGivesNothing)
{
    startGame();
    Server_Card *ward = place(players[1], "Test Hexproofer", ZoneNames::TABLE);
    ASSERT_NE(ward, nullptr);
    ward->setFaceDown(true);
    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[1]).isEmpty());
}

TEST_F(PlayerHexproofTest, ProtectionFromEverythingUntilEndOfTurn)
{
    startGame();
    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[1]).isEmpty());
    EndOfTurnBuff buff;
    buff.targetPlayerId = players[1]->getPlayerId();
    buff.addKeywords = {QString::fromLatin1(rules::kPlayerProtectionKeyword)};
    game->addEotBuffs({buff});
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[1]).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[2]).isEmpty());
}

TEST_F(PlayerHexproofTest, AutomationOffRefusesNothing)
{
    startGame(false);
    place(players[1], "Test Shrouder", ZoneNames::TABLE);
    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[1]).isEmpty());
}

} // namespace
