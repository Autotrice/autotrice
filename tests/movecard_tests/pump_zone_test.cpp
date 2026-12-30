/** @file pump_zone_test.cpp
 *  @brief Pump/PumpAll PumpZone$ for non-battlefield zones
 *         Uses made-up scripts only.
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

// Standalone target (not in grouped-tests.cmake), so it owns the global `rng`; the grouped
// pump_perpetual_test takes it from movecard_rng.cpp instead.
// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"zone buff", "Name:Zone Buff\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ Pump | Defined$ Self | NumAtt$ 2 | PumpZone$ Battlefield,Hand,Graveyard\n"},
    {"zone all", "Name:Zone All\nManaCost:1\nTypes:Sorcery\n"
                 "A:SP$ PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ 1 | PumpZone$ Hand,Graveyard\n"},
    {"zone stack", "Name:Zone Stack\nManaCost:1\nTypes:Sorcery\n"
                   "A:SP$ Pump | Defined$ Self | NumAtt$ 1 | PumpZone$ Stack\n"},
    {"perm hand", "Name:Perm Hand\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ 1 | PumpZone$ Hand | Duration$ Permanent\n"},
    {"perp library", "Name:Perp Library\nManaCost:1\nTypes:Sorcery\n"
                     "A:SP$ PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ 1 | PumpZone$ Library | "
                     "Duration$ Perpetual\n"},
    {"perp exile", "Name:Perp Exile\nManaCost:1\nTypes:Sorcery\n"
                   "A:SP$ PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ 1 | PumpZone$ Exile | Duration$ Perpetual\n"},
    {"eot library", "Name:Eot Library\nManaCost:1\nTypes:Sorcery\n"
                    "A:SP$ PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ 1 | PumpZone$ Library\n"},
    {"eot exile", "Name:Eot Exile\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ PumpAll | ValidCards$ Creature.YouOwn | NumAtt$ 1 | PumpZone$ Exile\n"},
    {"perp both", "Name:Perp Both\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ Pump | Defined$ ValidLibrary Creature.YouOwn & ValidHand Creature.YouOwn | NumAtt$ 1 | "
                  "PumpZone$ Library,Hand | Duration$ Perpetual\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Zone Buff" : i % 3 == 1 ? "Zone All" : "Test Bear", "main");
        deck.addCard("Zone Stack", "main");
    }
    for (const char *name : {"Perm Hand", "Perp Library", "Perp Exile", "Eot Library", "Eot Exile", "Perp Both"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PumpZoneTest : public ::testing::Test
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

TEST_F(PumpZoneTest, PumpAllHandAndGraveyardResolvesWithNothingRecorded)
{
    startGame();
    Server_Card *inHand = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *inGrave = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(inHand, nullptr);
    ASSERT_NE(inGrave, nullptr);
    Server_Card *spell = put(players[0], "Zone All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(PumpZoneTest, PumpAllHandUndoRestoresTheSpell)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Zone All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpZoneTest, StackPumpZoneFollowsTheSpell)
{
    startGame();
    Server_Card *spell = put(players[0], "Zone Stack", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    // M5c: a card on the stack is followed until the turn ends, so the +1 is kept for when it becomes a permanent.
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, EndOfTurnBuff::kOffBattlefield);
    EXPECT_EQ(game->getEotBuffs().first().duration.card.data(), spell);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// A pump that is not perpetual ends as the card changes zone (CR 400.7), so it records nothing and the spell still
// resolves; Duration$ Permanent is no exception.
// Spec deviation, justified: a non-perpetual pump on a card outside the battlefield ends as the card changes zone
// (CR 400.7), so nothing is recorded and the resolve only warns. The three *RecordsNothing tests pin that.
TEST_F(PumpZoneTest, PermanentOffBattlefieldRecordsNothing)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(players[0], "Perm Hand", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(PumpZoneTest, UntilEndOfTurnExileRecordsNothing)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::EXILE), nullptr);
    Server_Card *spell = put(players[0], "Eot Exile", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpZoneTest, PerpetualExileFollowsTheCardAndUndoDropsIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Perp Exile", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, EndOfTurnBuff::kOffBattlefield);
    EXPECT_EQ(game->getEotBuffs().first().duration.card, bear);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpZoneTest, UntilEndOfTurnLibraryRecordsNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Eot Library", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(PumpZoneTest, PerpetualLibraryFollowsTheCards)
{
    startGame();
    Server_Card *spell = put(players[0], "Perp Library", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_FALSE(game->getEotBuffs().isEmpty());
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_EQ(buff.targetCardId, EndOfTurnBuff::kOffBattlefield);
        auto *card = qobject_cast<Server_Card *>(buff.duration.card);
        ASSERT_NE(card, nullptr);
        EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::DECK));
    }
}

// A Combined value names cards in different zones: each part is read in its own zone, not refused because the
// other part names nothing there.
TEST_F(PumpZoneTest, CombinedLibraryAndHandPumpsEachZone)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(players[0], "Perp Both", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    bool deck = false;
    bool hand = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        auto *card = qobject_cast<Server_Card *>(buff.duration.card);
        ASSERT_NE(card, nullptr);
        deck = deck || card->getZone()->getName() == QString(ZoneNames::DECK);
        hand = hand || card->getZone()->getName() == QString(ZoneNames::HAND);
    }
    EXPECT_TRUE(deck);
    EXPECT_TRUE(hand);
}

} // namespace
