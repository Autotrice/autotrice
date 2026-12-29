/** @file taken_card_enters_test.cpp
 *  @brief A card an effect takes from another player's zone and puts onto the caster's battlefield (`GainControl$
 * True`) enters like any other: its enters trigger is offered to the caster once and its enters replacements apply.
 *         Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"reanimate", "Name:Test Reanimate\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
                  "Battlefield | GainControl$ True | ValidTgts$ Creature\n"},
    {"secret", "Name:Test Secret\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
               "Battlefield | GainControl$ True | FaceDown$ True | ValidTgts$ Creature\n"},
    {"detour",
     "Name:Test Detour\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
     "ValidTgts$ Creature | RememberChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
     "GainControl$ True | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"rise",
     "Name:Test Rise\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | "
     "Destination$ Battlefield | GainControl$ True\n"},
    {"risexile",
     "Name:Test Rise Exile\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ "
     "Exile | Destination$ Battlefield | GainControl$ True\n"},
    {"herald",
     "Name:Test Herald\nManaCost:2\nTypes:Creature Scout\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigGain | "
     "TriggerDescription$ x\nSVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"grower", "Name:Test Grower\nManaCost:G\nTypes:Creature Plant\nPT:0/0\nK:etbCounter:P1P1:2\n"},
    {"sleeper", "Name:Test Sleeper\nManaCost:G\nTypes:Creature Beast\nPT:3/3\n"
                "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                "ReplacementResult$ Updated | Description$ x\n"
                "SVar:ETBTapped:DB$ Tap | Defined$ ReplacedCard | ETB$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Reanimate", "Test Secret", "Test Detour", "Test Rise", "Test Rise Exile",
                             "Test Herald", "Test Grower", "Test Sleeper"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TakenCardEntersTest : public ::testing::Test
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
            server.library.addScript(script[0], script[1]);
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

    static QList<Server_Card *> cards(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards();
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> library = deck->getCards();
        for (int i = 0; i < library.size(); ++i) {
            if (library[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, player->getZones().value(zone), 0, 0), Response::RespOk);
                return library[i];
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Resolves players[0]'s @p spellName (at @p target in its graveyard, if set) as a client's command.
    void resolveAt(const char *spellName, const Server_Card *target)
    {
        spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        if (target) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[0]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(ZoneNames::GRAVE);
            arrow.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        game->clearTriggerEvents(); // the moves that set the game up
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        movers.clear();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_MoveCard::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) &&
                event.GetExtension(Event_MoveCard::ext).target_zone() == ZoneNames::TABLE) {
                movers.append(event.player_id());
            }
        }
    }

    void undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static int offers(Server_Player *player)
    {
        int found = 0;
        for (const Server_Card *card : cards(player, ZoneNames::STACK)) {
            // G1a: identical offers from one event share a token; count the triggers it stands for.
            found += card->isOfferedTrigger() ? card->getOfferCount() : 0;
        }
        return found;
    }

    void expectNoOffers()
    {
        for (Server_Player *player : players) {
            EXPECT_EQ(offers(player), 0) << player->getPlayerName().toStdString();
        }
    }

    static int plusCounters(Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("P1P1")), 0);
    }

    Server_Card *spell = nullptr;
    QList<int> movers; ///< the player each public move onto a battlefield was sent as (who the client's log names)
};

} // namespace

TEST_F(TakenCardEntersTest, ReanimatedOpponentsCreatureOffersItsTriggerToTheCasterAndUndoTakesItBack)
{
    startGame();
    Server_Card *herald = put(players[1], "Test Herald", ZoneNames::GRAVE);
    resolveAt("Test Reanimate", herald);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{herald});
    EXPECT_TRUE(herald->getAnnotation().contains("Owner: B"));
    EXPECT_EQ(offers(players[0]), 1);
    EXPECT_EQ(offers(players[1]), 0);
    EXPECT_EQ(movers, QList<int>{players[0]->getPlayerId()}); // "A puts it into play from B's graveyard"

    undo();
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), QList<Server_Card *>{herald});
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).isEmpty());
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).isEmpty());
    expectNoOffers();
}

TEST_F(TakenCardEntersTest, ReanimatedOpponentsCreatureEntersWithItsCounters)
{
    startGame();
    Server_Card *grower = put(players[1], "Test Grower", ZoneNames::GRAVE);
    resolveAt("Test Reanimate", grower);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{grower});
    EXPECT_EQ(plusCounters(grower), 2);
    undo();
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), QList<Server_Card *>{grower});
    EXPECT_EQ(plusCounters(grower), 0);
}

TEST_F(TakenCardEntersTest, ReanimatedOpponentsCreatureEntersTapped)
{
    startGame();
    Server_Card *sleeper = put(players[1], "Test Sleeper", ZoneNames::GRAVE);
    resolveAt("Test Reanimate", sleeper);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{sleeper});
    EXPECT_TRUE(sleeper->getTapped());
}

TEST_F(TakenCardEntersTest, OwnGraveyardStillOffersOnceAndUndoes)
{
    startGame();
    Server_Card *herald = put(players[0], "Test Herald", ZoneNames::GRAVE);
    resolveAt("Test Reanimate", herald);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{herald});
    EXPECT_FALSE(herald->getAnnotation().contains("Owner:"));
    EXPECT_EQ(offers(players[0]), 1);
    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(herald));
    expectNoOffers();
}

TEST_F(TakenCardEntersTest, ExiledThenReturnedUnderTheCasterOffersOnce)
{
    startGame();
    Server_Card *herald = put(players[1], "Test Herald", ZoneNames::GRAVE);
    resolveAt("Test Detour", herald);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{herald});
    EXPECT_EQ(offers(players[0]), 1);
    EXPECT_EQ(offers(players[1]), 0);
    undo();
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE), QList<Server_Card *>{herald});
    EXPECT_TRUE(cards(players[1], ZoneNames::EXILE).isEmpty());
    expectNoOffers();
}

TEST_F(TakenCardEntersTest, MassReanimationOffersEachTriggerOnceAndAppliesReplacements)
{
    startGame();
    Server_Card *own = put(players[0], "Test Herald", ZoneNames::GRAVE);
    Server_Card *theirs = put(players[1], "Test Herald", ZoneNames::GRAVE);
    Server_Card *grower = put(players[1], "Test Grower", ZoneNames::GRAVE);
    Server_Card *sleeper = put(players[2], "Test Sleeper", ZoneNames::GRAVE);
    resolveAt("Test Rise", nullptr);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE).size(), 4);
    EXPECT_EQ(offers(players[0]), 2); // its own herald and the taken one
    EXPECT_EQ(offers(players[1]), 0);
    EXPECT_EQ(plusCounters(grower), 2);
    EXPECT_TRUE(sleeper->getTapped());

    undo();
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).isEmpty());
    EXPECT_TRUE(cards(players[0], ZoneNames::GRAVE).contains(own));
    EXPECT_TRUE(cards(players[1], ZoneNames::GRAVE).contains(theirs));
    EXPECT_TRUE(cards(players[1], ZoneNames::GRAVE).contains(grower));
    EXPECT_TRUE(cards(players[2], ZoneNames::GRAVE).contains(sleeper));
    expectNoOffers();
}

TEST_F(TakenCardEntersTest, MassReturnFromExileOffersTheTakenCardsTrigger)
{
    startGame();
    Server_Card *herald = put(players[1], "Test Herald", ZoneNames::EXILE);
    resolveAt("Test Rise Exile", nullptr);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{herald});
    EXPECT_EQ(offers(players[0]), 1);
    undo();
    EXPECT_EQ(cards(players[1], ZoneNames::EXILE), QList<Server_Card *>{herald});
    expectNoOffers();
}

TEST_F(TakenCardEntersTest, ATakenCardEnteringFaceDownOffersNothing)
{
    startGame();
    Server_Card *herald = put(players[1], "Test Herald", ZoneNames::GRAVE);
    resolveAt("Test Secret", herald);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{herald});
    EXPECT_TRUE(herald->getFaceDown());
    expectNoOffers();
}
