/** @file t8_463_later_steps_that_check_a_remembered_card_test.cpp
 *  @brief T8-463: a step gated on what an earlier step remembered, followed by an ungated Shuffle tail, resolves.
 *         Shaped like Signal the Clans (search three creatures, remember them, choose one at random when they have
 *         three different names, move it to hand, shuffle). Made-up cards.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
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
    {"otter", "Name:Test Otter\nManaCost:1 U\nTypes:Creature Otter\nPT:1/1\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 R\nTypes:Creature Wolf\nPT:2/2\n"},
    {"clans", "Name:Test Clans\nManaCost:R G\nTypes:Instant\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Creature | ChangeNum$ 3 | "
              "RememberChanged$ True | Reveal$ True | Shuffle$ False | SubAbility$ DBChoose\n"
              "SVar:DBChoose:DB$ ChooseCard | Defined$ You | Amount$ 1 | AtRandom$ True | Choices$ Card.IsRemembered | "
              "ChoiceZone$ Library | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ3 | SubAbility$ DBMove\n"
              "SVar:DBMove:DB$ ChangeZone | Origin$ Library | Destination$ Hand | Defined$ ChosenCard | "
              "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ3 | SubAbility$ DBShuffle\n"
              "SVar:DBShuffle:DB$ Shuffle | Defined$ You | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
              "SVar:X:Remembered$DifferentCardNames\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Clans", "main");
    for (const char *name : {"Test Bear", "Test Otter", "Test Wolf"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_463LaterStepsRememberedTest : public ::testing::Test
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

    static QList<int> libraryIds(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
    }

    static QStringList handNames(Server_Player *player)
    {
        QStringList names;
        for (const Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            names.append(card->getName());
        }
        names.sort();
        return names;
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }
};

// The gated choice among the remembered cards is planned by the server, and the ungated Shuffle after it does not
// make the chain manual. One of the three revealed creatures ends up in hand, and the whole resolve undoes as one.
TEST_F(T8_463LaterStepsRememberedTest, RememberedChoiceResolvesAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Clans", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 3);
    // Pick the three uniquely named creatures, so `Remembered$DifferentCardNames` counts three.
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    QSet<QString> taken;
    for (int i = 0; i < request.prompt().options_size() && taken.size() < 3; ++i) {
        const QString name = QString::fromStdString(request.prompt().options(i).card().name());
        if (taken.contains(name)) {
            continue;
        }
        taken.insert(name);
        reply.add_option(i);
    }
    ASSERT_EQ(taken.size(), 3);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
    EXPECT_EQ(handNames(players[0]).size(), 1) << "one revealed creature is chosen at random and put into hand";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), before.size() - 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(handNames(players[0]).isEmpty());
    EXPECT_EQ(libraryIds(players[0]), before) << "the shuffle is taken back with the moves";
}

} // namespace
