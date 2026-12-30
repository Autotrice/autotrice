/** @file goad_defined_test.cpp
 *  @brief Goad on Defined$ subjects (every opposing creature, an earlier link's target).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"horn", "Name:Test Horn\nManaCost:1 R\nTypes:Instant\nA:SP$ Goad | Defined$ Valid Creature.OppCtrl\n"},
    {"horn_perm",
     "Name:Test Permanent Horn\nManaCost:1 R\nTypes:Instant\n"
     "A:SP$ Goad | Defined$ Valid Creature.OppCtrl | Duration$ Permanent\n"},
    {"taunt",
     "Name:Test Taunt\nManaCost:1 R\nTypes:Instant\n"
     "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DBGoad\nSVar:DBGoad:DB$ Goad | Defined$ Targeted\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Horn", "Test Permanent Horn", "Test Taunt", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GoadDefinedTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
        keepAllOpeningHands(game);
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

    Response::ResponseCode resolve(Server_Card *spell)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

/// A spell of @p name on player 0's stack aimed at @p target, resolved. Returns the response.
static Response::ResponseCode aim(Server_Player *player, Server_Card *spell, Server_Card *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(target->getZone()->getName().toStdString());
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

TEST(GoadDefinedSupport, DefinedForms)
{
    auto supported = [](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty();
    };
    EXPECT_TRUE(supported("DB$ Goad | Defined$ Self"));
    EXPECT_TRUE(supported("DB$ Goad | Defined$ Targeted"));
    EXPECT_TRUE(supported("DB$ Goad | Defined$ Valid Creature.OppCtrl"));
    // #2189 reads TriggeredObject[LKICopy] as TriggeredCard[LKICopy] (the trigger scope gates it in the chain); a form
    // no Defined$ reader takes for Goad stays manual.
    EXPECT_TRUE(supported("DB$ Goad | Defined$ TriggeredObjectLKICopy"));
    EXPECT_FALSE(supported("DB$ Goad | Defined$ TopOfLibrary"));
    EXPECT_TRUE(supported("DB$ Goad | Defined$ Targeted | Duration$ Permanent"));
    EXPECT_FALSE(supported("DB$ Goad | Defined$ Remembered | Duration$ AsLongAsInPlay"));
    EXPECT_FALSE(supported("DB$ Goad | Defined$ Self | Duration$ AsLongAsControl"));
    EXPECT_FALSE(supported("DB$ Goad"));
}

TEST_F(GoadDefinedTest, GoadsEveryOpposingCreatureAndUndoes)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Horn", ZoneNames::STACK);
    ASSERT_EQ(resolve(spell), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_EQ(buff.goadedBy, 0);
        EXPECT_NE(buff.targetPlayerId, mine->getZone()->getPlayer()->getPlayerId());
    }
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(GoadDefinedTest, PermanentDurationOutlastsGoadersNextTurnAndUndoes)
{
    startGame();
    place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Permanent Horn", ZoneNames::STACK);
    ASSERT_EQ(resolve(spell), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    const EndOfTurnBuff buff = game->getEotBuffs().first();
    EXPECT_EQ(buff.goadedBy, 0);
    EXPECT_EQ(buff.duration.kind, serverrules::Duration::Kind::Permanent);
    EXPECT_EQ(buff.duration.playerId, -1);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(GoadDefinedTest, GoadsTheEarlierLinksTarget)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Taunt", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(spell), Response::RespOk);
    int goads = 0;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.goadedBy == 0) {
            ++goads;
            EXPECT_EQ(buff.targetPlayerId, 1);
            EXPECT_EQ(buff.targetCardId, bear->getId());
        }
    }
    EXPECT_EQ(goads, 1);
}

} // namespace
