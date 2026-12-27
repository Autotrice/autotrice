/** @file event_triggers_test.cpp
 *  @brief Drawn, Taps, LifeGained and BecomesTarget triggers offered for manual play (TRIG-S9).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"draw_mine", "Name:Test Draw Mine\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"draw_gated",
     "Name:Test Draw Gated\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Battlefield | IsPresent$ Creature.YouCtrl | "
     "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"draw_any", "Name:Test Draw Any\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Drawn | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"draw_second",
     "Name:Test Draw Second\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | Number$ 2 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"taps_self",
     "Name:Test Taps Self\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Taps | ValidCard$ Card.Self | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"taps_opp", "Name:Test Taps Opp\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Taps | ValidCard$ Artifact.OppCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"life_you", "Name:Test Life You\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ LifeGained | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"lifelost_you", "Name:Test Life Lost You\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ LifeLost | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"life_opp", "Name:Test Life Opp\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ LifeGained | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"target_self", "Name:Test Target Self\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ SpellAbility.OppCtrl | "
                    "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"target_first", "Name:Test Target First\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ BecomesTarget | ValidTarget$ Card.Self | FirstTime$ True | TriggerZones$ Battlefield | "
                     "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_enter", "Name:Test Zall Enter\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ ChangesZoneAll | ValidCards$ Land.YouCtrl | Destination$ Battlefield | "
                   "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_gy", "Name:Test Zall Graveyard\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ ChangesZoneAll | ValidCards$ Card.YouOwn | Origin$ Graveyard | Destination$ Any | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_dies", "Name:Test Zall Dies\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ ChangesZoneAll | ValidCards$ Card.YouCtrl | Origin$ Battlefield | Destination$ Graveyard | "
                  "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_limit",
     "Name:Test Zall Limit\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZoneAll | ValidCards$ Land.YouCtrl | Destination$ Battlefield | ActivationLimit$ 1 | "
     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_draw_any", "Name:Test Zall Draw Any\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ ChangesZoneAll | ValidCards$ Card.YouOwn | Origin$ Library | Destination$ Hand | "
                      "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_draw_land", "Name:Test Zall Draw Land\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ ChangesZoneAll | ValidCards$ Land.YouOwn | Origin$ Library | Destination$ Hand | "
                       "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"zall_exile", "Name:Test Zall Exile\nManaCost:2\nTypes:Sorcery\n"
                   "A:SP$ ChangeZoneAll | ChangeType$ Land | Origin$ Graveyard | Destination$ Exile\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"one_tgt", "Name:Test One Target\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1\n"},
    {"two_tgt", "Name:Test Two Targets\nManaCost:R\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 2 | NumAtt$ 1\n"},
    {"single_watch", "Name:Test Single Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | IsSingleTarget$ True | "
                     "TargetsValid$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                     "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"untap_mill", "Name:Test Untap Mill\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Untaps | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                   "SVar:TrigMill:DB$ Mill | Defined$ TriggeredCardController | NumCards$ 1\n"},
    {"lifelost_mill", "Name:Test Life Lost Mill\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ LifeLost | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                      "SVar:TrigMill:DB$ Mill | Defined$ TriggeredPlayer | NumCards$ X\n"
                      "SVar:X:TriggerCount$LifeAmount\n"},
    {"lifelost_turn",
     "Name:Test Life Lost Your Turn\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ LifeLost | ValidPlayer$ Opponent | PlayerTurn$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"magecraft", "Name:Test Magecraft\nManaCost:2 U\nTypes:Creature Wizard\nPT:2/2\n"
                  "T:Mode$ SpellCastOrCopy | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
                  "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"mill_watcher", "Name:Test Mill Watcher\nManaCost:1\nTypes:Artifact\n"
                     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Graveyard | ValidCard$ Creature.!token+OppOwn | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"leave_gy", "Name:Test Leave Gy\nManaCost:2\nTypes:Creature Knight\nPT:2/2\n"
                 "T:Mode$ ChangesZone | Origin$ Graveyard | Destination$ Any | ValidCard$ Card.Creature+Other+YouOwn | "
                 "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"leave_table", "Name:Test Leave Table\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ ChangesZone | Origin$ Battlefield | ValidCard$ Card.Self | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"grave_effect", "Name:Test Grave Effect\nManaCost:U B\nTypes:Creature Wizard\nPT:2/2\n"
                     "A:AB$ Effect | Cost$ 0 | Triggers$ EffectTrig\n"
                     "SVar:EffectTrig:Mode$ ChangesZone | Origin$ Any | Destination$ Graveyard | "
                     "ValidCard$ Card.!token+OppOwn | TriggerZones$ Command | Execute$ TrigLose\n"
                     "SVar:TrigLose:DB$ LoseLife | Defined$ TriggeredCardOwner | LifeAmount$ 1\n"},
    {"sting", "Name:Test Sting\nManaCost:3 R\nTypes:Enchantment\n"
              "T:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | "
              "Execute$ TrigDmg\nSVar:TrigDmg:DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 1\n"},
    {"panha", "Name:Test Panha\nManaCost:4\nTypes:Artifact\n"
              "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
              "ValidCause$ Artifact,Creature | Destination$ Battlefield | Description$ doubles ETB\n"},
    {"panha_any", "Name:Test Panha Any\nManaCost:4\nTypes:Artifact\n"
                  "S:Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | Description$ doubles every trigger\n"},
    {"panha_dies", "Name:Test Panha Dies\nManaCost:4\nTypes:Artifact\n"
                   "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
                   "ValidCause$ Creature | Origin$ Battlefield | Destination$ Graveyard | Description$ doubles dies\n"},
    {"etb_creature", "Name:Test Etb Creature\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"etb_land", "Name:Test Etb Land\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | "
                 "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"dies_power_gain",
     "Name:Test Dies Power Gain\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigGain\nSVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
     "SVar:X:TriggeredCard$CardPower\n"},
    {"etb_power_gain", "Name:Test Etb Power Gain\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                       "TriggerZones$ Battlefield | Execute$ TrigGain\nSVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                       "SVar:X:TriggeredCard$CardPower\n"},
    {"etb_counter",
     "Name:Test Etb Counter\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigPut\nSVar:TrigPut:DB$ PutCounter | Defined$ TriggeredCard | "
     "CounterType$ P1P1 | CounterNum$ 1\n"},
    {"dies_token", "Name:Test Dies Token\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
                   "TriggerZones$ Battlefield | Execute$ TrigTok\nSVar:TrigTok:DB$ Token | TokenScript$ w_1_1_test | "
                   "TokenAmount$ 1 | TokenOwner$ TriggeredCardController\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"limited_effect",
     "Name:Test Limited Effect\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ Effect | Cost$ 0 | Duration$ Permanent | Triggers$ EffectTrig\n"
     "SVar:EffectTrig:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Command | ActivationLimit$ 1 | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"heal", "Name:Test Heal\nManaCost:W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"heal_zero", "Name:Test Heal Zero\nManaCost:W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 0\n"},
    {"life_first", "Name:Test Life First\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ LifeGained | ValidPlayer$ You | FirstTime$ True | TriggerZones$ Battlefield | "
                   "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"hurt", "Name:Test Hurt\nManaCost:B\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ Opponent | LifeAmount$ 3\n"},
    {"mill_spell", "Name:Test Mill Spell\nManaCost:U\nTypes:Sorcery\nA:SP$ Mill | Defined$ Opponent | NumCards$ 2\n"},
};

/// TRIG-RECHECK: real Forge scripts (FORGE_CARDSFOLDER), by file; the tests skip when it is unset.
const char *kRealCards[] = {"l/lagonna_band_elder.txt", "s/settlement_blacksmith.txt",
                            "s/saruli_gatekeepers.txt", "p/pacifism.txt",
                            "s/short_sword.txt",        "a/azorius_guildgate.txt",
                            "f/faerie_mastermind.txt",  "a/alandra_sky_dreamer.txt",
                            "h/hero_of_iroas.txt",      "c/colleen_wing_street_samurai.txt",
                            "d/divination.txt",         "i/immortal_phoenix.txt",
                            "b/bottle_golems.txt"};
const char *kRealNames[] = {"Lagonna-Band Elder", "Settlement Blacksmith",
                            "Saruli Gatekeepers", "Pacifism",
                            "Short Sword",        "Azorius Guildgate",
                            "Faerie Mastermind",  "Alandra, Sky Dreamer",
                            "Hero of Iroas",      "Colleen Wing, Street Samurai",
                            "Divination",         "Immortal Phoenix",
                            "Bottle Golems"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Draw Mine",
                             "Test Draw Gated",
                             "Test Draw Any",
                             "Test Draw Second",
                             "Test Taps Self",
                             "Test Taps Opp",
                             "Test Life You",
                             "Test Life Opp",
                             "Test Life Lost You",
                             "Test Target Self",
                             "Test Target First",
                             "Test Bolt",
                             "Test One Target",
                             "Test Two Targets",
                             "Test Single Watcher",
                             "Test Zall Enter",
                             "Test Zall Graveyard",
                             "Test Zall Dies",
                             "Test Zall Limit",
                             "Test Zall Draw Any",
                             "Test Zall Draw Land",
                             "Test Zall Exile",
                             "Test Bear",
                             "Test Untap Mill",
                             "Test Life Lost Mill",
                             "Test Life Lost Your Turn",
                             "Test Magecraft",
                             "Test Mill Watcher",
                             "Test Leave Gy",
                             "Test Leave Table",
                             "Test Grave Effect",
                             "Test Cantrip",
                             "Test Limited Effect",
                             "Test Heal",
                             "Test Heal",
                             "Test Heal Zero",
                             "Test Life First",
                             "Test Hurt",
                             "Test Mill Spell",
                             "Test Sting",
                             "Test Panha",
                             "Test Panha",
                             "Test Panha Any",
                             "Test Panha Dies",
                             "Test Etb Creature",
                             "Test Etb Land",
                             "Test Bear",
                             "Test Dies Power Gain",
                             "Test Etb Power Gain",
                             "Test Etb Counter",
                             "Test Dies Token"}) {
        deck.addCard(name, "main");
    }
    if (!realScript(kRealCards[0]).isEmpty()) {
        for (const char *name : kRealNames) {
            deck.addCard(name, "main");
        }
        deck.addCard("Azorius Guildgate", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EventTriggersTest : public ::testing::Test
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
        for (const char *file : kRealCards) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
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

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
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

    /// `sender` (default `from`) is the player who draws the arrow; `from` owns the stack the source sits on.
    Response::ResponseCode arrowCmd(Server_Player *from,
                                    Server_Card *source,
                                    Server_Player *to,
                                    Server_Card *target,
                                    Server_Player *sender = nullptr)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(sender ? sender : from, command);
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
};

TEST_F(EventTriggersTest, DrawnOffersWatchersByWhoDrew)
{
    startGame();
    place(players[0], "Test Draw Mine", ZoneNames::TABLE);
    place(players[0], "Test Draw Second", ZoneNames::TABLE);
    place(players[1], "Test Draw Any", ZoneNames::TABLE);

    ASSERT_EQ(drawCmd(players[0], 2), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 3) << "one offer per card drawn, plus Number$ 2 on the second card only";
    EXPECT_EQ(memberCount(players[1]), 2) << "the any-player watcher sees both";
    int second = 0;
    for (Server_Card *offer : offers(players[0])) {
        second += offer->getName() == "Test Draw Second" ? 1 : 0;
        EXPECT_FALSE(offer->getAnnotation().contains("Forest")) << "the drawn card is never named";
    }
    EXPECT_EQ(second, 1);

    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 3) << "an opponent's draw is not 'you draw'";
    EXPECT_EQ(memberCount(players[1]), 3);
}

TEST_F(EventTriggersTest, IsPresentGatesAnEventTriggerAtOfferTime)
{
    startGame();
    place(players[0], "Test Draw Gated", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "no creature you control: the intervening if is false";

    place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Draw Gated");
}

#define NEED_FORGE()                                                                                                   \
    if (realScript(kRealCards[0]).isEmpty()) {                                                                         \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(EventTriggersTest, RecheckEnchantmentGoneBeforeResolveDoesNothing)
{
    NEED_FORGE();
    startGame();
    Server_Card *pacifism = place(players[0], "Pacifism", ZoneNames::TABLE);
    Server_Card *creature = place(players[0], "Lagonna-Band Elder", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {creature}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "an enchantment you control: offered";
    const int life = players[0]->getCounters().value(0)->getCount();

    ASSERT_EQ(moveCmd(players[0], {pacifism}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the offer stays on the stack";
    Server_Card *offer = offers(players[0])[0];
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk) << "resolving is not refused";
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the offer is removed";
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life) << "603.4: the condition is false, no life gained";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << "one undo unit";
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
}

TEST_F(EventTriggersTest, RecheckStillTrueStillResolves)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Pacifism", ZoneNames::TABLE);
    Server_Card *creature = place(players[0], "Lagonna-Band Elder", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {creature}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 3);
}

TEST_F(EventTriggersTest, RecheckEquipmentLeavesBeforeTheDrawDoesNothing)
{
    NEED_FORGE();
    startGame();
    Server_Card *sword = place(players[0], "Short Sword", ZoneNames::TABLE);
    Server_Card *creature = place(players[0], "Settlement Blacksmith", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {creature}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();

    ASSERT_EQ(moveCmd(players[0], {sword}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand) << "no card drawn";
}

TEST_F(EventTriggersTest, RecheckCompareGateFlipsWhenAGateLeaves)
{
    NEED_FORGE();
    startGame();
    Server_Card *first = place(players[0], "Azorius Guildgate", ZoneNames::TABLE);
    place(players[0], "Azorius Guildgate", ZoneNames::TABLE);
    Server_Card *creature = place(players[0], "Saruli Gatekeepers", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {creature}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "two Gates: GE2";
    const int life = players[0]->getCounters().value(0)->getCount();

    ASSERT_EQ(moveCmd(players[0], {first}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life) << "one Gate is not two";
}

TEST_F(EventTriggersTest, TapsOffersOnlyWhenAnUntappedPermanentIsTapped)
{
    startGame();
    Server_Card *self = place(players[0], "Test Taps Self", ZoneNames::TABLE);
    Server_Card *other = place(players[0], "Test Taps Opp", ZoneNames::TABLE);
    place(players[1], "Test Taps Opp", ZoneNames::TABLE);

    ASSERT_EQ(tapCmd(players[0], self, true), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Taps Self");
    EXPECT_EQ(offers(players[1]).size(), 1) << "only the opponent-artifact watcher sees it; Card.Self watches itself";

    ASSERT_EQ(tapCmd(players[0], self, true), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "already tapped: nothing new";
    ASSERT_EQ(tapCmd(players[0], self, false), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "untapping is not tapping";

    ASSERT_EQ(tapCmd(players[0], other, true), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 2) << "the opponent's watcher sees my artifact tap";
    EXPECT_EQ(offers(players[0]).size(), 1) << "my own watcher wants an opponent's artifact";
}

TEST_F(EventTriggersTest, LifeGainedOffersOnlyForGains)
{
    startGame();
    place(players[0], "Test Life You", ZoneNames::TABLE);
    place(players[1], "Test Life Opp", ZoneNames::TABLE);

    ASSERT_EQ(lifeCmd(players[0], -3), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());

    ASSERT_EQ(lifeCmd(players[0], 5), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "one gain, however large";
    EXPECT_EQ(offers(players[1]).size(), 1) << "an opponent gained life";

    ASSERT_EQ(lifeCmd(players[1], 2), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "my watcher wants my own gain";
    EXPECT_EQ(offers(players[1]).size(), 1)
        << "the opponent watcher wants an opponent's gain; player 1 is not their own opponent";
}

TEST_F(EventTriggersTest, ResolvedGainLifeOffersLifeGainedToYouAndOpponentWatchersAndUndoWithdraws)
{
    startGame();
    place(players[0], "Test Life You", ZoneNames::TABLE);
    place(players[1], "Test Life Opp", ZoneNames::TABLE);
    Server_Card *heal = place(players[0], "Test Heal", ZoneNames::STACK);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], heal), Response::RespOk);
    ASSERT_EQ(players[0]->getLifeTotal(), life + 3);
    EXPECT_EQ(offers(players[0]).size(), 1) << "my own gain offers my You watcher once";
    EXPECT_EQ(offers(players[1]).size(), 1) << "the opponent's watcher sees my gain";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(EventTriggersTest, UndoOfAResolvedGainOffersNoLifeLostWatcher)
{
    startGame();
    place(players[0], "Test Life Lost You", ZoneNames::TABLE);
    ASSERT_EQ(resolveCmd(players[0], place(players[0], "Test Heal", ZoneNames::STACK)), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a gain is not a loss";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "undoing a gain is not losing life";
}

TEST_F(EventTriggersTest, LifeGainedFirstTimeFiresAgainAfterTheFirstGainIsUndone)
{
    startGame();
    place(players[0], "Test Life First", ZoneNames::TABLE);
    ASSERT_EQ(resolveCmd(players[0], place(players[0], "Test Heal", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(resolveCmd(players[0], place(players[0], "Test Heal", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the undone gain never happened, so this is the first time";
}

TEST_F(EventTriggersTest, DamageToAPlayerIsNotALifeGain)
{
    startGame();
    place(players[0], "Test Life You", ZoneNames::TABLE);
    place(players[1], "Test Life Opp", ZoneNames::TABLE);
    ASSERT_EQ(resolveCmd(players[0], place(players[0], "Test Hurt", ZoneNames::STACK)), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(EventTriggersTest, ResolvedGainOfZeroLifeOffersNothing)
{
    startGame();
    place(players[0], "Test Life You", ZoneNames::TABLE);
    place(players[1], "Test Life Opp", ZoneNames::TABLE);
    Server_Card *heal = place(players[0], "Test Heal Zero", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], heal), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(EventTriggersTest, LifeGainedFirstTimeFiresOnceAcrossTwoResolvedGains)
{
    startGame();
    place(players[0], "Test Life First", ZoneNames::TABLE);
    ASSERT_EQ(resolveCmd(players[0], place(players[0], "Test Heal", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], place(players[0], "Test Heal", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the second gain this turn is not the first time";
}

TEST_F(EventTriggersTest, BecomesTargetNeedsAnArrowFromAStackCard)
{
    startGame();
    Server_Card *watcher = place(players[0], "Test Target Self", ZoneNames::TABLE);
    place(players[0], "Test Target First", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Bolt", ZoneNames::STACK);
    Server_Card *theirs = place(players[1], "Test Bolt", ZoneNames::STACK);

    ASSERT_EQ(arrowCmd(players[0], mine, players[0], watcher), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "my own spell is not an opponent's source";

    ASSERT_EQ(arrowCmd(players[1], theirs, players[0], watcher), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Target Self");
    EXPECT_EQ(offers(players[0])[0]->getOfferedTriggerSource(), watcher);
}

TEST_F(EventTriggersTest, ChangesZoneAllOffersOncePerBatch)
{
    startGame();
    place(players[0], "Test Zall Enter", ZoneNames::TABLE);
    place(players[0], "Test Zall Limit", ZoneNames::TABLE);
    place(players[1], "Test Zall Enter", ZoneNames::TABLE);
    Server_Card *a = place(players[0], "Forest", ZoneNames::HAND);
    Server_Card *b = place(players[0], "Forest", ZoneNames::HAND);
    Server_Card *c = place(players[0], "Forest", ZoneNames::HAND);

    ASSERT_EQ(moveCmd(players[0], {a, b}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2)
        << "two lands moved together are one batch; ActivationLimit$ 1 offers it once";
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Zall Enter");
    EXPECT_EQ(offers(players[0])[1]->getName(), "Test Zall Limit");
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "my lands are not 'lands you control' for them";

    ASSERT_EQ(moveCmd(players[0], {c}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 3)
        << "the next batch is another offer, but the limited trigger is used up this turn";

    ASSERT_EQ(moveCmd(players[0], {a}, ZoneNames::TABLE, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 3) << "reordering inside the battlefield changes no zone";
}

TEST_F(EventTriggersTest, ChangesZoneAllReadsOriginDestinationAndOwner)
{
    startGame();
    place(players[0], "Test Zall Graveyard", ZoneNames::TABLE);
    Server_Card *a = place(players[0], "Forest", ZoneNames::GRAVE);
    Server_Card *b = place(players[0], "Forest", ZoneNames::GRAVE);
    Server_Card *theirs = place(players[1], "Forest", ZoneNames::GRAVE);

    ASSERT_EQ(moveCmd(players[1], {theirs}, ZoneNames::GRAVE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "their graveyard card is not 'one of your cards'";

    ASSERT_EQ(moveCmd(players[0], {a, b}, ZoneNames::GRAVE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);

    Server_Card *c = place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {c}, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "entering a graveyard is not leaving one";
}

TEST_F(EventTriggersTest, ChangesZoneAllLeaversSeeTheBatchTheyLeaveWith)
{
    startGame();
    Server_Card *watcher = place(players[0], "Test Zall Dies", ZoneNames::TABLE);
    Server_Card *land = place(players[0], "Forest", ZoneNames::TABLE);

    ASSERT_EQ(moveCmd(players[0], {watcher, land}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the watcher saw itself and the land leave in one batch";
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Zall Dies");
}

TEST_F(EventTriggersTest, ChangesZoneAllHidesWhatAHiddenMoveHolds)
{
    startGame();
    place(players[0], "Test Zall Draw Any", ZoneNames::TABLE);
    place(players[0], "Test Zall Draw Land", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "a draw names no card, so only the card-agnostic watcher offers";
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Zall Draw Any");
}

TEST_F(EventTriggersTest, ChangesZoneAllOffersAfterAResolve)
{
    startGame();
    place(players[0], "Test Zall Graveyard", ZoneNames::TABLE);
    place(players[0], "Test Zall Enter", ZoneNames::TABLE);
    place(players[0], "Forest", ZoneNames::GRAVE);
    place(players[0], "Forest", ZoneNames::GRAVE);
    Server_Card *spell = place(players[0], "Test Zall Exile", ZoneNames::STACK);

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
    ASSERT_EQ(offers(players[0]).size(), 1) << "both lands left the graveyard in one effect";
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Zall Graveyard");
}

TEST_F(EventTriggersTest, ChangesZoneAllAutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Zall Enter", ZoneNames::TABLE);
    Server_Card *land = place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {land}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2) << "manual play still works";
}

TEST_F(EventTriggersTest, AutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *self = place(players[0], "Test Taps Self", ZoneNames::TABLE);
    place(players[0], "Test Draw Mine", ZoneNames::TABLE);
    place(players[0], "Test Life You", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(tapCmd(players[0], self, true), Response::RespOk);
    ASSERT_EQ(lifeCmd(players[0], 3), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(self->getTapped()) << "manual play still works";
}

TEST_F(EventTriggersTest, UntapsOffersForSingleAndUntapAllSkippingDoesntUntapAndMillsController)
{
    startGame();
    place(players[0], "Test Untap Mill", ZoneNames::TABLE);
    Server_Card *a = place(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *b = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *frozen = place(players[1], "Forest", ZoneNames::TABLE);
    a->setTapped(true);
    b->setTapped(true);
    frozen->setTapped(true);
    frozen->setDoesntUntap(true);

    // Untapping a single tapped permanent triggers once and mills that permanent's controller.
    ASSERT_EQ(tapCmd(players[1], a, false), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Untap Mill");
    const int p1GraveBefore = zone(players[1], ZoneNames::GRAVE)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), p1GraveBefore + 1)
        << "Defined$ TriggeredCardController mills the untapped permanent's controller";

    // Untapping an already-untapped card does nothing.
    ASSERT_EQ(tapCmd(players[1], a, false), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    // Untap-all (card_id == -1) untaps b, skips frozen (doesntUntap), and skips already-untapped a -> 1 trigger.
    ASSERT_EQ(tapCmd(players[1], nullptr, false), Response::RespOk);
    EXPECT_FALSE(b->getTapped());
    EXPECT_TRUE(frozen->getTapped());
    ASSERT_EQ(offers(players[0]).size(), 1);
}

TEST_F(EventTriggersTest, LifeLostOffersOnManualAndResolvedLossMillsByAmountAndUndoes)
{
    startGame();
    place(players[0], "Test Life Lost Mill", ZoneNames::TABLE);
    place(players[0], "Test Life Lost Your Turn", ZoneNames::TABLE);
    place(players[1], "Test Life Lost Your Turn", ZoneNames::TABLE);

    // Gaining life does not trigger LifeLost.
    ASSERT_EQ(lifeCmd(players[1], 3), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    // Manual life loss by opponent: triggers both LifeLost watchers on player 0 (player 0 is turn player).
    ASSERT_EQ(lifeCmd(players[1], -4), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2);
    Server_Card *millOffer = nullptr;
    for (Server_Card *o : offers(players[0])) {
        if (o->getName() == "Test Life Lost Mill") {
            millOffer = o;
        }
    }
    ASSERT_NE(millOffer, nullptr);
    const int p1GraveBefore = zone(players[1], ZoneNames::GRAVE)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], millOffer), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), p1GraveBefore + 4)
        << "TriggerCount$LifeAmount mills equal to the life lost";

    // Player 0 losing life on player 0's turn does NOT trigger player 1's PlayerTurn$ True watcher.
    ASSERT_EQ(lifeCmd(players[0], -2), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty());

    // Automated LoseLife spell (3 life to each opponent) triggers LifeLost for each opponent and undo withdraws them.
    const int offersBefore = offers(players[0]).size();
    Server_Card *hurt = place(players[0], "Test Hurt", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], hurt), Response::RespOk);
    // G1a: one watcher's offers for the same trigger and event kind share a token, so the 2 opponents x 2 watchers
    // are 4 members in 2 new tokens, not 4 tokens.
    const QList<Server_Card *> hurtOffers = offers(players[0]);
    EXPECT_EQ(hurtOffers.size(), offersBefore + 2);
    int members = 0;
    for (Server_Card *token : hurtOffers) {
        members += token->getOfferCount();
    }
    EXPECT_EQ(members, offersBefore + 4);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), offersBefore) << "undo withdraws LifeLost offers created by the resolve";
}

TEST_F(EventTriggersTest, SpellCastOrCopyOffersOnMatchingCast)
{
    startGame();
    place(players[0], "Test Magecraft", ZoneNames::TABLE);
    Server_Card *instant = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *creature = place(players[0], "Test Bear", ZoneNames::HAND);

    ASSERT_EQ(moveCmd(players[0], {creature}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "creature spell is not Instant,Sorcery";

    ASSERT_EQ(moveCmd(players[0], {instant}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Magecraft");
}

/// SPELLCAST-TARGETS-VALID: a TargetsValid$ trigger is judged when the spell's arrow is drawn, not when it is cast.
TEST_F(EventTriggersTest, SpellCastTargetsValidSelfOffersWhenTheSpellTargetsTheWatcher)
{
    if (realScript("h/hero_of_iroas.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *hero = place(players[0], "Hero of Iroas", ZoneNames::TABLE);
    Server_Card *other = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "no target chosen yet: the cast alone offers nothing";

    ASSERT_EQ(arrowCmd(players[0], bolt, players[0], other), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "Card.Self: the spell targets another creature";

    ASSERT_EQ(arrowCmd(players[0], bolt, players[0], hero, players[1]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an arrow another player draws from the spell is not a target choice";

    ASSERT_EQ(arrowCmd(players[0], bolt, players[0], hero), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Hero of Iroas");
    EXPECT_EQ(offers(players[0])[0]->getOfferedTriggerSource(), hero);

    // An opponent's spell at the hero is not "a spell you cast".
    Server_Card *theirs = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {theirs}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[1], theirs, players[0], hero), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(EventTriggersTest, SpellCastTargetsValidCreatureYouCtrlOfferedOncePerSpell)
{
    if (realScript("c/colleen_wing_street_samurai.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    place(players[0], "Colleen Wing, Street Samurai", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine2 = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);

    ASSERT_EQ(arrowCmd(players[0], bolt, players[1], theirs), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a creature an opponent controls is not 'you control'";
    ASSERT_EQ(arrowCmd(players[0], bolt, players[0], mine), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(arrowCmd(players[0], bolt, players[0], mine2), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "a second matching target is the same spell: no second offer";
}

TEST_F(EventTriggersTest, SpellCastIsSingleTargetOffersOnlyForASpellThatTakesOneTarget)
{
    startGame();
    place(players[0], "Test Single Watcher", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine2 = place(players[0], "Test Bear", ZoneNames::TABLE);

    Server_Card *two = place(players[0], "Test Two Targets", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {two}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[0], two, players[0], mine), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "it may still take a second target";
    ASSERT_EQ(arrowCmd(players[0], two, players[0], mine2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "two targets";

    Server_Card *one = place(players[0], "Test One Target", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {one}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[0], one, players[0], mine), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Single Watcher");
}

TEST_F(EventTriggersTest, SpellCastTargetsValidStaysManualWithoutAutomation)
{
    if (realScript("h/hero_of_iroas.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(false);
    Server_Card *hero = place(players[0], "Hero of Iroas", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowCmd(players[0], bolt, players[0], hero), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(EventTriggersTest, TriggeredActivatorTakesDamageFromTheCasterOnly)
{
    startGame();
    place(players[0], "Test Sting", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {mine}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "ValidActivatingPlayer$ Opponent: your own cast does not trigger";

    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {theirs}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int casterLife = players[1]->getLifeTotal();
    const int watcherLife = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), casterLife - 1) << "Defined$ TriggeredActivator is the player who cast";
    EXPECT_EQ(players[0]->getLifeTotal(), watcherLife);
}

TEST_F(EventTriggersTest, ZoneChangedOffersForMillLeaveGyLeaveTableAndEffectTriggeredOwner)
{
    startGame();
    place(players[0], "Test Mill Watcher", ZoneNames::TABLE);
    place(players[0], "Test Leave Gy", ZoneNames::TABLE);
    Server_Card *leaveTable = place(players[0], "Test Leave Table", ZoneNames::TABLE);
    Server_Card *guildmage = place(players[0], "Test Grave Effect", ZoneNames::TABLE);

    // Activate AB$ Effect and resolve it so the command-zone ChangesZone trigger is active.
    ASSERT_EQ(activateCmd(players[0], guildmage, 0), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    // Opponent's non-token creature moved from hand to graveyard triggers both Mill Watcher and Grave Effect.
    Server_Card *oppBear = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {oppBear}, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2);
    Server_Card *effectOffer = nullptr;
    for (Server_Card *o : offers(players[0])) {
        if (o->getName() == "Test Grave Effect") {
            effectOffer = o;
        }
    }
    ASSERT_NE(effectOffer, nullptr);
    const int p1LifeBefore = players[1]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], effectOffer), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), p1LifeBefore - 1)
        << "Defined$ TriggeredCardOwner drains the milled/discarded card's owner";

    // Opponent's creature TOKEN dying does NOT match !token+OppOwn.
    const int offersBeforeToken = offers(players[0]).size();
    Server_Card *token = nullptr;
    {
        GameEventStorage ges;
        token = players[1]->createTokenCard(zone(players[1], ZoneNames::TABLE), {"Test Bear", ""}, 0, 0, "", true, ges);
    }
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(moveCmd(players[1], {token}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), offersBeforeToken) << "tokens do not match !token";

    // Your creature leaving your graveyard triggers Test Leave Gy.
    Server_Card *myBear = place(players[0], "Test Bear", ZoneNames::GRAVE);
    const int offersBeforeGy = offers(players[0]).size();
    ASSERT_EQ(moveCmd(players[0], {myBear}, ZoneNames::GRAVE, ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), offersBeforeGy + 1);

    // Permanent with Origin$ Battlefield (omitted Destination$) sees itself leave the battlefield.
    const int offersBeforeLeave = offers(players[0]).size();
    ASSERT_EQ(moveCmd(players[0], {leaveTable}, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), offersBeforeLeave + 1);
    EXPECT_EQ(offers(players[0]).last()->getName(), "Test Leave Table");

    // Automated Mill spell mills 2 cards from each opponent and triggers Grave Effect on each milled card.
    const int offersBeforeMill = offers(players[0]).size();
    Server_Card *millSpell = place(players[0], "Test Mill Spell", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], millSpell), Response::RespOk);
    EXPECT_GE(offers(players[0]).size(), offersBeforeMill + 4)
        << "2 cards milled per opponent (2 opponents) -> at least 4 Grave Effect offers";
}

TEST_F(EventTriggersTest, PanharmoniconOffersAnEntersTriggerOneExtraTime)
{
    startGame();
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    place(players[0], "Test Etb Land", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "no doubler: one offer";

    // Panharmonicon enters (an artifact): the creature trigger is still single at that moment only for cards that
    // entered before it; the bear that enters next triggers twice.
    Server_Card *panha = place(players[0], "Test Panha", ZoneNames::HAND);
    const int before = memberCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], {panha}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), before) << "an artifact enters but no trigger watches it";

    Server_Card *bear2 = place(players[0], "Test Bear", ZoneNames::HAND);
    const int beforeDouble = memberCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], {bear2}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), beforeDouble + 2) << "a creature entering triggers the watcher an extra time";

    // A land is not an artifact or creature: its trigger is not doubled.
    Server_Card *forest = place(players[0], "Forest", ZoneNames::HAND);
    const int beforeLand = memberCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], {forest}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), beforeLand + 1);
}

TEST_F(EventTriggersTest, TwoPanharmoniconsStackToThreeOffersAndUndoWithdrawsThem)
{
    startGame();
    place(players[0], "Test Panha", ZoneNames::TABLE);
    place(players[0], "Test Panha", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 3) << "1 + 2 doublers";
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 1);
    EXPECT_EQ(memberCount(players[0]), 2) << "the other two offers stay";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life) << "undo takes the life back";
    EXPECT_EQ(memberCount(players[0]), 3) << "undo restores the resolved offer";
}

TEST_F(EventTriggersTest, PanharmoniconWithoutValidModeDoublesEveryModeOfItsPermanentsButNotOthers)
{
    startGame();
    place(players[0], "Test Panha Any", ZoneNames::TABLE);
    place(players[0], "Test Dies Power Gain", ZoneNames::TABLE); // a dies trigger, not an enters trigger
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 2) << "a dies trigger of a permanent they control triggers twice";
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
    EXPECT_EQ(memberCount(players[0]), 2) << "undo restores the resolved offer";

    place(players[1], "Test Dies Power Gain", ZoneNames::TABLE); // opponent's permanent: not covered
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[1], {theirs}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1);
}

TEST_F(EventTriggersTest, PanharmoniconDyingFormDoublesDiesTriggersOnlyForADyingCreature)
{
    startGame();
    place(players[0], "Test Panha Dies", ZoneNames::TABLE);
    place(players[0], "Test Dies Power Gain", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 2);
    // An entering creature is not a death: an enters trigger stays single.
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    const int before = memberCount(players[0]);
    Server_Card *bear2 = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear2}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), before + 1);
}

TEST_F(EventTriggersTest, PanharmoniconOnlyCoversItsControllersPermanents)
{
    startGame();
    place(players[1], "Test Panha", ZoneNames::TABLE); // the opponent's doubler
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(EventTriggersTest, PanharmoniconDoublesNothingWithAutomationOff)
{
    startGame(false);
    place(players[0], "Test Panha", ZoneNames::TABLE);
    place(players[0], "Test Etb Creature", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

/// EVENT-CARD-AMOUNTS: a Triggered* amount reads the event card's last-known facts, also after the card left.
TEST_F(EventTriggersTest, TriggeredCardAmountReadsTheDiedCreatureLastKnownPowerAndUndoes)
{
    startGame();
    place(players[0], "Test Dies Power Gain", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 2)
        << "the bear is in the graveyard; its power as it died (2) is the amount";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life) << "undo takes the life back";
}

TEST_F(EventTriggersTest, TriggeredCardAmountForAnEnteredCreatureThatLeftBeforeResolveUsesItsLastKnownFacts)
{
    startGame();
    place(players[0], "Test Etb Power Gain", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 2)
        << "gone from the battlefield: last-known power";
}

TEST_F(EventTriggersTest, TriggeredCardAmountOffNothingIsOffered)
{
    startGame(false);
    place(players[0], "Test Dies Power Gain", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(EventTriggersTest, RealTriggeredCardPowerScriptsNoLongerReportTheirAmount)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *path :
         {"d/death_watch.txt", "c/cacophony_scamp.txt", "d/dreadhorde_butcher.txt", "d/dying_wish.txt"}) {
        QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        server.library.addScript(QString::fromLatin1(path), QString::fromUtf8(file.readAll()));
    }
    for (const char *name : {"Death Watch", "Cacophony Scamp", "Dreadhorde Butcher", "Dying Wish"}) {
        const auto script = server.library.find(QString::fromLatin1(name)).script;
        ASSERT_NE(script, nullptr) << name;
        const rules::FaceSupport support = rules::checkSupport(script->faces.first());
        for (const rules::AbilitySupport &ab : support.abilities) {
            for (const QString &reason : ab.reasons) {
                EXPECT_FALSE(reason.startsWith(QLatin1String("expr:")) && reason.contains(QLatin1String("Amount")))
                    << name << ": " << ab.reasons.join(", ").toStdString();
                EXPECT_FALSE(reason.contains(QLatin1String("TriggeredCard$"))) << name << ": " << reason.toStdString();
            }
        }
    }
}

/// TRIGGERED-CARD-DEFINED: Defined$ TriggeredCard acts on the event card only while it is still the same object.
TEST_F(EventTriggersTest, TriggeredCardCounterLandsOnTheEnteredCreatureAndUndoes)
{
    startGame();
    place(players[0], "Test Etb Counter", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(
        bear->getCounter(Server_Card::canonicalCounterId(Server_Card::normalizeCounterType(QStringLiteral("P1P1")))),
        1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(
        bear->getCounter(Server_Card::canonicalCounterId(Server_Card::normalizeCounterType(QStringLiteral("P1P1")))),
        0);
}

TEST_F(EventTriggersTest, TriggeredCardCounterFizzlesWhenTheCardLeftAndCameBack)
{
    startGame();
    place(players[0], "Test Etb Counter", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_GE(offers(players[0]).size(), 1);
    Server_Card *first = offers(players[0]).first();
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], first), Response::RespOk);
    EXPECT_EQ(
        bear->getCounter(Server_Card::canonicalCounterId(Server_Card::normalizeCounterType(QStringLiteral("P1P1")))), 0)
        << "the bear that came back is a new object (rule 400.7)";
}

TEST_F(EventTriggersTest, TriggeredCardControllerOwnsTheTokensEvenAfterTheCardLeft)
{
    startGame();
    server.library.addTokenScript("w_1_1_test",
                                  "Name:Test Soldier Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\nOracle:\n");
    place(players[0], "Test Dies Token", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[1], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1)
        << "the dead creature's controller gets the token";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1)
        << "only the watcher itself on the resolver's side";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(EventTriggersTest, RealTriggeredCardDefinedScriptsNoLongerReportTheirCodes)
{
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    for (const char *path : {"e/experiment_twelve.txt", "g/goldvein_hydra.txt", "a/aerid_konstrari.txt",
                             "g/grakmaw_skyclave_ravager.txt", "h/hooded_hydra.txt"}) {
        QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        server.library.addScript(QString::fromLatin1(path), QString::fromUtf8(file.readAll()));
    }
    for (const char *name :
         {"Experiment Twelve", "Goldvein Hydra", "Aerid Konstrari", "Grakmaw, Skyclave Ravager", "Hooded Hydra"}) {
        const auto script = server.library.find(QString::fromLatin1(name)).script;
        ASSERT_NE(script, nullptr) << name;
        for (const auto &face : script->faces) {
            const rules::FaceSupport support = rules::checkSupport(face);
            for (const rules::AbilitySupport &ab : support.abilities) {
                for (const QString &reason : ab.reasons) {
                    EXPECT_NE(reason, QLatin1String("defined:PutCounter.TriggeredCard")) << name;
                    EXPECT_NE(reason, QLatin1String("token-owner:TriggeredCardController")) << name;
                }
            }
        }
    }
}

/// LKI-TRIGGERED: Defined$ TriggeredNewCardLKICopy is the card as the object it became in the graveyard.
static int namedIn(Server_CardZone *zone, const QString &name)
{
    int count = 0;
    for (const Server_Card *card : zone->getCards()) {
        count += card->getName() == name ? 1 : 0;
    }
    return count;
}

TEST_F(EventTriggersTest, ImmortalPhoenixDiesReturnsToHandAndUndoes)
{
    NEED_FORGE();
    startGame();
    Server_Card *phoenix = place(players[0], "Immortal Phoenix", ZoneNames::TABLE);
    ASSERT_NE(phoenix, nullptr);
    const int handBefore = namedIn(zone(players[0], ZoneNames::HAND), "Immortal Phoenix");
    ASSERT_EQ(moveCmd(players[0], {phoenix}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(namedIn(zone(players[0], ZoneNames::HAND), "Immortal Phoenix"), handBefore + 1);
    EXPECT_EQ(namedIn(zone(players[0], ZoneNames::GRAVE), "Immortal Phoenix"), 0);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(namedIn(zone(players[0], ZoneNames::HAND), "Immortal Phoenix"), handBefore);
    EXPECT_EQ(namedIn(zone(players[0], ZoneNames::GRAVE), "Immortal Phoenix"), 1)
        << "undo puts it back in the graveyard";
}

TEST_F(EventTriggersTest, ImmortalPhoenixThatLeftTheGraveyardIsNotReturned)
{
    NEED_FORGE();
    startGame();
    Server_Card *phoenix = place(players[0], "Immortal Phoenix", ZoneNames::TABLE);
    ASSERT_NE(phoenix, nullptr);
    const int handBefore = namedIn(zone(players[0], ZoneNames::HAND), "Immortal Phoenix");
    ASSERT_EQ(moveCmd(players[0], {phoenix}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    const QList<Server_Card *> pending = offers(players[0]);
    ASSERT_EQ(pending.size(), 1);
    Server_Card *dead = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        dead = card->getName() == "Immortal Phoenix" ? card : dead;
    }
    ASSERT_NE(dead, nullptr);
    ASSERT_EQ(moveCmd(players[0], {dead}, ZoneNames::GRAVE, ZoneNames::EXILE), Response::RespOk);
    resolveCmd(players[0], pending.first());
    EXPECT_EQ(namedIn(zone(players[0], ZoneNames::HAND), "Immortal Phoenix"), handBefore)
        << "the exiled card is a new object (rule 400.7); the trigger can't find it";
    EXPECT_EQ(namedIn(zone(players[0], ZoneNames::EXILE), "Immortal Phoenix"), 1);
}

TEST_F(EventTriggersTest, BottleGolemsGainsItsPumpedPowerAsItDiedAndUndoes)
{
    NEED_FORGE();
    startGame();
    Server_Card *golems = place(players[0], "Bottle Golems", ZoneNames::TABLE);
    ASSERT_NE(golems, nullptr);
    golems->setPT(QStringLiteral("6/6"));
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(moveCmd(players[0], {golems}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 6) << "its power as it died, not the printed 3";
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
}

TEST_F(EventTriggersTest, RealTriggeredNewCardScriptsNoLongerReportTheirCode)
{
    NEED_FORGE();
    const auto script = server.library.find(QStringLiteral("Immortal Phoenix")).script;
    ASSERT_NE(script, nullptr);
    for (const rules::AbilitySupport &ab : rules::checkSupport(script->faces.first()).abilities) {
        for (const QString &reason : ab.reasons) {
            EXPECT_FALSE(reason.contains(QLatin1String("TriggeredNewCard"))) << reason.toStdString();
        }
    }
}

} // namespace

// TRIGGER-PARAMS-2: Number$ N is the Nth card its drawer drew this turn.
TEST_F(EventTriggersTest, DrawnNumberCountsPerPlayerThisTurnAndStartsOverNextTurn)
{
    startGame();
    place(players[0], "Test Draw Second", ZoneNames::TABLE);
    auto secondOffers = [&]() {
        int n = 0;
        for (Server_Card *offer : offers(players[0])) {
            n += offer->getName() == "Test Draw Second" ? 1 : 0;
        }
        return n;
    };
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(secondOffers(), 0) << "the first card is not the second";
    ASSERT_EQ(drawCmd(players[1], 3), Response::RespOk);
    EXPECT_EQ(secondOffers(), 0) << "an opponent's draws are not counted for you";
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(secondOffers(), 1) << "your second card this turn";
    ASSERT_EQ(drawCmd(players[0], 2), Response::RespOk);
    EXPECT_EQ(secondOffers(), 1) << "the third and fourth cards are not the second";
}

TEST_F(EventTriggersTest, DrawnNumberUndoDrawGivesBackTheOrdinal)
{
    startGame();
    place(players[0], "Test Draw Second", ZoneNames::TABLE);
    auto secondOffers = [&]() {
        int n = 0;
        for (Server_Card *offer : offers(players[0])) {
            n += offer->getName() == "Test Draw Second" ? 1 : 0;
        }
        return n;
    };
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    GameCommand undo;
    undo.MutableExtension(Command_UndoDraw::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(game->getTurnHistory()->drawn.value(players[0]->getPlayerId(), 0), 0) << "the undone draw is uncounted";
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(secondOffers(), 0) << "the redrawn card is the first again";
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(secondOffers(), 1);
}

// CR 603.2: a trigger needs its event to have happened. Undoing the draw takes back the offer the draw made.
TEST_F(EventTriggersTest, UndoDrawWithdrawsTheDrawTriggersOffer)
{
    startGame();
    place(players[0], "Test Draw Mine", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameCommand undo;
    undo.MutableExtension(Command_UndoDraw::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the offer goes with the undone draw";
}

// #2367: an undo after a multi-card draw never withdraws an earlier single-card draw's offer.
TEST_F(EventTriggersTest, UndoAfterAMultiCardDrawKeepsTheEarlierDrawsOffer)
{
    startGame();
    place(players[0], "Test Draw Mine", ZoneNames::TABLE);
    GameCommand undo;
    undo.MutableExtension(Command_UndoDraw::ext);

    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int first = offers(players[0])[0]->getId();
    ASSERT_EQ(memberCount(players[0]), 1);

    ASSERT_EQ(drawCmd(players[0], 2), Response::RespOk);
    ASSERT_EQ(memberCount(players[0]), 3) << "one more per card drawn";

    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 3) << "the multi-card draw's offers aren't tracked per card: none withdrawn";
    bool firstKept = false;
    for (Server_Card *offer : offers(players[0])) {
        firstKept = firstKept || offer->getId() == first;
    }
    EXPECT_TRUE(firstKept) << "the first draw really happened: its offer stays";

    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 3) << "the second card of the multi-card draw: none withdrawn either";

    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(memberCount(players[0]), 2) << "undoing the first draw withdraws its offer";
    for (Server_Card *offer : offers(players[0])) {
        EXPECT_NE(offer->getId(), first);
    }
}

// #2367: each undo withdraws the offer of the draw it undoes, however many undos follow one another.
TEST_F(EventTriggersTest, RepeatedUndoDrawsWithdrawEachDrawsOffer)
{
    startGame();
    place(players[0], "Test Draw Mine", ZoneNames::TABLE);
    GameCommand undo;
    undo.MutableExtension(Command_UndoDraw::ext);

    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int first = offers(players[0])[0]->getId();
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2);
    ASSERT_EQ(memberCount(players[0]), 2);

    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the second draw's offer goes with it";
    EXPECT_EQ(offers(players[0])[0]->getId(), first) << "the first draw's offer stays";

    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the first draw's offer goes with its undo";
}

TEST_F(EventTriggersTest, FaerieMastermindOffersOnTheOpponentsSecondDrawAndUndoRestoresTheCount)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Faerie Mastermind", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "their first card";
    ASSERT_EQ(drawCmd(players[0], 2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "your own draws are not an opponent's";
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "their second card this turn";
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "their third is not the second";

    const int ownDrawn = game->getTurnHistory()->drawn.value(players[0]->getPlayerId(), 0);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1) << "you draw a card";
    EXPECT_EQ(game->getTurnHistory()->drawn.value(players[0]->getPlayerId(), 0), ownDrawn + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(game->getTurnHistory()->drawn.value(players[0]->getPlayerId(), 0), ownDrawn)
        << "undo restores the draw count";
}

TEST_F(EventTriggersTest, AlandraOffersTheDrakeOnYourSecondDrawOnly)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Alandra, Sky Dreamer", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    ASSERT_EQ(drawCmd(players[1], 2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an opponent's draws are not yours";
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Alandra, Sky Dreamer");
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the third card is not the second";
}

// EFFECT-DRAW-EVENTS: cards a resolved Draw effect draws raise the same Drawn events a hand-made draw does.
TEST_F(EventTriggersTest, DrawSpellOffersDrawnWatchersPerCardAndUndoWithdrawsThem)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Test Draw Mine", ZoneNames::TABLE);
    place(players[0], "Test Draw Second", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Divination", ZoneNames::STACK);
    const int pid = players[0]->getPlayerId();
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    auto count = [&](const char *name) {
        int n = 0;
        for (Server_Card *offer : offers(players[0])) {
            // G1a: identical offers from one event share a token; count the triggers it stands for.
            n += offer->getName() == name ? offer->getOfferCount() : 0;
        }
        return n;
    };
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 2);
    EXPECT_EQ(game->getTurnHistory()->drawn.value(pid, 0), 2) << "the draws are in the turn history";
    EXPECT_EQ(count("Test Draw Mine"), 2) << "'whenever you draw a card' fires once per card";
    EXPECT_EQ(count("Test Draw Second"), 1) << "Number$ 2 fires on the second card only";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(game->getTurnHistory()->drawn.value(pid, 0), 0) << "undo takes the draws out of the turn history";
    EXPECT_EQ(count("Test Draw Mine"), 0) << "the offers go with the resolve";
    EXPECT_EQ(count("Test Draw Second"), 0);
}

TEST_F(EventTriggersTest, DrawSpellContinuesTheTurnsDrawOrdinal)
{
    NEED_FORGE();
    startGame();
    place(players[0], "Test Draw Second", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    Server_Card *spell = place(players[0], "Divination", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    int n = 0;
    for (Server_Card *offer : offers(players[0])) {
        n += offer->getName() == "Test Draw Second" ? 1 : 0;
    }
    EXPECT_EQ(n, 1) << "the spell's first card is the turn's second";
    EXPECT_EQ(game->getTurnHistory()->drawn.value(players[0]->getPlayerId(), 0), 3);
}

/// Takes an offer off the stack the way an undo or a refused offer does (its use goes back).
static void withdrawOffer(Server_Game *game, Server_Player *player, Server_Card *offer)
{
    GameEventStorage ges;
    effectsupport::withdrawOffers(game, {{player->getPlayerId(), offer->getId()}}, ges);
}

TEST_F(EventTriggersTest, EffectTriggerActivationLimitCapsOfferKeepsUseOnDeclineGivesBackOnWithdrawAndResetsNextTurn)
{
    startGame();
    Server_Card *fx = place(players[0], "Test Limited Effect", ZoneNames::TABLE);
    ASSERT_EQ(activateCmd(players[0], fx, 0), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], zone(players[0], ZoneNames::STACK)->getCards().last()), Response::RespOk);

    // First draw offers once; withdrawing it (an offer that did not stand) refunds the turn limit.
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1);
    withdrawOffer(game, players[0], triggerOffers(players[0]).first());
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());

    // Draw again -> offered again; next draw the same turn is capped by ActivationLimit$ 1.
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "ActivationLimit$ 1 suppresses second offer this turn";
    withdrawOffer(game, players[0], triggerOffers(players[0]).first());

    // Resolve a cantrip, verify limit hits, undo the cantrip (withdrawing offer & refunding limit), then draw again.
    Server_Card *cantrip = place(players[0], "Test Cantrip", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], cantrip), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
    // #2131: the capped draw is an undo entry of its own; undoing it leaves the cantrip's offer.
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(triggerOffers(players[0]).isEmpty());

    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(triggerOffers(players[0]).size(), 1) << "undo refunded Effect ActivationLimit use";

    // Next turn resets the turnHistoryEpoch cap.
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 2) << "new turn allows ActivationLimit$ 1 Effect trigger again";

    // Declining an offer by hand keeps the turn's use: the trigger happened.
    ASSERT_EQ(moveCmd(players[0], {triggerOffers(players[0]).last()}, ZoneNames::STACK, ZoneNames::GRAVE),
              Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(triggerOffers(players[0]).size(), 1) << "a declined offer still used the turn's ActivationLimit$ 1";
}
