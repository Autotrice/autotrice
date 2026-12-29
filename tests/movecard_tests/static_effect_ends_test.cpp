/** @file static_effect_ends_test.cpp
 *  @brief M1-1: static triggers that end their own Effect (43 cards): M1-1: static triggers that end their own Effect
 * (43 cards) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
    // Form 2: the next spell its controller casts ends the Effect.
    {"hush", "Name:Test Hush\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Effect | Triggers$ Cast | Duration$ EOT\n"
             "SVar:Cast:Mode$ SpellCast | ValidActivatingPlayer$ You | TriggerZones$ Command | Execute$ Gone | "
             "Static$ True\nSVar:Gone:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // Form 1: exile three cards, play one of them (the Play1/Play2 > ExileSelf pair is a limit of one).
    {"forage",
     "Name:Test Forage\nManaCost:1 R\nTypes:Sorcery\nA:SP$ Dig | Defined$ You | DigNum$ 3 | ChangeNum$ All | "
     "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | Triggers$ Play1,Play2 | RememberObjects$ Remembered | "
     "ForgetOnMoved$ Exile | SubAbility$ DBCleanup\n"
     "SVar:STPlay:Mode$ Continuous | AffectedZone$ Exile,Stack | Affected$ Card.IsRemembered+Artifact+nonLand | "
     "MayPlay$ True\n"
     "SVar:Play1:Mode$ SpellCast | ValidCard$ Card.IsRemembered | ValidActivatingPlayer$ You | TriggerZones$ Command | "
     "Execute$ ExileSelf | Static$ True\n"
     "SVar:Play2:Mode$ LandPlayed | ValidCard$ Land.IsRemembered | TriggerZones$ Command | Execute$ ExileSelf | "
     "Static$ True\n"
     "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"trinket", "Name:Test Trinket\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Hush", "main");
    deck.addCard("Test Forage", "main");
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Trinket", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StaticEffectEndsTest : public ::testing::Test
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

    ResponseContainer commandRc{0};

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A real move command, as a client sends it (a cast when it goes from the hand to the stack).
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(StaticEffectEndsTest, TheNextCastEndsTheEffectAndUndoBringsItBack)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Hush", ZoneNames::STACK), ges), Response::RespOk)
        << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const int id = game->getEffectStatics().first().id;

    // Another player's cast is not "you cast".
    ASSERT_EQ(moveCmd(players[1], put(players[1], "Test Trinket", ZoneNames::HAND), ZoneNames::HAND, ZoneNames::STACK),
              Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1);

    // The caster's own cast ends it in that command.
    ASSERT_EQ(moveCmd(players[0], put(players[0], "Test Trinket", ZoneNames::HAND), ZoneNames::HAND, ZoneNames::STACK),
              Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().id, id);
}

TEST_F(StaticEffectEndsTest, WithAutomationOffNothingEnds)
{
    startGame(false, false);
    GameEventStorage ges;
    resolve(players[0], put(players[0], "Test Hush", ZoneNames::STACK), ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(moveCmd(players[0], put(players[0], "Test Trinket", ZoneNames::HAND), ZoneNames::HAND, ZoneNames::STACK),
              Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(StaticEffectEndsTest, PlayingOneOfTheRememberedCardsSpendsTheOthers)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Forage", ZoneNames::STACK), ges), Response::RespOk)
        << noticeText(ges).toStdString();
    // No trigger runs: the pair is a play limit of one on the three permissions.
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    ASSERT_EQ(serverrules::playPermissionsOf(game, server.library, me).size(), 3);
    const QList<Server_Card *> exiled = zone(players[0], ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 3);

    ASSERT_EQ(moveCmd(players[0], exiled[1], ZoneNames::EXILE, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(serverrules::playPermissionsOf(game, server.library, me).isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(StaticEffectEndsTest, UndoTakesBackThePlayLimit)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Forage", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

} // namespace
