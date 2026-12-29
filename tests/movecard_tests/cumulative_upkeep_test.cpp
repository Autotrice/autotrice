/** @file cumulative_upkeep_test.cpp
 *  @brief K:Cumulative upkeep expands to an Upkeep trigger: age counter, then sacrifice unless the cost x counters is paid
 *         (KW-CUMULATIVE-UPKEEP). Scripts are made-up cards in Forge syntax plus real cards when FORGE_CARDSFOLDER is set.
 *  @ingroup Tests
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
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rules/unless_spec.h>
#include "game/server_mana.h"
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>


namespace
{
// The `RNG_Abstract *rng` global this test sets comes from the shared movecard test library.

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
    {"wall", "Name:Test Aging Wall\nManaCost:1\nTypes:Enchantment\nK:Cumulative upkeep:1 G\n"},
    {"hurt", "Name:Test Aching Wall\nManaCost:1\nTypes:Enchantment\nK:Cumulative upkeep:PayLife<1>:Pay 1 life.\n"},
    {"dark",
     "Name:Test Dark Wall\nManaCost:1\nTypes:Enchantment\nK:Cumulative upkeep:B PayLife<1>:Pay {B} and 1 life.\n"},
    {"pest", "Name:Test Pest Wall\nManaCost:1\nTypes:Enchantment\n"
             "K:Cumulative upkeep:AddCounter<1/P1P1/Creature/a creature>:Put a +1/+1 counter on a creature.\n"},
    {"coin", "Name:Test Coin Wall\nManaCost:1\nTypes:Enchantment\nK:Cumulative upkeep:FlipCoin<1>:Flip a coin.\n"},
    {"top", "Name:Test Top Wall\nManaCost:1\nTypes:Enchantment\n"
            "K:Cumulative upkeep:ExileFromTop<1/Card>:Exile the top card of your library.\n"},
    {"grab", "Name:Test Grab Wall\nManaCost:1\nTypes:Enchantment\n"
             "K:Cumulative upkeep:GainControl<1/Land.YouDontCtrl/land you don't control>:Gain control of a land.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aging Wall", "Test Aching Wall", "Test Dark Wall", "Mystic Remora", "Glacial Chasm",
                             "Test Pest Wall", "Test Coin Wall", "Test Top Wall", "Test Grab Wall", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CumulativeUpkeepTest : public ::testing::Test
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
    bool haveReal = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        QFile remora(folder + "/m/mystic_remora.txt");
        QFile chasm(folder + "/g/glacial_chasm.txt");
        if (!folder.isEmpty() && remora.open(QIODevice::ReadOnly) && chasm.open(QIODevice::ReadOnly)) {
            server.library.addScript("remora", QString::fromUtf8(remora.readAll()));
            server.library.addScript("chasm", QString::fromUtf8(chasm.readAll()));
            haveReal = true;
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
    Response::ResponseCode moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from,
                                   const char *to)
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

    Response::ResponseCode stackArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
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

    /// Answers whatever prompt is pending (the pay question, then a pick of a permanent) with option 0, until none is.
    void answerAll(Server_Player *player)
    {
        for (int guard = 0; game->getPendingResolve() && guard < 8; ++guard) {
            const PendingResolve *pending = game->getPendingResolve();
            Command_PromptResponse response;
            response.set_prompt_id(pending->promptId);
            response.add_option(0);
            GameEventStorage ges;
            ResponseContainer rc2(0);
            ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
            ges.sendToGame(game);
        }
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


TEST(CumulativeUpkeepParse, ExpandsToAnUpkeepTriggerWithAgeCounterThenSacrificeUnless)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:X\nTypes:Enchantment\nK:Cumulative upkeep:1 U U\nK:Cumulative upkeep:PayLife<2>:Pay 2 life.\nK:Flying\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].api, QStringLiteral("Phase"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Phase")), QStringLiteral("Upkeep"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidPlayer")), QStringLiteral("You"));
    const rules::ScriptAbility put =
        rules::ScriptAbility::parse(face.svars.value(face.triggers[0].param(QStringLiteral("Execute"))));
    EXPECT_EQ(put.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(put.param(QStringLiteral("CounterType")), QStringLiteral("AGE"));
    const rules::ScriptAbility pay = rules::ScriptAbility::parse(face.svars.value(put.param(QStringLiteral("SubAbility"))));
    EXPECT_EQ(pay.api, QStringLiteral("Sacrifice"));
    EXPECT_EQ(pay.param(QStringLiteral("UnlessCost")), QStringLiteral("1 U U"));
    EXPECT_NE(face.triggers[0].param(QStringLiteral("Execute")), face.triggers[1].param(QStringLiteral("Execute")));
    EXPECT_EQ(rules::ScriptAbility::parse(face.svars.value(rules::ScriptAbility::parse(
                  face.svars.value(face.triggers[1].param(QStringLiteral("Execute"))))
                  .param(QStringLiteral("SubAbility")))).param(QStringLiteral("UnlessCost")),
              QStringLiteral("PayLife<2>"));

    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 3);
    EXPECT_TRUE(support.keywordLines[0].parsed);
    EXPECT_TRUE(support.keywordLines[1].parsed);
    EXPECT_FALSE(support.keywordLines[2].parsed);
    // Both triggers are supported: S3a1 owes a life cost once for each age counter (PayLife<N> x counters).
    QList<rules::AbilitySupport> triggerSupport;
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (ability.source.startsWith(QStringLiteral("T:"))) {
            triggerSupport.append(ability);
        }
    }
    ASSERT_EQ(triggerSupport.size(), 2);
    EXPECT_TRUE(triggerSupport[0].reasons.isEmpty()) << triggerSupport[0].reasons.join(",").toStdString();
    EXPECT_TRUE(triggerSupport[1].reasons.isEmpty()) << triggerSupport[1].reasons.join(",").toStdString();
}

TEST(CumulativeUpkeepParse, PerCounterIsStrippedAndNeedsAManaCostForYou)
{
    using rules::UnlessSpec;
    const auto parse = [](const char *text) { return UnlessSpec::parse(rules::ScriptAbility::parse(text)); };
    UnlessSpec spec = parse("DB$ Sacrifice | Defined$ Self | UnlessCost$ 1 G | UnlessPayer$ You | UnlessPerCounter$ AGE");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.perCounter, QStringLiteral("AGE"));
    EXPECT_FALSE(UnlessSpec::stripped(rules::ScriptAbility::parse(
                     "DB$ Sacrifice | Defined$ Self | UnlessCost$ 1 | UnlessPerCounter$ AGE")).has(QStringLiteral("UnlessPerCounter")));
    EXPECT_FALSE(parse("DB$ Sacrifice | UnlessCost$ 1 | UnlessPayer$ TriggeredPlayer | UnlessPerCounter$ AGE").isSupported());
}

TEST_F(CumulativeUpkeepTest, AgeCounterEachUpkeepAndThePaymentScalesWithIt)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Aging Wall");
    ASSERT_NE(wall, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(ageOf(wall), 0) << "nothing happens before the offer resolves";
    floatMana(players[0], 'G', 5);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("x1"))) << game->getPendingResolve()->spec.text.toStdString();
    answer(players[0], 0);
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_EQ(pool(players[0], 'G'), 3) << "{1}{G} once";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));

    toNextUpkeepOfPlayerZero();
    floatMana(players[0], 'G', 4); // {1}{G} twice: the 3 left do not cover it
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("x2"))) << game->getPendingResolve()->spec.text.toStdString();
    answer(players[0], 0);
    EXPECT_EQ(ageOf(wall), 2);
    EXPECT_EQ(pool(players[0], 'G'), 0) << "{1}{G} twice";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));
}

TEST_F(CumulativeUpkeepTest, ManaAndLifeCostRepeatsWithTheAgeCounters)
{
    // t8-077: "Pay {B} and 1 life" is the whole cost once per age counter, mana included.
    startGame();
    Server_Card *wall = put(players[0], "Test Dark Wall");
    ASSERT_NE(wall, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    floatMana(players[0], 'B', 3);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("{B}, 1 life")))
        << game->getPendingResolve()->spec.text.toStdString();
    answer(players[0], 0);
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_EQ(pool(players[0], 'B'), 2) << "{B} once";
    EXPECT_EQ(players[0]->getLifeTotal(), 39) << "1 life once";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));

    toNextUpkeepOfPlayerZero();
    floatMana(players[0], 'B', 3); // the pool emptied between phases; 3 would cover one {B}, not two
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("{B}{B}, 2 life")))
        << game->getPendingResolve()->spec.text.toStdString();
    answer(players[0], 0);
    EXPECT_EQ(ageOf(wall), 2);
    EXPECT_EQ(pool(players[0], 'B'), 1) << "{B} twice of 3";
    EXPECT_EQ(players[0]->getLifeTotal(), 37) << "1 life twice";
}

TEST_F(CumulativeUpkeepTest, PayingTheScaledCostSpendsItAndUndoReturnsItAndTheCounter)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Aging Wall");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    floatMana(players[0], 'G', 2);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(players[0], 0);
    ASSERT_EQ(ageOf(wall), 1);
    ASSERT_EQ(pool(players[0], 'G'), 0);

    toNextUpkeepOfPlayerZero();
    floatMana(players[0], 'G', 4);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(players[0], 0);
    EXPECT_EQ(ageOf(wall), 2);
    EXPECT_EQ(pool(players[0], 'G'), 0) << "{1}{G} for each of two age counters";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));

    undoResolve(players[0]);
    EXPECT_EQ(ageOf(wall), 1) << "the new age counter goes";
    EXPECT_EQ(pool(players[0], 'G'), 4) << "the mana comes back";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));
    EXPECT_EQ(offers(players[0]).size(), 1) << "the offer is back";
}

TEST_F(CumulativeUpkeepTest, DecliningSacrificesAndUndoBringsItBackWhole)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Aging Wall");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    floatMana(players[0], 'G', 2);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(players[0], 1);
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, wall));
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Aging Wall"), 1);
    EXPECT_EQ(pool(players[0], 'G'), 2) << "declining spends nothing";

    undoResolve(players[0]);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Aging Wall"), 1);
    Server_Card *back = zone(players[0], ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(ageOf(back), 0) << "restored with the counters it had";
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(CumulativeUpkeepTest, OnlyTheControllersUpkeepTriggers)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk);
    Server_Card *wall = put(players[0], "Test Aging Wall");
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(phaseCmd(players[1], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
    EXPECT_EQ(ageOf(wall), 0);
}

TEST_F(CumulativeUpkeepTest, ALifeCostIsOwedOncePerAgeCounterAndUndoReturnsIt)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Aching Wall");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("1 life")))
        << game->getPendingResolve()->spec.text.toStdString();
    answer(players[0], 0);
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), 39);

    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("2 life")))
        << game->getPendingResolve()->spec.text.toStdString();
    answer(players[0], 0);
    EXPECT_EQ(ageOf(wall), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 37) << "1 life for each of two age counters";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));

    undoResolve(players[0]);
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), 39) << "the life comes back";
}

// t8-644: a counter put on another permanent is paid once per age counter, each time with its own pick.
TEST_F(CumulativeUpkeepTest, ACounterOnAnotherPermanentIsPaidOncePerAgeCounter)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Pest Wall");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(wall && bear);
    const auto bonus = [&bear]() {
        const int id = bear->counterIdForType(QStringLiteral("P1P1"));
        return id < 0 ? 0 : bear->getCounter(id);
    };
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    if (game->getPendingResolve()) {
        answer(players[0], 0);
    }
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_EQ(bonus(), 1) << "one age counter, one +1/+1 counter";

    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    if (game->getPendingResolve()) {
        answer(players[0], 0);
    }
    EXPECT_EQ(ageOf(wall), 2);
    EXPECT_EQ(bonus(), 3) << "two age counters: two more +1/+1 counters";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));

    undoResolve(players[0]);
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_EQ(bonus(), 1) << "undo takes both back as one unit";
}

// t8-319: the upkeep cost is flipping a coin; flipping pays it, so the permanent stays and the flip undoes with it.
TEST_F(CumulativeUpkeepTest, FlippingACoinPaysTheUpkeepAndUndoes)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Coin Wall");
    ASSERT_NE(wall, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    if (game->getPendingResolve()) {
        answer(players[0], 0);
    }
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));
    undoResolve(players[0]);
    EXPECT_EQ(ageOf(wall), 0);
}

// t8-319: the upkeep cost is exiling the top card of the library, once per age counter.
TEST_F(CumulativeUpkeepTest, ExilingTheTopCardPaysTheUpkeepPerAgeCounter)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Top Wall");
    ASSERT_NE(wall, nullptr);
    const int start = zone(players[0], ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    if (game->getPendingResolve()) {
        answer(players[0], 0);
    }
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), start - 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    if (game->getPendingResolve()) {
        answer(players[0], 0);
    }
    EXPECT_EQ(ageOf(wall), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 3) << "one card for each of two age counters";
    undoResolve(players[0]);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
}

// t8-319: the upkeep cost is gaining control of a land the payer does not control.
TEST_F(CumulativeUpkeepTest, GainingControlOfALandPaysTheUpkeepAndUndoes)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Grab Wall");
    Server_Card *land = put(players[1], "Forest");
    ASSERT_TRUE(wall && land);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    if (game->getPendingResolve()) {
        answer(players[0], 0);
    }
    EXPECT_EQ(ageOf(wall), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, wall));
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the lone land is taken without a second question";
    bool taken = false;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        taken = taken || card->getName() == QStringLiteral("Forest");
    }
    EXPECT_TRUE(taken) << "the opponent's land is now under the payer's control";
}

// t8-319: with two age counters each pick takes a different land, so the payer ends up with all three.
TEST_F(CumulativeUpkeepTest, GainingControlIsPaidOncePerAgeCounterWithDifferentLands)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Grab Wall");
    ASSERT_NE(wall, nullptr);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(put(players[1], "Forest"), nullptr);
    }
    const auto forestsOf = [this](int who) {
        int count = 0;
        for (const Server_Card *card : zone(players[who], ZoneNames::TABLE)->getCards()) {
            count += card->getName() == QStringLiteral("Forest") ? 1 : 0;
        }
        return count;
    };
    const auto payUpkeep = [this]() {
        ASSERT_EQ(offers(players[0]).size(), 1);
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
        answerAll(players[0]);
    };
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    payUpkeep();
    EXPECT_EQ(forestsOf(0), 1);
    toNextUpkeepOfPlayerZero();
    payUpkeep();
    EXPECT_EQ(ageOf(wall), 2);
    EXPECT_EQ(forestsOf(0), 3) << "two age counters take two different lands";
    EXPECT_EQ(forestsOf(1), 0);
}

// t8-319: two age counters owe two lands; with only one left the cost can't be paid and the permanent is sacrificed.
TEST_F(CumulativeUpkeepTest, GainingControlNeedsAsManyLandsAsAgeCounters)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Grab Wall");
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(put(players[1], "Forest"), nullptr);
    ASSERT_NE(put(players[1], "Forest"), nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answerAll(players[0]);
    ASSERT_EQ(ageOf(wall), 1);
    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answerAll(players[0]);
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, wall)) << "one land left for two age counters: not payable";
}

TEST_F(CumulativeUpkeepTest, ALifeCostDeclinedSacrificesAndLosesNoLife)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Aching Wall");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(players[0], 1);
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, wall));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(CumulativeUpkeepTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *wall = put(players[0], "Test Aging Wall");
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(ageOf(wall), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(CumulativeUpkeepTest, RealCardMysticRemora)
{
    if (!haveReal) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *remora = put(players[0], "Mystic Remora");
    ASSERT_NE(remora, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    int upkeepOffers = 0;
    Server_Card *upkeep = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        if (offer->getOfferedTriggerSource() == remora) {
            ++upkeepOffers;
            upkeep = offer;
        }
    }
    ASSERT_EQ(upkeepOffers, 1);
    floatMana(players[0], 'G', 2);
    ASSERT_EQ(resolveCmd(players[0], upkeep), Response::RespOk);
    answer(players[0], 0);
    EXPECT_EQ(ageOf(remora), 1);
    EXPECT_EQ(pool(players[0], 'G'), 1) << "{1} once";

    toNextUpkeepOfPlayerZero();
    for (Server_Card *offer : offers(players[0])) {
        if (offer->getOfferedTriggerSource() == remora) {
            upkeep = offer;
        }
    }
    ASSERT_EQ(resolveCmd(players[0], upkeep), Response::RespOk);
    answer(players[0], 1);
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, remora)) << "declined: sacrificed";
}

TEST_F(CumulativeUpkeepTest, RealCardWithALifeCostPaysItPerCounter)
{
    if (!haveReal) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *chasm = put(players[0], "Glacial Chasm");
    ASSERT_NE(chasm, nullptr);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    Server_Card *upkeep = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        if (offer->getOfferedTriggerSource() == chasm) {
            upkeep = offer;
        }
    }
    ASSERT_NE(upkeep, nullptr);
    ASSERT_EQ(resolveCmd(players[0], upkeep), Response::RespOk);
    answer(players[0], 0);
    EXPECT_EQ(ageOf(chasm), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "2 life once";
}

} // namespace
