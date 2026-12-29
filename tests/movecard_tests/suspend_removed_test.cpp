/** @file suspend_removed_test.cpp
 *  @brief KW-SUSPEND (CR 702.62a): the free cast is offered whenever the last time counter comes off a suspended card,
 *         in the upkeep or by any other removal on any turn, to the card's owner only. Made-up cards, three players.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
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
    {"test_bolt",
     "Name:Test Bolt\nManaCost:2 R\nTypes:Sorcery\n"
     "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | SpellDescription$ CARDNAME deals 3 damage to any target.\n"
     "K:Suspend:2:R\nOracle:Test Bolt deals 3 damage to any target.\n"},
    {"test_drain_beast",
     "Name:Test Drain Beast\nManaCost:9 R\nTypes:Creature Beast\nPT:9/7\nK:Suspend:3:R\n"
     "A:AB$ RemoveCounter | Cost$ Sac<1/Land/land> | Defined$ Self | CounterType$ TIME | CounterNum$ 1 | "
     "ActivationZone$ Exile | SpellDescription$ Remove a time counter from CARDNAME.\n"
     "Oracle:Suspend 3 - {R}\nSacrifice a land: Remove a time counter from Test Drain Beast.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bolt", "Test Drain Beast"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SuspendRemovedTest : public ::testing::Test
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
            server.library.addScript(path, QString::fromUtf8(text));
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
    /// The index of the suspend hand ability K:Suspend expanded into (the ChangeZone to exile from the hand).
    int suspendIndex(const QString &name)
    {
        const auto lookup = server.library.find(name);
        if (!lookup) {
            return -1;
        }
        const QList<rules::ScriptAbility> &abilities = lookup.script->faces[0].abilities;
        for (int i = 0; i < abilities.size(); ++i) {
            if (abilities[i].api == QLatin1String("ChangeZone") &&
                abilities[i].param(QStringLiteral("ActivationZone")) == QLatin1String("Hand")) {
                return i;
            }
        }
        return -1;
    }

    /// Activates the suspend ability of @p card in player 0's hand with @p mana floating, then resolves it.
    Server_Card *suspend(Server_Card *card, QChar mana)
    {
        floatMana(players[0], mana, 1);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(ZoneNames::HAND);
        cmd->set_ability_index(suspendIndex(card->getName()));
        cmd->set_pay_cost(true);
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        if (stack.isEmpty()) {
            ADD_FAILURE() << "the suspend ability is not on the stack";
            return nullptr;
        }
        EXPECT_EQ(resolveCmd(players[0], stack.last()), Response::RespOk);
        return find(players[0], ZoneNames::EXILE, card->getName());
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int timeOf(const Server_Card *card)
    {
        const int id = card ? card->counterIdForType(QStringLiteral("TIME")) : -1;
        return id >= 0 ? card->getCounter(id) : 0;
    }

    /// The upkeep offer whose source is @p card, or null.
    static Server_Card *offerOf(Server_Player *player, const Server_Card *card)
    {
        for (Server_Card *offer : offers(player)) {
            if (offer->getOfferedTriggerSource() == card) {
                return offer;
            }
        }
        return nullptr;
    }

    /// Answers the pending Confirm prompt: option 0 is yes, 1 is no.
    void confirm(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->spec.kind, PromptSpec::Confirm);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static bool hasHaste(Server_Game *g, const rules::CardScriptLibrary &library, const Server_Card *card)
    {
        return grantedKeywordsOf(g, library, card).keywords.contains(QStringLiteral("Haste"));
    }
};

TEST(SuspendRemovedParse, TheFreeCastRidesItsOwnCounterRemovedTrigger)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Phase")), QStringLiteral("Upkeep"));
    EXPECT_FALSE(face.svars.value(QStringLiteral("SuspendRemove")).contains(QStringLiteral("SubAbility")))
        << "the upkeep only removes a counter";
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("CounterType")), QStringLiteral("TIME"));
    EXPECT_EQ(face.triggers[1].param(QStringLiteral("NewCounterAmount")), QStringLiteral("0"));
    const rules::FaceSupport support = rules::checkSupport(face);
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty())
            << ability.source.toStdString() << ": " << ability.reasons.join(",").toStdString();
    }
    const rules::CardScript xCard = rules::CardScript::parse(
        QStringLiteral("Name:Z\nManaCost:X R\nTypes:Sorcery\nK:Suspend:X:XMin1 X R\nA:SP$ Draw | NumCards$ 1\n"));
    EXPECT_TRUE(xCard.faces[0].triggers.isEmpty()) << "Suspend X stays manual: nothing enforces X >= 1";
}

/// Player 0 suspends the beast (3 counters), leaves @p left counters on it and has a land to give up.
class SuspendRemovedFlow : public SuspendRemovedTest
{
protected:
    Server_Card *exiled = nullptr;

    void prepare(int left)
    {
        startGame();
        ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk);
        exiled = suspend(place(players[0], "Test Drain Beast", ZoneNames::HAND), 'R');
        ASSERT_NE(exiled, nullptr);
        ASSERT_EQ(timeOf(exiled), 3);
        exiled->setCounter(exiled->counterIdForType(QStringLiteral("TIME")), left);
    }
    int sacIndex()
    {
        const QList<rules::ScriptAbility> &abilities =
            server.library.find("Test Drain Beast").script->faces[0].abilities;
        for (int i = 0; i < abilities.size(); ++i) {
            if (abilities[i].api == QLatin1String("RemoveCounter")) {
                return i;
            }
        }
        return -1;
    }
    Response::ResponseCode removeOne(const char *fromZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(exiled->getId());
        cmd->set_zone(fromZone);
        cmd->set_ability_index(sacIndex());
        return send(players[0], command);
    }
    /// The owner's own turn is over: it is player 1's turn, then the sacrifice ability is resolved from exile.
    void removeOnAnotherPlayersTurn()
    {
        ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
        ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
        ASSERT_EQ(removeOne(ZoneNames::EXILE), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        ASSERT_EQ(resolveCmd(players[0], stack.last()), Response::RespOk);
    }
};

TEST_F(SuspendRemovedFlow, TheLastCounterRemovedByAnotherEffectOnAnotherTurnOffersTheCast)
{
    prepare(1);
    removeOnAnotherPlayersTurn();
    EXPECT_EQ(timeOf(exiled), 0);
    Server_Card *offer = offerOf(players[0], exiled);
    ASSERT_NE(offer, nullptr) << "the owner is offered the free cast outside their upkeep";
    EXPECT_TRUE(offers(players[1]).isEmpty());
    EXPECT_TRUE(offers(players[2]).isEmpty());
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    confirm(players[0], 0);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Test Drain Beast");
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(spell->isOfferedTrigger());
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, "Test Drain Beast"), nullptr);
    EXPECT_EQ(spell->getSuspendCastBy(), players[0]->getPlayerId()) << "cast with suspend: it will have haste";
}

TEST_F(SuspendRemovedFlow, DecliningTheCastLeavesTheCardInExileWithNoCounters)
{
    prepare(1);
    removeOnAnotherPlayersTurn();
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    confirm(players[0], 1);
    Server_Card *still = find(players[0], ZoneNames::EXILE, "Test Drain Beast");
    ASSERT_NE(still, nullptr);
    EXPECT_EQ(timeOf(still), 0);
    EXPECT_EQ(find(players[0], ZoneNames::STACK, "Test Drain Beast"), nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(SuspendRemovedFlow, ARemovalThatLeavesCountersOffersNothing)
{
    prepare(3);
    removeOnAnotherPlayersTurn();
    EXPECT_EQ(timeOf(exiled), 2);
    EXPECT_EQ(offerOf(players[0], exiled), nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(SuspendRemovedFlow, UndoingTheRemovalTakesBackTheCounterAndTheOffer)
{
    prepare(1);
    removeOnAnotherPlayersTurn();
    ASSERT_NE(offerOf(players[0], exiled), nullptr);
    const int castOfferId = offerOf(players[0], exiled)->getId();
    undoResolve(players[0]);
    Server_Card *back = find(players[0], ZoneNames::EXILE, "Test Drain Beast");
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(timeOf(back), 1) << "one undo restores the counter";
    for (const Server_Card *entry : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_NE(entry->getId(), castOfferId) << "the cast offer it raised goes with it";
        EXPECT_TRUE(entry->isOfferedAbility()) << "only the activated ability is back on the stack";
    }
}

TEST_F(SuspendRemovedFlow, ARefusedActivationChangesNothing)
{
    prepare(1);
    const int before = zone(players[0], ZoneNames::STACK)->getCards().size();
    EXPECT_NE(removeOne(ZoneNames::HAND), Response::RespOk) << "not from the hand";
    EXPECT_EQ(timeOf(exiled), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), before);
    EXPECT_EQ(offerOf(players[0], exiled), nullptr);
}

TEST_F(SuspendRemovedTest, TheUpkeepRemovalOfTheLastCounterStillOffersTheCastToTheOwnerOnly)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk);
    Server_Card *exiled = suspend(place(players[0], "Test Bolt", ZoneNames::HAND), 'R');
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(timeOf(exiled), 2);
    toNextUpkeepOfPlayerZero(); // three turns round the table
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    EXPECT_EQ(timeOf(exiled), 1);
    EXPECT_EQ(offerOf(players[0], exiled), nullptr) << "a counter is left: no cast yet";
    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    EXPECT_EQ(timeOf(exiled), 0);
    Server_Card *cast = offerOf(players[0], exiled);
    ASSERT_NE(cast, nullptr) << "the removal raises the cast offer";
    EXPECT_TRUE(offers(players[1]).isEmpty());
    EXPECT_TRUE(offers(players[2]).isEmpty());
    ASSERT_EQ(resolveCmd(players[0], cast), Response::RespOk);
    confirm(players[0], 0);
    EXPECT_NE(find(players[0], ZoneNames::STACK, "Test Bolt"), nullptr);
}

} // namespace
