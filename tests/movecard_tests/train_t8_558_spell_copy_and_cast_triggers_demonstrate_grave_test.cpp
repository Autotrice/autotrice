/** @file train_t8_558_spell_copy_and_cast_triggers_demonstrate_grave_test.cpp
 *  @brief KW-GRAVESTORM (CR 702.69a): one copy per permanent put into a graveyard from the battlefield this turn.
 *         KW-DEMONSTRATE (CR 702.144a): you may copy it; if you do, an opponent of your choice also copies it.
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
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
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
    {"gravebolt",
     "Name:Test Grave Bolt\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\nK:Gravestorm\n"},
    {"demo",
     "Name:Test Demo\nManaCost:R\nTypes:Sorcery\nK:Demonstrate\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Grave Bolt", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Demo", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GravestormTest : public ::testing::Test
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

    void startGame(bool automate = true, int count = 3)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = count,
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
        for (int i = 0; i < count; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < count; ++i) {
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
                if (cards[index]->getName() != name || from == to) {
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
        resolveFromUnder(player, command, ges);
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
        cmd->set_card_id(card ? card->getId() : -1);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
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

    /// An arrow from @p source on @p from's stack to a card (on whatever zone it is in) or, with no card, to @p to.
    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> result;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                result.append(arrow);
            }
        }
        return result;
    }

    /// The prompt (to its responder) a command left in @p ges, or an empty one.
    static Event_PromptRequest promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    /// Resolves @p card as @p player and returns what it asked.
    Event_PromptRequest resolveAsking(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameCommand command;
        *command.MutableExtension(Command_ResolveCard::ext) = cmd;
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return promptOf(ges);
    }

    /// Answers prompt @p promptId with option @p index; returns the next question, if any.
    Event_PromptRequest answer(Server_Player *player, const Event_PromptRequest &req, unsigned index)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(req.prompt().prompt_id());
        cmd.add_option(index);
        GameEventStorage ges;
        const auto code = player->cmdPromptResponse(cmd, rc, ges);
        EXPECT_EQ(code, Response::RespOk);
        return promptOf(ges);
    }
};

#define CAST_DEMO(var)                                                                                                 \
    Server_Card *var = place(players[0], "Test Demo", ZoneNames::HAND);                                                \
    ASSERT_NE(var, nullptr);                                                                                           \
    ASSERT_EQ(moveCmd(players[0], {var}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);                        \
    ASSERT_EQ(arrowTo(players[0], var, players[1], nullptr), Response::RespOk)

#define CAST_GRAVE(var)                                                                                                \
    Server_Card *var = place(players[0], "Test Grave Bolt", ZoneNames::HAND);                                          \
    ASSERT_NE(var, nullptr);                                                                                           \
    ASSERT_EQ(moveCmd(players[0], {var}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);                        \
    ASSERT_EQ(arrowTo(players[0], var, players[1], nullptr), Response::RespOk)

TEST(GravestormScript, ExpandsToASupportedSelfTrigger)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    ASSERT_EQ(script.faces.size(), 1);
    EXPECT_EQ(script.faces[0].triggers.size(), 1);
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    for (const auto &a : support.abilities) {
        EXPECT_TRUE(a.reasons.isEmpty()) << a.source.toStdString() << ": " << a.reasons.join(",").toStdString();
    }
    for (const auto &k : support.keywordLines) {
        EXPECT_TRUE(k.parsed) << k.reasons.join(",").toStdString();
    }
}

TEST_F(GravestormTest, CopiesOncePerPermanentPutIntoAGraveyardThisTurn)
{
    startGame();
    // Two creatures die (one of them an opponent's); a card discarded from hand is not a permanent.
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *survivor = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *discarded = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_TRUE(mine && theirs && survivor && discarded);
    ASSERT_EQ(moveCmd(players[0], {mine}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(moveCmd(players[1], {theirs}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {discarded}, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    CAST_GRAVE(spell);
    const QList<Server_Card *> trigger = offers(players[0]);
    ASSERT_EQ(trigger.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], trigger[0]), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 2) << "two permanents went from the battlefield to a graveyard";
    for (Server_Card *copy : copies) {
        const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copy);
        ASSERT_EQ(arrows.size(), 1);
        EXPECT_EQ(arrows.first()->getTargetItem(), players[1]);
        ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    }
    EXPECT_EQ(life(players[1]), 34);
    (void)spell;
}

TEST_F(GravestormTest, NothingDiedMeansNoCopies)
{
    startGame();
    CAST_GRAVE(spell);
    const QList<Server_Card *> trigger = offers(players[0]);
    ASSERT_EQ(trigger.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], trigger[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    (void)spell;
}

TEST_F(GravestormTest, UndoTakesBackAllTheCopies)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(mine, nullptr);
    ASSERT_EQ(moveCmd(players[0], {mine}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    CAST_GRAVE(spell);
    const QList<Server_Card *> trigger = offers(players[0]);
    ASSERT_EQ(trigger.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], trigger[0]), Response::RespOk);
    ASSERT_EQ(copiesOn(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    (void)spell;
}

const char *kCreativeTechnique =
    "Name:Creative Technique\nManaCost:4 R\nTypes:Sorcery\nK:Demonstrate\n"
    "A:SP$ Shuffle | SubAbility$ DBDigUntil | SpellDescription$ Shuffle your library,\n"
    "SVar:DBDigUntil:DB$ DigUntil | Defined$ You | Valid$ Card.nonLand | FoundDestination$ Exile | "
    "RevealedDestination$ Library | RevealedLibraryPosition$ -1 | RevealRandomOrder$ True | RememberFound$ True | "
    "SubAbility$ DBPlay\n"
    "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | WithoutManaCost$ True | Optional$ True | "
    "SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

TEST(DemonstrateScript, ExpandsToASupportedSelfTrigger)
{
    for (const char *text : {kCreativeTechnique, kScripts[1][1]}) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
        ASSERT_EQ(script.faces.size(), 1);
        EXPECT_EQ(script.faces[0].triggers.size(), 1);
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        for (const auto &a : support.abilities) {
            EXPECT_TRUE(a.reasons.isEmpty()) << a.source.toStdString() << ": " << a.reasons.join(",").toStdString();
        }
        for (const auto &k : support.keywordLines) {
            EXPECT_TRUE(k.parsed) << k.reasons.join(",").toStdString();
        }
    }
}

TEST_F(GravestormTest, DemonstrateDeclinedMakesNoCopy)
{
    startGame(true, 2);
    CAST_DEMO(spell);
    const QList<Server_Card *> trigger = offers(players[0]);
    ASSERT_EQ(trigger.size(), 1);
    const Event_PromptRequest ask = resolveAsking(players[0], trigger[0]);
    ASSERT_TRUE(ask.has_prompt());
    const Event_PromptRequest next = answer(players[0], ask, 1); // no
    EXPECT_FALSE(next.has_prompt());
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    EXPECT_TRUE(copiesOn(players[1]).isEmpty());
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(life(players[1]), 38);
}

TEST_F(GravestormTest, DemonstrateTwoPlayersCopiesForCasterAndOpponent)
{
    startGame(true, 2);
    CAST_DEMO(spell);
    const QList<Server_Card *> trigger = offers(players[0]);
    ASSERT_EQ(trigger.size(), 1);
    const Event_PromptRequest ask = resolveAsking(players[0], trigger[0]);
    ASSERT_TRUE(ask.has_prompt());
    const Event_PromptRequest next = answer(players[0], ask, 0); // yes
    EXPECT_FALSE(next.has_prompt()) << "the only opponent is not asked";
    ASSERT_EQ(copiesOn(players[0]).size(), 1);
    ASSERT_EQ(copiesOn(players[1]).size(), 1) << "the opponent controls their own copy";
    Server_Card *mine = copiesOn(players[0]).first();
    Server_Card *theirs = copiesOn(players[1]).first();
    EXPECT_EQ(arrowsFrom(players[0], mine).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], mine), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[1], theirs), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(life(players[1]), 34) << "the original and both copies each dealt 2";
}

TEST_F(GravestormTest, DemonstrateThreePlayersAsksWhichOpponent)
{
    startGame(true, 3);
    CAST_DEMO(spell);
    const QList<Server_Card *> trigger = offers(players[0]);
    ASSERT_EQ(trigger.size(), 1);
    const Event_PromptRequest ask = resolveAsking(players[0], trigger[0]);
    ASSERT_TRUE(ask.has_prompt());
    const Event_PromptRequest which = answer(players[0], ask, 0); // yes
    ASSERT_TRUE(which.has_prompt()) << "the caster picks the opponent";
    EXPECT_EQ(which.prompt().responder_player_id(), players[0]->getPlayerId());
    EXPECT_EQ(which.prompt().options_size(), 2);
    EXPECT_FALSE(answer(players[0], which, 1).has_prompt()); // the second opponent
    EXPECT_EQ(copiesOn(players[0]).size(), 1);
    EXPECT_TRUE(copiesOn(players[1]).isEmpty());
    EXPECT_EQ(copiesOn(players[2]).size(), 1);
    (void)spell;
}

TEST_F(GravestormTest, DemonstrateUndoTakesBackBothCopies)
{
    startGame(true, 2);
    CAST_DEMO(spell);
    const QList<Server_Card *> trigger = offers(players[0]);
    ASSERT_EQ(trigger.size(), 1);
    const Event_PromptRequest ask = resolveAsking(players[0], trigger[0]);
    ASSERT_TRUE(ask.has_prompt());
    answer(players[0], ask, 0);
    ASSERT_EQ(copiesOn(players[0]).size() + copiesOn(players[1]).size(), 2);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    EXPECT_TRUE(copiesOn(players[1]).isEmpty());
    (void)spell;
}

} // namespace
