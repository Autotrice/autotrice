/** @file pass_while_trigger_waits_test.cpp
 *  @brief #3313: a step or a turn is not passed while a trigger waits on a stack, whichever command asks for it. The
 *         refusal says which trigger waits, whose it is and how to clear it, and a judge can pass anyway. Made-up
 *         cards.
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

#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand_size.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    refusals.append(notice);
                    refusedPlayers.append(event.player_id());
                }
            }
        }
    }
    QList<Event_GameLogNotice> refusals;
    QList<int> refusedPlayers;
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
    {"warden", "Name:Test Warden\nManaCost:W\nTypes:Creature Cleric\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
               "TriggerZones$ Battlefield | Execute$ Heal\nSVar:Heal:DB$ GainLife | LifeAmount$ 1\n"},
    // Resolving this one asks for a target first, and it stays on the stack meanwhile.
    {"riddle", "Name:Test Riddle\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
               "TriggerZones$ Battlefield | Execute$ Zap\nSVar:Zap:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    {"grief", "Name:Test Grief\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ ChangesZone | Origin$ Hand | Destination$ Graveyard | ValidCard$ Card.YouOwn | "
              "TriggerZones$ Battlefield | Execute$ Heal\n"
              "SVar:Heal:DB$ GainLife | LifeAmount$ 1\n"},
    {"font", "Name:Test Font\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"},
    {"herald", "Name:Test Herald\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Heal\n"
               "SVar:Heal:DB$ GainLife | LifeAmount$ 1\n"},
    {"linger", "Name:Test Linger\nManaCost:0\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 0 | SubAbility$ Delay\n"
               "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Cleanup | ValidPlayer$ Player | Execute$ Heal\n"
               "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Linger", "Test Warden", "Test Riddle", "Test Grief", "Test Font", "Test Herald"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PassWhileTriggerWaitsTest : public ::testing::Test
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

    void startGame(bool commanderRules = false, bool lastIsJudge = false)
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (int i = 0; i < 3; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{.isJudge = lastIsJudge && i == 2, .isSpectator = false}, false);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name to @p to (from the hand, else the library).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    /// The command path (not the direct call), so what follows a command runs.
    static Response::ResponseCode command(Server_Player *player, const GameCommand &gc)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(gc, rc, ges);
        ges.sendToGame(player->getGame());
        return response;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameCommand gc;
        gc.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : -1);
        return command(player, gc);
    }

    static Response::ResponseCode pass(Server_Player *player)
    {
        GameCommand gc;
        gc.MutableExtension(Command_NextTurn::ext);
        return command(player, gc);
    }

    static int offersOn(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    static Server_Card *firstOffer(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode goTo(Server_Player *player, int phase)
    {
        GameCommand gc;
        gc.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        return command(player, gc);
    }

    static Response::ResponseCode move(Server_Player *player, const Server_Card *card, const char *from, const char *to)
    {
        GameCommand gc;
        auto *cmd = gc.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return command(player, gc);
    }

    /// A bear in @p player's hand, from the library when there is none yet.
    static Server_Card *bearInHand(Server_Player *player)
    {
        const auto held = [player]() -> Server_Card * {
            for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                if (card->getName() == QLatin1String("Test Bear")) {
                    return card;
                }
            }
            return nullptr;
        };
        const QList<Server_Card *> library = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < library.size() && !held(); ++i) {
            if (library[i]->getName() == QLatin1String("Test Bear")) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                    Response::RespOk);
                break;
            }
        }
        return held();
    }

    Server_Player *active() const
    {
        return players[game->getActivePlayer()];
    }

    Server_Player *another() const
    {
        return players[(game->getActivePlayer() + 1) % 2];
    }

    /// Main phase 1, with the trigger of @p name (@p owner's) waiting because the active player played a creature.
    void waitFor(Server_Player *owner, const QString &name = "Test Warden")
    {
        game->setActivePhase(3);
        put(owner, name, ZoneNames::TABLE);
        Server_Card *bear = bearInHand(active());
        ASSERT_NE(bear, nullptr);
        ASSERT_EQ(move(active(), bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        ASSERT_EQ(offersOn(owner), 1);
        forgetRefusals();
    }

    void forgetRefusals()
    {
        for (auto *ui : uis) {
            ui->refusals.clear();
            ui->refusedPlayers.clear();
        }
    }

    /// @p refused answered no, told the table once that @p card of @p owner waits, and moved nothing.
    void expectRefused(const std::function<Response::ResponseCode()> &refused,
                       Server_Player *asker,
                       const Server_Player *owner,
                       const std::string &card = "Test Warden")
    {
        const int phase = game->getActivePhase();
        const int turn = game->getActivePlayer();
        const int entries = game->nextUndoEntryId();
        forgetRefusals();
        EXPECT_EQ(refused(), Response::RespContextError);
        EXPECT_EQ(game->getActivePhase(), phase);
        EXPECT_EQ(game->getActivePlayer(), turn);
        EXPECT_EQ(game->nextUndoEntryId(), entries) << "a refused pass leaves nothing to undo";
        for (int i = 0; i < 2; ++i) {
            ASSERT_EQ(uis[i]->refusals.size(), 1);
            const Event_GameLogNotice &notice = uis[i]->refusals.first();
            EXPECT_EQ(uis[i]->refusedPlayers.first(), asker->getPlayerId());
            EXPECT_EQ(notice.card_name(), card);
            const QString reason = QString::fromStdString(notice.reason());
            EXPECT_TRUE(reason.contains(owner->getPlayerName() + "'s stack")) << notice.reason();
            EXPECT_TRUE(reason.contains("resolve it")) << notice.reason();
            EXPECT_TRUE(reason.contains("move it off the stack")) << notice.reason();
            EXPECT_EQ(reason.contains("a judge can pass anyway"), owner != asker) << notice.reason();
        }
    }

    /// Draws until the active player holds @p cards, a bear among them.
    Server_Player *activeWithHand(int cards)
    {
        Server_Player *player = active();
        EXPECT_NE(bearInHand(player), nullptr);
        GameEventStorage ges;
        player->drawCards(ges, qMax(0, cards - int(zone(player, ZoneNames::HAND)->getCards().size())));
        return player;
    }

    /// Resolves a delayed Phase$ Cleanup trigger onto the current turn, from the active player's hand.
    Server_Player *armDelayedCleanup()
    {
        Server_Player *player = active();
        EXPECT_EQ(resolve(player, put(player, "Test Linger", ZoneNames::STACK)), Response::RespOk);
        return player;
    }
};

TEST_F(PassWhileTriggerWaitsTest, EveryWayOfPassingIsRefusedUntilTheTriggerIsResolved)
{
    startGame();
    Server_Player *player = active();
    waitFor(player);
    expectRefused([&] { return goTo(player, 4); }, player, player); // the next step
    expectRefused([&] { return goTo(player, 9); }, player, player); // a later step
    expectRefused([&] { return pass(player); }, player, player);    // the turn

    ASSERT_EQ(resolve(player, firstOffer(player)), Response::RespOk);
    EXPECT_EQ(player->getLifeTotal(), 41);
    EXPECT_EQ(goTo(player, 4), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 4);
    EXPECT_EQ(pass(player), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, MovingTheTriggerOffTheStackLetsThePassThrough)
{
    startGame();
    Server_Player *player = active();
    waitFor(player);
    expectRefused([&] { return pass(player); }, player, player);
    ASSERT_EQ(move(player, firstOffer(player), ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(pass(player), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, ATriggerWithAnOpenQuestionStillWaitsAndIsClearedByHand)
{
    startGame();
    Server_Player *player = active();
    waitFor(player, "Test Riddle");
    ASSERT_EQ(resolve(player, firstOffer(player)), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(offersOn(player), 1);
    expectRefused([&] { return goTo(player, 4); }, player, player, "Test Riddle");
    ASSERT_EQ(move(player, firstOffer(player), ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(goTo(player, 4), Response::RespOk);
}

TEST_F(PassWhileTriggerWaitsTest, APassThatStopsForAPhaseTriggerGoesOnOnceItIsResolved)
{
    startGame();
    Server_Player *player = active();
    game->setActivePhase(3);
    put(player, "Test Herald", ZoneNames::TABLE);
    ASSERT_EQ(pass(player), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), 4) << "the pass stopped where the trigger was offered";
    ASSERT_EQ(offersOn(player), 1);
    expectRefused([&] { return pass(player); }, player, player, "Test Herald");
    ASSERT_EQ(resolve(player, firstOffer(player)), Response::RespOk);
    EXPECT_EQ(pass(player), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, AnotherPlayersTriggerIsNamedAsTheirs)
{
    startGame();
    Server_Player *player = active();
    Server_Player *owner = another();
    waitFor(owner);
    expectRefused([&] { return goTo(player, 4); }, player, owner);
    expectRefused([&] { return pass(player); }, player, owner);
    ASSERT_EQ(resolve(owner, firstOffer(owner)), Response::RespOk);
    EXPECT_EQ(pass(player), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, TheOwnerConcedingLetsThePassThrough)
{
    startGame();
    Server_Player *player = active();
    Server_Player *owner = another();
    waitFor(owner);
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(command(owner, concede), Response::RespOk);
    EXPECT_EQ(goTo(player, 4), Response::RespOk);
    EXPECT_EQ(pass(player), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, RemovingAnAbsentOwnerLetsThePassThrough)
{
    startGame();
    Server_Player *player = active();
    Server_Player *owner = another();
    waitFor(owner);
    ASSERT_TRUE(game->kickParticipant(owner->getPlayerId()));
    EXPECT_EQ(goTo(player, 4), Response::RespOk);
    EXPECT_EQ(pass(player), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, TheActivePlayerConcedingEndsTheirTurnWhateverWaits)
{
    startGame();
    Server_Player *player = active();
    Server_Player *owner = another();
    waitFor(owner);
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(command(player, concede), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, AJudgePassesAnyway)
{
    startGame(/*commanderRules=*/false, /*lastIsJudge=*/true);
    Server_Player *player = active();
    ASSERT_NE(player, players[2]);
    waitFor(player);
    EXPECT_EQ(goTo(players[2], 4), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 4);
    EXPECT_EQ(pass(players[2]), Response::RespOk);
    EXPECT_NE(active(), player);
    EXPECT_EQ(offersOn(player), 1) << "the trigger stays where it was";
}

TEST_F(PassWhileTriggerWaitsTest, AJudgeActingForThePlayerPassesAnyway)
{
    startGame(/*commanderRules=*/false, /*lastIsJudge=*/true);
    Server_Player *player = active();
    ASSERT_NE(player, players[2]);
    waitFor(player);
    const auto asJudge = [&](const GameCommand &inner) {
        GameCommand gc;
        auto *judge = gc.MutableExtension(Command_Judge::ext);
        judge->set_target_id(player->getPlayerId());
        *judge->add_game_command() = inner;
        return command(players[2], gc);
    };
    GameCommand step;
    step.MutableExtension(Command_SetActivePhase::ext)->set_phase(4);
    ASSERT_EQ(asJudge(step), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 4);
    GameCommand turn;
    turn.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(asJudge(turn), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, SpellsAndActivatedAbilitiesDoNotStopAPass)
{
    startGame();
    Server_Player *player = active();
    game->setActivePhase(3);
    const Server_Card *font = put(player, "Test Font", ZoneNames::TABLE);
    GameCommand gc;
    auto *activate = gc.MutableExtension(Command_ActivateAbility::ext);
    activate->set_card_id(font->getId());
    activate->set_ability_index(0);
    ASSERT_EQ(command(player, gc), Response::RespOk);
    ASSERT_EQ(offersOn(player), 1);
    put(player, "Test Linger", ZoneNames::STACK);
    EXPECT_EQ(goTo(player, 4), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 4);
}

TEST_F(PassWhileTriggerWaitsTest, APassInAHeldCleanupSaysWhatWaits)
{
    startGame();
    Server_Player *player = armDelayedCleanup();
    game->endTurnToCleanup();
    ASSERT_EQ(offersOn(player), 1);
    expectRefused([&] { return pass(player); }, player, player, "Test Linger");
    ASSERT_EQ(resolve(player, firstOffer(player)), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, KeepingAnOversizedHandWaitsForTheTriggerToo)
{
    startGame(/*commanderRules=*/true);
    Server_Player *player = activeWithHand(10);
    put(player, "Test Grief", ZoneNames::TABLE);
    game->endTurnToCleanup();
    ASSERT_EQ(game->handSizeHeldPlayer(), player->getPlayerId());
    ASSERT_EQ(move(player, bearInHand(player), ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offersOn(player), 1);
    GameCommand keep;
    keep.MutableExtension(Command_KeepHandSize::ext);
    expectRefused([&] { return command(player, keep); }, player, player, "Test Grief");
    ASSERT_EQ(resolve(player, firstOffer(player)), Response::RespOk);
    EXPECT_EQ(active(), player) << "the hand is still too large";
    EXPECT_EQ(command(player, keep), Response::RespOk);
    EXPECT_NE(active(), player);
}

TEST_F(PassWhileTriggerWaitsTest, DiscardingToHandSizeWaitsForTheDiscardTrigger)
{
    startGame(/*commanderRules=*/true);
    Server_Player *player = activeWithHand(8);
    put(player, "Test Grief", ZoneNames::TABLE);
    activeWithHand(8);
    ASSERT_EQ(zone(player, ZoneNames::HAND)->getCards().size(), 8);
    game->endTurnToCleanup();
    ASSERT_EQ(game->handSizeHeldPlayer(), player->getPlayerId());
    ASSERT_EQ(move(player, bearInHand(player), ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offersOn(player), 1);
    EXPECT_EQ(active(), player) << "the turn waits for the trigger";
    ASSERT_EQ(resolve(player, firstOffer(player)), Response::RespOk);
    EXPECT_NE(active(), player) << "and goes on by itself once it is dealt with";
}

} // namespace
