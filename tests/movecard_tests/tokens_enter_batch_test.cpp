/** @file tokens_enter_batch_test.cpp
 *  @brief #4303, #4304: tokens the server or a player makes raise one "one or more ... enter" batch per command, so
 *         Kambal, Profiteering Mayor's two abilities see them: copies of an opponent's tokens (once each turn) and the
 *         drain for its own. Made-up cards with Kambal's and Tribute to Horobi's lines.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

constexpr int kSeats = 5;
constexpr int kCopyTrigger = 0;  // Test Mayor's first ability
constexpr int kDrainTrigger = 1; // its second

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
    {"mayor", "Name:Test Mayor\nManaCost:1 W B\nTypes:Legendary Creature Human Advisor\nPT:2/4\n"
              "T:Mode$ ChangesZoneAll | ValidCards$ Card.token+OppCtrl | Origin$ Any | Destination$ Battlefield | "
              "TriggerZones$ Battlefield | ActivationLimit$ 1 | Execute$ TrigCopy | TriggerDescription$ Copy them.\n"
              "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCards | TokenTapped$ True\n"
              "T:Mode$ ChangesZoneAll | ValidCards$ Card.token+YouCtrl | Origin$ Any | Destination$ Battlefield | "
              "TriggerZones$ Battlefield | Execute$ TrigLoseLife | TriggerDescription$ Drain.\n"
              "SVar:TrigLoseLife:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 1 | SubAbility$ DBGainLife\n"
              "SVar:DBGainLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"tribute", "Name:Test Tribute\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ Token | TokenScript$ b_1_1_test_rat | TokenOwner$ Opponent\n"},
    {"brood", "Name:Test Brood\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Token | TokenScript$ b_1_1_test_rat | TokenAmount$ 3 | TokenOwner$ You\n"},
    {"champion", "Name:Test Champion\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\n"
                 "T:Mode$ ChangesZone | ValidCard$ Creature.token+YouCtrl | Origin$ Any | Destination$ Battlefield | "
                 "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ Gain 1 life for each.\n"
                 "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
};

const char *kRat = "Test Rat Token";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Mayor", "Test Tribute", "Test Tribute", "Test Brood", "Test Brood", "Test Champion"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokensEnterBatchTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kSeats];
    QuietUserInterface *uis[kSeats] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kSeats] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript(
            "b_1_1_test_rat",
            "Name:Test Rat Token\nManaCost:no cost\nColors:black\nTypes:Creature Rat Rogue\nPT:1/1\nOracle:\n");
        for (int i = 0; i < kSeats; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
                          .maxPlayers = kSeats,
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
        for (int i = 0; i < kSeats; ++i) {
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
        return player->getZones().value(name);
    }

    /// Moves the first card called @p name from the library or the hand to @p to, outside any command.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    Server_Card *card = cards[i];
                    CardToMove move;
                    move.set_card_id(QLatin1String(from) == ZoneNames::DECK ? i : card->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    return zone(player, to)->getCards().contains(card) ? card : nullptr;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    static Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// @p count Rats made by hand.
    static Response::ResponseCode createRats(Server_Player *player, int count)
    {
        GameCommand command;
        auto *create = command.MutableExtension(Command_CreateToken::ext);
        create->set_zone(ZoneNames::TABLE);
        create->set_card_name(kRat);
        create->set_token_script("b_1_1_test_rat");
        create->set_pt("1/1");
        create->set_destroy_on_zone_change(true);
        create->set_count(count);
        return send(player, command);
    }

    /// The offers on @p player's stack of the trigger line @p index.
    static QList<Server_Card *> offers(Server_Player *player, int index)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && card->getOfferedTrigger() == index) {
                found.append(card);
            }
        }
        return found;
    }

    static int rats(Server_Player *player, bool tapped)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getName() == QLatin1String(kRat) && card->getTapped() == tapped ? 1 : 0;
        }
        return n;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

// #4303: each opponent of the caster gets a Rat. The Mayor's controller is one of them, so three Rats are their
// opponents' (copied, tapped) and one is their own (the drain), all of one batch.
TEST_F(TokensEnterBatchTest, TributeWithAnOpponentsMayorMakesThreeTappedCopies)
{
    Server_Player *caster = players[0];
    Server_Player *mayor = players[1];
    ASSERT_NE(put(mayor, "Test Mayor"), nullptr);
    Server_Card *tribute = put(caster, "Test Tribute", ZoneNames::STACK);
    ASSERT_NE(tribute, nullptr);
    ASSERT_EQ(resolve(caster, tribute), Response::RespOk);
    for (int i = 1; i < kSeats; ++i) {
        ASSERT_EQ(rats(players[i], false), 1) << "seat " << i;
    }
    ASSERT_EQ(offers(mayor, kCopyTrigger).size(), 1) << "one trigger for the three Rats";
    ASSERT_EQ(offers(mayor, kDrainTrigger).size(), 1) << "and one for the Mayor's controller's own";

    ASSERT_EQ(resolve(mayor, offers(mayor, kCopyTrigger).first()), Response::RespOk);
    EXPECT_EQ(rats(mayor, true), 3) << "a tapped copy of each token the server made";
    EXPECT_EQ(rats(mayor, false), 1);
    EXPECT_EQ(offers(mayor, kDrainTrigger).size(), 2) << "the three copies are one more batch";
    EXPECT_TRUE(offers(mayor, kCopyTrigger).isEmpty()) << "its own copies are not an opponent's: no loop";

    ASSERT_EQ(undo(mayor), Response::RespOk);
    EXPECT_EQ(rats(mayor, true), 0);
    EXPECT_EQ(offers(mayor, kDrainTrigger).size(), 1) << "the copies' batch went with them";
}

// Two Mayors: each copies the other's tokens once a turn at most, so the copies of copies end.
TEST_F(TokensEnterBatchTest, TwoMayorsDoNotLoop)
{
    ASSERT_NE(put(players[0], "Test Mayor"), nullptr);
    ASSERT_NE(put(players[1], "Test Mayor"), nullptr);
    ASSERT_EQ(createRats(players[2], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0], kCopyTrigger).size(), 1);
    ASSERT_EQ(offers(players[1], kCopyTrigger).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0], kCopyTrigger).first()), Response::RespOk);
    EXPECT_EQ(rats(players[0], true), 1);
    EXPECT_EQ(offers(players[1], kCopyTrigger).size(), 1) << "already used this turn";
    ASSERT_EQ(resolve(players[1], offers(players[1], kCopyTrigger).first()), Response::RespOk);
    EXPECT_EQ(rats(players[1], true), 1);
    EXPECT_TRUE(offers(players[0], kCopyTrigger).isEmpty());
}

// #4304: its controller's own tokens drain once for the batch, however many there are.
TEST_F(TokensEnterBatchTest, OwnTokensDrainOncePerBatch)
{
    Server_Player *mayor = players[0];
    ASSERT_NE(put(mayor, "Test Mayor"), nullptr);
    Server_Card *brood = put(mayor, "Test Brood", ZoneNames::STACK);
    ASSERT_NE(brood, nullptr);
    ASSERT_EQ(resolve(mayor, brood), Response::RespOk);
    ASSERT_EQ(rats(mayor, false), 3);
    EXPECT_TRUE(offers(mayor, kCopyTrigger).isEmpty());
    ASSERT_EQ(offers(mayor, kDrainTrigger).size(), 1);
    ASSERT_EQ(resolve(mayor, offers(mayor, kDrainTrigger).first()), Response::RespOk);
    EXPECT_EQ(life(mayor), 41);
    EXPECT_EQ(life(players[1]), 39);

    // The next effect is another batch: this ability has no limit.
    Server_Card *second = put(mayor, "Test Brood", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(resolve(mayor, second), Response::RespOk);
    EXPECT_EQ(offers(mayor, kDrainTrigger).size(), 1);
}

TEST_F(TokensEnterBatchTest, TokensMadeByHandAreOneBatchPerCommand)
{
    Server_Player *mayor = players[0];
    ASSERT_NE(put(mayor, "Test Mayor"), nullptr);
    ASSERT_EQ(createRats(mayor, 1), Response::RespOk);
    EXPECT_EQ(offers(mayor, kDrainTrigger).size(), 1) << "a single token is a batch too";
    ASSERT_EQ(createRats(mayor, 3), Response::RespOk);
    EXPECT_EQ(offers(mayor, kDrainTrigger).size(), 2);
    ASSERT_EQ(undo(mayor), Response::RespOk);
    EXPECT_EQ(rats(mayor, false), 1);
    EXPECT_EQ(offers(mayor, kDrainTrigger).size(), 1) << "undo takes the second batch's trigger back";
}

TEST_F(TokensEnterBatchTest, TheCopyAbilityTriggersOnceEachTurnAndUndoGivesItBack)
{
    Server_Player *caster = players[0];
    Server_Player *mayor = players[1];
    ASSERT_NE(put(mayor, "Test Mayor"), nullptr);
    Server_Card *brood = put(caster, "Test Brood", ZoneNames::STACK);
    ASSERT_NE(brood, nullptr);
    ASSERT_EQ(resolve(caster, brood), Response::RespOk);
    ASSERT_EQ(offers(mayor, kCopyTrigger).size(), 1);
    ASSERT_EQ(undo(caster), Response::RespOk);
    EXPECT_EQ(rats(caster, false), 0);
    EXPECT_TRUE(offers(mayor, kCopyTrigger).isEmpty());

    ASSERT_EQ(createRats(caster, 1), Response::RespOk);
    EXPECT_EQ(offers(mayor, kCopyTrigger).size(), 1) << "the undone trigger didn't use up the turn's one";
    ASSERT_EQ(createRats(caster, 1), Response::RespOk);
    EXPECT_EQ(offers(mayor, kCopyTrigger).size(), 1) << "once each turn";
}

// A card that watches each token (Mode$ ChangesZone) still triggers once for each, not again for the batch.
TEST_F(TokensEnterBatchTest, WatchersOfSingleTokensTriggerOnceForEach)
{
    ASSERT_NE(put(players[0], "Test Champion"), nullptr);
    Server_Card *brood = put(players[0], "Test Brood", ZoneNames::STACK);
    ASSERT_NE(brood, nullptr);
    ASSERT_EQ(resolve(players[0], brood), Response::RespOk);
    // Three equal triggers wait in one offer, which resolves once for each.
    const QList<Server_Card *> gains = offers(players[0], 0);
    ASSERT_EQ(gains.size(), 1);
    EXPECT_EQ(gains.first()->getOfferedQueue().size(), 2) << "two more behind the first";
}

} // namespace
