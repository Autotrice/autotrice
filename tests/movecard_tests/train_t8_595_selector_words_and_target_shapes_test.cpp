/** @file train_t8_595_selector_words_and_target_shapes_test.cpp
 *  @brief A dies trigger whose card selector compares power with X (`Creature.powerGTX`, `X:Count$CardPower`): the
 *         watcher's own power is X when the event is judged. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_trigger_offers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point. Grouped movecard tests share movecard_rng.cpp; a standard test defines it here.
RNG_Abstract *rng = nullptr;

namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test builds standalone).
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

const char *kWatcher =
    "Name:Test Watcher\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl+powerGTX+Other | "
    "TriggerZones$ Battlefield | Execute$ TrigPut | TriggerDescription$ Test\n"
    "SVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"
    "SVar:X:Count$CardPower\n";
// Fires when a creature you control dies while its controller was dealt combat damage by two Pirates this turn.
const char *kAvenger =
    "Name:Test Avenger\nManaCost:1 B\nTypes:Creature Human\nPT:2/2\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
    "Creature.YouCtrl+Other+ControlledBy "
    "Player.wasDealtCombatDamageThisTurnBy Creature.Pirate GE2 | TriggerZones$ Battlefield | Execute$ TrigPut | "
    "TriggerDescription$ Test\n"
    "SVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n";
const char *kBig = "Name:Test Big\nManaCost:3 G\nTypes:Creature Beast\nPT:4/4\n";
const char *kSmall = "Name:Test Small\nManaCost:G\nTypes:Creature Beast\nPT:1/1\n";
const char *kSame = "Name:Test Same\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Watcher", "Test Avenger", "Test Big", "Test Small", "Test Same"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class HostStatXTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[1];
    QuietUserInterface *uis[1] = {};
    Server_Game *game = nullptr;
    Server_Player *players[1] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("watcher", kWatcher);
        server.library.addScript("avenger", kAvenger);
        server.library.addScript("big", kBig);
        server.library.addScript("small", kSmall);
        server.library.addScript("same", kSame);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        users[0].set_name("A");
        users[0].set_user_level(ServerInfo_User::IsRegistered);
        uis[0] = new QuietUserInterface(&server, users[0]);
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
                          .maxPlayers = 1,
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
        players[0] = qobject_cast<Server_Player *>(all.value(0));
        ASSERT_NE(players[0], nullptr);
        Command_DeckSelect cmd;
        cmd.set_deck(makeDeck());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
        players[0]->setReadyStart(true);
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from the battlefield to its owner's graveyard through a game command, so dies triggers are
    /// offered.
    Response::ResponseCode moveToGrave(Server_Card *card)
    {
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->processGameCommand(container.game_command(0), rc, ges);
        ges.sendToGame(game);
        return code;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Answers the pending prompt with option @p option.
    bool answer(int option)
    {
        if (!game->getPendingResolve()) {
            return false;
        }
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(response, rc, ges) == Response::RespOk;
    }

    Response::ResponseCode arrowTo(Server_Card *source, Server_Card *target)
    {
        GameCommand command;
        auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(players[0]->getPlayerId());
        arrow->set_start_zone(ZoneNames::STACK);
        arrow->set_start_card_id(source->getId());
        arrow->set_target_player_id(players[0]->getPlayerId());
        arrow->set_target_zone(ZoneNames::GRAVE);
        arrow->set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    static Server_Card *inZone(Server_Player *player, const char *where, const QString &name)
    {
        for (Server_Card *card : zone(player, where)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static Server_Card *onTable(Server_Player *player, const QString &name)
    {
        return inZone(player, ZoneNames::TABLE, name);
    }

    /// The token cards on the battlefield (tokens are destroyed when they change zone).
    static QList<Server_Card *> tokensOnTable(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getDestroyOnZoneChange()) {
                result.append(card);
            }
        }
        return result;
    }

    /// @p source dealt @p amount damage to player 0; combat or not.
    void damagePlayer(Server_Card *source, const QStringList &types, int amount, bool combat)
    {
        TriggerEvent event;
        event.subject = source;
        event.kind = rules::TriggerSpec::Event::DamageDone;
        event.damageToPlayer = true;
        event.damagedPlayerId = players[0]->getPlayerId();
        event.combatDamage = combat;
        event.eventAmount = amount;
        event.facts.typesKnown = true;
        event.facts.types = types;
        game->noteDamageTally(event);
    }

    /// Whether a creature dying now (Test Avenger watching) offers its trigger.
    bool dyingOffersTrigger()
    {
        Server_Card *avenger = put(players[0], "Test Avenger", ZoneNames::TABLE);
        Server_Card *big = put(players[0], "Test Big", ZoneNames::TABLE);
        EXPECT_NE(avenger, nullptr);
        EXPECT_NE(big, nullptr);
        EXPECT_EQ(moveToGrave(big), Response::RespOk);
        return !offers(players[0]).isEmpty();
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }
};

} // namespace

TEST_F(HostStatXTest, ABiggerCreatureDyingPutsACounterOnTheWatcher)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *big = put(players[0], "Test Big", ZoneNames::TABLE);
    ASSERT_NE(watcher, nullptr);
    ASSERT_NE(big, nullptr);
    ASSERT_EQ(moveToGrave(big), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr) << "no trigger offered";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(watcher->getCounter(watcher->counterIdForType(QStringLiteral("P1P1"))), 1);
}

TEST_F(HostStatXTest, ASmallerOrEqualCreatureDyingIsNotOffered)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *small = put(players[0], "Test Small", ZoneNames::TABLE);
    Server_Card *same = put(players[0], "Test Same", ZoneNames::TABLE);
    ASSERT_NE(watcher, nullptr);
    ASSERT_NE(small, nullptr);
    ASSERT_NE(same, nullptr);
    ASSERT_EQ(moveToGrave(small), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(moveToGrave(same), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(HostStatXTest, TheCounterUndoesAsOneUnit)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *big = put(players[0], "Test Big", ZoneNames::TABLE);
    ASSERT_NE(watcher, nullptr);
    ASSERT_NE(big, nullptr);
    ASSERT_EQ(moveToGrave(big), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(watcher->getCounter(watcher->counterIdForType(QStringLiteral("P1P1"))), 0);
}

TEST_F(HostStatXTest, AWatcherThatGrewIgnoresTheCreatureThatNowTiesIt)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *same = put(players[0], "Test Same", ZoneNames::TABLE);
    ASSERT_NE(watcher, nullptr);
    ASSERT_NE(same, nullptr);
    // Two +1/+1 counters make the watcher 4/4, so a 2/2 dying is no longer bigger.
    watcher->setCounter(watcher->counterIdForType(QStringLiteral("P1P1")), 2);
    ASSERT_EQ(moveToGrave(same), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// `ControlledBy Player.wasDealtCombatDamageThisTurnBy <sel> GE<n>` counts creatures that actually dealt combat damage.
TEST_F(HostStatXTest, DamagedControllerIgnoresNoncombatAndZeroDamage)
{
    startGame();
    Server_Card *a = put(players[0], "Test Small", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Same", ZoneNames::TABLE);
    const QStringList pirate{"Creature", "Pirate"};
    damagePlayer(a, pirate, 2, false);
    damagePlayer(b, pirate, 0, true);
    EXPECT_FALSE(dyingOffersTrigger());
}

TEST_F(HostStatXTest, DamagedControllerCountsOneSourceOnce)
{
    startGame();
    Server_Card *a = put(players[0], "Test Small", ZoneNames::TABLE);
    // The same creature dealing combat damage twice (an extra combat phase) is still one creature.
    damagePlayer(a, {"Creature", "Pirate"}, 1, true);
    damagePlayer(a, {"Creature", "Pirate"}, 1, true);
    EXPECT_FALSE(dyingOffersTrigger());
}

TEST_F(HostStatXTest, DamagedControllerIgnoresNonMatchingDamagers)
{
    startGame();
    Server_Card *a = put(players[0], "Test Small", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Same", ZoneNames::TABLE);
    damagePlayer(a, {"Creature", "Elf"}, 2, true);
    damagePlayer(b, {"Creature", "Elf"}, 2, true);
    EXPECT_FALSE(dyingOffersTrigger());
}

TEST_F(HostStatXTest, DamagedControllerCountsPiratesThatDealtCombatDamage)
{
    startGame();
    Server_Card *a = put(players[0], "Test Small", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Same", ZoneNames::TABLE);
    damagePlayer(a, {"Creature", "Pirate"}, 2, true);
    damagePlayer(b, {"Creature", "Pirate"}, 3, true);
    EXPECT_TRUE(dyingOffersTrigger());
}
