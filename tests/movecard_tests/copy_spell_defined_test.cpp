/** @file copy_spell_defined_test.cpp
 *  @brief Q5b: CopySpellAbility of a Defined spell, CopyPermanent RememberTokens readers, named token copies (33
 * cards): Q5b: CopySpellAbility of a Defined spell, CopyPermanent RememberTokens readers, named token copies (33 cards)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
    // Q5b: tokens a later link reads. Counters on the new tokens are read; a Goad on them stays manual.
    {"geometry",
     "Name:Test Geometry\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ CopyPermanent | ValidTgts$ Creature | AddTypes$ Fractal | RememberTokens$ True | SubAbility$ DBPut\n"
     "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 3 | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"goader", "Name:Test Goader\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBGoad\n"
               "SVar:DBGoad:DB$ Goad | Defined$ Remembered | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // T5B-COPY-SOURCE: the copy names what the earlier link targeted, having no target of its own.
    {"mirror", "Name:Test Mirror\nManaCost:U U\nTypes:Instant\n"
               "A:SP$ TargetOnly | TargetType$ Spell | TgtZone$ Stack | ValidTgts$ Instant | SubAbility$ DBCopy\n"
               "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Targeted | MayChooseTarget$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Geometry", "Test Goader", "Test Mirror"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopySpellDefinedTest : public ::testing::Test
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

/// Draws an arrow from the spell on the stack to @p target, as a player aims it.
static Response::ResponseCode aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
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

/// The tokens on @p player's battlefield that are copies of the bear.
static QList<Server_Card *> bearTokens(Server_Player *player)
{
    QList<Server_Card *> out;
    for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear") && card->getCopyOf() == QLatin1String("Test Bear")) {
            out.append(card);
        }
    }
    return out;
}

static int counters(const Server_Card *card)
{
    return card->getCounters().value(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("P1P1")), 0);
}

TEST_F(CopySpellDefinedTest, CopyPermanentCountersLandOnTheRememberedTokenAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[1], "Test Geometry", ZoneNames::STACK);
    ASSERT_EQ(aim(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    const QList<Server_Card *> tokens = bearTokens(players[1]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(counters(tokens.first()), 3);
    EXPECT_EQ(counters(bear), 0); // the original is not the remembered card
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(bearTokens(players[1]).size(), 0);
    EXPECT_EQ(counters(bear), 0);
}

TEST_F(CopySpellDefinedTest, ALinkThatDoesMoreThanCountTheTokensStaysManualAndChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[1], "Test Goader", ZoneNames::STACK);
    ASSERT_EQ(aim(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[1], spell, ges), Response::RespOk);
    EXPECT_EQ(bearTokens(players[1]).size(), 0);
}

TEST_F(CopySpellDefinedTest, CopySpellDefinedTargetedCopiesWhatTheEarlierLinkTargeted)
{
    startGame();
    Server_Card *geometry = put(players[0], "Test Geometry", ZoneNames::STACK);
    ASSERT_NE(geometry, nullptr);
    Server_Card *mirror = put(players[0], "Test Mirror", ZoneNames::STACK);
    ASSERT_NE(mirror, nullptr);
    ASSERT_EQ(aim(players[0], mirror, geometry), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], mirror, ges), Response::RespOk) << noticeText(ges).toStdString();
    int copies = 0;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->getDestroyOnZoneChange() && card->getName() == QLatin1String("Test Geometry")) {
            ++copies;
        }
    }
    EXPECT_EQ(copies, 1);
}

TEST_F(CopySpellDefinedTest, WithAutomationOffNothingIsMade)
{
    startGame(false, false);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[1], "Test Geometry", ZoneNames::STACK);
    ASSERT_EQ(aim(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[1], spell, ges);
    EXPECT_EQ(bearTokens(players[1]).size(), 0);
}

} // namespace
