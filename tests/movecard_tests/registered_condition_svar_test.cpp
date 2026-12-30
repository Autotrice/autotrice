/** @file registered_condition_svar_test.cpp
 *  @brief A registered family link gated by ConditionCheckSVar$ resolves only when the count holds: the third
 *         resolution of an ability this turn adds mana, the second does not. A "you may" whose condition already
 *         fails is not asked (#2744). Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/effects/guarded_effect.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp; the fixture only assigns it.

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
                reasons += event.GetExtension(Event_GameLogNotice::ext).reason() + "; ";
            }
        }
    }
    QList<int> notices;
    std::string reasons; // why anything was refused
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ReconnectServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int getMaxGameInactivityTime() const override
    {
        return 120;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"pony", "Name:Test Pony\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
             "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | SubAbility$ DBMana\n"
             "SVar:DBMana:DB$ Mana | Produced$ R | Amount$ 4 | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ3 | "
             "OrOtherConditionSVarCompare$ GE5\n"
             "SVar:X:Count$ResolvedThisTurn\n"},
    // Soulbright Flamekin's chain (its pump aimed at itself): on the third resolution you may add eight red mana.
    {"flamekin", "Name:Test Flamekin\nManaCost:1 R\nTypes:Creature Elemental Shaman\nPT:2/1\n"
                 "A:AB$ Pump | Cost$ 0 | Defined$ Self | KW$ Trample | SubAbility$ SoulbrightMana\n"
                 "SVar:SoulbrightMana:DB$ Mana | Produced$ R R R R R R R R | ConditionCheckSVar$ SoulbrightNum | "
                 "ConditionSVarCompare$ EQ3 | Optional$ True\n"
                 "SVar:SoulbrightNum:Count$ResolvedThisTurn\n"},
    // Bounty of the Luxa's chain, as an activated ability.
    {"luxa", "Name:Test Luxa\nManaCost:2 G U\nTypes:Enchantment\n"
             "A:AB$ RemoveCounter | Cost$ 0 | CounterType$ FLOOD | CounterNum$ All | RememberRemoved$ True | "
             "SubAbility$ DBPutCounter\n"
             "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | "
             "CounterType$ FLOOD | CounterNum$ 1 | SubAbility$ DBDraw\n"
             "SVar:DBDraw:DB$ Draw | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ DBGetMana\n"
             "SVar:DBGetMana:DB$ Mana | Produced$ C G U | ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Count$RememberedSize\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    // Court of Vantress's upkeep: a copy of the target as the monarch, otherwise the Court becomes one.
    {"court", "Name:Test Court\nManaCost:2 U U\nTypes:Enchantment\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigClone\n"
              "SVar:TrigClone:DB$ Clone | Optional$ True | GainThisAbility$ True | AddSVars$ TrigClone | "
              "ValidTgts$ Artifact.Other,Enchantment.Other | TargetMin$ 0 | TargetMax$ 1 | ConditionCheckSVar$ X | "
              "ConditionSVarCompare$ LT1 | SubAbility$ DBCopy\n"
              "SVar:DBCopy:DB$ CopyPermanent | Optional$ True | Defined$ Targeted | ConditionCheckSVar$ X | "
              "ConditionSVarCompare$ GE1\n"
              "SVar:X:Count$Monarch.1.0\n"},
    // Deepfathom Echo's chain with a life gain in place of the explore: then it may become a copy of a creature picked
    // as the trigger resolves.
    {"echo", "Name:Test Echo\nManaCost:2 G U\nTypes:Creature Merfolk\nPT:4/4\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigGain\n"
             "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBClone\n"
             "SVar:DBClone:DB$ Clone | Choices$ Creature.Other+YouCtrl | Optional$ True | Duration$ UntilEndOfTurn\n"},
    // Mistbreath Elder's upkeep: whether it may return itself depends on what its first part returned.
    {"elder", "Name:Test Elder\nManaCost:G\nTypes:Creature Frog\nPT:2/2\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigBounce\n"
              "SVar:TrigBounce:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | "
              "ChangeType$ Creature.StrictlyOther+YouCtrl | ChangeNum$ 1 | Mandatory$ True | Hidden$ True | "
              "RememberChanged$ True | SubAbility$ DBPutCounter\n"
              "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
              "ConditionCheckSVar$ X | SubAbility$ DBChangeZone\n"
              "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Optional$ True | "
              "ConditionCheckSVar$ X | ConditionSVarCompare$ LE0 | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
              "SVar:X:Remembered$Amount\n"},
    // "If you control an artifact, you may draw", behind a life gain that can't change it.
    {"sage", "Name:Test Sage\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
             "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | SubAbility$ DBDraw\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Optional$ True | ConditionPresent$ Artifact.YouCtrl\n"},
    // The same count behind the life gain that decides it.
    {"healer", "Name:Test Healer\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
               "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Optional$ True | ConditionCheckSVar$ X | "
               "ConditionSVarCompare$ GE41\n"
               "SVar:X:Count$YourLifeTotal\n"},
    // Not a draw: a counter behind the same life gain.
    {"medic", "Name:Test Medic\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
              "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | SubAbility$ DBGrow\n"
              "SVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | Optional$ True | "
              "ConditionCheckSVar$ X | ConditionSVarCompare$ GE41\n"
              "SVar:X:Count$YourLifeTotal\n"},
    // A draw can't change your life total, unless something replaces it.
    {"scholar", "Name:Test Scholar\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | SubAbility$ DBGrow\n"
                "SVar:DBGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | Optional$ True | "
                "ConditionCheckSVar$ X | ConditionSVarCompare$ GE41\n"
                "SVar:X:Count$YourLifeTotal\n"},
    {"thief", "Name:Test Thief\nManaCost:2 U\nTypes:Creature Rogue\nPT:2/2\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DBGain | "
              "Description$ gain life instead\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    // A condition that holds until the ability's own first part ends it.
    {"martyr", "Name:Test Martyr\nManaCost:1 B\nTypes:Creature Human\nPT:1/1\n"
               "A:AB$ LoseLife | Cost$ 0 | LifeAmount$ 1 | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Optional$ True | ConditionCheckSVar$ X | "
               "ConditionSVarCompare$ GE40\n"
               "SVar:X:Count$YourLifeTotal\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Pony", "Test Flamekin", "Test Luxa", "Test Relic", "Test Court", "Test Elder", "Test Sage",
          "Test Healer", "Test Medic", "Test Martyr", "Test Scholar", "Test Thief", "Test Echo"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RegisteredConditionTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ReconnectServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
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
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// A card called @p name in @p player's hand (moved there from the library when it is not already in it).
    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
            for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                if (!before.contains(card)) {
                    return card;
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

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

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

    int life(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Puts the named watcher on the battlefield without a command (so it offers nothing).
    Server_Card *watcher(const QString &name)
    {
        Server_Card *card = inHand(players[0], name);
        EXPECT_NE(card, nullptr);
        if (!card) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        return card;
    }

    /// A Test Bear enters the battlefield from the hand by a move command; the offers made are left on the stack.
    void bearEnters()
    {
        Server_Card *bear = inHand(players[0], QStringLiteral("Test Bear"));
        ASSERT_NE(bear, nullptr);
        ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    }

    void resolveOnlyOffer(int expectedGain)
    {
        ASSERT_EQ(offers(players[0]).size(), 1);
        const int before = life(players[0]);
        ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
        EXPECT_EQ(life(players[0]), before + expectedGain);
    }

    void activate(Server_Card *source)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(0);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    /// Resolves the activated ability on top of the stack.
    void resolveAbility()
    {
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        ASSERT_EQ(resolveCmd(players[0], stack.last()), Response::RespOk);
    }

    int mana(char letter) const
    {
        return players[0]->getCounters().value(ManaTapper::counterIdFor(players[0], QLatin1Char(letter)))->getCount();
    }

    int red() const
    {
        return mana('R');
    }

    /// The pending question's text; empty when nothing is asked.
    QString question() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->spec.text : QString();
    }

    int onTable(const QString &name) const
    {
        int count = 0;
        for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Player 0's upkeep begins; returns its one offered trigger.
    Server_Card *upkeepOffer()
    {
        game->setActivePhase(1);
        const QList<Server_Card *> made = offers(players[0]);
        EXPECT_EQ(made.size(), 1);
        return made.value(0);
    }

    void setMonarch(int player)
    {
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, players[player]->getPlayerId(), ges);
    }

    Server_Card *court() const
    {
        for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QLatin1String("Test Court")) {
                return card;
            }
        }
        return nullptr;
    }

    Server_Card *relic() const
    {
        for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QLatin1String("Test Relic")) {
                return card;
            }
        }
        return nullptr;
    }

    /// The Court's upkeep trigger, aimed at the Relic, starts to resolve. @p monarch: player 0 is the monarch as it
    /// triggers; @p monarchAtResolve: as it resolves.
    void courtUpkeep(bool monarch, bool monarchAtResolve)
    {
        startGame();
        ASSERT_NE(watcher("Test Court"), nullptr);
        ASSERT_NE(watcher("Test Relic"), nullptr);
        setMonarch(monarch ? 0 : 1);
        ASSERT_NO_FATAL_FAILURE(resolveCourt(monarchAtResolve));
    }

    void courtUpkeep(bool monarch)
    {
        courtUpkeep(monarch, monarch);
    }

    void resolveCourt(bool monarchAtResolve)
    {
        Server_Card *offer = upkeepOffer();
        ASSERT_NE(offer, nullptr);
        ASSERT_NE(relic(), nullptr);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(offer->getId());
        cmd.set_target_player_id(players[0]->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(relic()->getId());
        GameEventStorage arrowGes;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
        setMonarch(monarchAtResolve ? 0 : 1);
        ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    }

    /// The Echo's upkeep trigger starts to resolve; @p other: Test Pony is there to copy.
    void echoUpkeep(bool other, Server_Card *&echo, Server_Card *&pony)
    {
        startGame();
        echo = watcher("Test Echo");
        ASSERT_NE(echo, nullptr);
        if (other) {
            pony = watcher("Test Pony");
            ASSERT_NE(pony, nullptr);
        }
        Server_Card *offer = upkeepOffer();
        ASSERT_NE(offer, nullptr);
        ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk) << uis[0]->reasons;
    }

    /// Answers the pending pick: its first card, or none.
    Response::ResponseCode pick(bool first)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(game->getPendingResolve()->promptId);
        if (first) {
            cmd->add_option(0);
        }
        return send(players[0], command);
    }

    /// Answers the pending yes/no question.
    Response::ResponseCode answer(bool yes)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(game->getPendingResolve()->promptId);
        cmd->add_option(yes ? 0 : 1);
        return send(players[0], command);
    }
};

TEST_F(RegisteredConditionTest, TheThirdResolutionAddsManaAndTheSecondDoesNot)
{
    startGame();
    Server_Card *pony = watcher("Test Pony");
    ASSERT_NE(pony, nullptr);
    ASSERT_EQ(red(), 0);
    activate(pony);
    resolveAbility();
    EXPECT_EQ(red(), 0);
    activate(pony);
    resolveAbility();
    EXPECT_EQ(red(), 0);
    activate(pony);
    resolveAbility();
    EXPECT_EQ(red(), 4);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(red(), 0);
}

TEST_F(RegisteredConditionTest, TheOrOtherCompareRunsTheLinkToo)
{
    startGame();
    Server_Card *pony = watcher("Test Pony");
    ASSERT_NE(pony, nullptr);
    ASSERT_EQ(red(), 0);
    // X counts this turn's resolutions; the gate is X == 3 or X >= 5, so the 3rd and 5th resolutions add mana.
    for (int i = 1; i <= 4; ++i) {
        activate(pony);
        resolveAbility();
        EXPECT_EQ(red(), i >= 3 ? 4 : 0) << i;
    }
    activate(pony);
    resolveAbility();
    EXPECT_EQ(red(), 8);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(red(), 4);
}

TEST_F(RegisteredConditionTest, OnlyTheThirdFlamekinResolutionAddsTheMana)
{
    startGame();
    Server_Card *flamekin = watcher("Test Flamekin");
    ASSERT_NE(flamekin, nullptr);
    // #2744: the other resolutions don't ask.
    for (int i = 1; i <= 4; ++i) {
        activate(flamekin);
        resolveAbility();
        EXPECT_EQ(game->getPendingResolve() != nullptr, i == 3) << i;
        if (game->getPendingResolve()) {
            ASSERT_EQ(answer(true), Response::RespOk) << i;
        }
        ASSERT_EQ(game->getPendingResolve(), nullptr) << i;
        EXPECT_EQ(red(), i >= 3 ? 8 : 0) << i;
        if (i == 3) {
            // Undone, the third resolution is again the one that asks.
            ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
            ASSERT_EQ(red(), 0);
            resolveAbility();
            ASSERT_NE(game->getPendingResolve(), nullptr);
            ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
            EXPECT_EQ(red(), 8);
        }
    }
}

TEST_F(RegisteredConditionTest, TheFlamekinManaCanBeDeclined)
{
    startGame();
    Server_Card *flamekin = watcher("Test Flamekin");
    ASSERT_NE(flamekin, nullptr);
    for (int i = 1; i <= 3; ++i) {
        activate(flamekin);
        resolveAbility();
        EXPECT_EQ(game->getPendingResolve() != nullptr, i == 3) << "only the third resolution asks: " << i;
        if (game->getPendingResolve()) {
            ASSERT_EQ(answer(false), Response::RespOk) << i;
        }
        EXPECT_EQ(red(), 0) << i;
    }
}

TEST_F(RegisteredConditionTest, TheMonarchsCourtAsksOnlyAboutTheCopy)
{
    ASSERT_NO_FATAL_FAILURE(courtUpkeep(true));
    EXPECT_TRUE(question().contains("CopyPermanent")) << question().toStdString();
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(onTable("Test Relic"), 2);
    EXPECT_EQ(onTable("Test Court"), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(onTable("Test Relic"), 1);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RegisteredConditionTest, TheMonarchsCourtWithNoTargetCopiesNothing)
{
    startGame();
    ASSERT_NE(watcher("Test Court"), nullptr);
    ASSERT_NE(watcher("Test Relic"), nullptr);
    setMonarch(0);
    Server_Card *offer = upkeepOffer();
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk) << uis[0]->reasons;
    // Yes to the copy, and no target when asked for one.
    for (int asked = 0; asked < 3 && game->getPendingResolve(); ++asked) {
        if (game->getPendingResolve()->spec.kind == PromptSpec::Confirm) {
            ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
            continue;
        }
        ASSERT_EQ(game->getPendingResolve()->spec.min, 0) << question().toStdString();
        GameCommand command;
        command.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(game->getPendingResolve()->promptId);
        ASSERT_EQ(send(players[0], command), Response::RespOk) << uis[0]->reasons;
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(onTable("Test Relic"), 1);
    EXPECT_EQ(onTable("Test Court"), 1);
    EXPECT_TRUE(court()->getCopyOf().isEmpty());
    EXPECT_TRUE(offers(players[0]).isEmpty()) << uis[0]->reasons;
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RegisteredConditionTest, WithoutTheCrownTheCourtAsksOnlyAboutBecomingACopy)
{
    ASSERT_NO_FATAL_FAILURE(courtUpkeep(false));
    EXPECT_TRUE(question().contains("become a copy of Test Relic")) << question().toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Declined: the copy is not offered after it.
    ASSERT_EQ(answer(false), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(onTable("Test Relic"), 1);
    EXPECT_EQ(onTable("Test Court"), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RegisteredConditionTest, WithoutTheCrownTheCourtBecomesACopyAndUndoGivesItBack)
{
    ASSERT_NO_FATAL_FAILURE(courtUpkeep(false));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    ASSERT_NE(court(), nullptr);
    EXPECT_EQ(court()->getCopyOf(), QString("Test Relic")) << uis[0]->reasons;
    EXPECT_EQ(onTable("Test Relic"), 1) << "no token copy is made as well";
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(court()->getCopyOf().isEmpty());
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RegisteredConditionTest, TheCourtThatBecameACopyKeepsItsUpkeepTrigger)
{
    ASSERT_NO_FATAL_FAILURE(courtUpkeep(false));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    ASSERT_EQ(court()->getCopyOf(), QString("Test Relic"));
    // Player 0's next upkeep, now as the monarch: the kept trigger makes a token copy. The crown changes hands in
    // between so that no end step draws for the monarch.
    game->nextTurn(true);
    setMonarch(0);
    game->nextTurn(true);
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    ASSERT_NO_FATAL_FAILURE(resolveCourt(true));
    EXPECT_TRUE(question().contains("CopyPermanent")) << question().toStdString() << uis[0]->reasons;
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(onTable("Test Relic"), 2);
    EXPECT_EQ(court()->getCopyOf(), QString("Test Relic"));
}

TEST_F(RegisteredConditionTest, LosingTheCrownBeforeTheResolveMakesTheCourtACopy)
{
    ASSERT_NO_FATAL_FAILURE(courtUpkeep(true, false));
    EXPECT_TRUE(question().contains("become a copy of Test Relic")) << question().toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(court()->getCopyOf(), QString("Test Relic"));
    EXPECT_EQ(onTable("Test Relic"), 1);
}

TEST_F(RegisteredConditionTest, TakingTheCrownBeforeTheResolveMakesATokenCopy)
{
    ASSERT_NO_FATAL_FAILURE(courtUpkeep(false, true));
    EXPECT_TRUE(question().contains("CopyPermanent")) << question().toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_TRUE(court()->getCopyOf().isEmpty());
    EXPECT_EQ(onTable("Test Relic"), 2);
}

TEST_F(RegisteredConditionTest, WithNothingToCopyTheOptionalCopyIsSkippedAndTheRestHappens)
{
    Server_Card *echo = nullptr;
    Server_Card *pony = nullptr;
    ASSERT_NO_FATAL_FAILURE(echoUpkeep(false, echo, pony));
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(life(players[0]), 41) << uis[0]->reasons;
    EXPECT_TRUE(echo->getCopyOf().isEmpty());
    EXPECT_TRUE(offers(players[0]).isEmpty()) << uis[0]->reasons;
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RegisteredConditionTest, PickingTheCardToCopyIsTheOnlyQuestion)
{
    Server_Card *echo = nullptr;
    Server_Card *pony = nullptr;
    ASSERT_NO_FATAL_FAILURE(echoUpkeep(true, echo, pony));
    ASSERT_NE(game->getPendingResolve(), nullptr) << uis[0]->reasons;
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards) << question().toStdString();
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    ASSERT_EQ(pick(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(echo->getCopyOf(), QString("Test Pony")) << uis[0]->reasons;
    EXPECT_EQ(life(players[0]), 41);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(echo->getCopyOf().isEmpty());
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RegisteredConditionTest, PickingNothingToCopyStillDoesTheRest)
{
    Server_Card *echo = nullptr;
    Server_Card *pony = nullptr;
    ASSERT_NO_FATAL_FAILURE(echoUpkeep(true, echo, pony));
    ASSERT_NE(game->getPendingResolve(), nullptr) << uis[0]->reasons;
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards) << question().toStdString();
    ASSERT_EQ(pick(false), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_TRUE(echo->getCopyOf().isEmpty());
    EXPECT_EQ(life(players[0]), 41) << uis[0]->reasons;
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RegisteredConditionTest, ACreatureTheServerCantCopyCanStillBeDeclined)
{
    startGame();
    Server_Card *echo = watcher("Test Echo");
    Server_Card *pony = watcher("Test Pony");
    ASSERT_NE(echo, nullptr);
    ASSERT_NE(pony, nullptr);
    pony->setFaceDown(true); // a legal choice, but the server doesn't copy a face-down creature
    Server_Card *offer = upkeepOffer();
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk) << uis[0]->reasons;
    ASSERT_NE(game->getPendingResolve(), nullptr) << uis[0]->reasons;
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm) << question().toStdString();
    ASSERT_EQ(answer(false), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_TRUE(echo->getCopyOf().isEmpty());
    EXPECT_EQ(life(players[0]), 41) << uis[0]->reasons;
}

TEST_F(RegisteredConditionTest, AConditionOnWhatAnEarlierPartReturnedIsStillAskedFirst)
{
    startGame();
    ASSERT_NE(watcher("Test Elder"), nullptr);
    ASSERT_NE(watcher("Test Sage"), nullptr);
    Server_Card *offer = upkeepOffer();
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    EXPECT_TRUE(question().contains("ChangeZone")) << question().toStdString();
    // Yes, and then the Sage as the creature to return: the Elder stays, as another creature went back.
    for (int i = 0; i < 3 && game->getPendingResolve(); ++i) {
        ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    }
    ASSERT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(onTable("Test Sage"), 0);
    EXPECT_EQ(onTable("Test Elder"), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(onTable("Test Sage"), 1);
    EXPECT_EQ(onTable("Test Elder"), 1);
}

TEST_F(RegisteredConditionTest, APresenceConditionThatFailsAsksNothing)
{
    startGame();
    Server_Card *sage = watcher("Test Sage");
    ASSERT_NE(sage, nullptr);
    const int before = life(players[0]);
    const auto hand = [&]() { return int(zone(players[0], ZoneNames::HAND)->getCards().size()); };
    activate(sage);
    resolveAbility();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(life(players[0]), before + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    ASSERT_NE(watcher("Test Relic"), nullptr);
    const int cards = hand();
    resolveAbility();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "with an artifact the draw is offered";
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(hand(), cards + 1);
}

TEST_F(RegisteredConditionTest, ADrawItsOwnLifeGainAllowsHappens)
{
    startGame();
    Server_Card *healer = watcher("Test Healer");
    ASSERT_NE(healer, nullptr);
    ASSERT_EQ(life(players[0]), 40); // one short until the ability's own life gain
    const auto hand = [&]() { return int(zone(players[0], ZoneNames::HAND)->getCards().size()); };
    const int cards = hand();
    activate(healer);
    resolveAbility();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(life(players[0]), 41);
    EXPECT_EQ(hand(), cards + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(hand(), cards);
    // Declined, only the life is gained.
    resolveAbility();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(false), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(life(players[0]), 41);
    EXPECT_EQ(hand(), cards);
}

TEST_F(RegisteredConditionTest, ACounterItsOwnLifeGainAllowsIsPut)
{
    startGame();
    Server_Card *medic = watcher("Test Medic");
    ASSERT_NE(medic, nullptr);
    const auto counters = [&]() {
        int count = 0;
        for (const int each : medic->getCounters()) {
            count += each;
        }
        return count;
    };
    activate(medic);
    resolveAbility();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(life(players[0]), 41);
    EXPECT_EQ(counters(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(counters(), 0);
}

TEST_F(RegisteredConditionTest, APartNobodyWasAskedAboutDoesNotHappenAfterAReplacedDraw)
{
    startGame();
    Server_Card *scholar = watcher("Test Scholar");
    ASSERT_NE(scholar, nullptr);
    ASSERT_NE(watcher("Test Thief"), nullptr);
    const auto counters = [&]() {
        int count = 0;
        for (const int each : scholar->getCounters()) {
            count += each;
        }
        return count;
    };
    const auto hand = [&]() { return int(zone(players[0], ZoneNames::HAND)->getCards().size()); };
    const int cards = hand();
    // At 40 life the counter isn't offered. The draw becomes a life gain, which makes the condition true too late.
    activate(scholar);
    resolveAbility();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(life(players[0]), 41) << uis[0]->reasons;
    EXPECT_EQ(hand(), cards);
    EXPECT_EQ(counters(), 0);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(hand(), cards);
    EXPECT_EQ(counters(), 0);
}

TEST_F(RegisteredConditionTest, ADrawItsOwnLifeLossRulesOutDoesNotHappen)
{
    startGame();
    Server_Card *martyr = watcher("Test Martyr");
    ASSERT_NE(martyr, nullptr);
    const int cards = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    activate(martyr);
    resolveAbility();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(true), Response::RespOk) << uis[0]->reasons;
    EXPECT_EQ(life(players[0]), 39);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), cards);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), cards);
}

TEST_F(RegisteredConditionTest, LuxaDrawsWithoutCountersAndAddsManaWithThem)
{
    startGame();
    Server_Card *luxa = watcher("Test Luxa");
    ASSERT_NE(luxa, nullptr);
    const auto flood = [&]() {
        int count = 0;
        for (const int each : luxa->getCounters()) {
            count += each;
        }
        return count;
    };
    const auto hand = [&]() { return int(zone(players[0], ZoneNames::HAND)->getCards().size()); };
    const int before = hand();
    // No counter was removed: one goes on and a card is drawn, no mana.
    activate(luxa);
    resolveAbility();
    EXPECT_EQ(flood(), 1);
    EXPECT_EQ(hand(), before + 1);
    EXPECT_EQ(mana('C') + mana('G') + mana('U'), 0);
    // The counter is removed: mana only, no new counter and no card.
    activate(luxa);
    resolveAbility();
    EXPECT_EQ(flood(), 0);
    EXPECT_EQ(hand(), before + 1);
    EXPECT_EQ(mana('C'), 1);
    EXPECT_EQ(mana('G'), 1);
    EXPECT_EQ(mana('U'), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(flood(), 1);
    EXPECT_EQ(mana('C') + mana('G') + mana('U'), 0);
}

TEST_F(RegisteredConditionTest, TheFaceIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[1][1]));
    for (const rules::AbilitySupport &ability : rules::checkSupport(script.faces.first()).abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(",").toStdString();
    }
}

TEST(CountSettled, APlayerPropertyBeyondTheLandOnesIsNotSettledByAnEarlierLink)
{
    const EffectPlanContext ctx;
    const QList<rules::ScriptAbility> earlier = {rules::ScriptAbility::parse("DB$ LoseLife | LifeAmount$ 1")};
    EXPECT_FALSE(guardedeffect::countSettled("PlayerCountOpponents$HasPropertyLostLifeThisTurn", earlier, ctx));
}

TEST(CountSettled, WhatAnEarlierUnlessCostPaysIsNotSettled)
{
    const EffectPlanContext ctx;
    const QList<rules::ScriptAbility> earlier = {
        rules::ScriptAbility::parse("DB$ Draw | NumCards$ 1 | UnlessCost$ PayLife<2> | UnlessPayer$ You")};
    EXPECT_FALSE(guardedeffect::countSettled("Count$YourLifeTotal", earlier, ctx));
}

} // namespace
