/** @file selector_named_test.cpp
 *  @brief W20-7 / W20-6: `namedX`, the generic `!` negation, `hasKeywordFlash` and `wasCastFromGraveyard` in a
 *         DestroyAll selector, answered from a real battlefield. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"wolf", "Name:Test Wolf\nManaCost:2 G\nTypes:Creature Wolf\nPT:3/3\nK:Flash\n"},
    {"eagle", "Name:Test Eagle\nManaCost:1 W\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"nameblast",
     "Name:Test Nameblast\nManaCost:G\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.namedTest Bear\n"},
    {"notblast",
     "Name:Test Notblast\nManaCost:G\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.!namedTest Bear\n"},
    {"flashblast",
     "Name:Test Flashblast\nManaCost:G\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.hasKeywordFlash\n"},
    {"groundblast",
     "Name:Test Groundblast\nManaCost:G\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.!withFlying\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Wolf", "Test Eagle", "Test Nameblast", "Test Notblast",
                             "Test Flashblast", "Test Groundblast"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SelectorNamedTest : public ::testing::Test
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

    void startGame(int seats = 2)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = seats,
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
        for (int i = 0; i < seats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < seats; ++i) {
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        return player->processGameCommand(command, rc, ges);
    }

    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    /// Casts @p spell for @p caster (an arrow to @p target when given) and resolves it; true when it resolved.
    bool cast(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        if (!onStack) {
            return false;
        }
        if (target) {
            Command_CreateArrow arrowCmd;
            arrowCmd.set_start_player_id(caster->getPlayerId());
            arrowCmd.set_start_zone(ZoneNames::STACK);
            arrowCmd.set_start_card_id(onStack->getId());
            arrowCmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrowCmd.set_target_zone(ZoneNames::TABLE);
            arrowCmd.set_target_card_id(target->getId());
            GameEventStorage arrowGes;
            EXPECT_EQ(caster->cmdCreateArrow(arrowCmd, rc, arrowGes), Response::RespOk);
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(onStack->getId());
        GameEventStorage ges;
        send(caster, command, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CARD_RESOLVED) {
                return true;
            }
        }
        return false;
    }

    rules::Match match(const QString &selector, const Server_Card *card)
    {
        const bool mine = card->getZone() && card->getZone()->getPlayer() == players[0];
        return rules::ValidSelector::parse(selector).matches(serverrules::factsOf(server.library, card, mine));
    }
};

} // namespace

TEST_F(SelectorNamedTest, NamedMatchesOnlyThatName)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *wolf = put(players[0], "Test Wolf", ZoneNames::TABLE);
    EXPECT_EQ(match("Creature.namedTest Bear", bear), rules::Match::Yes);
    EXPECT_EQ(match("Creature.namedTest Bear", wolf), rules::Match::No);
    EXPECT_EQ(match("Creature.!namedTest Bear", wolf), rules::Match::Yes);
}

TEST_F(SelectorNamedTest, FaceDownCardIsNamedNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setFaceDown(true);
    EXPECT_EQ(match("Creature.namedTest Bear", bear), rules::Match::No);
    EXPECT_EQ(match("Creature.!namedTest Bear", bear), rules::Match::Yes);
}

TEST_F(SelectorNamedTest, DestroyAllNamedKillsOnlyTheNamedAndSparesAFaceDownOne)
{
    startGame(3);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *hidden = put(players[1], "Test Bear", ZoneNames::TABLE);
    hidden->setFaceDown(true);
    Server_Card *theirs = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *wolf = put(players[0], "Test Wolf", ZoneNames::TABLE);
    const int bearId = bear->getId();
    const int theirId = theirs->getId();
    ASSERT_TRUE(cast(players[0], "Test Nameblast", nullptr));
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bearId), nullptr);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCard(theirId), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(hidden->getId()), nullptr); // nameless: not "Test Bear"
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(wolf->getId()), nullptr);
}

TEST_F(SelectorNamedTest, DestroyAllNegatedNameSparesTheNamed)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *wolf = put(players[1], "Test Wolf", ZoneNames::TABLE);
    const int wolfId = wolf->getId();
    ASSERT_TRUE(cast(players[0], "Test Notblast", nullptr));
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(wolfId), nullptr);
}

TEST_F(SelectorNamedTest, DestroyAllHasKeywordFlashKillsTheFlashCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *wolf = put(players[1], "Test Wolf", ZoneNames::TABLE);
    const int wolfId = wolf->getId();
    ASSERT_TRUE(cast(players[0], "Test Flashblast", nullptr));
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(wolfId), nullptr);
}

TEST_F(SelectorNamedTest, DestroyAllNotFlyingKeepsTheFlyer)
{
    startGame();
    Server_Card *eagle = put(players[0], "Test Eagle", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    ASSERT_TRUE(cast(players[0], "Test Groundblast", nullptr));
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(eagle->getId()), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bearId), nullptr);
}

TEST_F(SelectorNamedTest, WasCastFromGraveyardReadsTheCastZone)
{
    startGame();
    Server_Card *uncast = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(match("Card.wasCastFromGraveyard", uncast), rules::Match::Unknown); // never seen cast
    Server_Card *fromGrave = put(players[0], "Test Bear", ZoneNames::STACK);
    fromGrave->setCastInfo(ZoneNames::GRAVE, 0);
    fromGrave = move(players[0], fromGrave, ZoneNames::TABLE);
    ASSERT_NE(fromGrave, nullptr);
    EXPECT_EQ(match("Card.wasCastFromGraveyard", fromGrave), rules::Match::Yes);
    Server_Card *fromHand = put(players[0], "Test Wolf", ZoneNames::STACK);
    fromHand->setCastInfo(ZoneNames::HAND, 0);
    fromHand = move(players[0], fromHand, ZoneNames::TABLE);
    ASSERT_NE(fromHand, nullptr);
    EXPECT_EQ(match("Card.wasCastFromGraveyard", fromHand), rules::Match::No);
    EXPECT_EQ(match("Card.!wasCastFromGraveyard", fromHand), rules::Match::Yes);
}
