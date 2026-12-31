/** @file train_t8_612_zone_change_counter_life_untap_and_phase_test.cpp
 *  @brief Stun-counter protection (Event$ RemoveCounter) at the untap step, and an Effect-held "goes to the bottom
 *  of its library instead" spell redirect. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_replacement_gates.h"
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
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Creature Construct\nPT:1/1\n"
               "R:Event$ RemoveCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.OppCtrl | "
               "ValidCounterType$ STUN | Layer$ CantHappen | Description$ Stun counters can't be removed.\n"},
    {"gain", "Name:Test Gain\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"sink", "Name:Test Sink\nManaCost:U\nTypes:Instant\n"
             "A:SP$ Effect | ValidTgts$ Card | TgtZone$ Stack | ReplacementEffects$ StaticReplace | "
             "RememberObjects$ Targeted\n"
             "SVar:StaticReplace:Event$ Moved | ValidLKI$ Card.IsRemembered | Origin$ Stack | "
             "Destination$ Graveyard | ReplaceWith$ MoveLibrary\n"
             "SVar:MoveLibrary:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Library | "
             "LibraryPosition$ -1 | SubAbility$ ExileSelf\n"
             "SVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"sinktop", "Name:Test Sinktop\nManaCost:U\nTypes:Instant\n"
                "A:SP$ Effect | ValidTgts$ Card | TgtZone$ Stack | ReplacementEffects$ StaticReplace | "
                "RememberObjects$ Targeted\n"
                "SVar:StaticReplace:Event$ Moved | ValidLKI$ Card.IsRemembered | Origin$ Stack | "
                "Destination$ Graveyard | ReplaceWith$ MoveLibrary\n"
                "SVar:MoveLibrary:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Library | "
                "LibraryPosition$ 0 | SubAbility$ ExileSelf\n"
                "SVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"sinktwo", "Name:Test Sinktwo\nManaCost:U\nTypes:Instant\n"
                "A:SP$ Effect | ValidTgts$ Card | TgtZone$ Stack | ReplacementEffects$ StaticReplace | "
                "RememberObjects$ Targeted\n"
                "SVar:StaticReplace:Event$ Moved | ValidLKI$ Card.IsRemembered | Origin$ Stack | "
                "Destination$ Graveyard | ReplaceWith$ MoveLibrary\n"
                "SVar:MoveLibrary:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Library | "
                "LibraryPosition$ -1 | SubAbility$ ExileSelf\n"
                "SVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Warden", "Test Gain", "Test Gain", "Test Sink", "Test Sinktop", "Test Sinktwo"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_612StunTest : public ::testing::Test
{
public:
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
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

int stunOn(const Server_Card *card)
{
    return card->getCounter(Server_Card::canonicalCounterId(QStringLiteral("stun")));
}

void stunTapped(Server_Card *card)
{
    card->setTapped(true);
    (void)card->setCounterByType(QStringLiteral("stun"), 1);
}

TEST_F(T8_612StunTest, UntapStepSpendsAStunCounterWithoutAWarden)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    stunTapped(bear);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_EQ(stunOn(bear), 0);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(T8_612StunTest, AnOpponentsWardenKeepsTheStunCounter)
{
    startGame();
    put(players[0], "Test Warden");
    Server_Card *bear = put(players[1], "Test Bear");
    stunTapped(bear);
    game->markCommandStart();
    game->setActivePlayer(1);
    EXPECT_EQ(stunOn(bear), 1);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(T8_612StunTest, TheWardensOwnControllerStillSpendsStunCounters)
{
    startGame();
    put(players[0], "Test Warden");
    Server_Card *bear = put(players[0], "Test Bear");
    stunTapped(bear);
    game->markCommandStart();
    game->setActivePlayer(0);
    EXPECT_EQ(stunOn(bear), 0);
}

QString removalRefusal(Server_Game *game, const rules::CardScriptLibrary &library, const char *link)
{
    QList<Server_Player *> live;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        if (auto *p = qobject_cast<Server_Player *>(each)) {
            live.append(p);
        }
    }
    return effectsupport::stunRemovalRefusal(game, library, live,
                                             rules::ScriptAbility::parse(QString::fromLatin1(link)));
}

TEST_F(T8_612StunTest, AutomatedCounterRemovalRefusesWhileAWardenIsOnTheBattlefield)
{
    startGame();
    EXPECT_TRUE(
        removalRefusal(game, server.library, "DB$ RemoveCounter | Defined$ Targeted | CounterType$ STUN").isEmpty());
    put(players[0], "Test Warden");
    for (const char *link : {"DB$ RemoveCounter | Defined$ Targeted | CounterType$ STUN | CounterNum$ 1",
                             "DB$ RemoveCounterAll | ValidCards$ Creature | CounterType$ STUN",
                             "DB$ RemoveCounterAll | ValidCards$ Creature | AllCounterTypes$ True",
                             "DB$ MoveCounter | Source$ Targeted | Defined$ Self | CounterType$ STUN",
                             "DB$ AddOrRemoveCounter | Defined$ Targeted | CounterType$ Any"}) {
        EXPECT_FALSE(removalRefusal(game, server.library, link).isEmpty()) << link;
    }
    // A counter kind that is certainly not stun is untouched.
    EXPECT_TRUE(
        removalRefusal(game, server.library, "DB$ RemoveCounter | Defined$ Targeted | CounterType$ P1P1").isEmpty());
}

} // namespace

namespace
{
QList<int> deckIds(Server_Player *p)
{
    QList<int> ids;
    for (const Server_Card *c : p->getZones().value(ZoneNames::DECK)->getCards()) {
        ids.append(c->getId());
    }
    return ids;
}
} // namespace

class T8_612SinkUndoTest : public T8_612StunTest
{
public:
    void sinkAndUndo(const char *sinkName, bool top)
    {
        startGame();
        Server_Card *gain = put(players[1], "Test Gain", ZoneNames::STACK);
        Server_Card *sink = put(players[0], sinkName, ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], sink, gain), Response::RespOk);
        GameEventStorage sinkResolve;
        ASSERT_EQ(resolve(players[0], sink, sinkResolve), Response::RespOk) << noticeText(sinkResolve).toStdString();

        const int life = players[1]->getLifeTotal();
        const QList<int> before = deckIds(players[1]);
        const int graveSize = static_cast<int>(zone(players[1], ZoneNames::GRAVE)->getCards().size());
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[1], gain, ges), Response::RespOk) << noticeText(ges).toStdString();
        EXPECT_EQ(players[1]->getLifeTotal(), life + 3);
        EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 0);
        EXPECT_EQ(static_cast<int>(zone(players[1], ZoneNames::GRAVE)->getCards().size()), graveSize);
        const QList<Server_Card *> deck = zone(players[1], ZoneNames::DECK)->getCards();
        ASSERT_EQ(deck.size(), before.size() + 1);
        EXPECT_EQ((top ? deck.first() : deck.last())->getName(), "Test Gain");

        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[1], undo), Response::RespOk);
        EXPECT_EQ(players[1]->getLifeTotal(), life);
        EXPECT_EQ(deckIds(players[1]), before);
        ASSERT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
        EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().first()->getName(), "Test Gain");
        EXPECT_EQ(static_cast<int>(zone(players[1], ZoneNames::GRAVE)->getCards().size()), graveSize);
    }
};

TEST_F(T8_612SinkUndoTest, ASinkedSpellGoesToTheBottomOfItsOwnersLibraryAndUndoRestoresTheOrder)
{
    sinkAndUndo("Test Sink", false);
}

TEST_F(T8_612SinkUndoTest, ASinkedSpellGoesToTheTopOfItsOwnersLibraryAndUndoRestoresTheOrder)
{
    sinkAndUndo("Test Sinktop", true);
}

TEST_F(T8_612StunTest, AnEffectRememberingTwoSpellsSinksNoneOfThem)
{
    startGame();
    Server_Card *gain = put(players[1], "Test Gain", ZoneNames::STACK);
    Server_Card *gain2 = put(players[1], "Test Gain", ZoneNames::STACK);
    Server_Card *sink = put(players[0], "Test Sinktwo", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], sink, gain), Response::RespOk);
    ASSERT_EQ(arrow(players[0], sink, gain2), Response::RespOk);
    GameEventStorage sinkResolve;
    (void)resolve(players[0], sink, sinkResolve);
    const QList<int> before = deckIds(players[1]);
    GameEventStorage ges;
    (void)resolve(players[1], gain, ges);
    EXPECT_EQ(deckIds(players[1]), before);
}
