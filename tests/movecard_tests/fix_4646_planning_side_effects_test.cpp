/**
 * @file fix_4646_planning_side_effects_test.cpp
 * @brief #4646: planning a resolve must not leave anything behind when it pauses at a prompt. The trigger events
 *        (FacesDilemma, GiveGift), the "chooses at random" chat line and the optional-cost answer are only
 *        recorded when the resolve commits.
 * @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Two choices in a row: the first answer is planned while the second question is still open.
    {"twochoice", "Name:Test Two Dilemmas\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ GenericChoice | Choices$ DBGain,DBDrain | SubAbility$ DBSecond\n"
                  "SVar:DBSecond:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                  "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"dilemmawatch", "Name:Test Dilemma Watch\nManaCost:1 W\nTypes:Enchantment\n"
                     "T:Mode$ FacesDilemma | ValidPlayer$ You | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // A random Charm whose modes each ask a question afterwards.
    {"randomask", "Name:Test Random Asker\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ Charm | Choices$ ModeA,ModeB | Random$ True\n"
                  "SVar:ModeA:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                  "SVar:ModeB:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                  "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    // The optional-cost question, then a choice.
    {"gainask", "Name:Test Blight Asker\nManaCost:G\nTypes:Instant\n"
                "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | Cost$ Blight<1> | "
                "Description$ You may blight 1.\n"
                "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBBonus\n"
                "SVar:DBBonus:DB$ GainLife | LifeAmount$ 4 | Condition$ OptionalCost | ConditionOptionalPaid$ True | "
                "SubAbility$ DBChoice\n"
                "SVar:DBChoice:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"giftwatch", "Name:Test Gift Watcher\nManaCost:2\nTypes:Creature Hamster Citizen\nPT:2/3\n"
                  "T:Mode$ GiveGift | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw\n"},
    // A gift spell that asks a question after the gift is given.
    {"giftask", "Name:Test Gift Asker\nManaCost:1 U\nTypes:Sorcery\nK:Gift\n"
                "SVar:GiftAbility:DB$ Draw | Defined$ Promised | NumCards$ 1\n"
                "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBChoice\n"
                "SVar:DBChoice:DB$ GenericChoice | Choices$ DBGain,DBDrain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Two Dilemmas", "Test Dilemma Watch", "Test Random Asker", "Test Blight Asker",
                             "Test Gift Watcher", "Test Gift Asker"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlanningSideEffectsTest : public ::testing::Test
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
                move.set_card_id(index);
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

    /// Runs @p command through the command path (so noted events are offered) and returns the chat lines it said.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command, QStringList *said = nullptr)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (said && event.HasExtension(Event_GameSay::ext)) {
                said->append(QString::fromStdString(event.GetExtension(Event_GameSay::ext).message()));
            }
        }
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, QStringList *said = nullptr)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command, said);
    }

    /// Answers the open prompt with @p option (negative cancels it).
    Response::ResponseCode answer(Server_Player *player, int option, QStringList *said = nullptr)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (pending == nullptr) {
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        if (option < 0) {
            cmd->set_cancel(true);
        } else {
            cmd->add_option(static_cast<unsigned>(option));
        }
        return send(player, command, said);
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

    static int countRandom(const QStringList &said)
    {
        int n = 0;
        for (const QString &line : said) {
            n += line.contains(QStringLiteral("at random")) ? 1 : 0;
        }
        return n;
    }
};

// The first choice's dilemma is not offered while the second question is open; both are offered once it commits.
TEST_F(PlanningSideEffectsTest, ADilemmaIsNotOfferedWhileTheResolveIsPaused)
{
    startGame();
    place(players[0], "Test Dilemma Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Two Dilemmas", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the first choice asks";
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the second choice asks";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the first answer is only planned, nothing was chosen yet";
    EXPECT_FALSE(game->hasPendingTriggerEvents());
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    int members = 0;
    for (const Server_Card *offer : offers(players[0])) {
        members += offer->getOfferCount();
    }
    EXPECT_EQ(members, 2) << "one dilemma per choice, each offered once";
}

// Cancelling the second question leaves no dilemma behind.
TEST_F(PlanningSideEffectsTest, CancellingLeavesNoDilemma)
{
    startGame();
    place(players[0], "Test Dilemma Watch", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Two Dilemmas", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], -1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_FALSE(game->hasPendingTriggerEvents());
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

// The random pick is announced when the resolve commits, not while its mode's question is open, and only once.
TEST_F(PlanningSideEffectsTest, TheRandomPickIsAnnouncedOnlyOnCommit)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Random Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    QStringList saidAtResolve;
    ASSERT_EQ(resolve(players[0], spell, &saidAtResolve), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the picked mode asks";
    EXPECT_EQ(countRandom(saidAtResolve), 0) << "nothing is said while the resolve is paused";
    QStringList saidAtAnswer;
    ASSERT_EQ(answer(players[0], 0, &saidAtAnswer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countRandom(saidAtAnswer), 1) << "the pick is announced once, when the resolve happens";
}

// A cancelled random resolve says nothing.
TEST_F(PlanningSideEffectsTest, ACancelledRandomPickIsNotAnnounced)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Random Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    QStringList said;
    ASSERT_EQ(resolve(players[0], spell, &said), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], -1, &said);
    EXPECT_EQ(countRandom(said), 0);
}

// The optional-cost answer stays off the card while a later question is open, and undo takes it back off.
TEST_F(PlanningSideEffectsTest, TheOptionalCostAnswerIsNotKeptWhilePaused)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Blight Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "was the cost paid?";
    ASSERT_EQ(answer(players[0], 0), Response::RespOk); // paid
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the choice asks";
    EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "the answer is only planned";
    ASSERT_EQ(answer(players[0], -1), Response::RespOk);
    EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "cancelled: nothing changed";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 48) << "+1, +4 for the paid cost, +3";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::GRAVE)); // leaving the stack clears the answer
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(spell->getOptionalCostPaid(), -1) << "undo restores the unanswered state";
}

// The gift is not given (no GiveGift offer) while the spell's later question is open.
TEST_F(PlanningSideEffectsTest, GiveGiftIsNotOfferedWhilePaused)
{
    startGame();
    place(players[0], "Test Gift Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Gift Asker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setGiftPromisedTo(players[1]->getPlayerId());
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the choice asks";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the gift is only planned";
    EXPECT_FALSE(game->hasPendingTriggerEvents());
    ASSERT_EQ(answer(players[0], 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offers(players[0]).size(), 1) << "given once the resolve commits";
}

} // namespace
