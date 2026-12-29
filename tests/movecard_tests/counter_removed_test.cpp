#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mutators.h"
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
#include <libcockatrice/rules/set_state_spec.h>
#include <libcockatrice/rules/trigger_spec.h>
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
    {"once", "Name:Test Once\nManaCost:2\nTypes:Creature Plant\nPT:1/1\n"
             "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"
             "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 3\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ PLAN | CounterNum$ 2\n"
             "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ PLAN | CounterNum$ 1\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2\n"
             "T:Mode$ CounterRemovedOnce | ValidCard$ Card.Self | CounterType$ P1P1 | TriggerZones$ Battlefield | "
             "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"each", "Name:Test Each\nManaCost:2\nTypes:Creature Plant\nPT:1/1\n"
             "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"
             "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 3\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ PLAN | CounterNum$ 2\n"
             "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ PLAN | CounterNum$ 1\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2\n"
             "T:Mode$ CounterRemoved | ValidCard$ Card.Self | CounterType$ P1P1 | TriggerZones$ Battlefield | "
             "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"orebox", "Name:Test Mine\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ PLAN | CounterNum$ 3\n"
               "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ PLAN | CounterNum$ 1\n"
               "A:AB$ RemoveCounter | Cost$ 0 | Defined$ Self | CounterType$ PLAN | CounterNum$ 3\n"
               "T:Mode$ CounterRemoved | ValidCard$ Card.Self | CounterType$ PLAN | NewCounterAmount$ 0 | "
               "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"cell", "Name:Test Cell\nTypes:Land\nA:AB$ Mana | Cost$ T SubCounter<2/CHARGE> | Produced$ G\n"
             "T:Mode$ CounterRemovedOnce | ValidCard$ Card.Self | CounterType$ CHARGE | TriggerZones$ Battlefield | "
             "Execute$ TrigLife\n"
             "T:Mode$ CounterRemoved | ValidCard$ Card.Self | CounterType$ CHARGE | TriggerZones$ Battlefield | "
             "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"fader", "Name:Test Fader\nManaCost:2\nTypes:Creature Spirit\nPT:1/1\n"
              "T:Mode$ CounterRemoved | ValidCard$ Card.Self | TriggerZones$ Exile | CounterType$ TIME | "
              "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// The real script of @p file ("f/flamespeaker_adept.txt") from FORGE_CARDSFOLDER, or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"a/aeon_chronicler.txt", "aeon"},
    {"d/detritivore.txt", "detritivore"},
    {"b/benalish_commander.txt", "benalish"},
    {"f/fungal_behemoth.txt", "fungal"},
    {"o/orcish_mine.txt", "mine"},
    {"w/watcher_of_hours.txt", "watcher"},
    {"c/chandra_fire_artisan.txt", "chandra"},
    {"r/regenerations_restored.txt", "regen"},
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("a/aeon_chronicler.txt").isEmpty()) {                                                               \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Once", "Test Each", "Test Mine", "Test Cell", "Test Fader", "Test Fader", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CounterRemovedTest : public ::testing::Test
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
        for (const auto &[file, key] : kRealScripts) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(key, text);
            }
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

    /// G1a: how many triggers @p player's offers stand for (identical ones from one event share a token).
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : offers(player)) {
            members += offer->getOfferCount();
        }
        return members;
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

    Response::ResponseCode setFace(Server_Player *player, Server_Card *card, const QString &face)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrActiveFace);
        cmd->set_attr_value(face.toStdString());
        return send(player, command);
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
};

int counterOf(Server_Card *card, const QString &type)
{
    return card->getCounters().value(card->counterIdForType(type), 0);
}

TEST_F(CounterRemovedTest, OnceOneRemovedOffersOnce)
{
    startGame();
    Server_Card *card = place(players[0], "Test Once", ZoneNames::TABLE);
    ASSERT_TRUE(card->setCounterByType("+1/+1", 5, nullptr));
    activateAndResolve(players[0], card, 0);
    EXPECT_EQ(counterOf(card, "+1/+1"), 4);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(CounterRemovedTest, ThreeRemovedAtOnceOnceFiresOncePerEventAndEachFiresPerCounter)
{
    startGame();
    Server_Card *once = place(players[0], "Test Once", ZoneNames::TABLE);
    ASSERT_TRUE(once->setCounterByType("+1/+1", 5, nullptr));
    activateAndResolve(players[0], once, 1);
    EXPECT_EQ(counterOf(once, "+1/+1"), 2);
    EXPECT_EQ(offers(players[0]).size(), 1) << "CounterRemovedOnce: one trigger for three counters";

    Server_Card *each = place(players[1], "Test Each", ZoneNames::TABLE);
    ASSERT_TRUE(each->setCounterByType("+1/+1", 5, nullptr));
    activateAndResolve(players[1], each, 1);
    EXPECT_EQ(counterOf(each, "+1/+1"), 2);
    EXPECT_EQ(memberCount(players[1]), 3) << "CounterRemoved: one trigger per counter";
}

TEST_F(CounterRemovedTest, KindFilterIgnoresOtherCounters)
{
    startGame();
    Server_Card *card = place(players[0], "Test Each", ZoneNames::TABLE);
    activateAndResolve(players[0], card, 2); // two plan counters on
    ASSERT_EQ(counterOf(card, "plan"), 2);
    activateAndResolve(players[0], card, 3);
    EXPECT_EQ(counterOf(card, "plan"), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a plan counter off is not a +1/+1 counter off";
}

TEST_F(CounterRemovedTest, LastCounterFormFiresOnlyAtZero)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Mine", ZoneNames::TABLE);
    activateAndResolve(players[0], mine, 0);
    ASSERT_EQ(counterOf(mine, "plan"), 3);
    activateAndResolve(players[0], mine, 1);
    activateAndResolve(players[0], mine, 1);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "two left, then one left";
    activateAndResolve(players[0], mine, 1);
    EXPECT_EQ(counterOf(mine, "plan"), 0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the last one";
}

TEST_F(CounterRemovedTest, ThreeRemovedAtOnceFiresTheLastFormOnce)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Mine", ZoneNames::TABLE);
    activateAndResolve(players[0], mine, 0);
    activateAndResolve(players[0], mine, 2);
    EXPECT_EQ(counterOf(mine, "plan"), 0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "only the third removal leaves none";
}

TEST_F(CounterRemovedTest, RemovalPaidAsACostCounts)
{
    startGame();
    Server_Card *cell = place(players[0], "Test Cell", ZoneNames::TABLE);
    ASSERT_TRUE(cell->setCounterByType("charge", 3, nullptr));
    ASSERT_EQ(tapCmd(players[0], cell), Response::RespOk);
    EXPECT_EQ(counterOf(cell, "charge"), 1);
    EXPECT_EQ(memberCount(players[0]), 3) << "one trigger for the two together, one for each of the two";
}

TEST_F(CounterRemovedTest, LeavingTheBattlefieldFiresNothing)
{
    startGame();
    Server_Card *card = place(players[0], "Test Each", ZoneNames::TABLE);
    ASSERT_TRUE(card->setCounterByType("+1/+1", 3, nullptr));
    ASSERT_EQ(moveCmd(players[0], card, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(CounterRemovedTest, AddingAndManualClicksAndUndoFireNothing)
{
    startGame();
    Server_Card *card = place(players[0], "Test Each", ZoneNames::TABLE);
    activateAndResolve(players[0], card, 4);
    ASSERT_EQ(counterOf(card, "+1/+1"), 2);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "adding";
    ASSERT_EQ(setCounterCmd(players[0], card, Server_Card::canonicalCounterId("+1/+1"), 0), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a manual click";
    GameCommand put;
    auto *cmd = put.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(card->getId());
    cmd->set_ability_index(4);
    ASSERT_EQ(send(players[0], put), Response::RespOk);
    const int stackSize = zone(players[0], ZoneNames::STACK)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], zone(players[0], ZoneNames::STACK)->getCards().last()), Response::RespOk);
    ASSERT_EQ(counterOf(card, "+1/+1"), 2);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(counterOf(card, "+1/+1"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), stackSize)
        << "undoing the put takes counters off with no trigger offered";
}

TEST_F(CounterRemovedTest, AnExiledFaceUpCardFiresAndAFaceDownOneDoesNot)
{
    startGame();
    Server_Card *up = place(players[0], "Test Fader", ZoneNames::EXILE);
    Server_Card *down = place(players[0], "Test Fader", ZoneNames::EXILE);
    ASSERT_TRUE(up->setCounterByType("time", 3, nullptr));
    ASSERT_TRUE(down->setCounterByType("time", 3, nullptr));
    down->setFaceDown(true);
    GameEventStorage ges;
    mutators::setCardCounterByType(ges, players[0]->getPlayerId(), zone(players[0], ZoneNames::EXILE), down, "time", 2);
    game->offerZoneBatches(ges);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a face-down card reveals nothing";
    mutators::setCardCounterByType(ges, players[0]->getPlayerId(), zone(players[0], ZoneNames::EXILE), up, "time", 2);
    game->offerZoneBatches(ges);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), "Test Fader");
}

TEST_F(CounterRemovedTest, UnreadParamsStayManualAndRealCardsParse)
{
    const auto unsupported = [](const char *line) {
        const auto script = rules::CardScript::parse(QString("Name:N\nTypes:Creature\n%1\n").arg(line));
        return rules::TriggerSpec::parse(script.faces[0].triggers[0]).unsupported;
    };
    // #2209 reads ValidPlayer$ You from the counter actor; a player word the filter can't judge stays manual.
    EXPECT_TRUE(unsupported("T:Mode$ CounterRemoved | ValidCard$ Card.Self | CounterType$ TIME | ValidPlayer$ You | "
                            "Execute$ X")
                    .isEmpty());
    EXPECT_FALSE(unsupported("T:Mode$ CounterRemoved | ValidCard$ Card.Self | CounterType$ TIME | "
                             "ValidPlayer$ Player.IsRemembered | Execute$ X")
                     .isEmpty());
    EXPECT_FALSE(
        unsupported("T:Mode$ CounterRemovedOnce | ValidCard$ Card.Self | CounterType$ Any | Execute$ X").isEmpty());
    EXPECT_FALSE(
        unsupported("T:Mode$ CounterRemoved | ValidCard$ Card.Self | NewCounterAmount$ 0 | Execute$ X").isEmpty())
        << "a last-counter form without a kind";
    EXPECT_TRUE(unsupported("T:Mode$ CounterRemoved | ValidCard$ Card.Self | CounterType$ ORE | NewCounterAmount$ 0 | "
                            "Execute$ X")
                    .isEmpty());
    if (realScript("a/aeon_chronicler.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file :
         {"a/aeon_chronicler.txt", "d/detritivore.txt", "b/benalish_commander.txt", "f/fungal_behemoth.txt",
          "o/orcish_mine.txt", "c/chandra_fire_artisan.txt", "r/regenerations_restored.txt"}) {
        const auto script = rules::CardScript::parse(realScript(file));
        for (const rules::ScriptAbility &trigger : script.faces[0].triggers) {
            if (trigger.param("Mode").startsWith("CounterRemoved")) {
                EXPECT_TRUE(rules::TriggerSpec::parse(trigger).unsupported.isEmpty()) << file;
            }
        }
    }
    const auto watcher = rules::CardScript::parse(realScript("w/watcher_of_hours.txt"));
    for (const rules::ScriptAbility &trigger : watcher.faces[0].triggers) {
        if (trigger.param("Mode").startsWith("CounterRemoved")) {
            EXPECT_FALSE(rules::TriggerSpec::parse(trigger).unsupported.isEmpty()) << "ValidPlayer$ stays manual";
        }
    }
}

} // namespace
