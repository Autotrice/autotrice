/** @file t8_679_conditions_branches_and_amounts_after_an_earli_v2_rest_test.cpp
 *  @brief A Branch whose condition reads whether its target was dealt noncombat damage this turn.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"soldier", "Name:Test Soldier\nManaCost:1 G\nTypes:Creature Soldier\nPT:1/1\n"},
    {"faramir",
     "Name:Test Faramir\nManaCost:2 W U\nTypes:Legendary Creature Human Noble\nPT:3/3\n"
     "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigChooseOpp\n"
     "SVar:TrigChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Opponent | SubAbility$ DBDelayTrig\n"
     "SVar:DBDelayTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player.IsTriggerRemembered "
     "| "
     "RememberObjects$ ChosenPlayer | SubAbility$ DBCleanup | Execute$ TrigBranch\n"
     "SVar:TrigBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBToken "
     "| "
     "FalseSubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw\n"
     "SVar:DBToken:DB$ Token | TokenScript$ w_1_1_human_soldier | TokenAmount$ 3\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearChosenPlayer$ True\n"
     "SVar:X:PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Faramir", "main");
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Soldier", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class FaramirBranchTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript(
            "w_1_1_human_soldier",
            "Name:Human Soldier Token\nColors:white\nTypes:Creature Human Soldier\nPT:1/1\nOracle:\n");
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_zone(source->getZone() ? source->getZone()->getName().toStdString() : "table");
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers the open question with the option for card @p cardId.
    Response::ResponseCode answerPending(Server_Player *player, int cardId, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == cardId) {
                cmd.add_option(i);
                ResponseContainer rc(0);
                return player->cmdPromptResponse(cmd, rc, ges);
            }
        }
        ADD_FAILURE() << "card " << cardId << " is not an option";
        return Response::RespContextError;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// The gap records written so far, as `code: detail`, for a failing expectation.
    QStringList gaps() const
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            out << gap.code + QStringLiteral(": ") + gap.detail;
        }
        return out;
    }

    /// The reason of a RESOLVE_REFUSED notice in @p ges, empty when the resolve was not refused.
    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

namespace
{
int offersOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

Server_Card *firstOffer(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

int tokens(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getName() == "Human Soldier Token" ? 1 : 0;
    }
    return n;
}
} // namespace

/// Faramir's end step trigger and its delayed trigger at the opponent's end step; @p attacked says whether the
/// opponent attacked the controller in between.
class FaramirScenario : public FaramirBranchTest
{
protected:
    void run(bool attacked, int &handBefore, int &handAfter, int &tokensAfter)
    {
        startGame();
        put(players[0], "Test Faramir");
        game->setActivePlayer(0);
        game->setActivePhase(10);
        ASSERT_EQ(offersOn(players[0]), 1);
        GameEventStorage first;
        ASSERT_EQ(resolve(players[0], firstOffer(players[0]), first), Response::RespOk)
            << refusalOf(first).toStdString();
        // the caster picks the opponent
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameEventStorage pick;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, pick), Response::RespOk);
        ASSERT_EQ(game->getPendingResolve(), nullptr);
        ASSERT_EQ(game->getEffectStatics().size(), 1) << gaps().join(" | ").toStdString();
        game->setActivePlayer(1);
        game->setActivePhase(1);
        if (attacked) {
            game->noteAttackedPlayer({1, 0}, players[0]->getPlayerId(), true, players[1]->getPlayerId(), true);
        }
        game->setActivePhase(10);
        ASSERT_EQ(offersOn(players[0]), 1);
        handBefore = handSize(players[0]);
        GameEventStorage second;
        ASSERT_EQ(resolve(players[0], firstOffer(players[0]), second), Response::RespOk)
            << refusalOf(second).toStdString();
        handAfter = handSize(players[0]);
        tokensAfter = tokens(players[0]);
    }
};

TEST_F(FaramirScenario, OpponentDidNotAttackYouDrawsACard)
{
    int before = 0, after = 0, made = 0;
    run(false, before, after, made);
    EXPECT_EQ(after, before + 1);
    EXPECT_EQ(made, 0);
}

TEST_F(FaramirScenario, OpponentAttackedYouMakesThreeSoldiers)
{
    int before = 0, after = 0, made = 0;
    run(true, before, after, made);
    EXPECT_EQ(after, before);
    EXPECT_EQ(made, 3);
}
