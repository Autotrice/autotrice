/** @file train_t8_409_destroy_and_counter_replacements_test.cpp
 *  @brief T8-409: a permanent whose own script says "if it would be destroyed, regenerate it"
 *         (`Event$ Destroy | ValidCard$ Card.Self | Regeneration$ True`) regenerates without spending a
 *         regeneration shield, from Destroy and from lethal damage, and `NoRegen$` still destroys it.
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"Test Troll", "Name:Test Troll\nManaCost:5 G G\nTypes:Creature Troll\nPT:5/5\n"
                   "R:Event$ Destroy | ActiveZones$ Battlefield | ValidCard$ Card.Self | Regeneration$ True | "
                   "ReplaceWith$ DBRegeneration | Description$ If CARDNAME would be destroyed, regenerate it.\n"
                   "SVar:DBRegeneration:DB$ Regeneration | Defined$ ReplacedCard\n"},
    {"Test Doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"Test Doom Exile", "Name:Test Doom Exile\nManaCost:1 B\nTypes:Instant\n"
                        "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBExile\n"
                        "SVar:DBExile:DB$ ChangeZone | Defined$ Targeted | Origin$ Battlefield | Destination$ Exile\n"},
    {"Test Doom Plain", "Name:Test Doom Plain\nManaCost:1 B\nTypes:Instant\n"
                        "A:SP$ Destroy | ValidTgts$ Creature | NoRegen$ True\n"},
    {"Test Blast",
     "Name:Test Blast\nManaCost:5 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 6\n"},
    {"Test Shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"Test Edict", "Name:Test Edict\nManaCost:1 B\nTypes:Sorcery\n"
                   "A:SP$ Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | Destroy$ True\n"},
    {"Test Doomed Surge", "Name:Test Doomed Surge\nManaCost:1 R\nTypes:Instant\n"
                          "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | AtEOT$ Destroy\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            deck.addCard(QString::fromLatin1(script[0]), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DestroyAndCounterReplacementsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(QString::fromLatin1(script[0]), QString::fromLatin1(script[1]));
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(DestroyAndCounterReplacementsTest, SelfRegenerationSavesFromDestroyWithoutAShield)
{
    startGame();
    Server_Card *troll = put(players[1], "Test Troll", ZoneNames::TABLE);
    ASSERT_NE(troll, nullptr);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, troll), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Troll"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Troll"), 0);
    EXPECT_TRUE(troll->getTapped());
    EXPECT_TRUE(hasNotice(ges, Event_GameLogNotice::REGENERATED));
    EXPECT_EQ(game->regenShieldsOf(1, troll->getId()), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(troll->getTapped());
}

TEST_F(DestroyAndCounterReplacementsTest, NoRegenDestroysIt)
{
    startGame();
    Server_Card *troll = put(players[1], "Test Troll", ZoneNames::TABLE);
    ASSERT_NE(troll, nullptr);
    Server_Card *doom = put(players[0], "Test Doom Plain", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, troll), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Troll"), 1);
}

TEST_F(DestroyAndCounterReplacementsTest, LethalDamageRegeneratesIt)
{
    startGame();
    Server_Card *troll = put(players[1], "Test Troll", ZoneNames::TABLE);
    ASSERT_NE(troll, nullptr);
    Server_Card *blast = put(players[0], "Test Blast", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], blast, troll), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], blast, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Troll"), 1);
    EXPECT_EQ(troll->getDamage(), 0);
    EXPECT_TRUE(troll->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(troll->getTapped());
    EXPECT_EQ(troll->getDamage(), 0);
}

// #2861: a permanent that left and came back is a new object (CR 400.7), so undo leaves it as it is.
TEST_F(DestroyAndCounterReplacementsTest, UndoLeavesARegeneratedPermanentThatLeftAndReturnedAlone)
{
    startGame();
    Server_Card *troll = put(players[1], "Test Troll", ZoneNames::TABLE);
    ASSERT_NE(troll, nullptr);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, troll), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(troll->getTapped());
    for (const auto &[from, to] :
         {std::pair{ZoneNames::TABLE, ZoneNames::EXILE}, std::pair{ZoneNames::EXILE, ZoneNames::TABLE}}) {
        Server_CardZone *start = players[1]->getZones().value(from);
        CardToMove move;
        move.set_card_id(start->getCards().last()->getId());
        GameEventStorage moveGes;
        ASSERT_EQ(players[1]->moveCard(moveGes, start, {&move}, players[1]->getZones().value(to), 0, 0),
                  Response::RespOk);
    }
    Server_Card *returned = players[1]->getZones().value(ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(returned->getName(), QString("Test Troll"));
    returned->setTapped(true);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Troll"), 1);
    EXPECT_TRUE(returned->getTapped()) << "the tap of the new object is not undone";
}

// #2861: the same spell exiles what it regenerated; that is undone first, so it doesn't stop the undo.
TEST_F(DestroyAndCounterReplacementsTest, UndoWorksWhenTheSameSpellThenExilesTheRegeneratedPermanent)
{
    startGame();
    Server_Card *troll = put(players[1], "Test Troll", ZoneNames::TABLE);
    ASSERT_NE(troll, nullptr);
    Server_Card *spell = put(players[0], "Test Doom Exile", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, troll), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[1], ZoneNames::EXILE, "Test Troll"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Test Troll"), 1);
    EXPECT_FALSE(players[1]->getZones().value(ZoneNames::TABLE)->getCards().last()->getTapped());
}

TEST_F(DestroyAndCounterReplacementsTest, AnIntrinsicRegenerationKeepsAShield)
{
    startGame();
    Server_Card *troll = put(players[1], "Test Troll", ZoneNames::TABLE);
    ASSERT_NE(troll, nullptr);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, troll), Response::RespOk);
    GameEventStorage shieldGes;
    ASSERT_EQ(resolve(players[0], shield, shieldGes), Response::RespOk) << refusalOf(shieldGes).toStdString();
    ASSERT_EQ(game->regenShieldsOf(1, troll->getId()), 1);

    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], doom, troll), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], doom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Troll"), 1);
    EXPECT_EQ(game->regenShieldsOf(1, troll->getId()), 1);
}

TEST_F(DestroyAndCounterReplacementsTest, SacrificeDestroyRefusesASelfRegeneratingPermanent)
{
    // Imperial Edict shape (`Sacrifice | Destroy$ True`): the destruction would be replaced by the
    // permanent's own regeneration, which this arm does not run, so it must refuse instead of moving it.
    startGame();
    Server_Card *troll = put(players[1], "Test Troll", ZoneNames::TABLE);
    ASSERT_NE(troll, nullptr);
    Server_Card *edict = put(players[0], "Test Edict", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], edict, players[1]), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], edict, ges); // refused: the destruction would be replaced by a regeneration
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("would regenerate"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Troll"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Troll"), 0);
}

TEST_F(DestroyAndCounterReplacementsTest, AtEotDestroyDutyIsSkippedForASelfRegeneratingPermanent)
{
    // The end-step Destroy duty moves the permanent directly, so the self-regeneration replacement is not run
    // there either: it must be skipped (by hand), never silently destroyed.
    startGame();
    Server_Card *troll = put(players[0], "Test Troll", ZoneNames::TABLE);
    ASSERT_NE(troll, nullptr);
    Server_Card *pump = put(players[0], "Test Doomed Surge", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], pump, troll), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], pump, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    game->setActivePhase(10);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Troll"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Troll"), 0);
}

} // namespace
