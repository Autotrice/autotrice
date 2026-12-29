/** @file trigger_gates_test.cpp
 *  @brief TRIGGER-GATES-2: Phase triggers from the graveyard, "End Of Turn" spelling, Player.Opponent, and the werewolf
 *         transform conditions (no spells / two or more spells cast last turn). Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The shared `RNG_Abstract *rng = nullptr;` comes from the test group (movecard_rng.cpp).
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
    {"wolfling", "Name:Test Wolfling\nManaCost:1\nTypes:Creature Human Werewolf\nPT:1/1\n"
                 "T:Mode$ Phase | Phase$ Upkeep | WerewolfTransformCondition$ True | TriggerZones$ Battlefield | "
                 "Execute$ TrigDraw\n"
                 "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"packhound", "Name:Test Packhound\nManaCost:1\nTypes:Creature Werewolf\nPT:2/2\n"
                  "T:Mode$ Phase | Phase$ Upkeep | WerewolfUntransformCondition$ True | TriggerZones$ Battlefield | "
                  "Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"ghoul", "Name:Test Ghoul\nManaCost:1\nTypes:Creature Zombie\nPT:1/1\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Graveyard | Execute$ TrigDraw\n"
              "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"sentry", "Name:Test Sentry\nManaCost:1\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ Phase | Phase$ End Of Turn | ValidPlayer$ Player.Opponent | TriggerZones$ Battlefield | "
               "Execute$ TrigDraw\n"
               "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:1\nTypes:Instant\nA:SP$ Draw | Cost$ 1 | Defined$ You | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // H9a: an intervening-if on a counter count (`counters_LT2_AGE`) and on your team's creatures (`YourTeamCtrl`).
    {"sapling", "Name:Test Sapling\nManaCost:1\nTypes:Creature Treefolk\nPT:1/1\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                "IsPresent$ Card.Self+counters_LT2_AGE | Execute$ TrigDraw\n"
                "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    // H9a: `attackedThisCombat` / `blockedThisCombat` read from the combat state at the end of combat step.
    {"clockwork", "Name:Test Clockwork\nManaCost:1\nTypes:Artifact Creature Bird\nPT:2/2\n"
                  "T:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ Player | TriggerZones$ Battlefield | "
                  "IsPresent$ Card.Self+attackedThisCombat,Card.Self+blockedThisCombat | Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"drummer",
     "Name:Test Drummer\nManaCost:1\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
     "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"squire", "Name:Test Squire\nManaCost:1\nTypes:Creature Warrior\nPT:1/1\n"
               "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
               "IsPresent$ Warrior.Other+YourTeamCtrl | Execute$ TrigDraw\n"
               "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    // P5c: CheckSVar$ on an AttackersDeclared trigger, read from the board when the attackers are confirmed.
    {"wardrum", "Name:Test War Drum\nManaCost:1\nTypes:Artifact\n"
                "T:Mode$ AttackersDeclared | AttackingPlayer$ You | CheckSVar$ X | SVarCompare$ GE2 | "
                "Execute$ TrigDraw\n"
                "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\nSVar:X:Count$Valid Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Wolfling", "Test Packhound", "Test Ghoul", "Test Sentry", "Test Sapling", "Test Squire", "Test Squire",
          "Test Clockwork", "Test Clockwork", "Test Drummer", "Test Bolt", "Test Bolt", "Test War Drum"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerGatesTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode
    stackArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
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

    /// Puts @p name on the battlefield outside any command.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        return place(player, name, ZoneNames::TABLE);
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Passes the turn round the table back to player 0 and moves to their upkeep.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    static int ageOf(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("AGE"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    int pool(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    /// Answers the pending UnlessPay prompt: option 0 pays, 1 declines.
    void answer(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }
};

} // namespace

/// The offer a card's Phase trigger put on its controller's stack, or nullptr.
static Server_Card *offerFrom(Server_Player *player, const Server_Card *source)
{
    for (Server_Card *offer : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == source) {
            return offer;
        }
    }
    return nullptr;
}

/// How many offers of @p source's triggers sit on the stack (earlier offers stay until resolved).
static int offerCount(Server_Player *player, const Server_Card *source)
{
    int n = 0;
    for (Server_Card *offer : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == source ? 1 : 0;
    }
    return n;
}

TEST_F(TriggerGatesTest, GraveyardWatcherOffersOnYourUpkeepOnlyFromItsZone)
{
    startGame();
    Server_Card *ghoul = place(players[0], "Test Ghoul", ZoneNames::GRAVE);
    Server_Card *onTable = place(players[0], "Test Wolfling", ZoneNames::TABLE);
    ASSERT_NE(ghoul, nullptr);
    ASSERT_NE(onTable, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_NE(offerFrom(players[0], ghoul), nullptr) << "TriggerZones$ Graveyard watches from the graveyard";
}

TEST_F(TriggerGatesTest, GraveyardTriggerDoesNotFireFromTheBattlefield)
{
    startGame();
    Server_Card *ghoul = put(players[0], "Test Ghoul");
    ASSERT_NE(ghoul, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offerFrom(players[0], ghoul), nullptr);
}

TEST_F(TriggerGatesTest, EndOfTurnSpellingAndOpponentFilter)
{
    startGame();
    Server_Card *sentry = put(players[0], "Test Sentry");
    ASSERT_NE(sentry, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 10), Response::RespOk);
    EXPECT_EQ(offerFrom(players[0], sentry), nullptr) << "your own end step is not an opponent's";
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(phaseCmd(players[1], 10), Response::RespOk);
    EXPECT_NE(offerFrom(players[0], sentry), nullptr) << "an opponent's end step";
}

TEST_F(TriggerGatesTest, WerewolfConditionsFollowLastTurnsSpells)
{
    startGame();
    Server_Card *wolf = put(players[0], "Test Wolfling");
    Server_Card *hound = put(players[0], "Test Packhound");
    ASSERT_NE(wolf, nullptr);
    ASSERT_NE(hound, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], wolf), 1) << "no spells were cast last turn";
    EXPECT_EQ(offerCount(players[0], hound), 0);

    // Two spells this turn: the next upkeep untransforms, and does not transform.
    for (int i = 0; i < 2; ++i) {
        Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
        ASSERT_NE(bolt, nullptr);
        ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    }
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(phaseCmd(players[1], 1), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], wolf), 1) << "spells were cast last turn";
    EXPECT_EQ(offerCount(players[0], hound), 1) << "a player cast two spells last turn";

    // One spell is neither.
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(nextTurnCmd(players[1]), Response::RespOk);
    ASSERT_EQ(phaseCmd(players[2], 1), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], wolf), 1);
    EXPECT_EQ(offerCount(players[0], hound), 1);

    // A quiet turn: back to transforming.
    ASSERT_EQ(nextTurnCmd(players[2]), Response::RespOk);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], wolf), 2);
    EXPECT_EQ(offerCount(players[0], hound), 1);
}

TEST_F(TriggerGatesTest, AutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *wolf = put(players[0], "Test Wolfling");
    ASSERT_NE(wolf, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offerFrom(players[0], wolf), nullptr);
}

TEST_F(TriggerGatesTest, CounterCountBelowGateOffersOnlyWhileUnderTheLimit)
{
    startGame();
    Server_Card *sapling = put(players[0], "Test Sapling");
    ASSERT_NE(sapling, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], sapling), 1) << "no age counters: fewer than two";
    (void)sapling->setCounterByType(QStringLiteral("AGE"), 2);
    toNextUpkeepOfPlayerZero();
    EXPECT_EQ(offerCount(players[0], sapling), 1) << "two age counters: the gate fails, no new offer";
    (void)sapling->setCounterByType(QStringLiteral("AGE"), 1);
    toNextUpkeepOfPlayerZero();
    EXPECT_EQ(offerCount(players[0], sapling), 2) << "one age counter: fewer than two again";
}

TEST_F(TriggerGatesTest, YourTeamCtrlReadsAsYourOwnCreatures)
{
    startGame();
    Server_Card *squire = put(players[0], "Test Squire");
    Server_Card *foe = put(players[1], "Test Squire");
    ASSERT_NE(squire, nullptr);
    ASSERT_NE(foe, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], squire), 0) << "an opponent's Warrior is not on your team";
    Server_Card *ally = put(players[0], "Test Squire");
    ASSERT_NE(ally, nullptr);
    toNextUpkeepOfPlayerZero();
    // G1a: both Warriors' triggers share one grouped token (its source is the first), with a member each.
    EXPECT_EQ(offerCount(players[0], squire), 1) << "another Warrior you control";
    int members = 0;
    for (Server_Card *offer : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        members += offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == squire ? offer->getOfferCount() : 0;
    }
    EXPECT_EQ(members, 2) << "the ally's trigger is the second member";
}

TEST_F(TriggerGatesTest, AttackedOrBlockedThisCombatGatesTheEndOfCombatOffer)
{
    startGame();
    Server_Card *idle = put(players[0], "Test Clockwork");
    Server_Card *attacker = put(players[0], "Test Clockwork");
    Server_Card *blocker = put(players[1], "Test Clockwork");
    Server_Card *bystander = put(players[1], "Test Clockwork");
    ASSERT_NE(idle, nullptr);
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(blocker, nullptr);
    ASSERT_NE(bystander, nullptr);
    for (Server_Card *card : {idle, attacker, blocker, bystander}) {
        card->setSummoningSick(false);
    }
    // The end of combat step is offered once a turn, so the idle watchers below stand for "nobody took part".
    ASSERT_EQ(phaseCmd(players[0], 5), Response::RespOk);
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(attacker->getId());
        cmd.set_defender_player_id(players[1]->getPlayerId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(phaseCmd(players[0], 6), Response::RespOk);
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacker->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    EXPECT_TRUE(attacker->getAttacking());
    Server_Card *drummer = put(players[0], "Test Drummer");
    ASSERT_NE(drummer, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 7), Response::RespOk);
    ASSERT_EQ(phaseCmd(players[0], 8), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], drummer), 1) << "ungated end of combat trigger offers at all";
    EXPECT_EQ(offerCount(players[0], attacker), 1) << "it attacked this combat";
    EXPECT_EQ(offerCount(players[1], blocker), 1) << "it blocked this combat";
    EXPECT_EQ(offerCount(players[0], idle), 0) << "it did neither";
    EXPECT_EQ(offerCount(players[1], bystander), 0) << "it did neither";
}

// P5c: an AttackersDeclared trigger's CheckSVar$ is measured when the attackers are confirmed.
TEST_F(TriggerGatesTest, AttackersDeclaredCheckSVarBelowTheGateOffersNothing)
{
    startGame();
    Server_Card *drum = put(players[0], "Test War Drum");
    Server_Card *attacker = put(players[0], "Test Clockwork");
    ASSERT_NE(drum, nullptr);
    ASSERT_NE(attacker, nullptr);
    attacker->setSummoningSick(false);
    ASSERT_EQ(phaseCmd(players[0], 5), Response::RespOk);
    Command_DeclareAttacker cmd;
    cmd.set_card_id(attacker->getId());
    cmd.set_defender_player_id(players[1]->getPlayerId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], drum), 0) << "one creature you control is below GE2";
}

TEST_F(TriggerGatesTest, AttackersDeclaredCheckSVarAtTheGateOffers)
{
    startGame();
    Server_Card *drum = put(players[0], "Test War Drum");
    Server_Card *attacker = put(players[0], "Test Clockwork");
    Server_Card *bystander = put(players[0], "Test Clockwork");
    ASSERT_NE(drum, nullptr);
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(bystander, nullptr);
    attacker->setSummoningSick(false);
    ASSERT_EQ(phaseCmd(players[0], 5), Response::RespOk);
    Command_DeclareAttacker cmd;
    cmd.set_card_id(attacker->getId());
    cmd.set_defender_player_id(players[1]->getPlayerId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], drum), 1) << "two creatures you control reach GE2";
}
