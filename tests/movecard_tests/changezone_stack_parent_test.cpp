/** @file changezone_stack_parent_test.cpp
 *  @brief B4: ChangeZone Origin.Stack, Defined Parent, Origin.Command/Exile: B4: ChangeZone Origin.Stack, Defined
 * Parent, Origin.Command/Exile Uses made-up scripts only.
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
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2\n"},
    {"banish", "Name:Test Banish\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | TargetType$ Spell | ValidTgts$ Card | "
               "TgtZone$ Stack | Origin$ Stack | Destination$ Exile | RememberChanged$ True\n"},
    {"banishcommand", "Name:Test Banish Command\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | TargetType$ Spell | "
                      "ValidTgts$ Card | TgtZone$ Stack | Origin$ Stack | Destination$ Command\n"},
    {"echohand", "Name:Test Echo Hand\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                 "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Hand\n"},
    {"echoexile", "Name:Test Echo Exile\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                  "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Exile\n"},
    {"echoflash", "Name:Test Echo Flash\nManaCost:1\nTypes:Sorcery\nK:Flashback:1 R\n"
                  "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                  "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Hand\n"},
    {"echobottom", "Name:Test Echo Bottom\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                   "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Library | "
                   "LibraryPosition$ -1\n"},
    {"echoshuffle", "Name:Test Echo Shuffle\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                    "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Library | "
                    "Shuffle$ True\n"},
    {"echodeep", "Name:Test Echo Deep\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
                 "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Library | "
                 "LibraryPosition$ 6\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Insight", "Test Banish", "Test Banish Command", "Test Echo Hand", "Test Echo Exile",
                             "Test Echo Flash", "Test Echo Bottom", "Test Echo Shuffle", "Test Echo Deep"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneStackParentTest : public ::testing::Test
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

    /// Moves the first card called @p name in @p from to @p to and returns it there.
    static Server_Card *putFrom(Server_Player *player, const QString &name, const char *from, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, from)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << from;
        return nullptr;
    }

    /// Draws the arrow @p spell -> @p target as @p player (the spell's controller).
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

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> arrows;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                arrows.append(arrow);
            }
        }
        return arrows;
    }
};

static int countNamed(Server_CardZone *z, const QString &name)
{
    int n = 0;
    for (const Server_Card *c : z->getCards()) {
        n += c->getName() == name ? 1 : 0;
    }
    return n;
}

static QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

TEST_F(ChangezoneStackParentTest, SpellReturnsToHandAndUndoPutsItBackOnTheStack)
{
    startGame();
    put(players[0], "Test Echo Hand", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Hand"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::GRAVE), "Test Echo Hand"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2); // the draw and the spell

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Hand"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Hand"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ChangezoneStackParentTest, SpellGoesToExileAndUndoBringsItBack)
{
    startGame();
    put(players[0], "Test Echo Exile", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Exile", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::EXILE), "Test Echo Exile"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::GRAVE), "Test Echo Exile"), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Exile"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::EXILE), "Test Echo Exile"), 0);
}

TEST_F(ChangezoneStackParentTest, SpellGoesToLibraryBottomAndUndoBringsItBack)
{
    startGame();
    put(players[0], "Test Echo Bottom", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Bottom", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> deck = zone(players[0], ZoneNames::DECK)->getCards();
    ASSERT_FALSE(deck.isEmpty());
    EXPECT_EQ(deck.last()->getName(), "Test Echo Bottom");
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Bottom"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::DECK), "Test Echo Bottom"), 0);
}

TEST_F(ChangezoneStackParentTest, SpellShufflesIntoLibraryAndUndoBringsItBack)
{
    startGame();
    put(players[0], "Test Echo Shuffle", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Shuffle", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<Server_Card *> libraryBefore = zone(players[0], ZoneNames::DECK)->getCards();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::DECK), "Test Echo Shuffle"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::GRAVE), "Test Echo Shuffle"), 0);
    // The shuffle keeps the old order, so undo finds the spell wherever the shuffle left it (#2790).
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards(), QList<Server_Card *>{spell});
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards(), libraryBefore);
}

TEST_F(ChangezoneStackParentTest, LibraryPositionDownTheLibraryStaysManual)
{
    startGame();
    put(players[0], "Test Echo Deep", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Deep", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Deep"), 0);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::DECK), "Test Echo Deep"), 0);
    // The refused link is left for the table; the spell is not moved by it.
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Echo Deep"), 0);
}

TEST_F(ChangezoneStackParentTest, CommanderSpellReturnsToHandAndIsOfferedTheCommandZone)
{
    startGame(true);
    put(players[0], "Test Echo Hand", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    players[0]->registerCommander(spell, nullptr, false);
    ASSERT_TRUE(spell->isCommander());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Hand"), 1);
    const auto notices = noticesOf(ges, Event_GameLogNotice::COMMANDER_ZONE_CHANGE);
    ASSERT_EQ(notices.size(), 2) << "the owner is offered the command zone (a private and a public notice)";
    EXPECT_EQ(notices.first().zone_name(), ZoneNames::HAND);
    EXPECT_EQ(notices.last().card_id(), -1) << "hidden zone: only the owner sees the card id";
    // Taking the offer moves it to the command zone.
    Server_Card *inHand = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == "Test Echo Hand") {
            inHand = card;
        }
    }
    ASSERT_NE(inHand, nullptr);
    CardToMove move;
    move.set_card_id(inHand->getId());
    GameEventStorage toCommand;
    ASSERT_EQ(players[0]->moveCard(toCommand, zone(players[0], ZoneNames::HAND), {&move},
                                   zone(players[0], ZoneNames::COMMAND), 0, 0),
              Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::COMMAND), "Test Echo Hand"), 1);
}

TEST_F(ChangezoneStackParentTest, CommanderSpellExiledIsStillOfferedTheCommandZone)
{
    startGame(true);
    put(players[0], "Test Echo Exile", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Exile", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    players[0]->registerCommander(spell, nullptr, false);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::EXILE), "Test Echo Exile"), 1);
    // Exile is public: one notice, with the card id.
    const auto notices = noticesOf(ges, Event_GameLogNotice::COMMANDER_ZONE_CHANGE);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().zone_name(), ZoneNames::EXILE);
}

TEST_F(ChangezoneStackParentTest, CommanderSpellMovedToTheCommandZoneAndUndone)
{
    startGame(true);
    Server_Card *commander = put(players[0], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(commander, nullptr);
    players[0]->registerCommander(commander, nullptr, false);
    Server_Card *spell = put(players[1], "Test Banish Command", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[1], spell, commander), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::COMMAND), "Test Insight"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Insight"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[1], undo), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::COMMAND), "Test Insight"), 0);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::STACK), "Test Insight"), 1);
}

TEST_F(ChangezoneStackParentTest, FlashbackSpellCastFromGraveyardIsExiledInstead)
{
    startGame();
    put(players[0], "Test Echo Flash", ZoneNames::GRAVE);
    Server_Card *spell = putFrom(players[0], "Test Echo Flash", ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(spell->getCastFromZone(), QString(ZoneNames::GRAVE));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::EXILE), "Test Echo Flash"), 1)
        << "a flashback spell is exiled instead of returned to its owner's hand";
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Flash"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    EXPECT_EQ(stack.first()->getCastFromZone(), QString(ZoneNames::GRAVE)) << "LKI: it was cast from the graveyard";
}

TEST_F(ChangezoneStackParentTest, GraveyardCastWithoutFlashbackIsNotExiled)
{
    // Escape (and any other graveyard cast that is not Flashback) moves on as the script says.
    startGame();
    put(players[0], "Test Echo Hand", ZoneNames::GRAVE);
    Server_Card *spell = putFrom(players[0], "Test Echo Hand", ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(spell->getCastFromZone(), QString(ZoneNames::GRAVE));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Hand"), 1);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::EXILE), "Test Echo Hand"), 0);
}

TEST_F(ChangezoneStackParentTest, FaceDownSpellMovesWithoutRevealingItsFace)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    victim->setFaceDown(true);
    Server_Card *spell = put(players[0], "Test Banish", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> exiled = zone(players[1], ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 1);
    EXPECT_TRUE(exiled.first()->getFaceDown()) << "it moves without revealing its face";
}

TEST_F(ChangezoneStackParentTest, UndoRestoresTheMovedSpellsArrows)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *spell = put(players[0], "Test Banish", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(victim, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[1], victim, bear), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[1], victim).size(), 1);
    ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countNamed(zone(players[1], ZoneNames::EXILE), "Test Insight"), 1);
    EXPECT_TRUE(arrowsFrom(players[1], victim).isEmpty()) << "the move deletes them";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    Server_Card *back = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::STACK)->getCards()) {
        if (card->getName() == "Test Insight") {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[1], back);
    ASSERT_EQ(arrows.size(), 1) << "undo draws the spell's arrow again";
    EXPECT_EQ(arrows.first()->getTargetItem(), bear);
}

TEST_F(ChangezoneStackParentTest, AutomationOffLeavesTheSpellToTheTable)
{
    startGame(false, false);
    put(players[0], "Test Echo Hand", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Echo Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(countNamed(zone(players[0], ZoneNames::HAND), "Test Echo Hand"), 0);
}

} // namespace
