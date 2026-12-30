/** @file t8_447_for_each_loop_leftovers_test.cpp
 *  @brief t8-447: for-each loop leftovers. `ClearRemembered$ True` on a RepeatEach over cards clears the remembered
 *         set once before the passes, so the chain's own Remember writes accumulate across them (the Starlight
 *         Spectacular parade). Made-up scripts: the card script is the same shape as the blocked card.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

// Made-up scripts in the shape of the blocked cards.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Starlight Spectacular: a loop over your creatures that clears the remembered set before it runs, pumps the
    // iteration card and remembers it, so the amount read is "chosen so far".
    {"parade",
     "Name:Test Parade\nManaCost:1 W\nTypes:Sorcery\n"
     "A:SP$ RepeatEach | RepeatCards$ Creature.YouCtrl | RepeatSubAbility$ ParadePump | ClearRemembered$ True | "
     "UseImprinted$ True | SpellDescription$ Each creature gets +1/+1 for each creature before it.\n"
     "SVar:ParadePump:DB$ Pump | Defined$ Imprinted | NumAtt$ +X | NumDef$ +X | RememberPumped$ True\n"
     "SVar:X:Remembered$Amount\n"},
    // The same clear on a loop over players is not a card loop: it stays manual.
    {"cheer", "Name:Test Cheer\nManaCost:1 W\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ CheerGain | ClearRemembered$ True\n"
              "SVar:CheerGain:DB$ GainLife | LifeAmount$ 1 | Defined$ Player.IsRemembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Parade", "Test Cheer"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ForEachLoopLeftoversTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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
};

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

} // namespace

// The parser takes ClearRemembered on a plain RepeatCards loop (it refused every loop not over the remembered set).
TEST_F(ForEachLoopLeftoversTest, ParserAcceptsClearRememberedOnACardLoop)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Parade").isEmpty())
        << reasonsOf(server.library, "Test Parade").join(' ').toStdString();
}

// It stays manual on a loop over players, where the pass frames a player rather than a card.
TEST_F(ForEachLoopLeftoversTest, ClearRememberedOnAPlayerLoopStaysManual)
{
    EXPECT_TRUE(reasonsOf(server.library, "Test Cheer").contains(QStringLiteral("param:RepeatEach.ClearRemembered")))
        << reasonsOf(server.library, "Test Cheer").join(' ').toStdString();
}

// The parade: each creature gets +1/+1 for each creature before it. The remembered set is cleared once before the
// loop, so the first creature gets +0/+0, the second +1/+1 and the third +2/+2.
TEST_F(ForEachLoopLeftoversTest, ClearRememberedLetsThePumpAmountGrowAcrossPasses)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *third = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(third, nullptr);
    Server_Card *spell = put(players[0], "Test Parade", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage recompute;
    game->recomputeStatics(recompute);
    EXPECT_EQ(first->getPT(), "2/2") << "nothing was chosen before it";
    EXPECT_EQ(second->getPT(), "3/3") << "one creature chosen before it";
    EXPECT_EQ(third->getPT(), "4/4") << "two creatures chosen before it";
    // The whole loop is one undoable unit: undoing the resolve takes every buff back.
    Command_UndoResolve undo;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, recompute), Response::RespOk);
    game->recomputeStatics(recompute);
    EXPECT_EQ(first->getPT(), "2/2");
    EXPECT_EQ(second->getPT(), "2/2");
    EXPECT_EQ(third->getPT(), "2/2");
}
