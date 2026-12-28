/** @file replacement_counter_granted_test.cpp
 *  @brief R:Event$ Counter | ValidSA$ Spell... | Layer$ CantHappen | ActiveZones$ Battlefield: a battlefield permanent
 *         that makes the spells it names uncounterable ("creature spells you control can't be countered").
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */
#include "game/game_config.h"
#include "game/remembered_object.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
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
#include <libcockatrice/rules/triggers/chapter.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"ruin", "Name:Test Ruin\nManaCost:U U\nTypes:Instant\nA:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"rhythm", "Name:Test Rhythm\nManaCost:2 G\nTypes:Enchantment\n"
               "R:Event$ Counter | ValidSA$ Spell.Creature+YouCtrl | Layer$ CantHappen | ActiveZones$ Battlefield\n"},
    {"chimil", "Name:Test Chimil\nManaCost:3\nTypes:Artifact\n"
               "R:Event$ Counter | ValidCard$ Card.nonCreature+YouCtrl | ValidSA$ Spell | Layer$ CantHappen | "
               "ActiveZones$ Battlefield\n"},
    {"cause", "Name:Test Cause\nManaCost:3\nTypes:Artifact\n"
              "R:Event$ Counter | ValidSA$ Spell.YouCtrl | ValidCause$ SpellAbility.YouCtrl | Layer$ CantHappen | "
              "ActiveZones$ Battlefield\n"},
    {"conditional", "Name:Test Conditional\nManaCost:2\nTypes:Creature Beast\nPT:3/3\n"
                    "R:Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen | CheckSVar$ X | "
                    "SVarCompare$ GE5 | Secondary$ True\n"
                    "SVar:X:Count$xPaid\n"},
    {"veil", "Name:Test Veil\nManaCost:1 G\nTypes:Enchantment\n"
             "R:Event$ Counter | ValidSA$ Spell.YouCtrl | ValidCause$ Spell.Blue,Spell.Black | Layer$ CantHappen | "
             "ActiveZones$ Battlefield\n"},
    {"red_counter", "Name:Test Red Counter\nManaCost:R R\nTypes:Instant\n"
                    "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"determined", "Name:Test Determined\nManaCost:G\nTypes:Instant\n"
                   "A:SP$ Effect | ReplacementEffects$ CantBeCountered | Duration$ EOT\n"
                   "SVar:CantBeCountered:Event$ Counter | ValidSA$ Spell.YouCtrl | Layer$ CantHappen\n"},
    {"nightbonder", "Name:Test Nightbonder\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                    "R:Event$ Counter | ValidSA$ Spell.hasKeywordFlash+wasCastByYou | Layer$ CantHappen | "
                    "ActiveZones$ Battlefield | Secondary$ True\n"},
    {"quickling", "Name:Test Quickling\nManaCost:1 U\nTypes:Creature Faerie\nPT:1/1\nK:Flash\n"},
    {"insist", "Name:Test Insist\nManaCost:G\nTypes:Instant\n"
               "A:SP$ TargetOnly | ValidTgts$ Spell | RememberObjects$ Targeted | SubAbility$ DBEffect\n"
               "SVar:DBEffect:DB$ Effect | ReplacementEffects$ AntiMagic | Duration$ EOT\n"
               "SVar:AntiMagic:Event$ Counter | ValidCard$ Card.IsRemembered | ValidSA$ Spell | Layer$ CantHappen\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Insight", "Test Ruin", "Test Rhythm", "Test Chimil", "Test Cause", "Test Conditional",
          "Test Veil", "Test Red Counter", "Test Determined", "Test Nightbonder", "Test Quickling", "Test Insist"}) {
        for (int copy = 0; copy < 3; ++copy) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplacementCounterGrantedTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name) {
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
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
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
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// @p player activates ability @p index of @p source (cost not paid); returns the new stack token, or null.
    Server_Card *activate(Server_Player *player, Server_Card *source, int index = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        if (player->cmdActivateAbility(cmd, rc2, ges) != Response::RespOk) {
            return nullptr;
        }
        ges.sendToGame(game);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    /// A triggered-ability token of @p source on @p player's stack (trigger index 0), as a trigger offer makes it.
    Server_Card *triggerToken(Server_Player *player, Server_Card *source)
    {
        GameEventStorage ges;
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        Server_Card *token =
            player->createTokenCard(stack, {source->getName(), source->getProviderId()}, stack->getCards().size(), 0,
                                    QString(), true, ges, false, QString(), QString(), AbilityTokenMark{source, -1, 0});
        ges.sendToGame(game);
        return token;
    }

    /// Like triggerToken, but the offer index is @p index (a chapter, the lore or the read-ahead offer, ...).
    Server_Card *offerToken(Server_Player *player, Server_Card *source, int index)
    {
        GameEventStorage ges;
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        Server_Card *token = player->createTokenCard(stack, {source->getName(), source->getProviderId()},
                                                     stack->getCards().size(), 0, QString(), true, ges, false,
                                                     QString(), QString(), AbilityTokenMark{source, -1, index});
        ges.sendToGame(game);
        return token;
    }

    /// Plays the first card called @p name from the library onto the battlefield with a real move command, which is
    /// what offers a Saga's chapter; returns the card.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        int cardId = -1;
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size() && cardId < 0; ++i) {
            if (deck[i]->getName() == name) {
                cardId = i;
            }
        }
        if (cardId < 0) {
            ADD_FAILURE() << name.toStdString();
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::DECK);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(cardId);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name && !card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Server_Card *chapterToken(Server_Player *player, const Server_Card *saga)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kChapterOfferBase &&
                card->getOfferedTriggerSource() == saga) {
                return card;
            }
        }
        return nullptr;
    }

    int sacrificeNotices() const
    {
        return int(uis[0]->notices.count(int(Event_GameLogNotice::SBA_SAGA_SACRIFICE)));
    }

    static int lifeOf(Server_Player *player)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getId() == 0) {
                return c->getCount();
            }
        }
        return -1;
    }

    static bool onStack(Server_Player *player, const Server_Card *card)
    {
        return zone(player, ZoneNames::STACK)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static int graveTotal(const QList<Server_Player *> &all)
    {
        int n = 0;
        for (Server_Player *p : all) {
            n += zone(p, ZoneNames::GRAVE)->getCards().size();
        }
        return n;
    }

    QList<Server_Player *> everyone() const
    {
        return {players[0], players[1], players[2]};
    }

    bool sawCounteredNotice() const
    {
        return uis[0]->notices.contains(Event_GameLogNotice::SPELL_COUNTERED);
    }
};

TEST_F(ReplacementCounterGrantedTest, CreatureSpellYouControlCantBeCountered)
{
    startGame();
    place(players[1], "Test Rhythm", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], bear), Response::RespOk);
    resolveCmd(players[0], ruin);
    EXPECT_TRUE(onStack(players[1], bear)) << "shielded by Rhythm";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(ReplacementCounterGrantedTest, TheShieldOnlyCoversItsControllersSpells)
{
    startGame();
    place(players[1], "Test Rhythm", ZoneNames::TABLE);
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::STACK);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[2], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_FALSE(onStack(players[2], bear));
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(ReplacementCounterGrantedTest, ASpellOfAnotherTypeIsStillCountered)
{
    startGame();
    place(players[1], "Test Rhythm", ZoneNames::TABLE);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], insight), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], insight));
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(ReplacementCounterGrantedTest, ValidCardFormShieldsTheNamedSpells)
{
    startGame();
    place(players[1], "Test Chimil", ZoneNames::TABLE);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], insight), Response::RespOk);
    resolveCmd(players[0], ruin);
    EXPECT_TRUE(onStack(players[1], insight));

    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *ruin2 = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin2, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin2), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], bear)) << "creature spells are not covered";
}

TEST_F(ReplacementCounterGrantedTest, AnUnreadFormStillRefusesAndChangesNothing)
{
    startGame();
    place(players[1], "Test Cause", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], bear), Response::RespOk);
    resolveCmd(players[0], ruin);
    EXPECT_TRUE(onStack(players[1], bear));
    EXPECT_TRUE(onStack(players[0], ruin)) << "refused: nothing moved";
}

TEST_F(ReplacementCounterGrantedTest, ConditionalSelfShieldIsJudgedWhenTheCounterResolves)
{
    startGame();
    Server_Card *shielded = place(players[1], "Test Conditional", ZoneNames::STACK);
    ASSERT_NE(shielded, nullptr);
    shielded->setXPaid(5);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], shielded), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], shielded)) << "X is 5: it can't be countered";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "the counterspell still resolves";

    Server_Card *low = place(players[1], "Test Conditional", ZoneNames::STACK);
    ASSERT_NE(low, nullptr);
    low->setXPaid(1);
    Server_Card *ruin2 = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin2, players[1], low), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin2), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], low)) << "X is 1: countered";
}

TEST_F(ReplacementCounterGrantedTest, CauseSelectorOnlyShieldsAgainstTheNamedSpells)
{
    startGame();
    place(players[1], "Test Veil", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK); // blue
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], bear)) << "countered by a blue spell: shielded";

    Server_Card *red = place(players[0], "Test Red Counter", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], red, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], red), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], bear)) << "a red spell is not named";
}

TEST_F(ReplacementCounterGrantedTest, EffectHostedShieldApplies)
{
    startGame();
    Server_Card *determined = place(players[1], "Test Determined", ZoneNames::STACK);
    ASSERT_NE(determined, nullptr);
    ASSERT_EQ(resolveCmd(players[1], determined), Response::RespOk);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], bear)) << "the Effect shields spells its controller controls";
}

TEST_F(ReplacementCounterGrantedTest, FlashAndCastByYouSelectorIsJudged)
{
    startGame();
    place(players[1], "Test Nightbonder", ZoneNames::TABLE);
    Server_Card *quick = place(players[1], "Test Quickling", ZoneNames::STACK);
    ASSERT_NE(quick, nullptr);
    quick->setCastInfo(ZoneNames::HAND, 0);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], quick), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], quick)) << "a flash spell cast by the shield's controller";

    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    bear->setCastInfo(ZoneNames::HAND, 0);
    Server_Card *ruin2 = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin2, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin2), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], bear)) << "no flash";
}

TEST_F(ReplacementCounterGrantedTest, RememberedSpellShieldApplies)
{
    // An Effect holding `Event$ Counter | ValidCard$ Card.IsRemembered` (Insist style) shields the spell it
    // remembers, and only that one.
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *host = place(players[1], "Test Insist", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(host, nullptr);
    EffectStatic effect;
    effect.controllerId = players[1]->getPlayerId();
    effect.sourcePlayerId = players[1]->getPlayerId();
    effect.sourceCardId = host->getId();
    effect.sourceCard = host;
    effect.replacements = {QStringLiteral("AntiMagic")};
    effect.remembered = {recordObject(bear)};
    effect.remembers = true;
    const int effectId = game->addEffectStatic(effect);
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], bear)) << "the Effect remembers it";

    Server_Card *other = place(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *ruin2 = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin2, players[1], other), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin2), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], other)) << "not the remembered spell";
    game->removeEffectStaticById(effectId);
}

TEST_F(ReplacementCounterGrantedTest, ShieldGoneAfterTheEnchantmentLeaves)
{
    startGame();
    Server_Card *rhythm = place(players[1], "Test Rhythm", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::STACK);
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(rhythm->getId());
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    Server_Card *bear = zone(players[1], ZoneNames::STACK)->getCards().first();
    Server_Card *ruin = place(players[0], "Test Ruin", ZoneNames::STACK);
    ASSERT_EQ(arrowCmd(players[0], ruin, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ruin), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], bear));
}

} // namespace
