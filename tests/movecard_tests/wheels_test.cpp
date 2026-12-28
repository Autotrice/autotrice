/** @file wheels_test.cpp
 *  @brief Wheels (Mode$ Hand discards, the highest-discard draw) and UnlessPayer$ TriggeredActivator (WHEELS).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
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
#include <libcockatrice/protocol/pb/event_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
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
#include <vector>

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
        received.push_back(container);
    }
    QList<int> notices;
    std::vector<GameEventContainer> received; ///< every game event container this player was sent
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
    {"wheel", "Name:Test Wheel\nManaCost:2 R\nTypes:Sorcery\nA:SP$ Discard | Mode$ Hand | Defined$ Player | SubAbility$ DBEachDraw\nSVar:DBEachDraw:DB$ Draw | Defined$ Player | NumCards$ 7\n"},
    {"windfall", "Name:Test Windfall\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Discard | Defined$ Player | Mode$ Hand | RememberDiscarded$ True | SubAbility$ WindfallDraw\nSVar:WindfallDraw:DB$ Draw | Defined$ Player | NumCards$ X | SubAbility$ WindfallCleanup\nSVar:WindfallCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:PlayerCountPlayers$HighestValidGraveyard,Library,Exile Card.IsRemembered+YouOwn\n"},
    {"study", "Name:Test Study\nManaCost:2 U\nTypes:Enchantment\nT:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ 1 | UnlessPayer$ TriggeredActivator\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Wheel", "Test Windfall", "Test Study", "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class WheelsTest : public ::testing::Test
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
};

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(0)->getCount();
}


int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

int graveSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::GRAVE)->getCards().size();
}

TEST(WheelsSupportTest, ModeHandAndTheActivatorPayerAreSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Discard | Mode$ Hand | Defined$ Player")), QStringList{});
    // #2413 made Mode$ RevealTgtChoose supported (the link's target picks); a mode with no reader stays manual.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ Discard | Mode$ RevealTgtDiscard | Defined$ You")).isEmpty());
    // Outside a SpellCast trigger nobody is the activator.
    const ScriptAbility link = ScriptAbility::parse("DB$ GainLife | LifeAmount$ 1 | UnlessCost$ 1 | UnlessPayer$ TriggeredActivator");
    EXPECT_EQ(checkAbilityLink(link), QStringList{QStringLiteral("unless:payer:TriggeredActivator")});
    rules::TriggerScope scope;
    scope.hasTriggeredActivator = true;
    EXPECT_EQ(checkAbilityLink(link, false, nullptr, scope, false), QStringList{});
}

TEST_F(WheelsTest, EveryoneDiscardsTheirHandAndDrawsSeven)
{
    startGame();
    Server_Card *wheel = place(players[0], "Test Wheel", ZoneNames::HAND);
    ASSERT_NE(wheel, nullptr);
    int before[3], graves[3];
    for (int i = 0; i < 3; ++i) {
        before[i] = handSize(players[i]);
        graves[i] = graveSize(players[i]);
    }
    ASSERT_EQ(moveCmd(players[0], {wheel}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    before[0] -= 1; // the wheel left the hand when it was cast
    ASSERT_EQ(resolveCmd(players[0], wheel), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody chooses anything";
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(handSize(players[i]), 7) << i;
        EXPECT_GE(graveSize(players[i]), graves[i] + before[i]) << i;
    }
}

/// Casts the wheel from player 0 and returns it on the stack, ready to resolve.
#define CAST_WHEEL(wheelVar)                                                                                           \
    startGame();                                                                                                       \
    Server_Card *wheelVar = place(players[0], "Test Wheel", ZoneNames::HAND);                                          \
    ASSERT_NE(wheelVar, nullptr);                                                                                      \
    ASSERT_EQ(moveCmd(players[0], {wheelVar}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk)

TEST_F(WheelsTest, EachPlayerGetsTheirOwnDrawnCardsAndOnlyACountOfTheOthers)
{
    CAST_WHEEL(wheel);
    for (auto *ui : uis) {
        ui->received.clear();
    }
    ASSERT_EQ(resolveCmd(players[0], wheel), Response::RespOk);
    for (int viewer = 0; viewer < 3; ++viewer) {
        int draws[3] = {};
        for (const GameEventContainer &container : uis[viewer]->received) {
            for (const GameEvent &event : container.event_list()) {
                if (!event.HasExtension(Event_DrawCards::ext)) {
                    continue;
                }
                const Event_DrawCards &draw = event.GetExtension(Event_DrawCards::ext);
                const int drawer = event.player_id();
                ++draws[drawer];
                EXPECT_EQ(draw.number(), 7) << viewer << " sees player " << drawer;
                if (drawer == viewer) {
                    ASSERT_EQ(draw.cards_size(), 7) << viewer;
                    for (const ServerInfo_Card &card : draw.cards()) {
                        EXPECT_FALSE(card.name().empty()) << viewer;
                    }
                } else {
                    EXPECT_EQ(draw.cards_size(), 0) << viewer << " must not see player " << drawer << "'s cards";
                }
            }
        }
        for (int drawer = 0; drawer < 3; ++drawer) {
            EXPECT_EQ(draws[drawer], 1) << viewer << " sees player " << drawer << " draw once";
        }
    }
}

TEST_F(WheelsTest, UndoingTheWheelShowsEachPlayerTheirOwnCardsGoingBack)
{
    CAST_WHEEL(wheel);
    ASSERT_EQ(resolveCmd(players[0], wheel), Response::RespOk);
    for (auto *ui : uis) {
        ui->received.clear();
    }
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    for (int viewer = 0; viewer < 3; ++viewer) {
        int back[3] = {};
        for (const GameEventContainer &container : uis[viewer]->received) {
            for (const GameEvent &event : container.event_list()) {
                if (!event.HasExtension(Event_MoveCard::ext)) {
                    continue;
                }
                const Event_MoveCard &move = event.GetExtension(Event_MoveCard::ext);
                if (move.start_zone() != ZoneNames::HAND || move.target_zone() != ZoneNames::DECK) {
                    continue;
                }
                const int mover = event.player_id();
                ++back[mover];
                if (mover == viewer) {
                    EXPECT_NE(move.card_id(), -1) << viewer << " needs the card id of their own card";
                } else {
                    EXPECT_EQ(move.card_id(), -1) << viewer << " must not see player " << mover << "'s card id";
                    EXPECT_TRUE(move.card_name().empty()) << viewer << " must not see player " << mover << "'s card";
                }
            }
        }
        for (int mover = 0; mover < 3; ++mover) {
            EXPECT_GE(back[mover], 1) << viewer << " sees player " << mover << " put cards back";
        }
    }
}

TEST_F(WheelsTest, AJudgeActingForAPlayerStillGetsEveryPrivateEventInOneBatch)
{
    startGame();
    for (auto *ui : uis) {
        ui->received.clear();
    }
    GameEventStorage ges;
    ges.setForcedByJudge(2);
    ges.setOverwriteOwnership(true);
    for (int owner = 0; owner < 2; ++owner) {
        Event_DrawCards draw;
        draw.set_number(1);
        ges.enqueueGameEvent(draw, owner, GameEventStorageItem::SendToPrivate, owner);
    }
    ges.sendToGame(game);
    ASSERT_EQ(uis[2]->received.size(), 1u) << "the judge gets one batch";
    EXPECT_EQ(uis[2]->received[0].event_list_size(), 2);
}

TEST_F(WheelsTest, WindfallDrawsTheLargestDiscard)
{
    startGame();
    Server_Card *windfall = place(players[0], "Test Windfall", ZoneNames::HAND);
    ASSERT_NE(windfall, nullptr);
    ASSERT_EQ(drawCmd(players[1], 3), Response::RespOk); // the biggest hand
    ASSERT_EQ(moveCmd(players[0], {windfall}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    int most = 0;
    for (auto *p : players) {
        most = qMax(most, handSize(p));
    }
    ASSERT_EQ(resolveCmd(players[0], windfall), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(handSize(players[i]), most) << i;
    }
}

TEST_F(WheelsTest, TheCasterOfTheSpellAnswersTheUnlessPrompt)
{
    startGame();
    place(players[0], "Test Study", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId()) << "the opponent who cast the spell answers";
    Command_PromptResponse decline;
    decline.set_prompt_id(pending->promptId);
    decline.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(decline, rc2, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

} // namespace
