/** @file train_t8_207_spawner_subjects_test.cpp
 *  @brief t8-207: a `Spawner>` subject in a delayed trigger's Execute reads the record of the trigger that made it,
 *         not the delayed trigger's own phase event. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_card_snapshot.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    // When another creature dies, a delayed trigger returns it at the end of the turn: `Spawner>TriggeredCard`.
    {"reclaimer", "Name:Test Reclaimer\nManaCost:1 G\nTypes:Creature Human\nPT:1/2\n"
                  "T:Mode$ ChangesZone | ValidCard$ Creature.Other | Origin$ Battlefield | Destination$ Graveyard | "
                  "Execute$ TrigDelay | TriggerZones$ Battlefield\n"
                  "SVar:TrigDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn\n"
                  "SVar:TrigReturn:DB$ ChangeZone | Defined$ Spawner>TriggeredCard | Origin$ Graveyard | "
                  "Destination$ Battlefield\n"},
    // When it attacks, a delayed trigger at end of combat returns the attacker: `Spawner>TriggeredAttackerLKICopy`.
    {"bouncer", "Name:Test Bouncer\nManaCost:1 U\nTypes:Creature Spirit\nPT:2/1\n"
                "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ DelBounce | TriggerZones$ Battlefield\n"
                "SVar:DelBounce:DB$ DelayedTrigger | Mode$ Phase | Phase$ EndCombat | ValidPlayer$ Player | "
                "Execute$ BounceCritter\n"
                "SVar:BounceCritter:DB$ ChangeZone | Defined$ Spawner>TriggeredAttackerLKICopy | "
                "Origin$ Battlefield | Destination$ Hand\n"},
    // A delayed trigger that names the spawner's card with no record in its own event: it must do nothing.
    {"plain", "Name:Test Plain Delay\nManaCost:1 G\nTypes:Creature Human\nPT:1/2\n"
              "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ DelBounce | TriggerZones$ Battlefield\n"
              "SVar:DelBounce:DB$ DelayedTrigger | Mode$ Phase | Phase$ EndCombat | ValidPlayer$ Player | "
              "Execute$ BounceCritter\n"
              "SVar:BounceCritter:DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Battlefield | "
              "Destination$ Hand\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Reclaimer", "Test Bouncer", "Test Plain Delay"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SpawnerSubjectsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card between two zones, which may belong to different players, outside any command.
    static void
    move(Server_Player *from, const char *fromZone, Server_Card *card, Server_Player *to, const char *toZone)
    {
        CardToMove item;
        item.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->moveCard(ges, zone(from, fromZone), {&item}, zone(to, toZone), 0, 0), Response::RespOk);
        ASSERT_TRUE(zone(to, toZone)->getCards().contains(card));
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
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

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kEndCombat = 8;
    static constexpr int kEndStep = 10;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Moves @p card like move(), then makes the offers the move set off.
    void
    moveAndOffer(Server_Player *from, const char *fromZone, Server_Card *card, Server_Player *to, const char *toZone)
    {
        move(from, fromZone, card, to, toZone);
        GameEventStorage ges;
        game->recomputeStatics(ges);
        game->offerTriggers(ges);
    }

    /// Resolves the one offer @p player has, which must succeed.
    void resolveOnly(Server_Player *player)
    {
        ASSERT_EQ(offers(player).size(), 1);
        ASSERT_EQ(resolveCmd(player, offers(player).first()), Response::RespOk);
    }

    int delayedCount() const
    {
        int n = 0;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            n += entry.delayed ? 1 : 0;
        }
        return n;
    }

    static QString where(const Server_Card *card)
    {
        return card->getZone()->getName();
    }
};

// Desert Warfare: the delayed trigger returns the card that set the spawning trigger off.
TEST_F(SpawnerSubjectsTest, DelayedReturnReadsTheSpawnerCard)
{
    startGame();
    place(players[0], "Test Reclaimer", ZoneNames::TABLE);
    Server_Card *victim = place(players[1], "Test Bear", ZoneNames::TABLE);
    moveAndOffer(players[1], ZoneNames::TABLE, victim, players[1], ZoneNames::GRAVE);
    resolveOnly(players[0]);
    ASSERT_EQ(delayedCount(), 1);
    EXPECT_EQ(where(victim), QString(ZoneNames::GRAVE));
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "nothing before the end step";

    game->setActivePhase(kEndStep);
    resolveOnly(players[0]);
    EXPECT_EQ(where(victim), QString(ZoneNames::TABLE));
}

// Contempt: the delayed trigger returns the attacker that set the spawning trigger off.
TEST_F(SpawnerSubjectsTest, DelayedBounceReadsTheSpawnerAttacker)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *attacker = place(players[0], "Test Bouncer", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], attacker, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    resolveOnly(players[0]);
    ASSERT_EQ(delayedCount(), 1);

    game->setActivePhase(kEndCombat);
    resolveOnly(players[0]);
    EXPECT_EQ(where(attacker), QString(ZoneNames::HAND));
}

// Without the Spawner> qualifier the delayed trigger's own phase event names no card, so the delayed trigger is
// refused (manual) instead of acting on the wrong object.
TEST_F(SpawnerSubjectsTest, PlainTriggeredCardInADelayedTriggerNamesNothing)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *attacker = place(players[0], "Test Plain Delay", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], attacker, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the chain is manual, so the trigger is not offered";
    EXPECT_EQ(delayedCount(), 0);

    game->setActivePhase(kEndCombat);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(where(attacker), QString(ZoneNames::TABLE));
}

// The CounterSpell undo step snapshots an offer before it leaves the stack and recreates it from the snapshot. Both
// must keep the spawning trigger's record, or the restored offer refuses its Spawner> subject later.
TEST_F(SpawnerSubjectsTest, SnapshotAndRecreateKeepTheSpawnerRecord)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *attacker = place(players[0], "Test Bouncer", ZoneNames::TABLE);
    ASSERT_EQ(declare(players[0], attacker, 1), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    resolveOnly(players[0]);
    ASSERT_EQ(delayedCount(), 1);

    game->setActivePhase(kEndCombat);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    ASSERT_TRUE(offer->hasSpawnerEvent());
    const ResolveSnapshotCard snap =
        effectsupport::snapshotCard(offer, players[0]->getPlayerId(), players[0]->getPlayerId(), ZoneNames::GRAVE, 0);
    ASSERT_TRUE(snap.spawnerEventSet) << "the snapshot keeps the spawning trigger's record";
    EXPECT_EQ(snap.spawnerEvent.attackerPtr(), attacker);

    GameEventStorage ges;
    Server_Card *restored = effectsupport::recreateToken(players[0], ZoneNames::STACK, snap, ges);
    ASSERT_NE(restored, nullptr);
    EXPECT_TRUE(restored->hasSpawnerEvent()) << "the recreated offer keeps the spawning trigger's record";
    EXPECT_EQ(restored->getSpawnerEvent().attackerPtr(), attacker);
}

} // namespace
