/** @file t8_809d_restart_game_effect_test.cpp
 *  @brief RestartGame (Karn Liberated's ultimate): the support check accepts exactly Karn's shape, the effect keeps the
 *         non-Aura permanents exiled with the source and restarts the game after the command, and undo drops a request
 *         that has not run.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_restart.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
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

constexpr int kPlayers = 3;

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Karn", "main");
    deck.addCard("Test Bear", "main");
    deck.addCard("Test Bear", "main");
    deck.addCard("Test Aura", "main");
    deck.addCard("Test Priest", "main");
    deck.addCard("Test Bell", "main");
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

const QString kRestartLine =
    "AB$ RestartGame | Cost$ 1 | Planeswalker$ True | Ultimate$ True | RestrictFromZone$ Exile | "
    "RestrictFromValid$ Card.!ExiledWithSource,Spell,Card.Aura | SubAbility$ ReturnFromExile";
const QMap<QString, QString> kSvars = {
    {"ReturnFromExile", "DB$ ChangeZoneAll | ChangeType$ Permanent.nonAura+ExiledWithSource | Origin$ Exile | "
                        "Destination$ Battlefield | GainControl$ True"}};

const QString kKarnLines =
    "Name:Test Karn\nManaCost:7\nTypes:Artifact\n"
    "A:AB$ ChangeZoneAll | Cost$ 1 | ChangeType$ Card.Other | Origin$ Battlefield | Destination$ Exile\n"
    "A:AB$ RestartGame | Cost$ 1 | Planeswalker$ True | Ultimate$ True | RestrictFromZone$ Exile | "
    "RestrictFromValid$ Card.!ExiledWithSource,Spell,Card.Aura | SubAbility$ ReturnFromExile\n"
    "SVar:ReturnFromExile:DB$ ChangeZoneAll | ChangeType$ Permanent.nonAura+ExiledWithSource | Origin$ Exile | "
    "Destination$ Battlefield | GainControl$ True\n";

const QString kPriestLines =
    "Name:Test Priest\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
    "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.nonToken | Destination$ Battlefield | "
    "ReplaceWith$ Exiled\n"
    "SVar:Exiled:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile\n";

class RestartGameEffectTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kPlayers];
    QuietUserInterface *uis[kPlayers] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kPlayers] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("aura", "Name:Test Aura\nManaCost:1 G\nTypes:Enchantment Aura\n");
        server.library.addScript("karn", kKarnLines);
        server.library.addScript("priest", kPriestLines);
        server.library.addScript("bell", "Name:Test Bell\nManaCost:2\nTypes:Artifact\n"
                                         "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                         "ValidCard$ Card.Self | Execute$ TrigLife | TriggerDescription$ Gain 3.\n"
                                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3\n");
        for (int i = 0; i < kPlayers; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = kPlayers,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 20,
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
        for (int i = 0; i < kPlayers; ++i) {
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

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    /// Moves a card called @p name from anywhere in the owner's hand or library onto their battlefield.
    static Server_Card *enter(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *zone = player->getZones().value(from);
            const QList<Server_Card *> cards = zone->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(std::string(from) == ZoneNames::DECK
                                     ? i
                                     : cards[i]->getId()); // the library is addressed by position
                GameEventStorage ges;
                Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                EXPECT_EQ(player->moveCard(ges, zone, {&move}, table, 0, 0), Response::RespOk);
                return table->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        for (const Server_Card *c : z ? z->getCards() : QList<Server_Card *>()) {
            n += c->getName() == name;
        }
        return n;
    }

    static int count0(Server_Player *player, const char *zoneName)
    {
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        return z ? z->getCards().size() : -1;
    }

    static int total(Server_Player *player, const QString &name)
    {
        int n = 0;
        for (const char *z : {ZoneNames::HAND, ZoneNames::DECK, ZoneNames::TABLE, ZoneNames::EXILE, ZoneNames::GRAVE,
                              ZoneNames::COMMAND}) {
            n += count(player, z, name);
        }
        return n;
    }

    static inline GameEventStorage lastGes;
    static std::string refusalOf(const GameEventStorage &ges)
    {
        std::string out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                out += event.GetExtension(Event_GameLogNotice::ext).reason() + "; ";
            }
        }
        return out;
    }

    /// Leaves a Bear spell and an offered Bell trigger of player 1 on the stack, below what is activated next.
    void fillStack()
    {
        ASSERT_NE(enter(players[1], "Test Bell"), nullptr);
        GameEventStorage ges;
        game->offerTriggers(ges);
        Server_CardZone *stack = players[1]->getZones().value(ZoneNames::STACK);
        ASSERT_EQ(stack->getCards().size(), 1) << "the Bell's trigger";
        auto *spell = new Server_Card(CardRef{QStringLiteral("Test Bear"), QString()}, 9999, 0, 0, stack);
        stack->insertCard(spell, 0, 0);
        ASSERT_EQ(stack->getCards().size(), 2);
    }

    /// Activates Karn's restart; gives the ability's id on the stack.
    static int activateRestart(Server_Player *player, const Server_Card *karn)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(karn->getId());
        activate.set_ability_index(1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(activate, rc, ges), Response::RespOk) << refusalOf(ges);
        const QList<Server_Card *> stack = player->getZones().value(ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? -1 : stack.last()->getId();
    }

    /// Activates ability @p index of @p card as @p player and resolves it.
    static void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(card->getId());
        activate.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdActivateAbility(activate, rc, ges);
        ASSERT_EQ(code, Response::RespOk)
            << "activate index " << index << " code " << int(code) << " " << refusalOf(ges);
        const QList<Server_Card *> stack = player->getZones().value(ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        Command_ResolveCard resolve;
        resolve.set_card_id(stack.last()->getId());
        ASSERT_EQ(player->cmdResolveCard(resolve, rc, lastGes), Response::RespOk);
        // The command dispatcher runs this once the command is over; these tests call the handler directly.
        player->getGame()->runPendingRestart(lastGes);
    }
};
} // namespace

TEST_F(RestartGameEffectTest, SupportCheckAcceptsExactlyKarnsShape)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(kRestartLine), false, &kSvars), QStringList{});
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("RestartGame")), nullptr);
}

TEST_F(RestartGameEffectTest, SupportCheckRefusesOtherShapes)
{
    const QString base = kRestartLine;
    const auto reasons = [&](const QString &line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &kSvars);
    };
    EXPECT_TRUE(reasons(base + " | Bogus$ 1").contains(QStringLiteral("param:RestartGame.Bogus")));
    EXPECT_FALSE(reasons(QString(base).replace("Card.Aura", "Card.Land")).isEmpty());
    EXPECT_FALSE(reasons(QString(base).replace("RestrictFromZone$ Exile", "RestrictFromZone$ Graveyard")).isEmpty());
    EXPECT_FALSE(reasons(QString(base).replace(" | SubAbility$ ReturnFromExile", "")).isEmpty());
    QMap<QString, QString> other = kSvars;
    other.insert("ReturnFromExile", "DB$ ChangeZoneAll | ChangeType$ Permanent | Origin$ Exile | Destination$ Hand");
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse(base), false, &other).isEmpty());
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse(base)).isEmpty()); // no SVars: nothing to run
}

TEST_F(RestartGameEffectTest, KarnKeepsNonAuraPermanentsExiledWithItAndRestarts)
{
    Server_Card *karn = enter(players[0], "Test Karn");
    ASSERT_NE(karn, nullptr);
    ASSERT_NE(enter(players[0], "Test Bear"), nullptr);
    ASSERT_NE(enter(players[0], "Test Aura"), nullptr);
    ASSERT_NE(enter(players[1], "Test Bear"), nullptr); // an opponent's card: owner stays the opponent
    activateAndResolve(players[0], karn, 0);
    ASSERT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1)
        << "table " << count(players[0], "table", "Test Bear") << " grave " << count(players[0], "grave", "Test Bear")
        << " stack " << count0(players[0], "stack") << " karnTable " << count(players[0], "table", "Test Karn") << " "
        << refusalOf(lastGes);
    ASSERT_EQ(count(players[0], ZoneNames::EXILE, "Test Aura"), 1);

    // Move the start of the game to someone else, to see the activator go first after the restart.
    activateAndResolve(players[0], karn, 1);

    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_EQ(game->getTurnNumber(), 1);
    EXPECT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(count(players[0], "table", "Test Bear"), 2) << "both kept bears enter under the activator";
    EXPECT_EQ(count(players[1], "table", "Test Bear"), 0);
    EXPECT_EQ(total(players[1], "Test Bear"), 1) << "one copy of the opponent's bear left the library for the table";
    EXPECT_EQ(count(players[0], "table", "Test Aura"), 0);
    EXPECT_EQ(count(players[0], "table", "Test Karn"), 0);
    EXPECT_EQ(total(players[0], "Test Aura"), 1) << "the Aura goes back to the library with the rest";
    EXPECT_EQ(total(players[0], "Test Karn"), 1) << "Karn is back in the library: it does not repeat";
    EXPECT_EQ(total(players[0], "Test Bear"), 3) << "its own two (one kept) and the opponent's kept bear";
    EXPECT_EQ(count0(players[0], ZoneNames::EXILE), 0);
    EXPECT_EQ(count0(players[0], "stack"), 0);
    EXPECT_FALSE(game->hasResolveHistory()) << "a restart can't be undone";
}

TEST_F(RestartGameEffectTest, KarnRestartsWithNothingExiledWithIt)
{
    Server_Card *karn = enter(players[0], "Test Karn");
    ASSERT_NE(karn, nullptr);
    activateAndResolve(players[0], karn, 1);
    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_EQ(game->getTurnNumber(), 1);
    EXPECT_EQ(count(players[0], "table", "Test Karn"), 0);
    EXPECT_EQ(total(players[0], "Test Karn"), 1);
}

TEST_F(RestartGameEffectTest, OldBattlefieldReplacementDoesNotBlockTheRestart)
{
    Server_Card *karn = enter(players[0], "Test Karn");
    ASSERT_NE(karn, nullptr);
    ASSERT_NE(enter(players[0], "Test Bear"), nullptr);
    activateAndResolve(players[0], karn, 0);
    ASSERT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    ASSERT_NE(enter(players[1], "Test Priest"), nullptr); // a Moved replacement on the old battlefield
    activateAndResolve(players[0], karn, 1);
    EXPECT_FALSE(game->hasPendingRestart()) << refusalOf(lastGes);
    EXPECT_EQ(game->getTurnNumber(), 1);
    EXPECT_EQ(count(players[0], "table", "Test Bear"), 1) << "the kept bear enters the new game";
    EXPECT_EQ(count(players[1], "table", "Test Priest"), 0);
}

// #3932, CR 727.1: the game restarts as the ability finishes resolving; the spell and the trigger below it never
// resolve.
TEST_F(RestartGameEffectTest, WhatWaitsBelowTheAbilityNeverResolves)
{
    Server_Card *karn = enter(players[0], "Test Karn");
    ASSERT_NE(karn, nullptr);
    fillStack();
    const int ability = activateRestart(players[0], karn);
    ASSERT_GE(ability, 0);

    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(ability);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);

    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_EQ(game->getTurnNumber(), 1);
    EXPECT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(game->getStackOrder().isEmpty());
    for (auto *player : players) {
        EXPECT_EQ(count0(player, "stack"), 0);
        EXPECT_EQ(count0(player, "table"), 0);
        EXPECT_EQ(player->getCounters().value(0)->getCount(), 20);
    }
    EXPECT_EQ(total(players[1], "Test Bell"), 1);
    EXPECT_EQ(total(players[1], "Test Bear"), 2);
}

TEST_F(RestartGameEffectTest, UndoBeforeTheRestartKeepsTheOldGameAndItsStack)
{
    Server_Card *karn = enter(players[0], "Test Karn");
    ASSERT_NE(karn, nullptr);
    fillStack();
    const int ability = activateRestart(players[0], karn);
    ASSERT_GE(ability, 0);
    Command_ResolveCard resolve;
    resolve.set_card_id(ability);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk); // the command is not over yet
    ASSERT_TRUE(game->hasPendingRestart());

    ASSERT_EQ(players[0]->cmdUndoResolve(Command_UndoResolve(), rc, ges), Response::RespOk) << refusalOf(ges);

    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_FALSE(game->runPendingRestart(ges));
    EXPECT_EQ(count(players[0], "table", "Test Karn"), 1);
    EXPECT_EQ(count0(players[0], "stack"), 1) << "the ability waits again";
    EXPECT_EQ(count0(players[1], "stack"), 2);
}

TEST_F(RestartGameEffectTest, UndoOfTheEffectDropsAPendingRestart)
{
    const auto handler = EffectHandlerRegistry::instance().find(QStringLiteral("RestartGame"));
    ASSERT_NE(handler, nullptr);
    RestartRequest request;
    request.activatorId = players[0]->getPlayerId();
    game->requestRestart(request);
    ASSERT_TRUE(game->hasPendingRestart());

    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = QStringLiteral("RestartGame");
    EXPECT_TRUE(handler->checkUndo(game, step).isEmpty());
    GameEventStorage ges;
    handler->undo(game, step, ges);

    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_FALSE(game->runPendingRestart(ges));
    EXPECT_FALSE(handler->checkUndo(game, step).isEmpty()) << "nothing pending: the game already restarted";
}
