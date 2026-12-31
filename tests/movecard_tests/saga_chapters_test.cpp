/** @file saga_chapters_test.cpp
 *  @brief Saga chapters offered when a lore counter reaches them (SAGA-S2).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <cstdlib>
#include <fstream>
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
#include <libcockatrice/protocol/pb/command_inc_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <sstream>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

/// The real Forge script, from FORGE_CARDSFOLDER (empty when it is unset; the OfferTarget tests then skip).
static std::string bindingPath()
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    return folder.isEmpty() ? std::string() : (folder + QStringLiteral("/b/binding_the_old_gods.txt")).toStdString();
}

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
            if (event.HasExtension(Event_DestroyCard::ext)) {
                const auto &destroyed = event.GetExtension(Event_DestroyCard::ext);
                destroys.append({int(destroyed.card_id()), destroyed.ability_token()});
            }
            if (event.HasExtension(Event_SetCardCounter::ext)) {
                counterEvents.append(event.GetExtension(Event_SetCardCounter::ext).counter_id());
            }
        }
    }
    QList<int> notices;
    QList<QPair<int, bool>> destroys; ///< Event_DestroyCard: card id, ability_token
    QList<int> counterEvents;         ///< counter ids of Event_SetCardCounter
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
    {"saga", "Name:Test Saga\nManaCost:2 W\nTypes:Enchantment Saga\n"
             "K:Chapter:3:DBOne,DBTwo,DBThree\n"
             "SVar:DBOne:DB$ GainLife | LifeAmount$ 1 | SpellDescription$ You gain 1 life.\n"
             "SVar:DBTwo:DB$ GainLife | LifeAmount$ 2 | SpellDescription$ You gain 2 life.\n"
             "SVar:DBThree:DB$ GainLife | LifeAmount$ 3 | SpellDescription$ You gain 3 life.\n"},
    {"sagab", "Name:Test Saga B\nManaCost:2 W\nTypes:Enchantment Saga\n"
              "K:Chapter:2:DBOne,DBTwo\n"
              "SVar:DBOne:DB$ GainLife | LifeAmount$ 10\n"
              "SVar:DBTwo:DB$ GainLife | LifeAmount$ 20\n"},
    {"sagac", "Name:Test Saga C\nManaCost:2 W\nTypes:Enchantment Saga\n"
              "K:Chapter:2:DBOne,DBTwo\n"
              "SVar:DBOne:DB$ GainLife | LifeAmount$ 100\n"
              "SVar:DBTwo:DB$ GainLife | LifeAmount$ 200\n"},
    {"short", "Name:Test Short Saga\nManaCost:W\nTypes:Enchantment Saga\n"
              "K:Chapter:1:DBOne\nSVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"},
    {"aimed", "Name:Test Aimed Saga\nManaCost:W\nTypes:Enchantment Saga\n"
              "K:Chapter:1:DBOne\nSVar:DBOne:DB$ Destroy | ValidTgts$ Permanent.OppCtrl+nonLand | TgtPrompt$ Select "
              "target nonland permanent an opponent controls\n"},
    {"ahead", "Name:Test Ahead Saga\nManaCost:W\nTypes:Enchantment Saga\n"
              "K:Read ahead\nK:Chapter:2:DBOne,DBTwo\nSVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"
              "SVar:DBTwo:DB$ GainLife | LifeAmount$ 1\n"},
    {"bogus", "Name:Test Bogus Saga\nManaCost:W\nTypes:Enchantment Saga\n"
              "K:Chapter:1:DBOne\nSVar:DBOne:DB$ Bogus\n"},
    {"watcher", "Name:Test Chapter Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ AbilityResolves | ValidSource$ Saga.YouCtrl | ValidSpellAbility$ Ability.LastChapter | "
                "TriggerZones$ Battlefield | ActivationLimit$ 1 | Execute$ TrigGain | TriggerDescription$ Final "
                "chapter resolved.\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ 5\n"},
    {"drainer", "Name:Test Chapter Drainer\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ AbilityResolves | ValidSource$ Saga.YouCtrl | ValidSpellAbility$ Triggered.LastChapter | "
                "TriggerZones$ Battlefield | Execute$ TrigDrain\n"
                "SVar:TrigDrain:DB$ LoseLife | Defined$ Opponent | LifeAmount$ X | SubAbility$ DBGain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
                "SVar:X:TriggeredSpellAbility$CardManaCost\n"},
    {"three", "Name:Test Three Drop Saga\nManaCost:2 W\nTypes:Enchantment Saga\n"
              "K:Chapter:1:DBOne\nSVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"},
    {"twatcher", "Name:Test Chapter Trigger Watcher\nManaCost:2\nTypes:Enchantment\n"
                 "T:Mode$ AbilityTriggered | ValidMode$ CounterAdded | ValidSource$ Saga.YouCtrl | "
                 "ValidSpellAbility$ Triggered.LastChapter | TriggerZones$ Battlefield | Execute$ TrigGain\n"
                 "SVar:TrigGain:DB$ GainLife | LifeAmount$ 5\n"},
    {"fetch", "Name:Test Fetch\nManaCost:2\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Saga | ChangeNum$ 1 | "
              "Optional$ You\n"},
    {"turning", "Name:Test Turning Saga\n"
                "ManaCost:2 G\n"
                "Types:Enchantment Saga\n"
                "K:Chapter:2:DBOne,DBTurn\n"
                "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"
                "SVar:DBTurn:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
                "SubAbility$ DBReturn\n"
                "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                "Transformed$ True | GainControl$ True | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "AlternateMode:DoubleFaced\n"
                "\n"
                "ALTERNATE\n"
                "\n"
                "Name:Test Turned Beast\n"
                "ManaCost:no cost\n"
                "Colors:green\n"
                "Types:Enchantment Creature Beast\n"
                "PT:3/3\n"},
    {"exiling", "Name:Test Exiling Saga\n"
                "ManaCost:2 G\n"
                "Types:Enchantment Saga\n"
                "K:Chapter:2:DBOne,DBTurn\n"
                "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"
                "SVar:DBTurn:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
                "SubAbility$ DBReturn\n"
                "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                "SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"hollow", "Name:Test Hollow Saga\n"
               "ManaCost:2 G\n"
               "Types:Enchantment Saga\n"
               "K:Chapter:2:DBOne,DBTurn\n"
               "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"
               "SVar:DBTurn:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
               "SubAbility$ DBReturn\n"
               "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
               "Transformed$ True | GainControl$ True | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"binding",
     "Name:Test Binding Saga\nManaCost:2 B G\nTypes:Enchantment Saga\n"
     "K:Chapter:3:DBDestroy,DBFetch,DBPump\n"
     "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Permanent.OppCtrl+nonLand | TgtPrompt$ Select target nonland permanent "
     "an opponent controls | SpellDescription$ Destroy target.\n"
     "SVar:DBFetch:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Forest | Tapped$ True | "
     "ChangeNum$ 1 | SpellDescription$ Search your library for a Forest card, put it onto the battlefield tapped, then "
     "shuffle.\n"
     "SVar:DBPump:DB$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ Deathtouch | SpellDescription$ Deathtouch.\n"},
    // Medomai's Prophecy under another name: a chapter names a card, the next one waits for the first spell so named.
    {"prophecy", "Name:Test Prophecy\nManaCost:1 W U\nTypes:Enchantment Saga\n"
                 "K:Chapter:4:DBOne,DBName,DBEffect,DBOne\n"
                 "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"
                 "SVar:DBName:DB$ NameCard | SpellDescription$ Choose a card name.\n"
                 "SVar:DBEffect:DB$ Effect | Triggers$ NamedCardCast | SubAbility$ DBCleanup\n"
                 "SVar:NamedCardCast:Mode$ SpellCast | ValidCard$ Card.NamedCard | ValidActivatingPlayer$ You | "
                 "ActivatorThisTurnCast$ EQ1 | OneOff$ True | TriggerZones$ Command | Execute$ TrigDraw | "
                 "TriggerDescription$ x\n"
                 "SVar:TrigDraw:DB$ Draw | NumCards$ 2\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearNamedCard$ True\n"},
    {"named", "Name:Test Named Spell\nManaCost:1 G\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"other", "Name:Test Other Spell\nManaCost:1 G\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Artifact\n"},
    {"barbara", "Name:Test Barbara\nManaCost:1 W\nTypes:Legendary Creature Human\nPT:1/3\n"
                "S:Mode$ Continuous | Affected$ Saga.YouCtrl | AddKeyword$ Read ahead | Description$ x\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"doubling_season",
     "Name:Doubling Season\nManaCost:4 G\nTypes:Enchantment\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
     "EffectOnly$ True | ReplaceWith$ DoubleCounters\n"
     "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\nSVar:Y:ReplaceCount$CounterNum/Twice\n"},
    // Lines the server can't apply: one about effects only, one about whoever puts the counters.
    {"odd_season", "Name:Test Odd Season\nManaCost:4 G\nTypes:Enchantment\n"
                   "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
                   "EffectOnly$ True | ReplaceWith$ Odd\nSVar:Odd:DB$ Draw | NumCards$ 1\n"},
    {"odd_tide", "Name:Test Odd Tide\nManaCost:4 G\nTypes:Enchantment\n"
                 "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
                 "ReplaceWith$ Odd\nSVar:Odd:DB$ Draw | NumCards$ 1\n"},
    {"vorinclex",
     "Name:Vorinclex, Monstrous Raider\nManaCost:4 G G\nTypes:Legendary Creature Phyrexian Praetor\nPT:6/6\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
     "Permanent.inZoneBattlefield,Player | ReplaceWith$ DoubleCounters\n"
     "SVar:DoubleCounters:DB$ ReplaceCounter | ValidSource$ You | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Twice\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Opponent | ValidObject$ "
     "Permanent.inZoneBattlefield,Player | ReplaceWith$ HalfCounters\n"
     "SVar:HalfCounters:DB$ ReplaceCounter | ValidSource$ Opponent | Amount$ Y\n"
     "SVar:Y:ReplaceCount$CounterNum/HalfDown\n"},
    // Urza's Saga's chapters under another name (#2074, #2075).
    {"construct_saga",
     "Name:Test Construct Saga\nManaCost:no cost\nTypes:Enchantment Land Saga\n"
     "K:Chapter:3:Animate1,Animate2,Tutor\n"
     "SVar:Animate1:DB$ Animate | Defined$ Self | Abilities$ ABMana | Duration$ Permanent | SpellDescription$ CARDNAME "
     "gains \"{T}: Add {C}.\"\n"
     "SVar:ABMana:AB$ Mana | Cost$ T | Produced$ C | SpellDescription$ Add {C}.\n"
     "SVar:Animate2:DB$ Animate | Defined$ Self | Abilities$ ABToken | Duration$ Permanent | SpellDescription$ "
     "CARDNAME gains \"{2}, {T}: Create a Construct token.\"\n"
     "SVar:ABToken:AB$ Token | Cost$ 2 T | TokenScript$ c_0_0_a_construct_total_artifacts | SpellDescription$ Create a "
     "0/0 colorless Construct artifact creature token.\n"
     "SVar:Tutor:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ "
     "Artifact.ManaCost0,Artifact.ManaCost1 | ChangeNum$ 1 | SpellDescription$ Search your library for an artifact "
     "card with mana cost {0} or {1}, put it onto the battlefield, then shuffle.\n"},
    {"bauble", "Name:Test Bauble\nManaCost:0\nTypes:Artifact\n"},
    {"trinket", "Name:Test Trinket\nManaCost:1\nTypes:Artifact\n"},
    {"white_trinket", "Name:Test White Trinket\nManaCost:W\nTypes:Artifact\n"},
};

/// @p withBinding adds the real Binding the Old Gods, only when its script is loaded: an unscripted card in the
/// library makes every library search refuse.
std::string makeDeck(bool withBinding)
{
    DeckList deck;
    for (const char *name : {"Test Saga",
                             "Test Saga",
                             "Test Saga B",
                             "Test Saga C",
                             "Test Short Saga",
                             "Test Ahead Saga",
                             "Test Bogus Saga",
                             "Test Plain",
                             "Test Turning Saga",
                             "Test Exiling Saga",
                             "Test Hollow Saga",
                             "Test Chapter Watcher",
                             "Test Chapter Trigger Watcher",
                             "Test Fetch",
                             "Test Binding Saga",
                             "Test Barbara",
                             "Test Chapter Drainer",
                             "Test Three Drop Saga",
                             "Test Construct Saga",
                             "Test Bauble",
                             "Test Trinket",
                             "Test White Trinket",
                             "Test Prophecy",
                             "Doubling Season",
                             "Test Odd Season",
                             "Test Odd Tide",
                             "Vorinclex, Monstrous Raider",
                             "Test Aimed Saga",
                             "Test Named Spell",
                             "Test Named Spell",
                             "Test Other Spell"}) {
        deck.addCard(name, "main");
    }
    if (withBinding) {
        deck.addCard("Binding the Old Gods", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SagaChaptersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};
    bool bindingLoaded = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("c_0_0_a_construct_total_artifacts",
                                      "Name:Construct Token\nManaCost:no cost\nTypes:Artifact Creature Construct\n"
                                      "PT:0/0\n"
                                      "S:Mode$ Continuous | Affected$ Card.Self | AddPower$ X | AddToughness$ X | "
                                      "Description$ This creature gets +1/+1 for each artifact you control.\n"
                                      "SVar:X:Count$Valid Artifact.YouCtrl\n");
        // The real Forge script, read at runtime and never copied (its backslashes are part of the text).
        std::ifstream file(bindingPath(), std::ios::binary);
        if (!bindingPath().empty() && file) {
            std::stringstream text;
            text << file.rdbuf();
            server.library.addScript("binding_the_old_gods", QString::fromUtf8(text.str().c_str()));
            bindingLoaded = true;
        }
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(bindingLoaded));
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

    /// Plays the first card called @p name from the library onto the battlefield with a real move command, which is
    /// what offers entry triggers; the card must not already be on the battlefield.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        // Library cards are addressed by position.
        int cardId = -1;
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size() && cardId < 0; ++i) {
            if (deck[i]->getName() == name) {
                cardId = i;
            }
        }
        EXPECT_GE(cardId, 0) << name.toStdString();
        if (cardId < 0) {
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
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name && !card->isOfferedTrigger()) {
                return card;
            }
        }
        ADD_FAILURE() << "not on the battlefield: " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode setLore(Server_Player *player, Server_Card *card, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type("lore");
        cmd->set_counter_value(value);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Resolves through the command path, as a client does.
    Response::ResponseCode resolve(Server_Player *player, Server_Card *token)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(token->getId());
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Puts the first card called @p name from the library into @p to without any trigger processing.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *dest = zone(player, to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Resolves @p token through the command path and returns the prompt it asked (id 0 when none).
    ServerInfo_Prompt lastPrompt;

    unsigned resolveAsking(Server_Player *player, Server_Card *token, int *optionCount = nullptr)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(token->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                const auto &request = event.GetExtension(Event_PromptRequest::ext);
                lastPrompt = request.prompt();
                if (optionCount) {
                    *optionCount = request.prompt().options_size();
                }
                return request.prompt().prompt_id();
            }
        }
        return 0;
    }

    Response::ResponseCode answer(Server_Player *player, unsigned promptId, unsigned option)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        cmd->add_option(option);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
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
        GameEventStorage ges;
        const Response::ResponseCode code = from->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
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

    static QList<int> indexes(Server_Player *player)
    {
        QList<int> result;
        for (const Server_Card *card : offers(player)) {
            result.append(card->getOfferedTrigger());
        }
        return result;
    }

    static int lore(const Server_Card *card)
    {
        return card->getCounter(Server_Card::canonicalCounterId(QStringLiteral("lore")));
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Command_QueryCardSupport for @p card by name and id, as a client asks for a permanent's abilities.
    Response_CardSupport query(Server_Player *player, Server_Card *card)
    {
        Command_QueryCardSupport cmd;
        cmd.set_card_name(card->getName().toStdString());
        cmd.set_card_id(static_cast<uint32_t>(card->getId()));
        ResponseContainer queryRc(0);
        EXPECT_EQ(player->cmdQueryCardSupport(cmd, queryRc), Response::RespOk);
        Response_CardSupport answer;
        if (auto *re = dynamic_cast<Response_CardSupport *>(queryRc.getResponseExtension())) {
            answer = *re;
        }
        return answer;
    }

    static void addMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        const Server_Counter *c = player->getCounters().value(id, nullptr);
        ASSERT_NE(c, nullptr) << "no mana counter " << letter.toLatin1();
        Command_SetCounter cmd;
        cmd.set_counter_id(id);
        cmd.set_value(c->getCount() + amount);
        ResponseContainer counterRc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdSetCounter(cmd, counterRc, ges), Response::RespOk);
    }

    static int manaOf(Server_Player *player, QChar letter)
    {
        const Server_Counter *c = player->getCounters().value(ManaTapper::counterIdFor(player, letter), nullptr);
        return c ? c->getCount() : -1;
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Removes the waiting chapter offers, so the test picks which chapter runs.
    void dropOffers(Server_Player *player)
    {
        for (Server_Card *token : offers(player)) {
            zone(player, ZoneNames::STACK)->removeCard(token);
        }
    }

    Server_Card *offerFor(Server_Player *player, int chapter)
    {
        for (Server_Card *token : offers(player)) {
            if (token->getOfferedTrigger() == rules::kChapterOfferBase + chapter - 1) {
                return token;
            }
        }
        return nullptr;
    }
};

TEST_F(SagaChaptersTest, EnteringAddsALoreCounterAndOffersChapterOne)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    // 714.3a: the lore counter goes on as the Saga enters, with no stack; chapter I triggers from it.
    EXPECT_EQ(lore(saga), 1);
    ASSERT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
    EXPECT_EQ(offers(players[0])[0]->getOfferedTriggerSource(), saga);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::TRIGGER_OFFERED), 1);

    const int lifeBefore = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore + 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(lore(saga), 1);
}

TEST_F(SagaChaptersTest, EnteringAddsOneLoreCounterAndLaterCommandsAddNoMore)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1); // chapter I
    EXPECT_EQ(lore(saga), 1);
    // Another command (a phase change that is not the main phase) adds no counter and offers nothing more.
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(lore(saga), 1);
}

TEST_F(SagaChaptersTest, AHandAddedLoreCounterOffersEachChapterItReaches)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(lore(saga), 1); // chapter I was offered on entry
    for (Server_Card *token : offers(players[0])) {
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }
    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase + 1}));
    // Going on to three offers only the new chapter.
    ASSERT_EQ(setLore(players[0], saga, 3), Response::RespOk);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase + 1, rules::kChapterOfferBase + 2}));
    // Lowering or clearing the counter offers nothing.
    const int before = offers(players[0]).size();
    ASSERT_EQ(setLore(players[0], saga, 1), Response::RespOk);
    ASSERT_EQ(setLore(players[0], saga, 0), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), before);
}

TEST_F(SagaChaptersTest, TheLastChapterIsAnAdvisoryNoticeOnceNothingOfItIsOnTheStack)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Short Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 0); // chapter I is still waiting

    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 1);
    // Advisory only: the Saga stays where it is, and the notice is not repeated.
    EXPECT_EQ(saga->getZone(), zone(players[0], ZoneNames::TABLE));
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 1);
}

// 714.3b and 603.3b: three Sagas get their lore counters together as the precombat main phase begins, and the
// controller picks the order their chapter triggers resolve in; cmdResolveCard takes any stack item, not just the top.
TEST_F(SagaChaptersTest, ThreeSagasChapterTriggersResolveInAnyOrderFromTheMainPhase)
{
    startGame();
    Server_Card *sagaA = enter(players[0], "Test Saga");
    Server_Card *sagaB = enter(players[0], "Test Saga B");
    Server_Card *sagaC = enter(players[0], "Test Saga C");
    ASSERT_NE(sagaA, nullptr);
    ASSERT_NE(sagaB, nullptr);
    ASSERT_NE(sagaC, nullptr);
    for (Server_Card *token : offers(players[0])) { // chapter I of each, offered on entry
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(sagaA), 2);
    EXPECT_EQ(lore(sagaB), 2);
    EXPECT_EQ(lore(sagaC), 2);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 3);
    auto tokenOf = [&](Server_Card *saga) -> Server_Card * {
        for (Server_Card *token : offers(players[0])) {
            if (token->getOfferedTriggerSource() == saga) {
                EXPECT_EQ(token->getOfferedTrigger(), rules::kChapterOfferBase + 1);
                return token;
            }
        }
        ADD_FAILURE() << "no chapter II offer for " << saga->getName().toStdString();
        return nullptr;
    };
    auto life = [&] { return players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    ASSERT_NE(tokenOf(sagaA), nullptr);
    ASSERT_NE(tokenOf(sagaB), nullptr);
    ASSERT_NE(tokenOf(sagaC), nullptr);
    // Resolve a buried token first (the one that is neither the top nor the bottom of the stack), then the others.
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    Server_Card *middle = stack[1];
    Server_Card *middleSaga = middle->getOfferedTriggerSource();
    Server_Card *order[3] = {middle, nullptr, nullptr};
    int idx = 1;
    for (Server_Card *saga : {sagaA, sagaB, sagaC}) {
        if (saga != middleSaga) {
            order[idx++] = tokenOf(saga);
        }
    }
    // Last-in first: resolve the stack top-to-bottom reversed relative to the middle pick, so each step is non-top.
    int expected = life();
    int gains[3];
    auto gainOf = [&](Server_Card *saga) { return saga == sagaA ? 2 : saga == sagaB ? 20 : 200; };
    for (int i = 0; i < 3; ++i) {
        Server_Card *saga = order[i]->getOfferedTriggerSource();
        gains[i] = gainOf(saga);
        ASSERT_EQ(resolve(players[0], order[i]), Response::RespOk) << "step " << i;
        expected += gains[i];
        EXPECT_EQ(life(), expected) << "step " << i;
        EXPECT_EQ(offers(players[0]).size(), 2 - i) << "step " << i;
        for (Server_Card *left : offers(players[0])) {
            EXPECT_NE(left->getOfferedTriggerSource(), saga) << "step " << i;
        }
    }
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(lore(sagaA), 2);
    EXPECT_EQ(lore(sagaB), 2);
    EXPECT_EQ(lore(sagaC), 2);
}

TEST_F(SagaChaptersTest, TheMainPhaseAddsALoreCounterOnlyToSagasWithChaptersLeft)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    Server_Card *done = enter(players[0], "Test Short Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_NE(done, nullptr);
    ASSERT_EQ(lore(done), 1); // its only chapter is reached on entry
    for (Server_Card *token : offers(players[0])) {
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }

    // 714.3b: as the precombat main phase begins, each Saga with chapters left gets a counter (no stack), and the
    // chapter it reaches is offered.
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 2);
    EXPECT_EQ(lore(done), 1);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getOfferedTrigger(), rules::kChapterOfferBase + 1);
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), saga);
    // The opponent's turn offers this player nothing.
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

// #4451: the turn's lore counter is a turn-based action, not an effect (CR 714.3c, 703.4f, 609.1), so Doubling Season
// ("if an effect would put") leaves it alone. Vorinclex ("if an opponent would put") doesn't care who or what puts it.
TEST_F(SagaChaptersTest, TheTurnsLoreCounterMeetsOnlyTheLinesAboutMoreThanEffects)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(lore(saga), 1);
    ASSERT_NE(enter(players[0], "Doubling Season"), nullptr);
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 2);
}

// The same for a line the server can't apply: about effects only, it isn't about this counter and doesn't stop it.
TEST_F(SagaChaptersTest, ALineAboutEffectsThatCantBeAppliedLeavesTheTurnsLoreCounterAlone)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_NE(enter(players[0], "Test Odd Season"), nullptr);
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 2);
}

TEST_F(SagaChaptersTest, ALineThatCantBeAppliedStillStopsTheTurnsLoreCounter)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_NE(enter(players[0], "Test Odd Tide"), nullptr);
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 1);
}

TEST_F(SagaChaptersTest, AnOpponentsVorinclexStopsTheTurnsLoreCounter)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_NE(enter(players[1], "Vorinclex, Monstrous Raider"), nullptr);
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 1) << "half of one, rounded down";
}

// The other side: the lore counter a Saga enters with comes from its own replacement effect (CR 714.3a, 614.1c), so
// Doubling Season makes it two. Your own Vorinclex doubles both kinds.
TEST_F(SagaChaptersTest, TheEnteringLoreCounterIsAnEffect)
{
    startGame();
    ASSERT_NE(enter(players[0], "Doubling Season"), nullptr);
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    EXPECT_EQ(lore(saga), 2);
}

TEST_F(SagaChaptersTest, YourVorinclexDoublesTheTurnsLoreCounter)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_NE(enter(players[0], "Vorinclex, Monstrous Raider"), nullptr);
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 3) << "1 + 2";
}

TEST_F(SagaChaptersTest, TheMainPhaseAddsALoreCounterToASagaWhoseCountersWereAllRemoved)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    for (Server_Card *token : offers(players[0])) {
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }
    // Another card's ability removes the counter (webatrice#195): 0 lore, the counter entry gone.
    ASSERT_EQ(setLore(players[0], saga, 0), Response::RespOk);
    ASSERT_EQ(lore(saga), 0);
    ASSERT_TRUE(offers(players[0]).isEmpty());

    // 714.3b: the precombat main phase adds one whatever the count was; 714.2b: chapter I triggers again.
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 1);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
}

TEST_F(SagaChaptersTest, ReadAheadSagasAreOfferedAChapterChoiceOnEntryNotALoreCounter)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Ahead Saga");
    ASSERT_NE(saga, nullptr);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kReadAheadOffer}));
    EXPECT_EQ(lore(saga), 0);
    // Declining it leaves the choice to the controller's hand: a hand-made lore counter still offers its chapter.
    zone(players[0], ZoneNames::STACK)->removeCard(offers(players[0])[0]);
    ASSERT_EQ(setLore(players[0], saga, 1), Response::RespOk);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
}

TEST_F(SagaChaptersTest, ResolvingTheReadAheadOfferStartsOnTheChosenChapterWithoutTheSkippedOnes)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Ahead Saga");
    ASSERT_NE(saga, nullptr);
    int options = 0;
    const unsigned id = resolveAsking(players[0], offers(players[0])[0], &options);
    ASSERT_NE(id, 0u);
    EXPECT_EQ(options, 2);
    EXPECT_EQ(lore(saga), 0);                               // nothing changes until the answer
    ASSERT_EQ(answer(players[0], id, 1), Response::RespOk); // chapter II
    EXPECT_EQ(lore(saga), 2);
    // Only the chosen chapter is offered; chapter I is skipped.
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase + 1}));
}

TEST_F(SagaChaptersTest, TheFirstChapterCanBeChosenToo)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Ahead Saga");
    ASSERT_NE(saga, nullptr);
    const unsigned id = resolveAsking(players[0], offers(players[0])[0]);
    ASSERT_NE(id, 0u);
    ASSERT_EQ(answer(players[0], id, 0), Response::RespOk);
    EXPECT_EQ(lore(saga), 1);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
}

TEST_F(SagaChaptersTest, ASagaGrantedReadAheadByAStaticOffersAChapterChoiceOnEntry)
{
    startGame();
    ASSERT_NE(enter(players[0], "Test Barbara"), nullptr);
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kReadAheadOffer}));
    EXPECT_EQ(lore(saga), 0);
}

TEST_F(SagaChaptersTest, TheGrantedReadAheadOfferStartsOnTheChosenChapter)
{
    startGame();
    ASSERT_NE(enter(players[0], "Test Barbara"), nullptr);
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    int options = 0;
    const unsigned id = resolveAsking(players[0], offers(players[0])[0], &options);
    ASSERT_NE(id, 0u);
    EXPECT_EQ(options, 3);
    ASSERT_EQ(answer(players[0], id, 2), Response::RespOk); // chapter III
    EXPECT_EQ(lore(saga), 3);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase + 2}));
}

TEST_F(SagaChaptersTest, WithoutTheGrantASagaStillEntersWithALoreCounter)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    EXPECT_EQ(lore(saga), 1);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
}

TEST_F(SagaChaptersTest, AGrantOnlyReachesTheSagasItsControllerHas)
{
    startGame();
    ASSERT_NE(enter(players[0], "Test Barbara"), nullptr);
    Server_Card *theirs = enter(players[1], "Test Saga");
    ASSERT_NE(theirs, nullptr);
    EXPECT_EQ(lore(theirs), 1);
    EXPECT_EQ(indexes(players[1]), (QList<int>{rules::kChapterOfferBase}));
}

TEST_F(SagaChaptersTest, DrawingIntoTheMainPhaseAddsTheLoreCounterAndOffersTheChapterOnce)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    for (Server_Card *token : offers(players[0])) { // chapter I, out of the way so nothing holds the steps back
        zone(players[0], ZoneNames::STACK)->removeCard(token);
    }
    ASSERT_EQ(phase(players[0], 2), Response::RespOk); // draw step
    // The active player's draw auto-advances into the first main phase after the command's own lore watch ran:
    // the counter still goes on and chapter II is offered exactly once.
    GameCommand command;
    command.MutableExtension(Command_DrawCards::ext)->set_number(1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    ASSERT_EQ(game->getActivePhase(), 3);
    EXPECT_EQ(lore(saga), 2);
    EXPECT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase + 1}));
}

TEST_F(SagaChaptersTest, ASagaPutOntoTheBattlefieldByAResolveGetsItsLoreCounter)
{
    startGame();
    Server_Card *saga = put(players[0], "Test Saga", ZoneNames::HAND);
    Server_Card *ahead = put(players[0], "Test Ahead Saga", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Fetch", ZoneNames::STACK);
    ASSERT_TRUE(saga && ahead && spell);
    const unsigned id = resolveAsking(players[0], spell);
    ASSERT_NE(id, 0u);
    int pick = -1;
    for (int i = 0; i < lastPrompt.options_size(); ++i) {
        pick = lastPrompt.options(i).card().id() == saga->getId() ? i : pick;
    }
    ASSERT_GE(pick, 0);
    ASSERT_EQ(answer(players[0], id, unsigned(pick)), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(lore(zone(players[0], ZoneNames::TABLE)->getCards()[0]), 1);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getOfferedTrigger(), rules::kChapterOfferBase);
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource()->getName(), QStringLiteral("Test Saga"));
}

TEST_F(SagaChaptersTest, UndoingTheResolveThatPutASagaOntoTheBattlefieldWithdrawsItsLoreOffer)
{
    startGame();
    Server_Card *saga = put(players[0], "Test Saga", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Fetch", ZoneNames::STACK);
    ASSERT_TRUE(saga && spell);
    const unsigned id = resolveAsking(players[0], spell);
    ASSERT_NE(id, 0u);
    int pick = -1;
    for (int i = 0; i < lastPrompt.options_size(); ++i) {
        pick = lastPrompt.options(i).card().id() == saga->getId() ? i : pick;
    }
    ASSERT_GE(pick, 0);
    ASSERT_EQ(answer(players[0], id, unsigned(pick)), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(offers(players[0]).size(), 0);
}

TEST_F(SagaChaptersTest, AFinalChapterThatResolvesOffersTheTriggersWaitingForIt)
{
    startGame();
    Server_Card *watcher = enter(players[0], "Test Chapter Watcher");
    Server_Card *saga = enter(players[0], "Test Short Saga");
    ASSERT_TRUE(watcher && saga);
    ASSERT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk); // the final chapter resolves
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), watcher);
    EXPECT_EQ(tokens[0]->getOfferedTrigger(), 0);
    // Resolving it runs the watcher's effect.
    const int lifeBefore = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    ASSERT_EQ(resolve(players[0], tokens[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore + 5);
}

TEST_F(SagaChaptersTest, AFinalChapterTriggerWithALimitIsOfferedThatOftenATurn)
{
    startGame();
    Server_Card *watcher = enter(players[0], "Test Chapter Watcher"); // ActivationLimit$ 1
    ASSERT_TRUE(watcher);
    // Both final chapters wait on the stack before the first one resolves.
    ASSERT_TRUE(enter(players[0], "Test Short Saga"));
    ASSERT_TRUE(enter(players[0], "Test Three Drop Saga"));
    ASSERT_EQ(offers(players[0]).size(), 2);

    const auto watcherOffers = [&] {
        QList<Server_Card *> result;
        for (Server_Card *token : offers(players[0])) {
            if (token->getOfferedTriggerSource() == watcher) {
                result.append(token);
            }
        }
        return result;
    };
    const auto chapterOffer = [&]() -> Server_Card * {
        for (Server_Card *token : offers(players[0])) {
            if (token->getOfferedTriggerSource() != watcher) {
                return token;
            }
        }
        return nullptr;
    };
    ASSERT_NE(chapterOffer(), nullptr);
    ASSERT_EQ(resolve(players[0], chapterOffer()), Response::RespOk);
    ASSERT_EQ(watcherOffers().size(), 1);

    // Undoing the chapter withdraws the offer and gives its use back.
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer undoRc(0);
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, undoRc, undoGes), Response::RespOk);
    EXPECT_TRUE(watcherOffers().isEmpty());
    ASSERT_NE(chapterOffer(), nullptr);
    ASSERT_EQ(resolve(players[0], chapterOffer()), Response::RespOk);
    ASSERT_EQ(watcherOffers().size(), 1);

    ASSERT_EQ(resolve(players[0], watcherOffers().first()), Response::RespOk);
    ASSERT_NE(chapterOffer(), nullptr);
    ASSERT_EQ(resolve(players[0], chapterOffer()), Response::RespOk);
    EXPECT_TRUE(watcherOffers().isEmpty()) << "the second final chapter of the turn";
}

// CR 608.2b: an ability whose every target is illegal doesn't resolve, so nothing that waits for it triggers.
TEST_F(SagaChaptersTest, AFinalChapterThatFizzlesNeitherTriggersNorUsesTheLimit)
{
    startGame();
    Server_Card *watcher = enter(players[0], "Test Chapter Watcher"); // ActivationLimit$ 1
    Server_Card *victim = put(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_TRUE(watcher && victim);
    ASSERT_TRUE(enter(players[0], "Test Aimed Saga"));
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *chapter = offers(players[0])[0];
    ASSERT_EQ(arrowCmd(players[0], chapter, players[1], victim), Response::RespOk);

    // The only target leaves in response.
    CardToMove move;
    move.set_card_id(victim->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::HAND), 0, 0),
        Response::RespOk);
    ges.sendToGame(game);
    const int notes = noticeCount(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(resolveAsking(players[0], chapter), 0u);
    ASSERT_EQ(noticeCount(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED), notes + 1) << "the chapter fizzled";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a chapter that didn't resolve offers nothing";

    // The turn's one use is still there for a chapter that does resolve.
    ASSERT_TRUE(enter(players[0], "Test Short Saga"));
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getOfferedTriggerSource(), watcher);
}

TEST_F(SagaChaptersTest, AFinalChapterTriggerReadsTheManaValueOfItsSaga)
{
    startGame();
    const auto life = [this](int player) {
        return players[player]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    };
    ASSERT_TRUE(enter(players[0], "Test Chapter Drainer"));
    Server_Card *saga = enter(players[0], "Test Three Drop Saga");
    ASSERT_TRUE(saga);
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);

    // The Saga is sacrificed before the trigger resolves: its mana value is the one it had.
    CardToMove move;
    move.set_card_id(saga->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    const int mine = life(0);
    const int theirs = life(1);
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(life(0), mine + 3);
    EXPECT_EQ(life(1), theirs - 3);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer undoRc(0);
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, undoRc, undoGes), Response::RespOk);
    EXPECT_EQ(life(0), mine);
    EXPECT_EQ(life(1), theirs);
}

TEST_F(SagaChaptersTest, TwoFinalChaptersEachDrainForTheirOwnSaga)
{
    startGame();
    const auto life = [this] { return players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    ASSERT_TRUE(enter(players[0], "Test Chapter Drainer"));
    const int before = life();
    ASSERT_TRUE(enter(players[0], "Test Three Drop Saga"));
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(life(), before - 3);
    ASSERT_TRUE(enter(players[0], "Test Short Saga"));
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(life(), before - 4);
}

TEST_F(SagaChaptersTest, AChapterBeforeTheLastOffersNoFinalChapterTrigger)
{
    startGame();
    ASSERT_TRUE(enter(players[0], "Test Chapter Watcher"));
    ASSERT_TRUE(enter(players[0], "Test Saga"));
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk); // chapter I of III
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SagaChaptersTest, TheFinalChapterTriggeringOffersItsWatchers)
{
    startGame();
    Server_Card *watcher = enter(players[0], "Test Chapter Trigger Watcher");
    ASSERT_TRUE(enter(players[0], "Test Short Saga"));
    QList<int> sources;
    for (const Server_Card *token : offers(players[0])) {
        sources.append(token->getOfferedTriggerSource() == watcher ? 1 : 0);
    }
    EXPECT_EQ(indexes(players[0]).size(), 2); // chapter I and the watcher
    EXPECT_TRUE(sources.contains(1));
}

TEST_F(SagaChaptersTest, AChapterTheServerCannotRunIsStillOfferedAndRefusedOnResolve)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Bogus Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(setLore(players[0], saga, 1), Response::RespOk);
    Server_Card *chapter = nullptr;
    for (Server_Card *token : offers(players[0])) {
        if (token->getOfferedTrigger() == rules::kChapterOfferBase) {
            chapter = token;
        }
    }
    ASSERT_NE(chapter, nullptr);
    EXPECT_NE(resolve(players[0], chapter), Response::RespOk); // resolved by hand instead
    EXPECT_EQ(noticeCount(Event_GameLogNotice::RESOLVE_REFUSED), 1);
}

/// Chapter II names a card and chapter III's Effect waits for the first spell with that name.
class NamedChapterTest : public SagaChaptersTest
{
protected:
    /// Runs chapters II and III of a Test Prophecy, naming @p name. The hand holds two Test Named Spells and a Test
    /// Other Spell afterwards, less @p castBefore, which is cast between the two chapters.
    Server_Card *runToChapterThree(const std::string &name, const QString &castBefore = QString())
    {
        for (const char *spell : {"Test Named Spell", "Test Named Spell", "Test Other Spell"}) {
            put(players[0], spell, ZoneNames::HAND);
        }
        Server_Card *saga = enter(players[0], "Test Prophecy");
        if (!saga) {
            return nullptr;
        }
        dropOffers(players[0]);
        EXPECT_EQ(setLore(players[0], saga, 2), Response::RespOk);
        Server_Card *two = offerFor(players[0], 2);
        EXPECT_NE(two, nullptr);
        if (!two) {
            return nullptr;
        }
        const unsigned promptId = resolveAsking(players[0], two);
        EXPECT_NE(promptId, 0u) << "chapter II asks for the name";
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        cmd->set_text(name);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        EXPECT_EQ(saga->getChosenName().toStdString(), name);
        if (!castBefore.isEmpty()) {
            cast(castBefore);
        }
        EXPECT_EQ(setLore(players[0], saga, 3), Response::RespOk);
        Server_Card *three = offerFor(players[0], 3);
        EXPECT_NE(three, nullptr);
        if (!three) {
            return nullptr;
        }
        EXPECT_EQ(resolve(players[0], three), Response::RespOk);
        EXPECT_TRUE(saga->getChosenName().isEmpty()) << "chapter III forgets the name on the Saga";
        EXPECT_TRUE(offers(players[0]).isEmpty());
        return saga;
    }

    /// Casts a card called @p name from the hand through the command path.
    void cast(const QString &name)
    {
        int cardId = -1;
        for (const Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                cardId = card->getId();
            }
        }
        ASSERT_GE(cardId, 0) << name.toStdString();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(cardId);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    int handSize() const
    {
        return int(zone(players[0], ZoneNames::HAND)->getCards().size());
    }
};

TEST_F(NamedChapterTest, TheFirstSpellWithTheNameFromTheEarlierChapterDrawsTwo)
{
    startGame();
    ASSERT_NE(runToChapterThree("Test Named Spell"), nullptr);
    cast("Test Named Spell");
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1) << "the Effect kept the name although the Saga forgot it";
    const int before = handSize();
    ASSERT_EQ(resolve(players[0], tokens[0]), Response::RespOk);
    EXPECT_EQ(handSize(), before + 2);
    cast("Test Named Spell");
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "only the first one this turn";
}

TEST_F(NamedChapterTest, AnotherSpellOffersNothingAndTheNamedOneStillCounts)
{
    startGame();
    ASSERT_NE(runToChapterThree("Test Named Spell"), nullptr);
    cast("Test Other Spell");
    EXPECT_TRUE(offers(players[0]).isEmpty());
    cast("Test Named Spell"); // the second spell this turn, but the first with the name
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(NamedChapterTest, ANamedSpellCastBeforeTheChapterWasTheFirstOne)
{
    startGame();
    ASSERT_NE(runToChapterThree("Test Named Spell", "Test Named Spell"), nullptr);
    cast("Test Named Spell");
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the second one this turn";
}

TEST_F(NamedChapterTest, ANameNobodyCastsOffersNothing)
{
    startGame();
    ASSERT_NE(runToChapterThree("Test Plain"), nullptr);
    cast("Test Named Spell");
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(SagaChaptersTest, OtherCardsGainingLoreCountersOfferNothing)
{
    startGame();
    Server_Card *plain = enter(players[0], "Test Plain");
    ASSERT_NE(plain, nullptr);
    ASSERT_EQ(setLore(players[0], plain, 2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 0);
}

TEST_F(SagaChaptersTest, WithAutomationOffNothingIsOfferedOrAnnounced)
{
    startGame(false);
    Server_Card *saga = enter(players[0], "Test Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(setLore(players[0], saga, 3), Response::RespOk);
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 3);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(noticeCount(Event_GameLogNotice::TRIGGER_OFFERED), 0);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 0);
}

// SAGA-DFC: the last chapter of a double-faced Saga exiles it and returns it transformed.

/// Enters @p name, adds two lore counters, and returns the offered token of the last chapter (chapter II).
#define SAGA_TO_LAST_CHAPTER(name, saga, chapter)                                                                      \
    Server_Card *saga = enter(players[0], name);                                                                       \
    ASSERT_NE(saga, nullptr);                                                                                          \
    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);                                                         \
    Server_Card *chapter = nullptr;                                                                                    \
    for (Server_Card * token : offers(players[0])) {                                                                   \
        if (token->getOfferedTrigger() == rules::kChapterOfferBase + 1) {                                              \
            chapter = token;                                                                                           \
        }                                                                                                              \
    }                                                                                                                  \
    ASSERT_NE(chapter, nullptr)

TEST_F(SagaChaptersTest, ADoubleFacedSagasLastChapterReturnsItTransformedWithoutASacrificeNotice)
{
    startGame();
    SAGA_TO_LAST_CHAPTER("Test Turning Saga", saga, chapter);
    ASSERT_EQ(resolve(players[0], chapter), Response::RespOk);
    EXPECT_EQ(saga->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(saga->getActiveFace(), QStringLiteral("Test Turned Beast"));
    EXPECT_EQ(lore(saga), 0); // it is a new object: the lore counters are gone
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 0);
    // The returned card gets no new lore counter.
    EXPECT_EQ(lore(saga), 0);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 0);
}

TEST_F(SagaChaptersTest, UndoingTheLastChapterOfADoubleFacedSagaBringsItBackAsASagaWithItsCounters)
{
    startGame();
    SAGA_TO_LAST_CHAPTER("Test Turning Saga", saga, chapter);
    ASSERT_EQ(resolve(players[0], chapter), Response::RespOk);
    ASSERT_EQ(saga->getActiveFace(), QStringLiteral("Test Turned Beast"));
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(saga->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_TRUE(saga->getActiveFace().isEmpty());
    EXPECT_EQ(lore(saga), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    // The chapter is offered again.
    bool offered = false;
    for (const int index : indexes(players[0])) {
        offered = offered || index == rules::kChapterOfferBase + 1;
    }
    EXPECT_TRUE(offered);
}

TEST_F(SagaChaptersTest, ALastChapterThatReturnsTheSagaWithoutTransformingItStartsItOver)
{
    startGame();
    SAGA_TO_LAST_CHAPTER("Test Exiling Saga", saga, chapter);
    EXPECT_EQ(resolve(players[0], chapter), Response::RespOk);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    ASSERT_EQ(saga->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(lore(saga), 1); // a new object (CR 400.7): chapter I again
}

TEST_F(SagaChaptersTest, ALastChapterOfASagaWithNoBackFaceIsRefusedAndMovesNothing)
{
    startGame();
    SAGA_TO_LAST_CHAPTER("Test Hollow Saga", saga, chapter);
    EXPECT_NE(resolve(players[0], chapter), Response::RespOk);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::RESOLVE_REFUSED), 1);
    EXPECT_EQ(saga->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(lore(saga), 2);
}

TEST_F(SagaChaptersTest, ABindingSagasChaptersRunInOrderAndItIsSacrificedAfterThree)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(victim, nullptr);
    Server_Card *saga = enter(players[0], "Test Binding Saga");
    ASSERT_NE(saga, nullptr);
    EXPECT_EQ(lore(saga), 1);
    ASSERT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
    Server_Card *chapter = offers(players[0])[0];
    // Without an arrow the chapter asks for its target (OFFER-TARGET). Its own Saga is not an option: the target
    // must be a nonland permanent an opponent controls, so it never destroys the Saga itself.
    int options = 0;
    ASSERT_NE(resolveAsking(players[0], chapter, &options), 0u);
    EXPECT_EQ(lastPrompt.kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(options, 1);
    EXPECT_EQ(lastPrompt.options(0).card_id(), victim->getId());
    EXPECT_EQ(saga->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(victim->getZone()->getName(), QString(ZoneNames::TABLE)); // nothing happens before the answer
}

TEST_F(SagaChaptersTest, ABindingSagaRunsAllThreeChaptersThenIsAdvisedToBeSacrificed)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Plain", ZoneNames::TABLE);
    Server_Card *saga = enter(players[0], "Test Binding Saga");
    ASSERT_NE(victim, nullptr);
    ASSERT_NE(saga, nullptr);
    EXPECT_EQ(lore(saga), 1);
    Server_Card *chapter = offers(players[0])[0];
    ASSERT_EQ(arrowCmd(players[0], chapter, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolve(players[0], chapter), Response::RespOk);
    EXPECT_EQ(victim->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(saga->getZone()->getName(), QString(ZoneNames::TABLE));

    const int forests = zone(players[0], ZoneNames::TABLE)->getCards().size();
    ASSERT_EQ(phase(players[0], 3), Response::RespOk); // the first main phase: another lore counter, no stack
    EXPECT_EQ(lore(saga), 2);
    ASSERT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase + 1}));
    const unsigned promptId = resolveAsking(players[0], offers(players[0])[0]);
    if (promptId != 0) { // the library search asks which Forest
        ASSERT_EQ(answer(players[0], promptId, 0), Response::RespOk);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), forests + 1);

    // The next turn adds the third counter the same way (once per turn); here it is added by hand.
    ASSERT_EQ(setLore(players[0], saga, 3), Response::RespOk);
    EXPECT_EQ(lore(saga), 3);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 0);
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::SBA_SAGA_SACRIFICE), 1);
}

TEST_F(SagaChaptersTest, ACastBindingSagaGetsItsLoreCounterWhenItsSpellResolves)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Plain", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Binding Saga", ZoneNames::STACK);
    ASSERT_TRUE(victim && spell);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *saga = zone(players[0], ZoneNames::TABLE)->getCards()[0];
    EXPECT_EQ(lore(saga), 1);
    Server_Card *chapter = offers(players[0])[0];
    const unsigned id = resolveAsking(players[0], chapter); // no arrow: asks for the target, nothing destroyed yet
    ASSERT_NE(id, 0u);
    EXPECT_EQ(saga->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(victim->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_EQ(lastPrompt.options_size(), 1);
    ASSERT_EQ(answer(players[0], id, 0), Response::RespOk);
    EXPECT_EQ(victim->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(saga->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(SagaChaptersTest, ABindingSagaWithAutomationOffOffersNothingAndManualLoreStillWorks)
{
    startGame(false);
    Server_Card *saga = enter(players[0], "Test Binding Saga");
    ASSERT_NE(saga, nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(setLore(players[0], saga, 1), Response::RespOk);
    EXPECT_EQ(lore(saga), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// #2074: chapter II's Animate gives the Saga "{2}, {T}: create a Construct token". The client lists it by asking for
// the permanent's abilities with its card id, activates it by key, and the server pays {2} and the tap, then makes the
// token.
TEST_F(SagaChaptersTest, AnUrzaStyleChapterTwoGrantsATokenAbilityThatActivatesPaysAndUndoes)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Construct Saga");
    ASSERT_NE(saga, nullptr);
    ASSERT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase}));
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk); // I: "{T}: Add {C}."
    EXPECT_TRUE(grantedAbilitiesOf(game, server.library, saga).isEmpty())
        << "chapter I's mana line is offered by the mana path, not as an activated ability";

    ASSERT_EQ(setLore(players[0], saga, 2), Response::RespOk);
    ASSERT_EQ(indexes(players[0]), (QList<int>{rules::kChapterOfferBase + 1}));
    ASSERT_EQ(resolve(players[0], offers(players[0])[0]), Response::RespOk); // II
    const auto granted = grantedAbilitiesOf(game, server.library, saga);
    ASSERT_EQ(granted.size(), 1);
    EXPECT_EQ(granted[0].svar, QStringLiteral("ABToken"));

    bool listed = false;
    // Keep the answer alive: a range-for over a member of the temporary would read it after it is destroyed.
    const Response_CardSupport support = query(players[0], saga);
    for (const auto &ability : support.abilities()) {
        if (ability.ability_key() == granted[0].key.toStdString()) {
            listed = true;
            EXPECT_TRUE(ability.automated()) << ability.reason();
            EXPECT_FALSE(ability.is_mana_ability());
            EXPECT_EQ(ability.cost(), "2 T");
        }
    }
    EXPECT_TRUE(listed) << "the card support answer for the Saga's id lists the granted ability";

    addMana(players[0], QLatin1Char('C'), 2);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(saga->getId());
    cmd->set_ability_key(granted[0].key.toStdString());
    cmd->set_pay_cost(true);
    {
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility() && card->getOfferedTriggerSource() == saga) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    // pay_cost pays a granted ability's {T} too, not only its mana (#2737).
    EXPECT_TRUE(saga->getTapped()) << "{T} is paid";
    EXPECT_EQ(manaOf(players[0], QLatin1Char('C')), 0) << "{2} is paid";

    const QString constructName = QStringLiteral("Construct Token");
    ASSERT_EQ(countNamed(players[0], ZoneNames::TABLE, constructName), 0);
    ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, constructName), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, constructName), 0) << "undo takes the token back";
}

// #2075: chapter III searches the library for an artifact card with mana cost {0} or {1} (`ManaCost0` / `ManaCost1`).
TEST_F(SagaChaptersTest, AnUrzaStyleChapterThreeSearchesForAZeroOrOneCostArtifact)
{
    startGame();
    Server_Card *saga = enter(players[0], "Test Construct Saga");
    ASSERT_NE(saga, nullptr);
    dropOffers(players[0]);
    ASSERT_EQ(setLore(players[0], saga, 3), Response::RespOk);
    Server_Card *chapter = offerFor(players[0], 3);
    ASSERT_NE(chapter, nullptr);
    int options = 0;
    const unsigned promptId = resolveAsking(players[0], chapter, &options);
    ASSERT_NE(promptId, 0u) << "the search asks which artifact";
    // Test Plain ({2}), Test White Trinket ({W}) and the lands are not offered.
    ASSERT_EQ(options, 2);
    QStringList offered;
    for (const auto &option : lastPrompt.options()) {
        offered << QString::fromStdString(option.card().name());
    }
    QStringList sorted = offered;
    sorted.sort();
    EXPECT_EQ(sorted, (QStringList{QStringLiteral("Test Bauble"), QStringLiteral("Test Trinket")}));

    const QString picked = offered.value(0);
    const unsigned pickIndex = 0;
    ASSERT_EQ(answer(players[0], promptId, pickIndex), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, picked), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::DECK, picked), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, picked), 0) << "undo puts the artifact back";
    EXPECT_EQ(countNamed(players[0], ZoneNames::DECK, picked), 1);
}

} // namespace

// OFFER-TARGET (webatrice #129): Binding the Old Gods, automation on.
class OfferTargetTest : public SagaChaptersTest
{
protected:
    /// Binding the Old Gods enters, its lore offer resolves, and chapter I's offer is on the stack.
    Server_Card *chapterOne(Server_Card **saga = nullptr)
    {
        Server_Card *binding = enter(players[0], "Binding the Old Gods");
        EXPECT_NE(binding, nullptr);
        if (!binding) {
            return nullptr;
        }
        if (saga) {
            *saga = binding;
        }
        EXPECT_EQ(lore(binding), 1); // the lore counter goes on as it enters
        for (Server_Card *token : offers(players[0])) {
            if (token->getOfferedTrigger() == rules::kChapterOfferBase) {
                return token;
            }
        }
        ADD_FAILURE() << "no chapter I offer";
        return nullptr;
    }

    static bool inZone(Server_Player *player, const char *name, const Server_Card *card)
    {
        return zone(player, name)->getCards().contains(const_cast<Server_Card *>(card));
    }

    int optionFor(const Server_Card *card) const
    {
        for (int i = 0; i < lastPrompt.options_size(); ++i) {
            if (lastPrompt.options(i).card_id() == card->getId()) {
                return i;
            }
        }
        return -1;
    }
};

TEST_F(OfferTargetTest, EnteringAddsTheLoreCounterWithoutAStackToken)
{
    if (!bindingLoaded) {
        GTEST_SKIP() << "Forge cardsfolder not available";
    }
    startGame();
    Server_Card *binding = enter(players[0], "Binding the Old Gods");
    ASSERT_NE(binding, nullptr);
    EXPECT_EQ(lore(binding), 1); // 714.3a: the lore counter goes on as the Saga enters, with no stack
    EXPECT_FALSE(uis[0]->counterEvents.isEmpty());
    const QList<Server_Card *> pending = offers(players[0]);
    ASSERT_EQ(pending.size(), 1);
    EXPECT_EQ(pending[0]->getOfferedTrigger(), rules::kChapterOfferBase); // chapter I triggers from it
    EXPECT_TRUE(uis[0]->destroys.isEmpty());                              // no lore token came and went
}

TEST_F(OfferTargetTest, ATargetedChapterWithNoArrowAsksForTheTargetAndDestroysThePick)
{
    if (!bindingLoaded) {
        GTEST_SKIP() << "Forge cardsfolder not available";
    }
    startGame();
    Server_Card *theirs = put(players[1], "Test Plain", ZoneNames::TABLE);
    Server_Card *theirLand = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Plain", ZoneNames::TABLE);
    ASSERT_TRUE(theirs && theirLand && mine);
    Server_Card *binding = nullptr;
    Server_Card *chapter = chapterOne(&binding);
    ASSERT_NE(chapter, nullptr);
    EXPECT_EQ(lore(binding), 1);

    int options = 0;
    const unsigned id = resolveAsking(players[0], chapter, &options);
    ASSERT_NE(id, 0u) << "a targeted offer with no arrow must ask";
    EXPECT_EQ(lastPrompt.kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(lastPrompt.min(), 1u);
    EXPECT_EQ(lastPrompt.max(), 1u);
    EXPECT_EQ(options, 1); // only the opponent's nonland permanent is legal
    const int pick = optionFor(theirs);
    ASSERT_GE(pick, 0);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, theirs)); // nothing happened before the answer
    ASSERT_EQ(answer(players[0], id, unsigned(pick)), Response::RespOk);
    EXPECT_FALSE(inZone(players[1], ZoneNames::TABLE, theirs));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, mine));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, binding)); // the Saga itself is never destroyed
    for (const Server_Card *token : offers(players[0])) {
        EXPECT_NE(token->getOfferedTrigger(), rules::kChapterOfferBase); // chapter I left the stack
    }
    for (const auto &destroyed : uis[0]->destroys) {
        EXPECT_TRUE(destroyed.second) << "only ability tokens were removed";
    }
}

TEST_F(OfferTargetTest, AnArrowToALegalTargetWinsWithNoPrompt)
{
    if (!bindingLoaded) {
        GTEST_SKIP() << "Forge cardsfolder not available";
    }
    startGame();
    Server_Card *theirs = put(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(theirs, nullptr);
    Server_Card *chapter = chapterOne();
    ASSERT_NE(chapter, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_start_card_id(chapter->getId());
    cmd->set_target_player_id(players[1]->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_target_card_id(theirs->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(resolveAsking(players[0], chapter), 0u);
    EXPECT_FALSE(inZone(players[1], ZoneNames::TABLE, theirs));
}

TEST_F(OfferTargetTest, NoLegalTargetRemovesTheOfferWithALogLineAndDestroysNothing)
{
    if (!bindingLoaded) {
        GTEST_SKIP() << "Forge cardsfolder not available";
    }
    startGame();
    Server_Card *theirLand = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Plain", ZoneNames::TABLE);
    ASSERT_TRUE(theirLand && mine);
    Server_Card *binding = nullptr;
    Server_Card *chapter = chapterOne(&binding);
    ASSERT_NE(chapter, nullptr);
    EXPECT_EQ(resolveAsking(players[0], chapter), 0u);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, theirLand));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, mine));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, binding));
    EXPECT_EQ(noticeCount(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED), 1);
    for (const Server_Card *token : offers(players[0])) {
        EXPECT_NE(token->getOfferedTrigger(), rules::kChapterOfferBase);
    }
}

TEST_F(OfferTargetTest, CancellingTheTargetPickDeclinesTheChapterAndDestroysNothing)
{
    if (!bindingLoaded) {
        GTEST_SKIP() << "Forge cardsfolder not available";
    }
    startGame();
    Server_Card *theirs = put(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(theirs, nullptr);
    Server_Card *chapter = chapterOne();
    ASSERT_NE(chapter, nullptr);
    const unsigned id = resolveAsking(players[0], chapter);
    ASSERT_NE(id, 0u);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(id);
    cmd->set_cancel(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, theirs));
    for (const Server_Card *token : offers(players[0])) {
        EXPECT_NE(token->getOfferedTrigger(), rules::kChapterOfferBase);
    }
}

TEST_F(OfferTargetTest, WithAutomationOffNoTargetIsAskedAndNothingIsOffered)
{
    if (!bindingLoaded) {
        GTEST_SKIP() << "Forge cardsfolder not available";
    }
    startGame(false);
    Server_Card *theirs = put(players[1], "Test Plain", ZoneNames::TABLE);
    ASSERT_NE(theirs, nullptr);
    Server_Card *binding = enter(players[0], "Binding the Old Gods");
    ASSERT_NE(binding, nullptr);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, theirs));
    EXPECT_EQ(lore(binding), 0);
}
