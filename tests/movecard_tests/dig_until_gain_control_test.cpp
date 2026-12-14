/** @file dig_until_gain_control_test.cpp
 *  @brief DigUntil with `GainControl$ True`: the found card enters under the caster's control whoever's library it came
 *         from, the rest stays with the library's player, and undo rebuilds that library. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"takefield",
     "Name:Test Take Field\nManaCost:U\nTypes:Sorcery\nA:SP$ DigUntil | ValidTgts$ Opponent | IsCurse$ True | "
     "Valid$ Land | FoundDestination$ Battlefield | RevealedDestination$ Graveyard | GainControl$ True\n"},
    {"taketapped",
     "Name:Test Take Tapped\nManaCost:B\nTypes:Sorcery\nA:SP$ DigUntil | ValidTgts$ Opponent | IsCurse$ True | Valid$ "
     "Land | FoundDestination$ Battlefield | GainControl$ True | Tapped$ True | RevealedDestination$ Graveyard\n"},
    {"taketwo",
     "Name:Test Take Two\nManaCost:B\nTypes:Sorcery\nA:SP$ DigUntil | ValidTgts$ Opponent | Amount$ 2 | Valid$ "
     "Land | FoundDestination$ Battlefield | RevealedDestination$ Graveyard | GainControl$ True\n"},
    {"takedrain",
     "Name:Test Take Drain\nManaCost:B\nTypes:Sorcery\nA:SP$ DigUntil | ValidTgts$ Opponent | Valid$ Artifact | "
     "FoundDestination$ Battlefield | GainControl$ True | RevealedDestination$ Library | RevealedLibraryPosition$ -1 | "
     "RememberFound$ True | RevealRandomOrder$ True | SubAbility$ DBLose\n"
     "SVar:DBLose:DB$ LoseLife | LifeAmount$ X | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$CardManaCost\n"},
    {"takeown", "Name:Test Take Own\nManaCost:G\nTypes:Sorcery\nA:SP$ DigUntil | Valid$ Land | FoundDestination$ "
                "Battlefield | RevealedDestination$ Library | RevealedLibraryPosition$ -1 | RevealRandomOrder$ True | "
                "GainControl$ True\n"},
    {"bounce", "Name:Test Bounce\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ "
               "Battlefield | Destination$ Hand\n"},
    {"kismet",
     "Name:Test Kismet\nManaCost:3 W\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Artifact.OppCtrl,Creature.OppCtrl,Land.OppCtrl | "
     "Destination$ Battlefield | ReplaceWith$ ETBTapped | ReplacementResult$ Updated | Description$ x\n"
     "SVar:ETBTapped:DB$ Tap | Defined$ ReplacedCard | ETB$ True\n"},
    {"relic", "Name:Test Relic\nManaCost:3\nTypes:Artifact\n"},
    {"herald",
     "Name:Test Herald\nManaCost:2\nTypes:Artifact Creature Scout\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigGain | "
     "TriggerDescription$ x\nSVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Take Field", "Test Take Tapped", "Test Take Two", "Test Take Drain", "Test Take Own",
                             "Test Bounce", "Test Kismet", "Test Relic", "Test Herald"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DigUntilGainControlTest : public ::testing::Test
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
    }

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = stack->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                for (Server_Card *moved : stack->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *putTable(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = table->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                for (Server_Card *moved : table->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void
    pointArrow(Server_Player *caster, Server_Card *spell, Server_Player *targetPlayer, Server_Card *targetCard)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(targetCard->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    /// Makes the first Test Forest of the library sit at @p index: forests above it go to the bottom, a forest below
    /// it is moved up. The cards above it are never lands.
    static void forestAt(Server_Player *player, int index)
    {
        cardAt(player, index, QStringLiteral("Test Forest"));
    }

    static void cardAt(Server_Player *player, int index, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int tries = 0; tries < 20; ++tries) {
            int first = -1;
            const QList<Server_Card *> cards = deck->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    first = i;
                    break;
                }
            }
            ASSERT_GE(first, 0);
            if (first == index) {
                return;
            }
            CardToMove move;
            move.set_card_id(first);
            GameEventStorage ges;
            const int target = first > index ? index : int(cards.size()) - 1;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, target, 0), Response::RespOk);
            if (first > index) {
                return;
            }
        }
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Casts @p name from players[0] at players[1], whose library has @p wanted at @p index; returns that library.
    QList<int> castAtOpponent(const char *name, int index, const QString &wanted = QStringLiteral("Test Forest"))
    {
        spell = cast(players[0], name);
        pointArrow(players[0], spell, players[1], nullptr);
        cardAt(players[1], index, wanted);
        return library(players[1]);
    }

    /// The library's names, top first: a card that changed hands and came back has a new id.
    static QStringList names(Server_Player *player)
    {
        QStringList result;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            result.append(card->getName());
        }
        return result;
    }

    static QList<Server_Card *> cards(Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards();
    }

    Server_Card *spell = nullptr;
};

} // namespace

TEST_F(DigUntilGainControlTest, OpponentsCardEntersUnderTheCasterAndUndoRestoresTheirLibrary)
{
    startGame();
    const QList<int> before = castAtOpponent("Test Take Field", 2);
    const QList<Server_Card *> cardsBefore = cards(players[1], ZoneNames::DECK);
    const QList<int> casterLibrary = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE).size(), 1);
    EXPECT_EQ(cards(players[0], ZoneNames::TABLE).first(), cardsBefore[2]);
    EXPECT_FALSE(cardsBefore[2]->getTapped());
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).isEmpty());
    EXPECT_EQ(cards(players[1], ZoneNames::GRAVE).size(), 2); // the rest stays with the library's player
    EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCard(before[0]), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCard(before[1]), nullptr);
    EXPECT_EQ(library(players[1]), before.mid(3));
    EXPECT_EQ(library(players[0]), casterLibrary);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(cards(players[1], ZoneNames::DECK), cardsBefore); // the same cards in the same order
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).isEmpty());
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).isEmpty());
    EXPECT_TRUE(cards(players[1], ZoneNames::GRAVE).isEmpty());
    EXPECT_EQ(library(players[0]), casterLibrary);
}

// Card ids are per player: the caster already has a permanent whose id is the found card's id in the other library.
TEST_F(DigUntilGainControlTest, AnIdTheCasterAlreadyUsesIsNotMixedUp)
{
    startGame();
    const QList<int> before = castAtOpponent("Test Take Tapped", 2);
    const QList<Server_Card *> cardsBefore = cards(players[1], ZoneNames::DECK);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    const int at = int(library(players[0]).indexOf(before[2]));
    ASSERT_GE(at, 0);
    Server_Card *mine = deck->getCards().at(at);
    CardToMove move;
    move.set_card_id(at);
    GameEventStorage put;
    ASSERT_EQ(players[0]->moveCard(put, deck, {&move}, zone(players[0], ZoneNames::TABLE), 0, 0), Response::RespOk);
    ASSERT_EQ(mine->getId(), before[2]);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Server_Card *found = cardsBefore[2];
    ASSERT_EQ(cards(players[0], ZoneNames::TABLE).size(), 2);
    EXPECT_NE(found->getId(), mine->getId());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(found->getId()), found);
    EXPECT_TRUE(found->getTapped());
    EXPECT_FALSE(mine->getTapped());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{mine});
    EXPECT_EQ(cards(players[1], ZoneNames::DECK), cardsBefore);
    EXPECT_FALSE(found->getTapped());
}

TEST_F(DigUntilGainControlTest, TwoFoundCardsBothChangeHandsAndGoBackInOrder)
{
    startGame();
    castAtOpponent("Test Take Two", 1);
    const QList<Server_Card *> cardsBefore = cards(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(cards(players[0], ZoneNames::TABLE).size(), 2);
    EXPECT_TRUE(cards(players[1], ZoneNames::TABLE).isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(cards(players[1], ZoneNames::DECK), cardsBefore);
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).isEmpty());
}

TEST_F(DigUntilGainControlTest, TheRememberedCardIsReadAfterItChangedHands)
{
    startGame();
    const QList<int> before = castAtOpponent("Test Take Drain", 2, "Test Relic");
    const QList<Server_Card *> cardsBefore = cards(players[1], ZoneNames::DECK);
    const int life = players[0]->getCounters().value(0)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(cards(players[0], ZoneNames::TABLE), QList<Server_Card *>{cardsBefore[2]});
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life - 3);
    EXPECT_EQ(library(players[1]).size(), before.size() - 1); // the rest went to the bottom of their own library
    EXPECT_EQ(library(players[1]).mid(0, before.size() - 3), before.mid(3));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(cards(players[1], ZoneNames::DECK), cardsBefore);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
}

TEST_F(DigUntilGainControlTest, EnterReplacementsSeeTheCasterAsController)
{
    startGame();
    // The library's player has "permanents your opponents control enter tapped": the caster is their opponent.
    putTable(players[1], "Test Kismet");
    game->clearTriggerEvents(); // the command ends: the dig is not simultaneous with it
    castAtOpponent("Test Take Field", 1);
    Server_Card *found = cards(players[1], ZoneNames::DECK).at(1);
    game->clearTriggerEvents(); // the moves that set the game up
    GameCommand command;        // the whole command: enters replacements apply when the resolve is done
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(found));
    EXPECT_TRUE(found->getTapped());
}

TEST_F(DigUntilGainControlTest, TheCastersOwnReplacementLeavesTheCardUntapped)
{
    startGame();
    putTable(players[0], "Test Kismet");
    game->clearTriggerEvents(); // the command ends: the dig is not simultaneous with it
    castAtOpponent("Test Take Field", 1);
    Server_Card *found = cards(players[1], ZoneNames::DECK).at(1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(found));
    EXPECT_FALSE(found->getTapped());
}

TEST_F(DigUntilGainControlTest, TheCasterIsOfferedItsEntersTriggerAndUndoTakesTheOfferBack)
{
    startGame();
    castAtOpponent("Test Take Drain", 1, "Test Herald");
    const QList<Server_Card *> cardsBefore = cards(players[1], ZoneNames::DECK);
    game->clearTriggerEvents(); // the moves that set the game up
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(cardsBefore[1]));
    int offered = 0;
    for (const Server_Card *card : cards(players[0], ZoneNames::STACK)) {
        offered += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offered, 1);
    EXPECT_TRUE(cards(players[1], ZoneNames::STACK).isEmpty());

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->processGameCommand(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(cards(players[1], ZoneNames::DECK), cardsBefore);
    EXPECT_EQ(cards(players[0], ZoneNames::STACK), QList<Server_Card *>{spell}); // and nothing new is offered
    EXPECT_TRUE(cards(players[1], ZoneNames::STACK).isEmpty());
}

TEST_F(DigUntilGainControlTest, TheCardStaysItsOwnersWhenItLeavesPlay)
{
    startGame();
    castAtOpponent("Test Take Drain", 1, "Test Relic"); // the relic is the only one each deck has
    Server_Card *found = cards(players[1], ZoneNames::DECK).at(1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_TRUE(cards(players[0], ZoneNames::TABLE).contains(found));
    Server_Card *bounce = cast(players[0], "Test Bounce");
    pointArrow(players[0], bounce, players[0], found);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], bounce, second), Response::RespOk);
    EXPECT_TRUE(cards(players[1], ZoneNames::HAND).contains(found));
    EXPECT_FALSE(cards(players[0], ZoneNames::HAND).contains(found));
}

TEST_F(DigUntilGainControlTest, UndoIsRefusedOnceTheCardHasLeftTheCastersBattlefield)
{
    startGame();
    castAtOpponent("Test Take Field", 1);
    Server_Card *found = cards(players[1], ZoneNames::DECK).at(1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QStringList after = names(players[1]);
    CardToMove move;
    move.set_card_id(found->getId());
    GameEventStorage manual;
    ASSERT_EQ(players[0]->moveCard(manual, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[2], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    EXPECT_NE(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1]), after);
    EXPECT_TRUE(cards(players[2], ZoneNames::TABLE).contains(found));
}

TEST_F(DigUntilGainControlTest, OwnLibraryFormKeepsTheCardWithTheCaster)
{
    startGame();
    spell = cast(players[0], "Test Take Own");
    cardAt(players[0], 2, "Test Forest");
    const QList<int> before = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(before[2]), nullptr); // the same player, the same id
    EXPECT_EQ(library(players[0]).size(), before.size() - 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(library(players[0]), before);
    EXPECT_TRUE(cards(players[0], ZoneNames::TABLE).isEmpty());
}
