/** @file zone_all_exile_test.cpp
 *  @brief ChangeZoneAll with `Origin$ Exile`: every matching exiled card moves (by selector, remembered by an earlier
 *         link, or exiled with the source), to a battlefield, hand or the bottom of a library, with undo.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"homecoming", "Name:Test Homecoming\nManaCost:3 W\nTypes:Sorcery\n"
                   "A:SP$ ChangeZoneAll | Origin$ Exile | Destination$ Battlefield | ChangeType$ Creature\n"},
    {"flicker", "Name:Test Flicker All\nManaCost:3 U\nTypes:Sorcery\n"
                "A:SP$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature | "
                "RememberChanged$ True | SubAbility$ DBBack\n"
                "SVar:DBBack:DB$ ChangeZoneAll | Origin$ Exile | Destination$ Hand | ChangeType$ Card.IsRemembered\n"},
    {"sink", "Name:Test Sink\nManaCost:3 U\nTypes:Sorcery\n"
             "A:SP$ ChangeZoneAll | Origin$ Exile | Destination$ Library | ChangeType$ Card | LibraryPosition$ -1 | "
             "RandomOrder$ True\n"},
    {"gravesink", "Name:Test Gravesink\nManaCost:3 U\nTypes:Sorcery\n"
                  "A:SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Library | ChangeType$ Card | "
                  "LibraryPosition$ -1 | RandomOrder$ True\n"},
    {"bfsink", "Name:Test Bfsink\nManaCost:3 U\nTypes:Sorcery\n"
               "A:SP$ ChangeZoneAll | Origin$ Battlefield | Destination$ Library | ChangeType$ Creature | "
               "LibraryPosition$ -1 | RandomOrder$ True\n"},
    {"handsink", "Name:Test Handsink\nManaCost:3 U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZoneAll | Origin$ Hand | Destination$ Library | ChangeType$ Card | "
                 "LibraryPosition$ -1 | RandomOrder$ True\n"},
    {"keeper",
     "Name:Test Keeper\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature.OppCtrl\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZoneAll | Origin$ Exile | Destination$ Battlefield | ChangeType$ "
     "Card.ExiledWithSource\n"},
    // Only an amount reads what was exiled (Bishop of Binding).
    {"binder",
     "Name:Test Binder\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature.OppCtrl\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
     "SVar:X:Count$ValidExile Card.ExiledWithSource$CardPower\n"},
    // J4d: the same exile, but the return is a hidden pick that takes control of what it brings back.
    {"thief",
     "Name:Test Thief\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature.OppCtrl\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Hidden$ True | "
     "ChangeType$ Creature.ExiledWithSource | GainControl$ True | Mandatory$ True | ChangeNum$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Homecoming", "Test Flicker All", "Test Sink", "Test Gravesink", "Test Bfsink",
                             "Test Handsink", "Test Keeper", "Test Thief", "Test Rock"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Binder", "main");
    return deck.writeToString_Native().toStdString();
}

class ZoneAllExileTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static void die(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    int count(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone)->getCards().size();
    }
};

} // namespace

TEST_F(ZoneAllExileTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *ok :
         {"DB$ ChangeZoneAll | ChangeType$ Card.ExiledWithSource | Origin$ Exile | Destination$ Battlefield",
          "DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Hand",
          "DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Exile | Destination$ Graveyard",
          "DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Exile | Destination$ Library | LibraryPosition$ -1 | "
          "RandomOrder$ True",
          "DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Library | LibraryPosition$ -1 | "
          "RandomOrder$ True",
          "DB$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Library | "
          "LibraryPosition$ -1 | RandomOrder$ True",
          "DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Exile | Destination$ Library",
          "DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Exile | Destination$ Library | LibraryPosition$ -1",
          "DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Library | LibraryPosition$ -1"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(ok)), QStringList{}) << ok;
    }
    for (const char *manual :
         {"DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Exile | Destination$ Exile",
          "DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Library | LibraryPosition$ 6 | "
          "RandomOrder$ True",
          "DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Library | Shuffle$ True | "
          "LibraryPosition$ -1 | RandomOrder$ True"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual;
    }
}

TEST_F(ZoneAllExileTest, EveryPlayersExiledCreaturesReturnAndUndo)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::EXILE);
    put(players[1], "Test Bear", ZoneNames::EXILE);
    put(players[1], "Test Rock", ZoneNames::EXILE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Homecoming", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::TABLE), 1);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::TABLE), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
    EXPECT_EQ(count(0, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 2);
}

TEST_F(ZoneAllExileTest, CardsAnEarlierLinkExilesAreMovedOnAndNoOthers)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::EXILE); // exiled before: not remembered
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Flicker All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
    EXPECT_EQ(count(1, ZoneNames::HAND), 1);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(count(1, ZoneNames::HAND), 0);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
}

TEST_F(ZoneAllExileTest, ExiledCardsGoToTheBottomOfTheirOwnersLibraryAndUndo)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::EXILE);
    put(players[1], "Test Rock", ZoneNames::EXILE);
    const int before = count(1, ZoneNames::DECK);
    const Server_Card *top = players[1]->getZones().value(ZoneNames::DECK)->getCards().first();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Sink", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    ASSERT_EQ(count(1, ZoneNames::DECK), before + 2);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::DECK)->getCards().first(), top);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 2);
    EXPECT_EQ(count(1, ZoneNames::DECK), before);
}

TEST_F(ZoneAllExileTest, GraveyardCardsGoToTheBottomOfTheirOwnersLibraryAndUndo)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Rock", ZoneNames::GRAVE);
    const int before = count(1, ZoneNames::DECK);
    const Server_Card *top = players[1]->getZones().value(ZoneNames::DECK)->getCards().first();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Gravesink", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::GRAVE), 0);
    ASSERT_EQ(count(1, ZoneNames::DECK), before + 2);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::DECK)->getCards().first(), top);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::GRAVE), 2);
    EXPECT_EQ(count(1, ZoneNames::DECK), before);
}

TEST_F(ZoneAllExileTest, WithNoExiledWithRecordItStaysManual)
{
    startGame();
    Server_Card *keeper = enter(players[0], "Test Keeper");
    Server_Card *entry = offerOn(players[0]);
    ASSERT_NE(entry, nullptr);
    CardToMove drop; // the exile is skipped
    drop.set_card_id(entry->getId());
    GameEventStorage ges;
    players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::STACK), {&drop},
                         players[0]->getZones().value(ZoneNames::GRAVE), 0, 0);
    put(players[1], "Test Bear", ZoneNames::EXILE);
    die(players[0], keeper);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_NE(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
}

TEST_F(ZoneAllExileTest, OnlyTheCardsExiledWithTheSourceReturn)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::EXILE); // exiled by something else
    Server_Card *keeper = enter(players[0], "Test Keeper");
    Server_Card *entry = offerOn(players[0]);
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(resolve(players[0], entry), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 2);
    die(players[0], keeper);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 2);
}

TEST_F(ZoneAllExileTest, AnAmountCountsTheCardsExiledWithTheSource)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::EXILE); // exiled by something else: not counted
    Server_Card *binder = enter(players[0], "Test Binder");
    Server_Card *entry = offerOn(players[0]);
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(resolve(players[0], entry), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 2);
    const Server_Counter *life = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID);
    ASSERT_NE(life, nullptr);
    const int before = life->getCount();
    die(players[0], binder);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(life->getCount(), before + 2);
}

// #4660: the cards exiled with the source are found by the source's serial: a stale address hint on the record (another
// card now sits at that address) neither hides them nor counts a stranger's.
TEST_F(ZoneAllExileTest, AnAmountFindsTheExiledCardsWhenTheRecordsAddressHintIsStale)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *binder = enter(players[0], "Test Binder");
    Server_Card *stranger = enter(players[0], "Test Bear");
    Server_Card *entry = offerOn(players[0]);
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(resolve(players[0], entry), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    for (const EffectStatic &each : game->getEffectStatics()) {
        if (each.exiledWith) {
            const_cast<EffectStatic &>(each).sourceCard = stranger;
        }
    }
    const Server_Counter *life = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID);
    ASSERT_NE(life, nullptr);
    const int before = life->getCount();
    die(players[0], binder);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(life->getCount(), before + 2);
}

TEST_F(ZoneAllExileTest, PickWithGainControlTakesTheCardExiledWithTheSourceFromAnotherPlayersExile)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::EXILE); // exiled by something else: not this source's
    Server_Card *thief = enter(players[0], "Test Thief");
    Server_Card *entry = offerOn(players[0]);
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(resolve(players[0], entry), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 2);
    die(players[0], thief);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::TABLE), 1); // under the caster's control
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::TABLE), 0);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 2);
}

TEST_F(ZoneAllExileTest, BattlefieldPermanentsGoToTheBottomOfTheirOwnersLibraryAndUndo)
{
    startGame();
    Server_Card *bear1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear1, nullptr);
    ASSERT_NE(bear2, nullptr);
    const int before = count(1, ZoneNames::DECK);
    const Server_Card *top = players[1]->getZones().value(ZoneNames::DECK)->getCards().first();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bfsink", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
    ASSERT_EQ(count(1, ZoneNames::DECK), before + 2);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::DECK)->getCards().first(), top);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::DECK)->getCards().last()->getName(), QString("Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 2);
    EXPECT_EQ(count(1, ZoneNames::DECK), before);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::DECK)->getCards().first(), top);
}

TEST_F(ZoneAllExileTest, BattlefieldBottomMoveKeepsTheOrderMovesWereMadeIn)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    const int before = count(1, ZoneNames::DECK);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bfsink", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::DECK), before + 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 3);
    EXPECT_EQ(count(1, ZoneNames::DECK), before);
}

TEST_F(ZoneAllExileTest, BattlefieldBottomMoveOfHostAndAttachmentTogetherRestoresTheAttachmentOnUndo)
{
    startGame();
    Server_Card *host = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *gear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(gear, nullptr);
    gear->setParentCard(host);
    const int hostId = host->getId();
    const int gearId = gear->getId();
    const int before = count(1, ZoneNames::DECK);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bfsink", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::DECK), before + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::DECK), before);
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    Server_Card *hostBack = table->getCard(hostId);
    Server_Card *gearBack = table->getCard(gearId);
    ASSERT_NE(hostBack, nullptr);
    ASSERT_NE(gearBack, nullptr);
    EXPECT_EQ(gearBack->getParentCard(), hostBack);
}

TEST_F(ZoneAllExileTest, HandCardsGoToTheBottomOfTheirOwnersLibraryAndUndo)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Test Rock", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Handsink", ZoneNames::STACK);
    const int handBefore = count(0, ZoneNames::HAND);
    const int before = count(0, ZoneNames::DECK);
    const Server_Card *top = players[0]->getZones().value(ZoneNames::DECK)->getCards().first();
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::HAND), 0);
    ASSERT_EQ(count(0, ZoneNames::DECK), before + handBefore);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first(), top);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(0, ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(0, ZoneNames::DECK), before);
}

TEST_F(ZoneAllExileTest, BattlefieldBottomMoveForSeveralOwnersAndUndo)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bfsink", ZoneNames::STACK);
    const int before[3] = {count(0, ZoneNames::DECK), count(1, ZoneNames::DECK), count(2, ZoneNames::DECK)};
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    const int after[3] = {before[0] + 2, before[1] + 2, before[2] + 1};
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(i, ZoneNames::TABLE), 0) << i;
        EXPECT_EQ(count(i, ZoneNames::DECK), after[i]) << i;
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    const int tables[3] = {2, 2, 1};
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(i, ZoneNames::TABLE), tables[i]) << i;
        EXPECT_EQ(count(i, ZoneNames::DECK), before[i]) << i;
    }
}
