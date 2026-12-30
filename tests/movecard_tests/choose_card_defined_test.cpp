/** @file choose_card_defined_test.cpp
 *  @brief Q3b2: ChooseCard from DefinedCards or by a trigger's player, and ChooseNumber without bounds (64 cards):
 * Q3b2: ChooseCard from DefinedCards or by a trigger's player, and ChooseNumber without bounds (64 cards) Uses made-up
 * scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    // two targets, the caster keeps one and the other is destroyed
    {"pair", "Name:Test Pair\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ TargetOnly | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | SubAbility$ DBPick\n"
             "SVar:DBPick:DB$ ChooseCard | DefinedCards$ Targeted | Mandatory$ True | Amount$ 1 | SubAbility$ DBKill\n"
             "SVar:DBKill:DB$ Destroy | Defined$ ChosenCard\n"},
    // the targeted creature's controller chooses which of the targets goes
    {"owner",
     "Name:Test Owner Picks\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ TargetOnly | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 1 | SubAbility$ DBPick\n"
     "SVar:DBPick:DB$ ChooseCard | Defined$ TargetedController | DefinedCards$ ParentTarget | Mandatory$ True | "
     "SubAbility$ DBKill\n"
     "SVar:DBKill:DB$ Destroy | Defined$ ChosenCard\n"},
    // any number at all
    {"anynum", "Name:Test Any Number\nManaCost:1 U\nTypes:Sorcery\n"
               "A:SP$ ChooseNumber | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$ChosenNumber\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Pair", "Test Owner Picks", "Test Any Number"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseCardDefinedTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(Server_Player *who, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return who->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode answerAmount(Server_Player *who, int amount, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_amount(amount);
        ResponseContainer rc(0);
        return who->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *p)
    {
        return zone(p, ZoneNames::HAND)->getCards().size();
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(ChooseCardDefinedTest, TheCasterPicksOneOfTheTwoTargetsAndTheResolveUndoesAsOneUnit)
{
    startGame();
    Server_Card *a = put(players[1], "Test Bear");
    Server_Card *b = put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Pair", ZoneNames::STACK);
    ASSERT_TRUE(a && b && spell);
    ASSERT_EQ(arrow(players[0], spell, a), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, b), Response::RespOk);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk) << noticeText(ask).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the caster is asked which target";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], 1, done), Response::RespOk) << noticeText(done).toStdString();
    EXPECT_EQ(a->getZone()->getName(), QString(ZoneNames::TABLE)) << "the first stays";
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 0) << "the second is destroyed";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(ChooseCardDefinedTest, ATargetedControllerChoosesFromTheParentTarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Owner Picks", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ask;
    const Response::ResponseCode code = resolve(players[0], spell, ask);
    ASSERT_EQ(code, Response::RespOk) << noticeText(ask).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage done;
        ASSERT_EQ(answer(players[1], 0, done), Response::RespOk) << noticeText(done).toStdString();
    }
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(ChooseCardDefinedTest, AnyNumberIsAskedAsAFreeAmountAndABadOneChangesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Any Number", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk) << noticeText(ask).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage bad;
    EXPECT_NE(answerAmount(players[0], -3, bad), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "still waiting for a valid number";
    GameEventStorage done;
    ASSERT_EQ(answerAmount(players[0], 7, done), Response::RespOk) << noticeText(done).toStdString();
    EXPECT_EQ(handSize(players[0]), hand + 7);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(ChooseCardDefinedTest, AutomationOffAsksNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Any Number", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    (void)resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand);
}

} // namespace
