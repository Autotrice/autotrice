/**
 * @file trigger_modes_5_test.cpp
 * @brief Mode$ Transformed and CounterAdded triggers (TRIGGER-MODES-5).
 *        Made-up cards in Forge syntax plus real-card scenarios (FORGE_CARDSFOLDER; skipped when unset).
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
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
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
    {"wolf", "Name:Test Wolf\nManaCost:2 G\nTypes:Creature Human Werewolf\nPT:2/2\n"
             "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
             "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Howler\nManaCost:\nTypes:Creature Werewolf\nPT:3/3\n"
             "T:Mode$ Transformed | ValidCard$ Card.Self | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
             "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"},
    {"wolfwatch", "Name:Test Wolf Watcher\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Transformed | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | "
                  "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"room", "Name:Test Lobby\nManaCost:1 W\nTypes:Enchantment Room\n"
             "T:Mode$ Transformed | ValidCard$ Card.Self | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
             "AlternateMode:Split\n\nALTERNATE\n\nName:Test Cellar\nManaCost:2 B\nTypes:Enchantment Room\n"},
    // A double-faced grantor whose back face alone holds the static and the trigger SVar it grants: the offer must
    // carry that face, or the resolver reads the front face (no such SVar) and refuses.
    {"granter", "Name:Test Granter\nManaCost:2\nTypes:Artifact\n"
                "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Granter Back\nManaCost:\nTypes:Artifact\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ SharedTrig | Description$ Each creature "
                "you control has \"When this enters, gain 1 life.\"\n"
                "SVar:SharedTrig:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigGain | TriggerDescription$ When this enters, gain 1 life.\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"grower", "Name:Test Grower\nManaCost:2\nTypes:Creature Plant\nPT:1/1\n"
               "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 3\n"
               "T:Mode$ CounterAdded | ValidCard$ Card.Self | CounterType$ P1P1 | TriggerZones$ Battlefield | "
               "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"planner", "Name:Test Planner\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ PLAN | CounterNum$ 3\n"
                "T:Mode$ CounterAdded | ValidCard$ Card.Self | TriggerZones$ Battlefield | CounterType$ PLAN | "
                "CounterAmount$ EQ2 | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"sourced", "Name:Test Sourced\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ CounterAdded | ValidCard$ Creature | ValidSource$ You | TriggerZones$ Battlefield | "
                "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"oddsourced", "Name:Test Oddsourced\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ CounterAdded | ValidCard$ Creature | ValidSource$ Card.Self | TriggerZones$ Battlefield | "
                   "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"sprouter", "Name:Test Sprouter\nManaCost:2\nTypes:Creature Plant\nPT:1/1\n"
                 "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // P5e: trigger modes batch B.
    {"dawn", "Name:Test Dawn\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ TurnBegin | ValidPlayer$ Player | Execute$ TrigLife | TriggerZones$ Battlefield\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"dawnyou", "Name:Test Dawn You\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ TurnBegin | ValidPlayer$ You | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"dawnopp", "Name:Test Dawn Opp\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ TurnBegin | ValidPlayer$ Opponent | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"shuffler", "Name:Test Shuffler\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Shuffled | ValidPlayer$ You | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Selfless Squire's shape: damage to you is prevented (a permanent's line) and the prevention is a trigger.
    {"squire", "Name:Test Squire\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | Prevent$ True\n"
               "T:Mode$ DamagePreventedOnce | ValidTarget$ You | TriggerZones$ Battlefield | Execute$ TrigPut\n"
               "SVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
               "SVar:X:TriggerCount$DamageAmount\n"},
    // The same trigger with nothing preventing: it must only ever fire on damage that was actually prevented.
    {"watchsquire", "Name:Test Squire Watch\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                    "T:Mode$ DamagePreventedOnce | ValidTarget$ You | TriggerZones$ Battlefield | Execute$ TrigPut\n"
                    "SVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                    "SVar:X:TriggerCount$DamageAmount\n"},
    {"warding", "Name:Test Warding\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | Defined$ You | Amount$ 2\n"},
    {"selfburn", "Name:Test Self Burn\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | Defined$ You | NumDmg$ 3\n"},
    {"reshuffle", "Name:Test Reshuffle\nManaCost:1\nTypes:Sorcery\nA:SP$ Shuffle | Defined$ You\n"},
    {"daywatch", "Name:Test Daywatch\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ DayTimeChanges | NewDayTime$ Day | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"daybreak", "Name:Test Daybreak\nManaCost:2\nTypes:Enchantment\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | DayTime$ Neither | "
                 "ReplaceWith$ DoDay | ReplacementResult$ Updated\n"
                 "SVar:DoDay:DB$ DayTime | Value$ Day\n"},
    {"watched", "Name:Test Watched\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"
                "T:Mode$ ChangesController | ValidCard$ Card.Self | ValidOriginalController$ You | Execute$ TrigLife | "
                "TriggerZones$ Battlefield\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"stealer", "Name:Test Stealer\nManaCost:3 U\nTypes:Sorcery\n"
                "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT\n"},
    {"loser", "Name:Test Loser\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ LosesGame | ValidPlayer$ Opponent | Execute$ TrigLife | TriggerZones$ Battlefield\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"dilemma", "Name:Test Dilemma\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ GenericChoice | Choices$ DBGain,DBDrain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
                "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"dilemmawatch", "Name:Test Dilemma Watch\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ FacesDilemma | ValidPlayer$ You | Execute$ TrigLife | TriggerZones$ Battlefield\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

/// The real script of @p file ("f/flamespeaker_adept.txt") from FORGE_CARDSFOLDER, or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"b/blightreaper_thallid_blightsower_thallid.txt", "thallid"},
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("b/blightreaper_thallid_blightsower_thallid.txt").isEmpty()) {                                      \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Wolf",          "Test Wolf Watcher", "Test Lobby",           "Test Grower",
                             "Test Planner",       "Test Sourced",      "Test Oddsourced",      "Test Sprouter",
                             "Test Bear",          "Test Granter",      "Blightreaper Thallid", "Test Dawn",
                             "Test Dawn You",      "Test Dawn Opp",     "Test Shuffler",        "Test Daywatch",
                             "Test Watched",       "Test Stealer",      "Test Loser",           "Test Dilemma",
                             "Test Dilemma Watch", "Test Reshuffle",    "Test Squire",          "Test Self Burn",
                             "Test Self Burn",      "Test Squire Watch", "Test Warding"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Daybreak", "main"); // a second copy proves an unchanged day offers nothing again
    deck.addCard("Test Daybreak", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerModes5Test : public ::testing::Test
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

    Response::ResponseCode shuffleCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_Shuffle::ext)->set_zone_name(ZoneNames::DECK);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Draws an arrow from the spell @p spell on the stack to @p target.
    Response::ResponseCode arrowCmd(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        return send(player, command);
    }

    /// Resolves @p card and returns the id of the prompt it opened (0 when none).
    unsigned resolveForPrompt(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        unsigned promptId = 0;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                promptId = event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id();
            }
        }
        ges.sendToGame(game);
        return promptId;
    }

    Response::ResponseCode answerPrompt(Server_Player *player, unsigned promptId, unsigned option)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        cmd->add_option(option);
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

TEST_F(TriggerModes5Test, TransformingOffersTheBackFacesTransformedTrigger)
{
    startGame();
    Server_Card *wolf = place(players[0], "Test Wolf", ZoneNames::TABLE);
    ASSERT_NE(wolf, nullptr);
    activateAndResolve(players[0], wolf, 0);
    EXPECT_EQ(wolf->getActiveFace(), "Test Howler");
    EXPECT_EQ(offers(players[0]).size(), 1) << "when this creature transforms into the back face";
}

TEST_F(TriggerModes5Test, TransformingBackToTheFrontFaceOffersNothingFromTheFront)
{
    startGame();
    Server_Card *wolf = place(players[0], "Test Wolf", ZoneNames::TABLE);
    activateAndResolve(players[0], wolf, 0);
    ASSERT_EQ(offers(players[0]).size(), 1);
    activateAndResolve(players[0], wolf, 0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the front face has no Transformed trigger";
}

TEST_F(TriggerModes5Test, FlippingTheFaceByHandOffersTheTrigger)
{
    startGame();
    Server_Card *wolf = place(players[0], "Test Wolf", ZoneNames::TABLE);
    ASSERT_EQ(setFace(players[0], wolf, "Test Howler"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(setFace(players[0], wolf, "Test Howler"), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the same face again is no transform";
}

TEST_F(TriggerModes5Test, AWatcherSeesAnotherPermanentTransform)
{
    startGame();
    place(players[0], "Test Wolf Watcher", ZoneNames::TABLE);
    Server_Card *wolf = place(players[0], "Test Wolf", ZoneNames::TABLE);
    activateAndResolve(players[0], wolf, 0);
    EXPECT_EQ(offers(players[0]).size(), 2) << "the Howler's own trigger and the watcher's";
}

TEST_F(TriggerModes5Test, UndoingATransformRestoresTheFace)
{
    startGame();
    Server_Card *wolf = place(players[0], "Test Wolf", ZoneNames::TABLE);
    activateAndResolve(players[0], wolf, 0);
    ASSERT_EQ(wolf->getActiveFace(), "Test Howler");
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_NE(wolf->getActiveFace(), "Test Howler") << "the face is restored; the transform keeps no state of its own";
}

TEST_F(TriggerModes5Test, ARoomSwitchingHalvesIsNotATransform)
{
    startGame();
    Server_Card *room = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_EQ(setFace(players[0], room, "Test Cellar"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// The granted trigger's line is on the grantor's showing face: the offer carries it, so resolving it finds the same
// face instead of the front face's (which has no such SVar).
TEST_F(TriggerModes5Test, GrantedTriggerFromTheShowingBackFaceResolves)
{
    startGame();
    Server_Card *granter = place(players[0], "Test Granter", ZoneNames::TABLE);
    ASSERT_NE(granter, nullptr);
    ASSERT_EQ(setFace(players[0], granter, "Test Granter Back"), Response::RespOk);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    // Through a game command, so the enters event and its trigger offers are processed.
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Granter");
    EXPECT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
}

TEST_F(TriggerModes5Test, TransformedAutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *wolf = place(players[0], "Test Wolf", ZoneNames::TABLE);
    ASSERT_EQ(setFace(players[0], wolf, "Test Howler"), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(wolf->getActiveFace(), "Test Howler") << "manual play still works";
}

TEST_F(TriggerModes5Test, CounterAddedOffersOncePerCounter)
{
    startGame();
    Server_Card *grower = place(players[0], "Test Grower", ZoneNames::TABLE);
    activateAndResolve(players[0], grower, 0);
    EXPECT_EQ(grower->getCounter(Server_Card::canonicalCounterId("+1/+1")), 3);
    EXPECT_EQ(memberCount(players[0]), 3) << "three counters, three triggers";
}

TEST_F(TriggerModes5Test, CounterAmountIsTheRunningTotal)
{
    startGame();
    Server_Card *planner = place(players[0], "Test Planner", ZoneNames::TABLE);
    activateAndResolve(players[0], planner, 0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "only the counter that made two";
}

TEST_F(TriggerModes5Test, ManualCounterClicksOfferNoCounterAdded)
{
    startGame();
    Server_Card *grower = place(players[0], "Test Grower", ZoneNames::TABLE);
    ASSERT_EQ(setCounterCmd(players[0], grower, Server_Card::canonicalCounterId("+1/+1"), 2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerModes5Test, UndoingTheCounterPutRestoresTheCount)
{
    startGame();
    Server_Card *grower = place(players[0], "Test Grower", ZoneNames::TABLE);
    activateAndResolve(players[0], grower, 0);
    ASSERT_EQ(memberCount(players[0]), 3);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(grower->getCounter(Server_Card::canonicalCounterId("+1/+1")), 0);
}

TEST_F(TriggerModes5Test, ValidSourceYouIsTrackedAndOffersForTheControllerOnly)
{
    startGame();
    const auto lookup = server.library.find("Test Sourced");
    ASSERT_TRUE(lookup);
    ASSERT_FALSE(lookup.script->faces[0].triggers.isEmpty());
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(lookup.script->faces[0].triggers[0]);
    EXPECT_TRUE(spec.supported());
    EXPECT_EQ(spec.activator, rules::TriggerSpec::PlayerFilter::You);

    place(players[0], "Test Sourced", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Sprouter", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Sprouter", ZoneNames::TABLE);
    activateAndResolve(players[1], theirs, 0);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an opponent put that counter";
    activateAndResolve(players[0], mine, 0);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the watcher's controller put this one";
}

TEST_F(TriggerModes5Test, UnsupportedValidSourceKeepsCounterAddedManual)
{
    startGame();
    const auto lookup = server.library.find("Test Oddsourced");
    ASSERT_TRUE(lookup);
    ASSERT_FALSE(lookup.script->faces[0].triggers.isEmpty());
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(lookup.script->faces[0].triggers[0]);
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:CounterAdded.ValidSource")));
}

TEST_F(TriggerModes5Test, RealBlightreaperThallidOffersWhenItTransforms)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *deserter = place(players[0], "Blightreaper Thallid", ZoneNames::TABLE);
    ASSERT_NE(deserter, nullptr);
    const auto lookup = server.library.find("Blightreaper Thallid");
    ASSERT_TRUE(lookup);
    const rules::FaceLayout layout = rules::FaceLayout::of(*lookup.script);
    ASSERT_TRUE(layout.doubleFaced);
    ASSERT_EQ(setFace(players[0], deserter, layout.faceNames.value(1)), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// P5e: Mode$ TurnBegin is offered when a turn begins.
TEST_F(TriggerModes5Test, TurnBeginOffersForAnyTurnPlayer)
{
    startGame();
    place(players[0], "Test Dawn", ZoneNames::TABLE);
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the turn of players[1] began";
}

TEST_F(TriggerModes5Test, TurnBeginValidPlayerNamesWhoseTurnItIs)
{
    startGame();
    place(players[0], "Test Dawn You", ZoneNames::TABLE);
    place(players[0], "Test Dawn Opp", ZoneNames::TABLE);

    // players[1]'s turn: only the Opponent watcher offers.
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    QList<Server_Card *> opponentTurn = offers(players[0]);
    ASSERT_EQ(opponentTurn.size(), 1);
    EXPECT_EQ(opponentTurn[0]->getName(), "Test Dawn Opp");
    ASSERT_EQ(resolveCmd(players[0], opponentTurn[0]), Response::RespOk);

    // players[2]'s turn is an opponent's too: clear its offer before moving on.
    ASSERT_EQ(nextTurnCmd(players[1]), Response::RespOk);
    for (Server_Card *offer : offers(players[0])) {
        ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    }

    // players[0]'s own turn: only the You watcher offers.
    ASSERT_EQ(nextTurnCmd(players[2]), Response::RespOk);
    QList<Server_Card *> ownTurn = offers(players[0]);
    ASSERT_EQ(ownTurn.size(), 1);
    EXPECT_EQ(ownTurn[0]->getName(), "Test Dawn You");
}

// P5e: Mode$ Shuffled is offered for the player who shuffles.
TEST_F(TriggerModes5Test, ShuffledOffersForYourOwnShuffle)
{
    startGame();
    place(players[0], "Test Shuffler", ZoneNames::TABLE);
    ASSERT_EQ(shuffleCmd(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerModes5Test, ShuffledDoesNotOfferForAnOpponentsShuffle)
{
    startGame();
    place(players[0], "Test Shuffler", ZoneNames::TABLE);
    ASSERT_EQ(shuffleCmd(players[1]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// P5e: a shuffle an effect makes (DB$ Shuffle, a search, a fetchland) offers Mode$ Shuffled too, not only a hand-made
// SHUFFLE: the event must survive offerZoneBatches at the end of the resolve.
TEST_F(TriggerModes5Test, ShuffledOffersForAShuffleAnEffectMakes)
{
    startGame();
    place(players[0], "Test Shuffler", ZoneNames::TABLE);
    Server_Card *reshuffle = place(players[0], "Test Reshuffle", ZoneNames::STACK);
    ASSERT_NE(reshuffle, nullptr);
    ASSERT_EQ(resolveCmd(players[0], reshuffle), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// P5e: Mode$ DayTimeChanges is offered when it becomes day, and only on a real change.
TEST_F(TriggerModes5Test, DayTimeChangesOffersWhenDayBegins)
{
    startGame();
    place(players[0], "Test Daywatch", ZoneNames::TABLE);
    Server_Card *daybreak = place(players[0], "Test Daybreak", ZoneNames::HAND);
    ASSERT_NE(daybreak, nullptr);
    ASSERT_EQ(moveCmd(players[0], daybreak, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    EXPECT_EQ(offers(players[0]).size(), 1);
    // It is already day: a second day-maker changes nothing and offers nothing.
    Server_Card *again = place(players[0], "Test Daybreak", ZoneNames::HAND);
    ASSERT_NE(again, nullptr);
    ASSERT_EQ(moveCmd(players[0], again, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// P5e: Mode$ ChangesController is offered for the card's own trigger when it loses its controller.
TEST_F(TriggerModes5Test, ChangesControllerOffersForTheCardsOwnTrigger)
{
    startGame();
    Server_Card *watched = place(players[1], "Test Watched", ZoneNames::TABLE);
    ASSERT_NE(watched, nullptr);
    Server_Card *stealer = place(players[0], "Test Stealer", ZoneNames::STACK);
    ASSERT_NE(stealer, nullptr);
    ASSERT_EQ(arrowCmd(players[0], stealer, watched), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], stealer), Response::RespOk);
    ASSERT_EQ(watched->getZone()->getPlayer()->getPlayerId(), players[0]->getPlayerId());
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// P5e: Mode$ LosesGame is offered for a player who lost the game.
TEST_F(TriggerModes5Test, LosesGameOffersWhenAnOpponentLoses)
{
    startGame();
    place(players[0], "Test Loser", ZoneNames::TABLE);
    GameCommand command;
    command.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(send(players[1], command), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "players[1] conceded";
}

// P5e: Mode$ FacesDilemma is offered to the player who chooses a mode for a spell or ability.
TEST_F(TriggerModes5Test, FacesDilemmaOffersWhenAModeIsChosen)
{
    startGame();
    place(players[0], "Test Dilemma Watch", ZoneNames::TABLE);
    Server_Card *dilemma = place(players[0], "Test Dilemma", ZoneNames::STACK);
    ASSERT_NE(dilemma, nullptr);
    const unsigned promptId = resolveForPrompt(players[0], dilemma);
    ASSERT_NE(promptId, 0u) << "the choice asks for a mode";
    ASSERT_EQ(answerPrompt(players[0], promptId, 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

// t8-949: Mode$ DamagePreventedOnce is supported (Selfless Squire's shape), not refused as an unknown mode.
TEST_F(TriggerModes5Test, DamagePreventedOnceTriggerIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(
        QString::fromLatin1("Name:Test Squire\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                            "T:Mode$ DamagePreventedOnce | ValidTarget$ You | TriggerZones$ Battlefield | "
                            "Execute$ TrigPut\n"
                            "SVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                            "SVar:X:TriggerCount$DamageAmount\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    bool found = false;
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (ability.source.startsWith(QLatin1String("T:"))) {
            found = true;
            EXPECT_TRUE(ability.supported) << ability.reasons.join(",").toStdString();
        }
    }
    EXPECT_TRUE(found);
}

// t8-949: a prevented burn at its controller puts that many counters on the Squire, once per damage event.
TEST_F(TriggerModes5Test, PreventedDamageToYouPutsThatManyCountersAndAgainOnTheNextEvent)
{
    startGame();
    Server_Card *squire = place(players[0], "Test Squire", ZoneNames::TABLE);
    ASSERT_NE(squire, nullptr);
    const int life = players[0]->getCounters().value(0)->getCount();
    for (int round = 1; round <= 2; ++round) {
        Server_Card *burn = place(players[0], "Test Self Burn", ZoneNames::STACK);
        ASSERT_NE(burn, nullptr);
        ASSERT_EQ(resolveCmd(players[0], burn), Response::RespOk);
        ASSERT_EQ(offers(players[0]).size(), 1) << "round " << round;
        ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
        EXPECT_EQ(squire->getCounter(Server_Card::canonicalCounterId("+1/+1")), 3 * round);
    }
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life) << "the damage was prevented";
}

// t8-949: with nothing preventing the damage, a Squire-shaped trigger on the battlefield offers nothing.
TEST_F(TriggerModes5Test, DamageThatIsNotPreventedOffersNoDamagePreventedTrigger)
{
    startGame();
    Server_Card *watcher = place(players[0], "Test Squire Watch", ZoneNames::TABLE);
    ASSERT_NE(watcher, nullptr);
    const int life = players[0]->getCounters().value(0)->getCount();
    Server_Card *burn = place(players[0], "Test Self Burn", ZoneNames::STACK);
    ASSERT_NE(burn, nullptr);
    ASSERT_EQ(resolveCmd(players[0], burn), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life - 3) << "the damage was dealt";
}

// t8-949: damage stopped by a prevention shield on the player is prevented damage too: it triggers, once.
TEST_F(TriggerModes5Test, DamageStoppedByAPreventionShieldOffersTheTriggerOnce)
{
    startGame();
    Server_Card *watcher = place(players[0], "Test Squire Watch", ZoneNames::TABLE);
    ASSERT_NE(watcher, nullptr);
    const int life = players[0]->getCounters().value(0)->getCount();
    Server_Card *ward = place(players[0], "Test Warding", ZoneNames::STACK);
    ASSERT_NE(ward, nullptr);
    ASSERT_EQ(resolveCmd(players[0], ward), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "casting the shield prevents nothing";
    Server_Card *burn = place(players[0], "Test Self Burn", ZoneNames::STACK);
    ASSERT_NE(burn, nullptr);
    ASSERT_EQ(resolveCmd(players[0], burn), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(watcher->getCounter(Server_Card::canonicalCounterId("+1/+1")), 2) << "the shield stopped 2";
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life - 1);
}

} // namespace
