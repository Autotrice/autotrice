/** @file draw_params_test.cpp
 *  @brief DRAW-PARAMS: Draw RememberDrawn, and CheckSVar / SVarCompare on activated draws.
 *         Scripts are made-up cards in Forge syntax.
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
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"remember", "Name:Test Remember Draw\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2 | RememberDrawn$ True | "
                 "SubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ Y | SubAbility$ "
                 "DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\nSVar:Y:Remembered$Amount\n"},
    {"loot", "Name:Test Remember Loot\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2 | RememberDrawn$ True | "
             "SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ TgtChoose | NumCards$ 1\n"},
    {"zone", "Name:Test Remember Zone\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | RememberDrawn$ True | SubAbility$ "
             "DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1 | ConditionCheckSVar$ X | "
             "ConditionSVarCompare$ EQ0\nSVar:X:Remembered$Valid Card.YouOwn+inZoneHand\n"},
    {"twice", "Name:Test Remember Twice\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | RememberDrawn$ True | SubAbility$ "
              "DBDraw\nSVar:DBDraw:DB$ Draw | RememberDrawn$ True\n"},
    {"sift", "Name:Test Sift Drawn\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 3 | RememberDrawn$ True | "
             "SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ TgtChoose | DiscardValid$ "
             "Card.IsRemembered | NumCards$ 1 | SubAbility$ DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ "
             "True\n"},
    {"excavate", "Name:Test Excavate\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2 | RememberDrawn$ "
                 "AllReplaced | SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ TgtChoose | "
                 "NumCards$ Y | SubAbility$ DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ "
                 "True\nSVar:Y:Remembered$Amount\n"},
    {"maybe", "Name:Test Each May Draw\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ Player | NumCards$ 1 | "
              "OptionalDecider$ True\n"},
    {"meddler", "Name:Test Meddler\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ Player | OptionalDecider$ True | "
                "RememberDrawn$ AllReplaced | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ "
                "RememberedController | LifeAmount$ 1 | SubAbility$ DBClean\nSVar:DBClean:DB$ Cleanup | "
                "ClearRemembered$ True\n"},
    {"tome", "Name:Test Gated Tome\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ T | CheckSVar$ X | SVarCompare$ GE2 "
             "| SpellDescription$ Draw a card.\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Remember Draw", "main");
    deck.addCard("Test Gated Tome", "main");
    deck.addCard("Test Sift Drawn", "main");
    deck.addCard("Test Excavate", "main");
    deck.addCard("Test Each May Draw", "main");
    deck.addCard("Test Meddler", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DrawParamsTest : public ::testing::Test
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
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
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
};

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

QStringList reasonsFor(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    for (const rules::AbilitySupport &ab :
         rules::checkSupport(library.find(QString::fromLatin1(name)).script->faces.first()).abilities) {
        all += ab.reasons;
    }
    return all;
}

} // namespace

TEST_F(DrawParamsTest, SupportCoversCountReadersOnly)
{
    EXPECT_EQ(reasonsFor(server.library, "Test Remember Draw"), QStringList());
    EXPECT_EQ(reasonsFor(server.library, "Test Gated Tome"), QStringList());
    // S4c2: a plain discard after the remembered draw is asked against the hand as the draw leaves it.
    EXPECT_EQ(reasonsFor(server.library, "Test Remember Loot"), QStringList());
    EXPECT_EQ(reasonsFor(server.library, "Test Sift Drawn"), QStringList());
    EXPECT_EQ(reasonsFor(server.library, "Test Excavate"), QStringList());
    // #2232 reads any Remembered$ property from the planned remembered list; the gate after the draw is measured
    // again when its step runs, so a zone-filtered count of the drawn cards is supported too.
    EXPECT_FALSE(reasonsFor(server.library, "Test Remember Zone").contains("param:Draw.RememberDrawn"));
    // Two remembered draws in a row are each read past the cards the plan has already taken.
    EXPECT_EQ(reasonsFor(server.library, "Test Remember Twice"), QStringList());
}

TEST_F(DrawParamsTest, RememberedDrawIsCountedAndUndone)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Remember Draw", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life - 2) << "one life for each card drawn this way";
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(DrawParamsTest, CheckSVarGatesActivation)
{
    startGame();
    Server_Card *tome = place(players[0], "Test Gated Tome", ZoneNames::TABLE);
    ASSERT_NE(tome, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(tome->getId());
    cmd->set_ability_index(0);
    EXPECT_NE(send(players[0], command), Response::RespOk) << "only one creature";
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    EXPECT_EQ(send(players[0], command), Response::RespOk);
}

namespace
{
QList<Server_Card *> topCards(Server_Player *p, int count)
{
    QList<Server_Card *> ids;
    const QList<Server_Card *> cards = p->getZones().value(ZoneNames::DECK)->getCards();
    for (int i = 0; i < count && i < cards.size(); ++i) {
        ids.append(cards.at(i));
    }
    return ids;
}
} // namespace

TEST_F(DrawParamsTest, DiscardOneOfTheDrawnOffersOnlyTheDrawnCardsAndUndoRestoresLibraryOrder)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Sift Drawn", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::HAND), nullptr)
        << "a card that is not drawn stays out of the pick";
    const QList<Server_Card *> top = topCards(players[0], 3);
    const int hand = handSize(players[0]);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(top.size(), 3);
    const int discardedId = top.at(1)->getId();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr) << "the pick of which drawn card to discard is asked";
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(prompt->spec.options.size(), 3) << "only the three drawn cards are offered, not the rest of the hand";
    QList<Server_Card *> offered;
    for (const PromptOption &o : prompt->spec.options) {
        offered.append(zone(players[0], ZoneNames::HAND)->getCard(o.cardId));
    }
    EXPECT_EQ(offered, top) << "the cards that were on top of the library, now in the hand";
    EXPECT_EQ(handSize(players[0]), hand + 3) << "the draw has happened, the discard is asked";
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt->promptId);
    answer.add_option(1);
    GameEventStorage answerEvents;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);
    answerEvents.sendToGame(game);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand + 2) << "drew three, discarded one";
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(discardedId), nullptr);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(topCards(players[0], 3), top) << "the drawn cards are back in their original order";
}

TEST_F(DrawParamsTest, DiscardAsManyAsDrawnCounts)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Excavate", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.min, 2) << "one discard for each card drawn this way";
    EXPECT_EQ(prompt->spec.max, 2);
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt->promptId);
    answer.add_option(0);
    answer.add_option(1);
    GameEventStorage answerEvents;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);
    answerEvents.sendToGame(game);
    EXPECT_EQ(handSize(players[0]), hand) << "drew two, discarded two";
}

TEST_F(DrawParamsTest, OptionalDeciderAsksEachDrawerAndOnlyYesDraws)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Each May Draw", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    int hand[3];
    QList<Server_Card *> top[3];
    for (int i = 0; i < 3; ++i) {
        hand[i] = handSize(players[i]);
        top[i] = topCards(players[i], 1);
    }
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    int asked = 0;
    while (const PendingResolve *prompt = game->getPendingResolve()) {
        ASSERT_LT(++asked, 10) << "one question per player";
        EXPECT_EQ(prompt->spec.kind, PromptSpec::Confirm);
        Server_Player *answerer = nullptr;
        int index = -1;
        for (int i = 0; i < 3; ++i) {
            if (players[i]->getPlayerId() == prompt->spec.responderId) {
                answerer = players[i];
                index = i;
            }
        }
        ASSERT_NE(answerer, nullptr) << "each question goes to the drawer";
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        answer.add_option(index == 1 ? 1 : 0); // the second player declines
        GameEventStorage answerEvents;
        ASSERT_EQ(answerer->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);
        answerEvents.sendToGame(game);
    }
    EXPECT_EQ(asked, 3);
    EXPECT_EQ(handSize(players[0]), hand[0] + 1);
    EXPECT_EQ(handSize(players[1]), hand[1]) << "declined";
    EXPECT_EQ(handSize(players[2]), hand[2] + 1);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(handSize(players[i]), hand[i]);
        EXPECT_EQ(topCards(players[i], 1), top[i]);
    }
}

TEST_F(DrawParamsTest, OnlyPlayersWhoChoseToDrawGainLifeFromRememberedController)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Meddler", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    int hand[3];
    int life[3];
    QList<Server_Card *> top[3];
    for (int i = 0; i < 3; ++i) {
        hand[i] = handSize(players[i]);
        life[i] = players[i]->getLifeTotal();
        top[i] = topCards(players[i], 1);
    }
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    int asked = 0;
    while (const PendingResolve *prompt = game->getPendingResolve()) {
        ASSERT_LT(++asked, 10) << "one question per player";
        Server_Player *answerer = nullptr;
        int index = -1;
        for (int i = 0; i < 3; ++i) {
            if (players[i]->getPlayerId() == prompt->spec.responderId) {
                answerer = players[i];
                index = i;
            }
        }
        ASSERT_NE(answerer, nullptr);
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        answer.add_option(index == 1 ? 1 : 0); // the second player declines
        GameEventStorage answerEvents;
        ASSERT_EQ(answerer->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);
        answerEvents.sendToGame(game);
    }
    EXPECT_EQ(asked, 3);
    EXPECT_EQ(handSize(players[0]), hand[0] + 1);
    EXPECT_EQ(handSize(players[1]), hand[1]) << "declined";
    EXPECT_EQ(handSize(players[2]), hand[2] + 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life[0] + 1);
    EXPECT_EQ(players[1]->getLifeTotal(), life[1]) << "drew nothing, gains nothing";
    EXPECT_EQ(players[2]->getLifeTotal(), life[2] + 1);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(handSize(players[i]), hand[i]);
        EXPECT_EQ(players[i]->getLifeTotal(), life[i]);
        EXPECT_EQ(topCards(players[i], 1), top[i]);
    }
}
