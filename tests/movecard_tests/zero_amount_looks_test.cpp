/**
 * @file zero_amount_looks_test.cpp
 * @brief Scry, Surveil and Manifest with a computed amount of 0 do nothing; Incubate 0 makes its token without counters.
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

#include <QList>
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
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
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
    {"scry_watcher", "Name:Test Scry Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"surveil_watcher", "Name:Test Surveil Watcher\nManaCost:2\nTypes:Artifact\n"
                        "T:Mode$ Surveil | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                        "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"opp_scry_watcher", "Name:Test Opp Scry Watcher\nManaCost:2\nTypes:Artifact\n"
                         "T:Mode$ Scry | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"scryzero", "Name:Test Scry Zero\nManaCost:1\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ X | SubAbility$ DBDraw\nSVar:X:Number$2/Minus.2\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"scrytwo", "Name:Test Scry Two\nManaCost:1\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ X | SubAbility$ DBDraw\nSVar:X:Number$2\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"scryneg", "Name:Test Scry Neg\nManaCost:1\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ X | SubAbility$ DBDraw\nSVar:X:Number$1/Minus.3\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"surveilzero", "Name:Test Surveil Zero\nManaCost:1\nTypes:Sorcery\nA:SP$ Surveil | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$2/Minus.2\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"surveiltwo", "Name:Test Surveil Two\nManaCost:1\nTypes:Sorcery\nA:SP$ Surveil | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$2\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"surveilneg", "Name:Test Surveil Neg\nManaCost:1\nTypes:Sorcery\nA:SP$ Surveil | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$1/Minus.3\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"manifestzero", "Name:Test Manifest Zero\nManaCost:1\nTypes:Sorcery\nA:SP$ Manifest | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$2/Minus.2\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"manifesttwo", "Name:Test Manifest Two\nManaCost:1\nTypes:Sorcery\nA:SP$ Manifest | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$2\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"manifestneg", "Name:Test Manifest Neg\nManaCost:1\nTypes:Sorcery\nA:SP$ Manifest | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$1/Minus.3\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"incubatezero", "Name:Test Incubate Zero\nManaCost:1\nTypes:Sorcery\nA:SP$ Incubate | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$2/Minus.2\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"incubatetwo", "Name:Test Incubate Two\nManaCost:1\nTypes:Sorcery\nA:SP$ Incubate | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$2\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"incubateneg", "Name:Test Incubate Neg\nManaCost:1\nTypes:Sorcery\nA:SP$ Incubate | Amount$ X | SubAbility$ DBDraw\nSVar:X:Number$1/Minus.3\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Scry Watcher", "Test Surveil Watcher", "Test Scry Zero", "Test Scry Two", "Test Scry Neg", "Test Surveil Zero", "Test Surveil Two", "Test Surveil Neg", "Test Manifest Zero", "Test Manifest Two", "Test Manifest Neg", "Test Incubate Zero", "Test Incubate Two", "Test Incubate Neg"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZeroAmountLooksTest : public ::testing::Test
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
        server.library.addTokenScript("incubator_c_0_0_a_phyrexian", R"(Name:Incubator Token
ManaCost:no cost
Types:Artifact Incubator
A:AB$ SetState | Cost$ 2 | Mode$ Transform | SpellDescription$ Transform this token.
AlternateMode:DoubleFaced
Oracle:

ALTERNATE

Name:Phyrexian Token
ManaCost:no cost
Types:Artifact Creature Phyrexian
PT:0/0
Oracle:
)");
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
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    Response::ResponseCode flipCmd(Server_Player *player, Server_Card *card, bool faceDown)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(faceDown);
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p card from hand to graveyard.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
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

    static QList<Server_Card *> triggerOffers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Resolves @p card on the stack and answers an open pick prompt (the scry or surveil) with nothing chosen.
    void resolveAndAnswerLook(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        Event_PromptRequest request;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                request = event.GetExtension(Event_PromptRequest::ext);
            }
        }
        ASSERT_NE(request.prompt().prompt_id(), 0u) << "the look asks which cards to move";
        ges.sendToGame(game);
        GameCommand answer;
        answer.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(request.prompt().prompt_id());
        GameEventStorage done;
        ASSERT_EQ(player->processGameCommand(answer, rc, done), Response::RespOk);
        done.sendToGame(game);
    }

    /// Activates ability @p index of @p card and resolves the ability on the stack.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
    }

    Response::ResponseCode setCounterCmd(Server_Player *player, Server_Card *card, int counterId, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_id(counterId);
        cmd->set_counter_value(value);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }
    Event_PromptRequest resolveForPrompt(Server_Player *player, Server_Card *spell, Response::ResponseCode *code);
    static QList<int> libraryIds(Server_Player *player);
    static int handSize(Server_Player *player);
    static QList<Server_Card *> incubators(Server_Player *player);
};

/// Resolves @p spell and returns the pick prompt it opened (prompt_id 0 when none).
Event_PromptRequest ZeroAmountLooksTest::resolveForPrompt(Server_Player *player, Server_Card *spell, Response::ResponseCode *code)
{
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    GameEventStorage ges;
    *code = player->processGameCommand(command, rc, ges);
    Event_PromptRequest request;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            request = event.GetExtension(Event_PromptRequest::ext);
        }
    }
    ges.sendToGame(game);
    return request;
}

QList<int> ZeroAmountLooksTest::libraryIds(Server_Player *player)
{
    QList<int> ids;
    for (Server_Card *c : zone(player, ZoneNames::DECK)->getCards()) {
        ids.append(c->getId());
    }
    return ids;
}

int ZeroAmountLooksTest::handSize(Server_Player *player)
{
    return zone(player, ZoneNames::HAND)->getCards().size();
}

QList<Server_Card *> ZeroAmountLooksTest::incubators(Server_Player *player)
{
    QList<Server_Card *> made;
    for (Server_Card *c : zone(player, ZoneNames::TABLE)->getCards()) {
        if (!c->getTokenScript().isEmpty()) {
            made.append(c);
        }
    }
    return made;
}

TEST_F(ZeroAmountLooksTest, ScryZeroDoesNothingAndOffersNoScryTrigger)
{
    startGame();
    place(players[0], "Test Scry Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Scry Zero", ZoneNames::STACK);
    const int hand = handSize(players[0]);
    const QList<int> before = libraryIds(players[0]);
    Response::ResponseCode code = Response::RespOk;
    const Event_PromptRequest request = resolveForPrompt(players[0], spell, &code);
    EXPECT_EQ(code, Response::RespOk);
    EXPECT_EQ(request.prompt().prompt_id(), 0u);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "scry 0 is no scry event";
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_EQ(libraryIds(players[0]), before.mid(1)) << "only the Draw link took a card";
}

TEST_F(ZeroAmountLooksTest, SurveilZeroDoesNothingAndOffersNoSurveilTrigger)
{
    startGame();
    place(players[0], "Test Surveil Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Surveil Zero", ZoneNames::STACK);
    const int hand = handSize(players[0]);
    const QList<int> before = libraryIds(players[0]);
    Response::ResponseCode code = Response::RespOk;
    const Event_PromptRequest request = resolveForPrompt(players[0], spell, &code);
    EXPECT_EQ(code, Response::RespOk);
    EXPECT_EQ(request.prompt().prompt_id(), 0u);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "surveil 0 is no surveil event";
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_EQ(libraryIds(players[0]), before.mid(1));
}

TEST_F(ZeroAmountLooksTest, ManifestZeroManifestsNothingAndTheNextLinkRuns)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Manifest Zero", ZoneNames::STACK);
    const int hand = handSize(players[0]);
    const QList<int> before = libraryIds(players[0]);
    Response::ResponseCode code = Response::RespOk;
    const Event_PromptRequest request = resolveForPrompt(players[0], spell, &code);
    EXPECT_EQ(code, Response::RespOk);
    EXPECT_EQ(request.prompt().prompt_id(), 0u);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_EQ(libraryIds(players[0]), before.mid(1));
}

TEST_F(ZeroAmountLooksTest, IncubateZeroMakesTheTokenWithoutCountersAndUndoRemovesIt)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Incubate Zero", ZoneNames::STACK);
    const int hand = handSize(players[0]);
    Response::ResponseCode code = Response::RespOk;
    resolveForPrompt(players[0], spell, &code);
    ASSERT_EQ(code, Response::RespOk);
    const QList<Server_Card *> made = incubators(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_TRUE(made[0]->getCounters().isEmpty()) << "no counter was set, not even at 0";
    EXPECT_EQ(handSize(players[0]), hand + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk); // the draw link
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(ZeroAmountLooksTest, ComputedTwoIsUnchanged)
{
    startGame();
    Response::ResponseCode code = Response::RespOk;
    Event_PromptRequest request =
        resolveForPrompt(players[0], place(players[0], "Test Scry Two", ZoneNames::STACK), &code);
    EXPECT_EQ(code, Response::RespOk);
    EXPECT_EQ(request.prompt().options_size(), 2);
    request = resolveForPrompt(players[1], place(players[1], "Test Surveil Two", ZoneNames::STACK), &code);
    EXPECT_EQ(code, Response::RespOk);
    EXPECT_EQ(request.prompt().options_size(), 2);
    resolveForPrompt(players[0], place(players[0], "Test Manifest Two", ZoneNames::STACK), &code);
    EXPECT_EQ(code, Response::RespOk);
    int faceDown = 0;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        faceDown += c->getFaceDown() ? 1 : 0;
    }
    EXPECT_EQ(faceDown, 2);
    resolveForPrompt(players[2], place(players[2], "Test Incubate Two", ZoneNames::STACK), &code);
    EXPECT_EQ(code, Response::RespOk);
    const QList<Server_Card *> made = incubators(players[2]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getCounter(made[0]->counterIdForType(QStringLiteral("+1/+1"))), 2);
}

TEST_F(ZeroAmountLooksTest, ANegativeAmountIsStillRefused)
{
    startGame();
    for (const char *name : {"Test Scry Neg", "Test Surveil Neg", "Test Manifest Neg", "Test Incubate Neg"}) {
        Server_Card *spell = place(players[0], name, ZoneNames::STACK);
        const QList<int> before = libraryIds(players[0]);
        const int hand = handSize(players[0]);
        Response::ResponseCode code = Response::RespOk;
        const Event_PromptRequest request = resolveForPrompt(players[0], spell, &code);
        EXPECT_NE(code, Response::RespOk) << name;
        EXPECT_EQ(request.prompt().prompt_id(), 0u) << name;
        EXPECT_EQ(libraryIds(players[0]), before) << name;
        EXPECT_EQ(handSize(players[0]), hand) << name;
        EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty()) << name;
    }
}

} // namespace
