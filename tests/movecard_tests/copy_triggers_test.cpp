/** @file copy_triggers_test.cpp
 *  @brief AU1: a permanent that is a copy (Clone-style copyOf, or a script token) is watched through the copied
 *         face's triggers, on the battlefield and as a leaver. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <memory>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

// Test Simulacrum: enters +3 life, dies draws. Test Clone: a printed enters (+13 life) and dies (+11 life) of its
// own, so the life total says which face was offered. Test Watcher sees another creature enter.
const char *kTokenScript = "Name:Test Soldier\nTypes:Creature Soldier\nPT:1/1\n"
                           "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
                           "Execute$ TrigGain\nSVar:TrigGain:DB$ GainLife | LifeAmount$ 7\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"sim", "Name:Test Simulacrum\nManaCost:4\nTypes:Artifact Creature Golem\nPT:2/2\n"
            "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigGain\n"
            "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
            "Execute$ TrigDraw\n"
            "SVar:TrigGain:DB$ GainLife | LifeAmount$ 3\n"
            "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:1/1\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\n"
              "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ TrigGain\n"
              "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
              "Execute$ TrigDie\n"
              "SVar:TrigGain:DB$ GainLife | LifeAmount$ 13\n"
              "SVar:TrigDie:DB$ GainLife | LifeAmount$ 11\n"},
    {"limited", "Name:Test Limited\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
                "ActivationLimit$ 1 | Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ 5\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
                "Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ 5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Simulacrum", "Test Clone", "Test Watcher", "Test Limited"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyTriggersTest : public ::testing::Test
{
protected:
    static constexpr int kPlayers = 3;
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kPlayers];
    QuietUserInterface *uis[kPlayers] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kPlayers] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("soldier", kTokenScript);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield (a client move).
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *offer)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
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

    int life(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Resolves every offer @p player has, returning the life gained.
    int resolveAll(Server_Player *player)
    {
        const int before = life(player);
        // G1a: identical offers share a token and each Resolve takes one member, so resolve until none are left.
        for (int guard = 0; guard < 100 && !offers(player).isEmpty(); ++guard) {
            EXPECT_EQ(resolve(player, offers(player).first()), Response::RespOk);
        }
        return life(player) - before;
    }

    /// Clone (player 1) enters as a copy of a Simulacrum that player 1 already has.
    Server_Card *cloneAsSimulacrum(Server_Player *player)
    {
        put(player, "Test Simulacrum");
        resolveAll(player); // its own enters offer
        Server_Card *clone = put(player, "Test Clone");
        EXPECT_NE(game->getPendingResolve(), nullptr);
        EXPECT_EQ(answer(player, {0}), Response::RespOk);
        EXPECT_EQ(clone ? clone->getCopyOf() : QString(), QString("Test Simulacrum"));
        return clone;
    }
};

TEST_F(CopyTriggersTest, CloneEntersWithTheCopiedEntersTriggerOnce)
{
    Server_Card *clone = cloneAsSimulacrum(players[1]);
    ASSERT_NE(clone, nullptr);
    ASSERT_EQ(offers(players[1]).size(), 1) << "one enters offer, from the copied face";
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[2]).isEmpty());
    EXPECT_EQ(resolveAll(players[1]), 3) << "the Simulacrum's +3, not the Clone's printed +13";
}

TEST_F(CopyTriggersTest, CloneDiesWithTheCopiedDiesTriggerOnce)
{
    Server_Card *clone = cloneAsSimulacrum(players[1]);
    ASSERT_NE(clone, nullptr);
    resolveAll(players[1]);
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    move(players[1], clone, ZoneNames::GRAVE);
    ASSERT_EQ(offers(players[1]).size(), 1) << "one dies offer, from the copied face";
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[2]).isEmpty());
    const int gained = resolveAll(players[1]);
    EXPECT_EQ(gained, 0) << "the printed +11 is not offered";
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand + 1) << "the copied draw";
}

TEST_F(CopyTriggersTest, AnOrdinaryCardKeepsItsPrintedTriggers)
{
    put(players[2], "Test Simulacrum");
    ASSERT_EQ(offers(players[2]).size(), 1);
    EXPECT_EQ(resolveAll(players[2]), 3);
    Server_Card *clone = put(players[2], "Test Clone");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[2], {}), Response::RespOk) << "declined: it stays a Clone";
    ASSERT_EQ(offers(players[2]).size(), 1);
    EXPECT_EQ(resolveAll(players[2]), 13) << "its own printed enters";
    (void)clone;
}

TEST_F(CopyTriggersTest, UndoTakesTheCopyBackAndTheLeaverIsJudgedByWhatItWas)
{
    Server_Card *clone = cloneAsSimulacrum(players[1]);
    ASSERT_NE(clone, nullptr);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_TRUE(clone->getCopyOf().isEmpty()) << "no longer a copy";
    resolveAll(players[1]); // the enters offer made before the undo stays (as it always did)
    move(players[1], clone, ZoneNames::GRAVE);
    ASSERT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(resolveAll(players[1]), 11) << "an undone copy dies with its printed text";
}

TEST_F(CopyTriggersTest, ACopyThatLeftAndCameBackUsesItsOwnPrintedTextAgain)
{
    Server_Card *clone = cloneAsSimulacrum(players[1]);
    ASSERT_NE(clone, nullptr);
    resolveAll(players[1]);
    Server_Card *gone = move(players[1], clone, ZoneNames::GRAVE);
    ASSERT_NE(gone, nullptr);
    resolveAll(players[1]);
    Server_Card *back = move(players[1], gone, ZoneNames::TABLE);
    ASSERT_NE(back, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], {}), Response::RespOk);
    EXPECT_TRUE(back->getCopyOf().isEmpty());
    ASSERT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(resolveAll(players[1]), 13) << "the printed enters again";
    move(players[1], back, ZoneNames::GRAVE);
    ASSERT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(resolveAll(players[1]), 11) << "and the printed dies, not the stale copy's";
}

TEST_F(CopyTriggersTest, AFaceDownCopyShowsNothing)
{
    Server_Card *clone = cloneAsSimulacrum(players[1]);
    ASSERT_NE(clone, nullptr);
    resolveAll(players[1]);
    clone->setFaceDown(true);
    move(players[1], clone, ZoneNames::GRAVE);
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "face-down: nothing of either face";
}

TEST_F(CopyTriggersTest, ACopyOfAWatcherWatchesOtherCreatures)
{
    put(players[1], "Test Watcher");
    Server_Card *clone = put(players[1], "Test Clone");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    ASSERT_EQ(clone->getCopyOf(), QString("Test Watcher"));
    resolveAll(players[1]);
    put(players[1], "Test Bear");
    ASSERT_EQ(offers(players[1]).size(), 1) << "G1a: identical triggers share one token";
    EXPECT_EQ(offers(players[1]).first()->getOfferCount(), 2)
        << "the Watcher and the copy of it each see the Bear enter";
    EXPECT_EQ(resolveAll(players[1]), 10);
}

TEST_F(CopyTriggersTest, TheCopiedEntersAndDiesOffersResolveAndUndoAsOneUnit)
{
    Server_Card *clone = cloneAsSimulacrum(players[1]);
    ASSERT_NE(clone, nullptr);
    ASSERT_EQ(offers(players[1]).size(), 1);
    const int before = life(players[1]);
    ASSERT_EQ(resolve(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(life(players[1]), before + 3);
    EXPECT_EQ(life(players[0]), 40);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), before) << "one undo takes the resolved enters back";
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    resolveAll(players[1]);
    move(players[1], clone, ZoneNames::GRAVE);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolve(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand + 1) << "the copied draw, for its controller";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(),
              zone(players[2], ZoneNames::HAND)->getCards().size());
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand) << "undo gives the draw back";
}

TEST_F(CopyTriggersTest, AOncePerTurnTriggerOnACopyIsOfferedOncePerTurn)
{
    put(players[1], "Test Limited");
    Server_Card *clone = put(players[1], "Test Clone");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    ASSERT_EQ(clone->getCopyOf(), QString("Test Limited"));
    resolveAll(players[1]);
    put(players[1], "Test Bear");
    EXPECT_EQ(offers(players[1]).size(), 1) 
        << "the Limited card spent its turn on the Clone; the copy's own is offered";
    resolveAll(players[1]);
    put(players[1], "Test Bear");
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "each is limited to once this turn";
}

TEST_F(CopyTriggersTest, AScriptTokenTriggerIsUnchanged)
{
    Server_CardZone *table = zone(players[1], ZoneNames::TABLE);
    GameEventStorage ges;
    Server_Card *token = players[1]->createTokenCard(table, {"Test Soldier", QString()}, 0, 0, QString(), true, ges,
                                                     false, QString(), QStringLiteral("1/1"));
    ASSERT_NE(token, nullptr);
    token->setTokenScript("soldier");
    put(players[1], "Test Bear");
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "still manual: the resolver finds a line by the offer's name";
}

} // namespace
