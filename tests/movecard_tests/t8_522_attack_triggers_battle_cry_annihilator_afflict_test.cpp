/** @file t8_522_attack_triggers_battle_cry_annihilator_afflict_test.cpp
 *  @brief t8-522: attack triggers written from keywords. `K:Battle cry`, `K:Annihilator:N`, `K:Afflict:N`,
 *         `K:Mentor`, `K:Training` and `K:Dethrone` each expand to the trigger and effects Forge scripts, so the
 *         generic Attacks / AttackerBlocked trigger paths play them. Uses made-up scripts only.
 *  @ingroup Tests
 */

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
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"crier", "Name:Test Battle Crier\nManaCost:1 R\nTypes:Creature Human\nPT:1/1\nK:Battle cry\n"},
    {"eater", "Name:Test World Eater\nManaCost:4\nTypes:Creature Eldrazi\nPT:4/4\nK:Annihilator:1\n"},
    {"afflicter", "Name:Test Afflicter\nManaCost:2 B\nTypes:Creature Horror\nPT:2/2\nK:Afflict:2\n"},
    {"mentor", "Name:Test Mentor\nManaCost:2 W\nTypes:Creature Human\nPT:3/3\nK:Mentor\n"},
    {"trainee", "Name:Test Trainee\nManaCost:1 G\nTypes:Creature Human\nPT:2/2\nK:Training\n"},
    {"usurper", "Name:Test Usurper\nManaCost:2 B\nTypes:Creature Vampire\nPT:3/3\nK:Dethrone\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:4/4\n"},
    {"idol", "Name:Test Idol\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Battle Crier", "Test World Eater", "Test Afflicter", "Test Mentor", "Test Trainee", "Test Usurper"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Giant", "main");
        deck.addCard("Test Idol", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttackTriggers522Test : public ::testing::Test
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

    void startGame(bool automate = true)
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to (a zone name) outside any command.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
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
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from @p player's battlefield to the graveyard.
    static void bury(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    /// Gives @p card on @p player's battlefield +@p amount/+@p amount until end of turn.
    void grow(Server_Player *player, const Server_Card *card, int amount)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = player->getPlayerId();
        buff.targetCardId = card->getId();
        buff.addPower = amount;
        buff.addToughness = amount;
        game->addEotBuffs({buff});
        recompute();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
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

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    void setLife(int a, int b, int c)
    {
        GameEventStorage ges;
        players[0]->changeLife(a - players[0]->getLifeTotal(), ges);
        players[1]->changeLife(b - players[1]->getLifeTotal(), ges);
        players[2]->changeLife(c - players[2]->getLifeTotal(), ges);
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

TEST_F(AttackTriggers522Test, DethroneCountersOnlyWhenAttackingTheMostLifePlayer)
{
    startGame();
    setLife(40, 40, 30); // a tie for the most life still counts (CR 702.105a)
    Server_Card *againstLeader = put(players[0], "Test Usurper");
    Server_Card *againstLowest = put(players[0], "Test Usurper");
    ASSERT_TRUE(againstLeader && againstLowest);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], againstLeader, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], againstLowest, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1) << "only the attack on the player with the most life triggers";
    EXPECT_EQ(offered[0]->getOfferedTriggerSource(), againstLeader);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered[0], ges), Response::RespOk);
    EXPECT_EQ(countOf(againstLeader, "+1/+1"), 1);
    EXPECT_EQ(countOf(againstLowest, "+1/+1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(againstLeader, "+1/+1"), 0);
}

TEST_F(AttackTriggers522Test, BattleCryPumpsOnlyTheOtherAttackers)
{
    startGame();
    Server_Card *crier = put(players[0], "Test Battle Crier");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[0], "Test Giant");
    ASSERT_TRUE(crier && bear && giant);
    recompute();
    game->setActivePhase(kDeclareAttackers);
    for (Server_Card *card : {crier, bear, giant}) {
        ASSERT_EQ(declare(players[0], card, players[1]->getPlayerId()), Response::RespOk);
    }
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered[0], ges), Response::RespOk) << refusalOf(ges).toStdString();
    recompute();
    EXPECT_EQ(crier->getPT(), QStringLiteral("1/1")) << "not itself";
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/2"));
    EXPECT_EQ(giant->getPT(), QStringLiteral("5/4"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    recompute();
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(giant->getPT(), QStringLiteral("4/4"));
}

TEST_F(AttackTriggers522Test, AfflictLosesLifeWhenBlocked)
{
    startGame();
    Server_Card *afflicter = put(players[0], "Test Afflicter");
    ASSERT_NE(afflicter, nullptr);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], afflicter, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "not yet blocked";
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], put(players[1], "Test Bear"), afflicter), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered[0], ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(AttackTriggers522Test, AnnihilatorMakesTheDefenderSacrifice)
{
    startGame();
    Server_Card *eater = put(players[0], "Test World Eater");
    Server_Card *idol = put(players[1], "Test Idol");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(eater && idol && bear);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], eater, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered[0], ges), Response::RespOk);
    // The defending player picks which permanent to sacrifice.
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    const int sacrificed = ask.prompt().options(0).card().id();
    const int kept = ask.prompt().options(1).card().id();
    const auto onBattlefield = [this](int id) {
        for (const Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
            if (card->getId() == id) {
                return true;
            }
        }
        return false;
    };
    EXPECT_FALSE(onBattlefield(sacrificed));
    EXPECT_TRUE(onBattlefield(kept));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(onBattlefield(sacrificed));
    EXPECT_TRUE(onBattlefield(kept));
}

TEST_F(AttackTriggers522Test, TrainingCountersWhenAnotherAttackerIsBigger)
{
    startGame();
    Server_Card *trainee = put(players[0], "Test Trainee");
    Server_Card *giant = put(players[0], "Test Giant");
    ASSERT_TRUE(trainee && giant);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], trainee, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], giant, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    EXPECT_EQ(offered[0]->getOfferedTriggerSource(), trainee);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered[0], ges), Response::RespOk);
    EXPECT_EQ(countOf(trainee, "+1/+1"), 1);
    EXPECT_EQ(countOf(giant, "+1/+1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(trainee, "+1/+1"), 0);
}

// CR 702.149a: the bigger attacker is part of what sets the trigger off, not an "if" that is tested again.
TEST_F(AttackTriggers522Test, TrainingStillCountersWhenTheBiggerAttackerIsGone)
{
    startGame();
    Server_Card *trainee = put(players[0], "Test Trainee");
    Server_Card *giant = put(players[0], "Test Giant");
    ASSERT_TRUE(trainee && giant);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], trainee, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], giant, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_NO_FATAL_FAILURE(bury(players[0], giant));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(countOf(trainee, "+1/+1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(trainee, "+1/+1"), 0);
}

TEST_F(AttackTriggers522Test, TrainingStillCountersWhenItGrewPastTheOtherAttacker)
{
    startGame();
    Server_Card *trainee = put(players[0], "Test Trainee");
    Server_Card *giant = put(players[0], "Test Giant");
    ASSERT_TRUE(trainee && giant);
    recompute();
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], trainee, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], giant, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    grow(players[0], trainee, 5);
    ASSERT_EQ(trainee->getPT(), QStringLiteral("7/7"));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(countOf(trainee, "+1/+1"), 1);
}

TEST_F(AttackTriggers522Test, MentorChecksItsTargetsPowerAsItResolves)
{
    startGame();
    Server_Card *mentor = put(players[0], "Test Mentor");
    Server_Card *grown = put(players[0], "Test Bear");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(mentor && grown && bear);
    recompute();
    game->setActivePhase(kDeclareAttackers);
    for (Server_Card *card : {mentor, grown, bear}) {
        ASSERT_EQ(declare(players[0], card, players[1]->getPlayerId()), Response::RespOk);
    }
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    grow(players[0], grown, 5);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().options_size(), 1) << "the bear that outgrew the mentor is no longer a legal target";
    EXPECT_EQ(ask.prompt().options(0).card().id(), bear->getId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 1);
    EXPECT_EQ(countOf(grown, "+1/+1"), 0);
}

TEST_F(AttackTriggers522Test, MentorDoesNothingWhenItsOnlyTargetIsGone)
{
    startGame();
    Server_Card *mentor = put(players[0], "Test Mentor");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(mentor && bear);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], mentor, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_NO_FATAL_FAILURE(bury(players[0], bear));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(countOf(mentor, "+1/+1"), 0);
}

TEST_F(AttackTriggers522Test, BattleCryStillPumpsWhenItsSourceIsGone)
{
    startGame();
    Server_Card *crier = put(players[0], "Test Battle Crier");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(crier && bear);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], crier, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_NO_FATAL_FAILURE(bury(players[0], crier));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    recompute();
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/2"));
}

TEST_F(AttackTriggers522Test, AfflictStillLosesLifeWhenBothCreaturesAreGone)
{
    startGame();
    Server_Card *afflicter = put(players[0], "Test Afflicter");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(afflicter && bear);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], afflicter, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], bear, afflicter), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_NO_FATAL_FAILURE(bury(players[1], bear));
    ASSERT_NO_FATAL_FAILURE(bury(players[0], afflicter));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(AttackTriggers522Test, AnnihilatorWithNothingToSacrificeIsDone)
{
    startGame();
    Server_Card *eater = put(players[0], "Test World Eater");
    ASSERT_NE(eater, nullptr);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], eater, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(AttackTriggers522Test, TrainingDoesNotTriggerAloneOrWithAnEqualAttacker)
{
    startGame();
    Server_Card *trainee = put(players[0], "Test Trainee");
    Server_Card *bear = put(players[0], "Test Bear"); // the same power: not greater
    ASSERT_TRUE(trainee && bear);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], trainee, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(AttackTriggers522Test, MentorCountersATargetSmallerAttacker)
{
    startGame();
    Server_Card *mentor = put(players[0], "Test Mentor");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[0], "Test Giant"); // bigger than the mentor: not a legal target
    ASSERT_TRUE(mentor && bear && giant);
    game->setActivePhase(kDeclareAttackers);
    for (Server_Card *card : {mentor, bear, giant}) {
        ASSERT_EQ(declare(players[0], card, players[1]->getPlayerId()), Response::RespOk);
    }
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered[0], ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(ask.prompt().options_size(), 1) << "only the attacker with lesser power";
    EXPECT_EQ(ask.prompt().options(0).card().id(), bear->getId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 1);
    EXPECT_EQ(countOf(mentor, "+1/+1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

TEST_F(AttackTriggers522Test, MentorWithNoLegalTargetIsNotOffered)
{
    startGame();
    Server_Card *mentor = put(players[0], "Test Mentor");
    Server_Card *giant = put(players[0], "Test Giant"); // bigger: no legal target for the mentor
    ASSERT_TRUE(mentor && giant);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], mentor, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], giant, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a trigger with no legal target must not be offered";
}

} // namespace
