/** @file replacement_untap_remembered_test.cpp
 *  @brief C4: replacement:Untap and replacement:remembered: C4: replacement:Untap and replacement:remembered
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_untap_face_up.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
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
    // `Player.Activator`: "doesn't untap during your next untap step".
    {"brace",
     "Name:Test Brace\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ Tap | ValidTgts$ Creature | SubAbility$ DBHold\n"
     "SVar:DBHold:DB$ Effect | ReplacementEffects$ Stay | RememberObjects$ Targeted | ExileOnMoved$ Battlefield"
     " | Duration$ UntilTheEndOfYourNextUntap\n"
     "SVar:Stay:Event$ Untap | ValidCard$ Card.IsRemembered | ValidStepTurnToController$ Player.Activator"
     " | Layer$ CantHappen\n"},
    // `You`: "doesn't untap during its controller's untap step".
    {"freeze",
     "Name:Test Freeze\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ Tap | ValidTgts$ Creature | SubAbility$ DBHold\n"
     "SVar:DBHold:DB$ Effect | ReplacementEffects$ Stay | RememberObjects$ Targeted | ExileOnMoved$ Battlefield"
     " | Duration$ Permanent\n"
     "SVar:Stay:Event$ Untap | ValidCard$ Creature.IsRemembered | ValidStepTurnToController$ You"
     " | Layer$ CantHappen\n"},
    // R1: no RememberObjects; a selector of the owner's creatures, held through the owner's next untap step.
    {"bontu", "Name:Test Bontu\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Effect | ReplacementEffects$ Stay | Duration$ UntilTheEndOfYourNextUntap\n"
              "SVar:Stay:Event$ Untap | ValidCard$ Creature.YouCtrl | ValidStepTurnToController$ Player.Activator"
              " | Layer$ CantHappen\n"},
    // t8-408: no step named, so the remembered creature can't be untapped by anything (Spider-Woman).
    {"web", "Name:Test Web\nManaCost:1 U\nTypes:Sorcery\n"
            "A:SP$ Tap | ValidTgts$ Creature | SubAbility$ DBHold\n"
            "SVar:DBHold:DB$ Effect | ReplacementEffects$ Stay | RememberObjects$ Targeted | ForgetOnMoved$ Battlefield"
            " | Duration$ Permanent\n"
            "SVar:Stay:Event$ Untap | ValidCard$ Card.IsRemembered | Layer$ CantHappen\n"},
    // S5c: the step of a remembered player (Blinding Beam): "creatures don't untap during target player's next
    // untap step".
    {"odd", "Name:Test Odd\nManaCost:1 U\nTypes:Sorcery\n"
            "A:SP$ Effect | ValidTgts$ Player | ReplacementEffects$ Stay | RememberObjects$ Targeted"
            " | Duration$ Permanent\n"
            "SVar:Stay:Event$ Untap | ValidCard$ Creature | ValidStepTurnToController$ Player.IsRemembered"
            " | Layer$ CantHappen\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 7 == 0   ? "Test Bontu"
                     : i == 5     ? "Test Web"
                     : i % 4 == 1 ? "Test Brace"
                     : i % 4 == 2 ? "Test Freeze"
                     : i % 4 == 3 ? "Test Odd"
                                  : "Test Bear",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplacementUntapRememberedTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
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

    /// Casts @p spell (on the stack) at @p target and resolves it.
    Response::ResponseCode
    cast(Server_Player *caster, const QString &spellName, Server_Card *target, QString *notice = nullptr)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        GameEventStorage ges;
        const Response::ResponseCode code = resolve(caster, spell, ges);
        if (notice) {
            *notice = noticeText(ges);
        }
        return code;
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

TEST_F(ReplacementUntapRememberedTest, ARememberedCreatureStaysTappedThroughItsControllersUntapStep)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    QString notice;
    ASSERT_EQ(cast(players[0], "Test Freeze", bear, &notice), Response::RespOk) << notice.toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(bear->getTapped());
    other->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getDoesntUntap());
    EXPECT_FALSE(other->getDoesntUntap()); // not remembered
    game->setActivePhase(1);
    EXPECT_FALSE(bear->getDoesntUntap()); // the untap step is over
}

TEST_F(ReplacementUntapRememberedTest, TheHoldFollowsTheCardNotTheStepOfAnotherPlayer)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_EQ(cast(players[0], "Test Freeze", bear), Response::RespOk);
    game->setActivePlayer(0); // the caster's untap step does not untap the opponent's creature anyway
    EXPECT_FALSE(bear->getDoesntUntap());
    game->setActivePlayer(2);
    EXPECT_FALSE(bear->getDoesntUntap());
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getDoesntUntap());
}

TEST_F(ReplacementUntapRememberedTest, ActivatorStepHoldsOnlyThroughTheEffectControllersUntapStep)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    QString notice;
    ASSERT_EQ(cast(players[0], "Test Brace", mine, &notice), Response::RespOk) << notice.toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(1); // somebody else's untap step: mine is not in it
    EXPECT_FALSE(mine->getDoesntUntap());
    game->setActivePlayer(0);
    EXPECT_TRUE(mine->getDoesntUntap());
}

TEST_F(ReplacementUntapRememberedTest, UndoResolveRemovesTheHold)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Freeze", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    bear->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_FALSE(bear->getDoesntUntap());
}

// S5c: `ValidStepTurnToController$ Player.IsRemembered` holds the creatures through the remembered player's untap
// step only.
TEST_F(ReplacementUntapRememberedTest, ARememberedPlayerStepHoldsOnlyThatPlayersUntapStep)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    mine->setTapped(true);
    theirs->setTapped(true);
    Server_Card *spell = put(players[0], "Test Odd", ZoneNames::STACK);
    Command_CreateArrow aim;
    aim.set_start_player_id(players[0]->getPlayerId());
    aim.set_start_zone(ZoneNames::STACK);
    aim.set_start_card_id(spell->getId());
    aim.set_target_player_id(players[1]->getPlayerId()); // a player target, not a card
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(players[0]->cmdCreateArrow(aim, rc, arrowEvents), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(0); // not the remembered player's step
    EXPECT_FALSE(mine->getDoesntUntap());
    EXPECT_FALSE(theirs->getDoesntUntap());
    game->setActivePlayer(1);
    EXPECT_FALSE(mine->getDoesntUntap()) << "not the caster's creature: the hold is by step, not by card";
    EXPECT_TRUE(theirs->getDoesntUntap());
    game->setActivePhase(1);
    EXPECT_FALSE(theirs->getDoesntUntap()); // the untap step is over
}

// t8-408: a stepless Effect untap line holds the remembered creature in every untap step and against untap effects.
TEST_F(ReplacementUntapRememberedTest, ASteplessHoldStopsTheRememberedCreatureFromUntappingAtAll)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    QString notice;
    ASSERT_EQ(cast(players[0], "Test Web", bear, &notice), Response::RespOk) << notice.toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    other->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_TRUE(bear->getDoesntUntap());
    EXPECT_FALSE(other->getDoesntUntap());
    const rules::CardScriptLibrary &lib = server.library;
    EXPECT_TRUE(effectsupport::untapEffectBlocked(game, lib, bear, players[1]));
    EXPECT_FALSE(effectsupport::untapEffectBlocked(game, lib, other, players[1]));
}

TEST_F(ReplacementUntapRememberedTest, NothingIsHeldWithAutomationOff)
{
    startGame(false, false);
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setTapped(true);
    Server_Card *spell = put(players[0], "Test Freeze", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    game->setActivePlayer(1);
    EXPECT_FALSE(bear->getDoesntUntap());
}

} // namespace

// R1: an Effect that holds a selector of its owner's permanents (no remembered cards) through the owner's untap step.
TEST_F(ReplacementUntapRememberedTest, ASelectorHoldHoldsEveryMatchingPermanentOfTheOwnersNextUntapStep)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    mine->setTapped(true);
    theirs->setTapped(true);
    Server_Card *spell = put(players[0], "Test Bontu", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(1); // an opponent's untap step: the hold is not in it
    EXPECT_FALSE(mine->getDoesntUntap());
    EXPECT_FALSE(theirs->getDoesntUntap()) << "not the owner's permanent";
    game->setActivePlayer(0);
    EXPECT_TRUE(mine->getDoesntUntap());
    EXPECT_FALSE(theirs->getDoesntUntap());
    game->setActivePhase(1);
    EXPECT_FALSE(mine->getDoesntUntap()) << "the untap step is over";
}

TEST_F(ReplacementUntapRememberedTest, ASelectorHoldUndoesAndLapsesWithTheOwnersNextTurn)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    mine->setTapped(true);
    Server_Card *spell = put(players[0], "Test Bontu", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    spell = put(players[0], "Test Bontu", ZoneNames::STACK);
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], spell, again), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        game->nextTurn(); // turns 1 (mine, made in), 2, 3 end
    }
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    game->nextTurn(); // my next turn ends
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}
