/** @file undo_snapshot_entries_test.cpp
 *  @brief UNDO-S3: a command of an automated game that pushes no resolve record gets a Snapshot entry holding its
 *  reverse delta; the server's untap and turn draw do too. Undo and undo-to-point apply the deltas (and records, in
 *  between) newest first. Made-up cards.
 */

#include "game/effect_support_counter_mill.h"
#include "game/effect_support_damage.h"
#include "game/effect_support_move_verdict.h"
#include "game/effect_support_replacement_gates.h"
#include "game/effect_support_untap_face_up.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_unless_cost.h"
#include "game/undo_entries.h"
#include "game_state_dump.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QElapsedTimer>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_resolve_history_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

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
    {"gain1", "Name:Test Gain1\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"rush", "Name:Test Rush\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +2\n"},
    {"doom", "Name:Test Doom\nManaCost:B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"watcher", "Name:Test Watcher\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Land | "
                "TriggerZones$ Battlefield | Static$ True | Execute$ TrigLife | TriggerDescription$ Landfall.\n"
                "SVar:TrigLife:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"elf", "Name:Test Elf\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
            "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
            "Execute$ TrigLife | TriggerDescription$ When CARDNAME enters, gain 1 life.\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"slay", "Name:Test Slay\nManaCost:B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"altar", "Name:Test Altar\nManaCost:3\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C | Amount$ 2\n"},
    {"horn", "Name:Test Horn\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ T | LifeAmount$ 1\n"},
    // #3912: permanents that change the turn while they are there (like Stasis, Intruder Alarm and Upwelling).
    {"stasis", "Name:Test Stasis\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ BeginPhase | ActiveZones$ Battlefield | Phase$ Untap | Skip$ True\n"},
    {"alarm", "Name:Test Alarm\nManaCost:2 U\nTypes:Enchantment\n"
              "R:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Land | ValidStepTurnToController$ You | "
              "Layer$ CantHappen\n"},
    {"well", "Name:Test Well\nManaCost:3 G\nTypes:Enchantment\nS:Mode$ UnspentMana\n"},
    {"no_extra_turns", "Name:Test No Extra Turns\nManaCost:3\nTypes:Artifact\n"
                       "R:Event$ BeginTurn | ActiveZones$ Battlefield | ExtraTurn$ True | Skip$ True\n"},
    {"odd_step", "Name:Test Odd Step\nManaCost:2 B\nTypes:Enchantment\n"
                 "R:Event$ BeginPhase | ActiveZones$ Battlefield | Phase$ NoSuchPhaseAtAll | Skip$ True\n"},
    // #3913: permanents that change an event while they are there (Rest in Peace, Furnace of Rath, Doubling Season,
    // Spider-Punk and others), and Teferi's Protection.
    {"rest", "Name:Test Rest\nManaCost:1 W\nTypes:Enchantment\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card | "
             "ReplaceWith$ Exile\n"
             "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"furnace", "Name:Test Furnace\nManaCost:1 R R R\nTypes:Enchantment\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card | ValidTarget$ Permanent,Player | "
                "ReplaceWith$ DmgTwice\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"season", "Name:Test Season\nManaCost:4 G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
               "EffectOnly$ True | ReplaceWith$ DoubleCounters\n"
               "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\n"
               "SVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"helm", "Name:Test Helm\nManaCost:2 W\nTypes:Artifact\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | Prevent$ True\n"},
    {"defiance", "Name:Test Defiance\nManaCost:1 R\nTypes:Enchantment\n"
                 "R:Event$ Counter | ValidSA$ Spell,Activated,Triggered | Layer$ CantHappen | "
                 "ActiveZones$ Battlefield\n"},
    {"odd_draw", "Name:Test Odd Draw\nManaCost:1 U\nTypes:Enchantment\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
                 "SVar:Body:DB$ MadeUpApi | Defined$ You\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"flare", "Name:Test Flare\nManaCost:2 R\nTypes:Enchantment\n"
              "T:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ TrigMana | "
              "TriggerZones$ Battlefield | Static$ True\n"
              "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ You\n"},
    {"explorer", "Name:Test Explorer\nManaCost:1 G\nTypes:Creature Scout\nPT:1/1\n"
                 "S:Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1\n"},
    {"returner", "Name:Test Returner\nManaCost:2 U\nTypes:Creature Spirit\nPT:2/2\n"
                 "T:Mode$ PhaseIn | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife | "
                 "TriggerDescription$ When CARDNAME phases in, gain 1 life.\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"shelter", "Name:Test Shelter\nManaCost:2 W\nTypes:Instant\n"
                "A:SP$ Effect | Duration$ UntilYourNextTurn | StaticAbilities$ STCantChange | SubAbility$ DBPump\n"
                "SVar:DBPump:DB$ Pump | Defined$ You | Duration$ UntilYourNextTurn | KW$ Protection from everything | "
                "SubAbility$ DBPhases\n"
                "SVar:STCantChange:Mode$ CantChangeLife | ValidPlayer$ You\n"
                "SVar:DBPhases:DB$ Phases | Defined$ Valid Permanent.YouCtrl | SubAbility$ DBChange\n"
                "SVar:DBChange:DB$ ChangeZone | Origin$ Stack | Destination$ Exile\n"},
    // #3916: spells that look over the battlefield by themselves (Innocent Blood, Overrun, bolster, Unsubstantiate).
    {"toll", "Name:Test Toll\nManaCost:B\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ Player | SacValid$ Creature\n"},
    {"rally", "Name:Test Rally\nManaCost:G\nTypes:Sorcery\n"
              "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ +1 | NumDef$ +1\n"},
    {"train", "Name:Test Train\nManaCost:W\nTypes:Sorcery\nA:SP$ PutCounter | Bolster$ 1\n"},
    {"census", "Name:Test Census\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ Draw | NumCards$ 1 | ConditionPresent$ Creature.YouCtrl\n"},
    {"recall", "Name:Test Recall\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature,Card.inZoneStack | TgtZone$ Stack,Battlefield | "
               "Origin$ Battlefield,Stack | Destination$ Hand\n"},
    {"spread", "Name:Test Spread\nManaCost:U\nTypes:Sorcery\nA:SP$ Proliferate\n"},
    {"sword", "Name:Test Sword\nManaCost:1\nTypes:Artifact Equipment\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact Equipment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Hit\n"
             "SVar:Hit:AB$ GainLife | Cost$ Unattach<OriginalHost/Test Rock> | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gain1", "Test Bear", "Test Elf", "Test Rush", "Test Watcher", "Test Doom"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    deck.addCard("Test Rock", "main");
    deck.addCard("Test Slay", "main");
    deck.addCard("Test Slay", "main");
    deck.addCard("Test Altar", "main");
    deck.addCard("Test Horn", "main");
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UndoSnapshotEntriesTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    QuietUserInterface *judgeUi = nullptr;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
        game->setActivePhase(3); // the first main phase, where lands are played
    }

    void TearDown() override
    {
        delete game;
        delete judgeUi;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    /// Moves the first library card called @p name to @p zone (outside any command, so no entry).
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> already = to->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) { // a zone may put the card at either end
                    if (!already.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static GameCommand moveCommand(Server_Player *player, const char *from, const char *to, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(from);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(to);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return command;
    }

    static GameCommand tokenCommand(const char *name)
    {
        GameCommand command;
        auto *token = command.MutableExtension(Command_CreateToken::ext);
        token->set_zone(ZoneNames::TABLE);
        token->set_card_name(name);
        token->set_pt("1/1");
        token->set_destroy_on_zone_change(true);
        token->set_x(2);
        token->set_y(1);
        return command;
    }

    /// An arrow from a spell of @p player to a permanent of theirs.
    static GameCommand aimCommand(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        GameCommand command;
        auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(player->getPlayerId());
        arrow->set_start_zone(ZoneNames::STACK);
        arrow->set_start_card_id(spell->getId());
        arrow->set_target_player_id(player->getPlayerId());
        arrow->set_target_zone(ZoneNames::TABLE);
        arrow->set_target_card_id(target->getId());
        return command;
    }

    static GameCommand resolveCommand(Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return command;
    }

    static GameCommand sacrificeForManaCommand(const Server_Card *altar, const Server_Card *creature)
    {
        GameCommand command;
        auto *tap = command.MutableExtension(Command_TapForMana::ext);
        tap->set_card_id(altar->getId());
        tap->set_ability_index(0);
        tap->set_sacrifice_card_id(creature->getId());
        return command;
    }

    static GameCommand activateCommand(const Server_Card *card)
    {
        GameCommand command;
        auto *activate = command.MutableExtension(Command_ActivateAbility::ext);
        activate->set_card_id(card->getId());
        activate->set_ability_index(0);
        activate->set_pay_cost(true);
        return command;
    }

    static int stackSize(const Server_Player *player)
    {
        return int(player->getZones().value(ZoneNames::STACK)->getCards().size());
    }

    static GameCommand undoManaCommand()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return command;
    }

    /// How many entries the zones of all players have for @p card.
    int placesOf(const Server_Card *card) const
    {
        int places = 0;
        for (const Server_Player *player : players) {
            for (const Server_CardZone *zone : player->getZones()) {
                places += int(zone->getCards().count(const_cast<Server_Card *>(card)));
            }
        }
        return places;
    }

    /// @p creature was sacrificed for mana after the newest entry: that is undone only after the mana.
    void
    expectUndoOnlyAfterTheMana(Server_Player *p, Server_Card *altar, Server_Card *creature, const QStringList &want)
    {
        ASSERT_EQ(run(p, sacrificeForManaCommand(altar, creature)), Response::RespOk);
        ASSERT_TRUE(p->getZones().value(ZoneNames::GRAVE)->getCards().contains(creature));
        const QStringList sacrificed = dump();
        EXPECT_NE(undo(p), Response::RespOk);
        expectSame(sacrificed);
        EXPECT_EQ(placesOf(creature), 1);
        ASSERT_EQ(run(p, undoManaCommand()), Response::RespOk);
        ASSERT_EQ(undo(p), Response::RespOk);
        EXPECT_EQ(placesOf(creature), 1);
        expectSame(want);
    }

    Response::ResponseCode undo(Server_Player *player, std::optional<int> toId = std::nullopt)
    {
        GameCommand command;
        auto *undoCmd = command.MutableExtension(Command_UndoResolve::ext);
        if (toId) {
            undoCmd->set_to_record_id(*toId);
        }
        return run(player, command);
    }

    QStringList dump() const
    {
        return gamedump::dumpState(game);
    }

    void expectSame(const QStringList &want)
    {
        EXPECT_TRUE(dump() == want) << gamedump::firstDifference(want, dump()).toStdString();
    }

    int entries() const
    {
        return game->resolveRecordCount();
    }

    const ResolveRecord &newest() const
    {
        return game->lastUndoEntry();
    }

    static int handIndex(Server_Player *player, const Server_Card *card)
    {
        return int(player->getZones().value(ZoneNames::HAND)->getCards().indexOf(const_cast<Server_Card *>(card)));
    }

    /// The player whose turn it is (the one whose commands the manual-play checks allow).
    Server_Player *active() const
    {
        return players[game->getActivePlayer()];
    }
};

TEST_F(UndoSnapshotEntriesTest, PlayingALandRecordsOneEntryAndUndoReturnsItToHandAtTheSameIndex)
{
    Server_Player *p = active();
    put(p, "Test Gain1", ZoneNames::HAND);
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    put(p, "Test Bear", ZoneNames::HAND);
    const int index = handIndex(p, land);
    const QStringList before = dump();
    const int entriesBefore = entries();

    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    ASSERT_EQ(entries(), entriesBefore + 1);
    EXPECT_EQ(newest().kind, ResolveRecord::Snapshot);
    EXPECT_EQ(newest().spellName, QStringLiteral("Play Test Meadow"));
    EXPECT_EQ(newest().casterPlayerId, p->getPlayerId());
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::TABLE));

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(entries(), entriesBefore);
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(handIndex(p, land), index);
    expectSame(before);
}

TEST_F(UndoSnapshotEntriesTest, UndoingAMoveFromTheHandNamesNoCardToTheOpponent)
{
    Server_Player *p = active();
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    ResponseContainer moveRc(0);
    GameEventStorage flushGes; // the command publishes its own entry
    ASSERT_EQ(p->processGameCommand(moveCommand(p, ZoneNames::HAND, ZoneNames::GRAVE, land), moveRc, flushGes),
              Response::RespOk);
    ASSERT_TRUE(newest().spellNameHidden);
    EXPECT_EQ(newest().displayName(false), QStringLiteral("a face-down spell"));
    EXPECT_EQ(newest().displayName(true), QStringLiteral("Move Test Meadow to the graveyard"));

    // The published history: each viewer's own copy; only the actor's label has the name.
    int checkedLabels = 0;
    for (const auto *item : flushGes.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_ResolveHistoryChanged::ext)) {
            continue;
        }
        const auto &list = event.GetExtension(Event_ResolveHistoryChanged::ext).entries();
        ASSERT_GT(list.size(), 0);
        const QString label = QString::fromStdString(list[list.size() - 1].label());
        EXPECT_EQ(label.contains("Test Meadow"), event.player_id() == p->getPlayerId()) << label.toStdString();
        ++checkedLabels;
    }
    EXPECT_GT(checkedLabels, 0);

    // The undo notice: the public (others') copy names no card.
    Command_UndoResolve command;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdUndoResolve(command, rc, ges), Response::RespOk);
    int notices = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_GameLogNotice::ext)) {
            continue;
        }
        ++notices;
        const QString name = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).card_name());
        if (item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            EXPECT_FALSE(name.contains("Test Meadow")) << name.toStdString();
        }
    }
    EXPECT_GT(notices, 0);
}

TEST_F(UndoSnapshotEntriesTest, GraveyardCreatureToTheBattlefieldUndoRestoresTheGraveyardOrder)
{
    Server_Player *p = active();
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Elf", ZoneNames::GRAVE);
    put(p, "Test Gain1", ZoneNames::GRAVE);
    Server_Card *middle = p->getZones().value(ZoneNames::GRAVE)->getCards().at(1);
    const QStringList before = dump();

    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::GRAVE, ZoneNames::TABLE, middle)), Response::RespOk);
    EXPECT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCards().size(), 2);
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().contains(middle)) << "same object on the table";
    ASSERT_GE(entries(), 1);
    EXPECT_EQ(newest().kind, ResolveRecord::Snapshot);

    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(before);
    EXPECT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCards().at(1), middle);
}

TEST_F(UndoSnapshotEntriesTest, CreatingATokenRecordsAnEntryAndUndoRemovesTheToken)
{
    Server_Player *p = active();
    const QStringList before = dump();
    const int tableBefore = int(p->getZones().value(ZoneNames::TABLE)->getCards().size());

    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    EXPECT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards().size(), tableBefore + 1);
    EXPECT_EQ(newest().kind, ResolveRecord::Snapshot);
    EXPECT_EQ(newest().spellName, QStringLiteral("Create token: Goblin"));

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards().size(), tableBefore);
    expectSame(before);
}

/// The undo of the spell makes the token again as a new object; the entries below it are about that one now.
TEST_F(UndoSnapshotEntriesTest, ATokenMadeAgainByAnUndoIsRemovedWhenItsCreationIsUndone)
{
    Server_Player *p = active();
    Server_Card *doom = put(p, "Test Doom", ZoneNames::STACK);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const int tableBefore = int(table->getCards().size());
    const int entriesBefore = entries();
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), tableBefore + 1);
    Server_Card *token = table->getCards().last();
    token->setTokenTypes(QStringLiteral("Creature Goblin"));
    Command_CreateArrow arrow;
    arrow.set_start_player_id(p->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(doom->getId());
    arrow.set_target_player_id(p->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(token->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    ASSERT_EQ(run(p, resolveCommand(doom)), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), tableBefore);

    ASSERT_EQ(undo(p), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), tableBefore + 1);
    ASSERT_EQ(undo(p), Response::RespOk) << "the creation of the token";
    EXPECT_EQ(table->getCards().size(), tableBefore);
    EXPECT_EQ(entries(), entriesBefore);
}

TEST_F(UndoSnapshotEntriesTest, TheUntapStepAndTheTurnDrawEachRecordAnEntryAndEachUndoes)
{
    Server_Player *next = players[1 - game->getActivePlayer()]; // the player the turn passes to
    Server_Card *land = put(next, "Test Meadow", ZoneNames::TABLE);
    GameEventStorage tapEvents;
    ASSERT_EQ(next->setCardAttrHelper(tapEvents, next->getPlayerId(), ZoneNames::TABLE, land->getId(), AttrTapped,
                                      QStringLiteral("1")),
              Response::RespOk);
    ASSERT_TRUE(land->getTapped());
    const int entriesBefore = entries();

    game->nextTurn(); // untap step, outside any command
    ASSERT_EQ(game->getActivePlayer(), next->getPlayerId());
    EXPECT_FALSE(land->getTapped());
    ASSERT_EQ(entries(), entriesBefore + 1);
    EXPECT_EQ(newest().spellName, QStringLiteral("Untap step"));
    const QStringList beforeDraw = dump();

    GameEventStorage ges;
    const int handBeforeDraw = next->getZones().value(ZoneNames::HAND)->getCards().size();
    game->autoPassSteps(ges, false, false, true); // the draw step draws the turn's card
    // The server's step entries are rewind points between the two actions; the actions themselves are exactly the
    // untap and the draw.
    int actions = 0;
    for (int i = entriesBefore; i < entries(); ++i) {
        actions += game->resolveRecordAt(i).step ? 0 : 1;
    }
    ASSERT_EQ(actions, 2);
    ASSERT_GE(entries(), entriesBefore + 2);
    EXPECT_EQ(newest().spellName, QStringLiteral("Turn draw"));
    EXPECT_FALSE(dump() == beforeDraw);

    ASSERT_EQ(undo(next), Response::RespOk);
    EXPECT_EQ(next->getZones().value(ZoneNames::HAND)->getCards().size(), handBeforeDraw);
    ASSERT_EQ(undo(next, game->resolveRecordAt(entriesBefore).id), Response::RespOk);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(entries(), entriesBefore);
}

TEST_F(UndoSnapshotEntriesTest, RewindingAcrossMixedEntriesRestoresTheStartingState)
{
    Server_Player *p = active();
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    Server_Card *spell = put(p, "Test Gain1", ZoneNames::STACK);
    const QStringList start = dump();
    const int entriesBefore = entries();

    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk); // Snapshot
    const int firstId = newest().id;
    ASSERT_EQ(run(p, resolveCommand(spell)), Response::RespOk);  // a record
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk); // Snapshot
    ASSERT_EQ(entries(), entriesBefore + 3);
    EXPECT_EQ(game->resolveRecordAt(entriesBefore).kind, ResolveRecord::Snapshot);
    EXPECT_NE(game->resolveRecordAt(entriesBefore + 1).kind, ResolveRecord::Snapshot);
    EXPECT_EQ(game->resolveRecordAt(entriesBefore + 2).kind, ResolveRecord::Snapshot);
    EXPECT_FALSE(dump() == start);

    ASSERT_EQ(undo(p, firstId), Response::RespOk);
    EXPECT_EQ(entries(), entriesBefore);
    expectSame(start);
}

TEST_F(UndoSnapshotEntriesTest, RewindingARunOfSnapshotEntriesRestoresTheKeyframe)
{
    Server_Player *p = active();
    ASSERT_FALSE(game->undoState().keyframes.isEmpty()); // taken as the game started
    const QStringList start = dump();
    const int entriesBefore = entries();

    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    const int firstId = newest().id;
    ASSERT_EQ(run(p, tokenCommand("Soldier")), Response::RespOk);
    ASSERT_EQ(run(p, tokenCommand("Elemental")), Response::RespOk);
    ASSERT_EQ(entries(), entriesBefore + 3);

    ASSERT_EQ(undo(p, firstId), Response::RespOk);
    EXPECT_EQ(entries(), entriesBefore);
    expectSame(start);
}

TEST_F(UndoSnapshotEntriesTest, AnEtbCreatureStillMakesExactlyOneEntryAndItIsNotASnapshot)
{
    Server_Player *p = active();
    Server_Card *elf = put(p, "Test Elf", ZoneNames::STACK);
    const int entriesBefore = entries();

    ASSERT_EQ(run(p, resolveCommand(elf)), Response::RespOk);
    ASSERT_EQ(entries(), entriesBefore + 1);
    EXPECT_NE(newest().kind, ResolveRecord::Snapshot);
}

TEST_F(UndoSnapshotEntriesTest, UndoAcrossAPhaseChangeRestoresThePhase)
{
    ServerInfo_User judgeUser;
    judgeUser.set_name("Judge");
    judgeUi = new QuietUserInterface(&server, judgeUser);
    ResponseContainer rc(0);
    GameRoleInfo role;
    role.isJudge = true;
    role.isSpectator = true;
    game->addPlayer(judgeUi, rc, role, false);
    Server_AbstractParticipant *judge = nullptr;
    for (Server_AbstractParticipant *participant : game->getParticipants()) {
        if (participant->isJudge()) {
            judge = participant;
        }
    }
    ASSERT_NE(judge, nullptr);
    const int phase = game->getActivePhase();
    const int entriesBefore = entries();

    GameCommand command;
    command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase + 2);
    GameEventStorage ges;
    ASSERT_EQ(judge->processGameCommand(command, rc, ges), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), phase + 2);
    ASSERT_GT(entries(), entriesBefore);

    // A judge's entry is the judge's to undo (a spectator has no undo command), so apply the entry directly.
    EXPECT_EQ(newest().kind, ResolveRecord::Snapshot);
    ASSERT_TRUE(undoentries::undoEntry(game, newest()).isEmpty());
    game->popResolveRecord();
    EXPECT_EQ(game->getActivePhase(), phase);
    EXPECT_EQ(entries(), entriesBefore);
}

TEST_F(UndoSnapshotEntriesTest, UndoOfACastRestoresTheStackAndItsSlots)
{
    Server_Player *p = active();
    Server_Card *spell = put(p, "Test Gain1", ZoneNames::HAND);
    const QStringList before = dump();
    const int stackBefore = game->getStackOrder().size();
    const int entriesBefore = entries();

    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, spell)), Response::RespOk);
    ASSERT_GT(entries(), entriesBefore);
    EXPECT_EQ(game->getStackOrder().size(), stackBefore + 1);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(game->getStackOrder().size(), stackBefore);
    EXPECT_EQ(entries(), entriesBefore);
    expectSame(before);
}

TEST_F(UndoSnapshotEntriesTest, UndoPastAnUntilEndOfTurnPumpRemovesTheEffect)
{
    Server_Player *p = active();
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    Server_Card *rush = put(p, "Test Rush", ZoneNames::STACK);
    const int entriesBefore = entries();

    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk); // Snapshot
    const int firstId = newest().id;
    Command_CreateArrow arrowCmd;
    arrowCmd.set_start_player_id(p->getPlayerId());
    arrowCmd.set_start_zone(ZoneNames::STACK);
    arrowCmd.set_start_card_id(rush->getId());
    arrowCmd.set_target_player_id(p->getPlayerId());
    arrowCmd.set_target_zone(ZoneNames::TABLE);
    arrowCmd.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdCreateArrow(arrowCmd, rc, ges), Response::RespOk);
    ASSERT_EQ(run(p, resolveCommand(rush)), Response::RespOk); // a record, with the pump's effect
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(run(p, tokenCommand("Soldier")), Response::RespOk); // Snapshot

    ASSERT_EQ(undo(p, firstId), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(entries(), entriesBefore);
}

TEST_F(UndoSnapshotEntriesTest, TheHistoryKeepsFiftyEntriesAndReleasesWhatTheOldOnesPinned)
{
    Server_Player *p = active();
    for (int i = 0; i < 40; ++i) {
        ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
        Server_Card *token = p->getZones().value(ZoneNames::TABLE)->getCards().last();
        ASSERT_EQ(run(p, moveCommand(p, ZoneNames::TABLE, ZoneNames::GRAVE, token)), Response::RespOk);
    }
    EXPECT_EQ(entries(), 50);
    // The tokens the 50 held entries name are parked; the ones that fell off were deleted.
    EXPECT_LE(game->snapshotRegistry().parkedCount(), 25);
    EXPECT_GT(game->snapshotRegistry().parkedCount(), 0);
    game->clearResolveHistory();
    EXPECT_EQ(game->snapshotRegistry().parkedCount(), 0);
}

TEST_F(UndoSnapshotEntriesTest, CostOfOneCommandOnALargeBoard)
{
    Server_Player *p = active();
    for (int i = 0; i < 2; ++i) {
        for (int n = 0; n < 40; ++n) {
            put(players[i], "Test Meadow", ZoneNames::TABLE);
        }
    }
    const int rounds = 20;
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < rounds; ++i) {
        const auto before = gamestate::GameStateSnapshot::capture(game);
        const auto after = gamestate::GameStateSnapshot::capture(game);
        (void)gamestate::GameStateDelta::diff(before, after);
    }
    const double ms = double(timer.nsecsElapsed()) / 1e6 / rounds;
    std::cout << "[cost] 80 battlefield cards: two captures and a diff take " << ms << " ms per command" << std::endl;
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    EXPECT_EQ(newest().kind, ResolveRecord::Snapshot);
}

} // namespace

// ---- server step entries, turn draw and untap rewinds, auto-advance hold, trigger groups ------------------------

namespace
{
GameCommand setPhaseCommand(int phase)
{
    GameCommand command;
    command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
    return command;
}
/// #3674: a land played while a token is there keeps the battlefield as it was, the token included. The spell that
/// destroys the token deletes it, and the undo of the spell makes it again as another object.
TEST_F(UndoSnapshotEntriesTest, UndoOfALandPlayedNextToATokenKeepsTheTokenAnEarlierUndoMadeAgain)
{
    Server_Player *p = active();
    Server_Card *slay = put(p, "Test Slay", ZoneNames::STACK);
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    ASSERT_TRUE(table->getCards().isEmpty());

    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 1);
    ASSERT_EQ(run(p, aimCommand(p, slay, table->getCards().first())), Response::RespOk);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 2);
    ASSERT_EQ(newest().kind, ResolveRecord::Snapshot);
    ASSERT_EQ(run(p, resolveCommand(slay)), Response::RespOk);
    ASSERT_EQ(table->getCards(), QList<Server_Card *>{land});

    ASSERT_EQ(undo(p), Response::RespOk) << "the spell";
    ASSERT_EQ(table->getCards().size(), 2);
    Server_Card *token = table->getCards().first() == land ? table->getCards().last() : table->getCards().first();
    ASSERT_EQ(undo(p), Response::RespOk) << "the land";
    ASSERT_EQ(table->getCards(), QList<Server_Card *>{token});
    EXPECT_EQ(token->getName(), QStringLiteral("Goblin"));
    EXPECT_GE(handIndex(p, land), 0);
}

/// Ids are each player's own, so two players can have equal tokens under one id. A saved arrow goes to the right one.
TEST_F(UndoSnapshotEntriesTest, UndoOfAnArrowAimsTheOtherOneAtTheTokenOfTheSamePlayer)
{
    Server_Player *first = players[0];
    Server_Player *p = players[1];
    Server_Card *waiting = put(p, "Test Slay", ZoneNames::STACK);
    Server_Card *slay = put(p, "Test Slay", ZoneNames::STACK);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    Server_CardZone *firstTable = first->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 1);
    const int id = table->getCards().first()->getId();
    Server_Card *twin = nullptr;
    for (int i = 0; i < 20 && !twin; ++i) {
        ASSERT_EQ(run(first, tokenCommand("Goblin")), Response::RespOk);
        twin = firstTable->getCard(id);
    }
    ASSERT_NE(twin, nullptr) << "a token of the first player under the same id";
    ASSERT_EQ(run(p, aimCommand(p, waiting, table->getCards().first())), Response::RespOk);
    ASSERT_EQ(run(p, aimCommand(p, slay, table->getCards().first())), Response::RespOk);
    GameCommand other = aimCommand(p, waiting, twin);
    other.MutableExtension(Command_CreateArrow::ext)->set_target_player_id(first->getPlayerId());
    ASSERT_EQ(run(p, other), Response::RespOk);
    ASSERT_EQ(run(p, resolveCommand(slay)), Response::RespOk);
    ASSERT_TRUE(table->getCards().isEmpty());

    ASSERT_EQ(undo(p), Response::RespOk) << "the spell";
    ASSERT_EQ(table->getCards().size(), 1);
    ASSERT_EQ(undo(p), Response::RespOk) << "the arrow to the other token";
    int aims = 0;
    for (const Server_Arrow *arrow : p->getArrows()) {
        EXPECT_NE(arrow->getTargetItem(), twin);
        aims += arrow->getStartCard() == waiting && arrow->getTargetItem() == table->getCards().first() ? 1 : 0;
    }
    EXPECT_EQ(aims, 1);
}

/// #3671: the entry of a tap keeps what the token was before, and an earlier undo made the token again.
TEST_F(UndoSnapshotEntriesTest, UndoOfATapUntapsTheTokenAnEarlierUndoMadeAgain)
{
    Server_Player *p = active();
    Server_Card *slay = put(p, "Test Slay", ZoneNames::STACK);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    ASSERT_EQ(table->getCards().size(), 1);
    const int tokenId = table->getCards().first()->getId();
    ASSERT_EQ(run(p, aimCommand(p, slay, table->getCards().first())), Response::RespOk);
    GameCommand tap;
    auto *attr = tap.MutableExtension(Command_SetCardAttr::ext);
    attr->set_zone(ZoneNames::TABLE);
    attr->set_card_id(tokenId);
    attr->set_attribute(AttrTapped);
    attr->set_attr_value("1");
    ASSERT_EQ(run(p, tap), Response::RespOk);
    ASSERT_TRUE(table->getCards().first()->getTapped());
    ASSERT_EQ(run(p, resolveCommand(slay)), Response::RespOk);
    ASSERT_TRUE(table->getCards().isEmpty());

    ASSERT_EQ(undo(p), Response::RespOk) << "the spell";
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *token = table->getCards().first();
    ASSERT_TRUE(token->getTapped());
    ASSERT_EQ(undo(p), Response::RespOk) << "the tap";
    ASSERT_EQ(table->getCards(), QList<Server_Card *>{token});
    EXPECT_FALSE(token->getTapped());
}

/// #4365: for every pair of entries, undo the older before the newer. Each undo either works or refuses with a
/// reason, and when the older is refused it can still be undone after the newer one is.
TEST_F(UndoSnapshotEntriesTest, UndoingAPairOutOfOrderEitherWorksOrRefusesWithAReasonAndLeavesTheOlderUndoable)
{
    Server_Player *p = active();
    Server_Card *firstLand = put(p, "Test Meadow", ZoneNames::HAND);
    Server_Card *secondLand = put(p, "Test Meadow", ZoneNames::HAND);
    Server_Card *spell = put(p, "Test Gain1", ZoneNames::HAND);
    game->clearResolveHistory();
    const gamestate::GameStateSnapshot base = gamestate::GameStateSnapshot::capture(game);
    game->snapshotRegistry().hold(&base, base.referencedCards());

    const auto replay = [&](int action) -> bool {
        GameCommand command;
        if (action == 0 || action == 2) {
            Server_Card *land = action == 0 ? firstLand : secondLand;
            command = moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land);
        } else if (action == 1) {
            command = tokenCommand("Goblin");
        } else {
            command = moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, spell);
        }
        return run(p, command) == Response::RespOk;
    };
    const auto attemptUndo = [&](int id) -> QPair<Response::ResponseCode, QString> {
        Command_UndoResolve cmd;
        cmd.set_to_record_id(id);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = p->cmdUndoResolve(cmd, rc, ges);
        QString reason;
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::UNDO_RESOLVE_FAILED) {
                reason = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {code, reason};
    };
    constexpr int kActions = 4;
    for (int older = 0; older < kActions; ++older) {
        for (int newer = older + 1; newer < kActions; ++newer) {
            game->clearResolveHistory();
            ASSERT_TRUE(base.restore(game));
            QList<int> ids;
            for (int action = 0; action <= newer; ++action) {
                ASSERT_TRUE(replay(action)) << action;
                ids.append(game->lastUndoEntry().id);
            }
            const QPair<Response::ResponseCode, QString> outOfOrder = attemptUndo(ids[older]);
            if (outOfOrder.first == Response::RespOk) {
                continue;
            }
            EXPECT_FALSE(outOfOrder.second.isEmpty()) << "a refusal names a reason";
            const QPair<Response::ResponseCode, QString> newerUndo = attemptUndo(ids[newer]);
            if (newerUndo.first != Response::RespOk) {
                EXPECT_FALSE(newerUndo.second.isEmpty());
            }
            const QPair<Response::ResponseCode, QString> olderAgain = attemptUndo(ids[older]);
            EXPECT_EQ(olderAgain.first, Response::RespOk)
                << "older entry " << older << " blocked by " << newer << ": "
                << (olderAgain.second.isEmpty() ? outOfOrder.second : olderAgain.second).toStdString();
        }
    }
    game->clearResolveHistory();
    game->snapshotRegistry().release(&base);
}

/// #3828: sacrifice a creature for mana, play a land, undo the mana (the creature is back), undo the land. The land's
/// entry restores only its own card and keeps the creature that came back later.
TEST_F(UndoSnapshotEntriesTest, UndoOfALandKeepsACreatureReturnedByUndoMana)
{
    Server_Player *p = active();
    Server_Card *altar = put(p, "Test Altar", ZoneNames::TABLE);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    ASSERT_EQ(run(p, sacrificeForManaCommand(altar, bear)), Response::RespOk);
    ASSERT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards(), QList<Server_Card *>{altar});
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    ASSERT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);

    ASSERT_EQ(run(p, undoManaCommand()), Response::RespOk);
    ASSERT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().contains(bear));
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_TRUE(p->getZones().value(ZoneNames::TABLE)->getCards().contains(altar));
    EXPECT_EQ(placesOf(bear), 1);
    const gamestate::GameStateSnapshot now = gamestate::GameStateSnapshot::capture(game);
    const gamestate::CardZoneState &tableState = now.zones.value({p->getPlayerId(), QString(ZoneNames::TABLE)});
    EXPECT_EQ(tableState.coordinateMap.value(bear->getY()).value(bear->getX()), bear);
}

/// #3695 case 7: undoing a cast keeps a later paid ability on the stack and in the stack order.
TEST_F(UndoSnapshotEntriesTest, UndoOfACastKeepsALaterPaidAbilityInTheStackOrder)
{
    Server_Player *p = active();
    Server_Player *other = players[1 - game->getActivePlayer()];
    Server_Card *spell = put(p, "Test Gain1", ZoneNames::HAND);
    Server_Card *horn = put(other, "Test Horn", ZoneNames::TABLE);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, spell)), Response::RespOk);
    ASSERT_EQ(run(other, activateCommand(horn)), Response::RespOk);
    ASSERT_EQ(stackSize(other), 1);
    Server_Card *ability = other->getZones().value(ZoneNames::STACK)->getCards().first();

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(stackSize(p), 0);
    EXPECT_EQ(stackSize(other), 1);
    EXPECT_EQ(game->getStackOrder().size(), 1);
    EXPECT_EQ(game->getStackOrder().first().playerId, other->getPlayerId());
    EXPECT_EQ(game->getStackOrder().first().cardId, ability->getId());
}

/// #3695 case 8: a card unattached to pay a cost, when neither it nor its host is in the older entry: the kept card
/// gets its grid place back.
TEST_F(UndoSnapshotEntriesTest, UndoOfAnOlderEntryKeepsAnUnattachedCardOnTheGrid)
{
    Server_Player *p = active();
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    Server_Card *rock = put(p, "Test Rock", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(rock->getId());
    attach.set_target_player_id(p->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ResponseContainer arc(0);
    GameEventStorage ages;
    ASSERT_EQ(p->cmdAttachCard(attach, arc, ages), Response::RespOk);
    game->recomputeStatics(ages);
    Command_ActivateAbility activate;
    activate.set_card_id(bear->getId());
    activate.set_ability_key(QStringLiteral("G:%1:%2:Hit").arg(p->getPlayerId()).arg(rock->getId()).toStdString());
    activate.set_pay_cost(true);
    ASSERT_EQ(p->cmdActivateAbility(activate, arc, ages), Response::RespOk);
    ASSERT_EQ(rock->getParentCard(), nullptr);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::HAND));
    const QList<Server_Card *> table = p->getZones().value(ZoneNames::TABLE)->getCards();
    EXPECT_TRUE(table.contains(bear));
    EXPECT_TRUE(table.contains(rock));
    const gamestate::GameStateSnapshot now = gamestate::GameStateSnapshot::capture(game);
    const gamestate::CardZoneState &tableState = now.zones.value({p->getPlayerId(), QString(ZoneNames::TABLE)});
    EXPECT_EQ(tableState.coordinateMap.value(bear->getY()).value(bear->getX()), bear);
    EXPECT_EQ(tableState.coordinateMap.value(rock->getY()).value(rock->getX()), rock);
}

/// #3683: the sacrifice for mana makes no entry, so the land's entry is still the newest one.
TEST_F(UndoSnapshotEntriesTest, UndoOfALandIsRefusedWhileACreatureIsSacrificedForMana)
{
    Server_Player *p = active();
    Server_Card *altar = put(p, "Test Altar", ZoneNames::TABLE);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(run(p, sacrificeForManaCommand(altar, bear)), Response::RespOk); // Undo mana writes its P/T out
    ASSERT_EQ(run(p, undoManaCommand()), Response::RespOk);
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    const QStringList before = dump();
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    expectUndoOnlyAfterTheMana(p, altar, bear, before);
}

/// The entry does move this card, but not out of the graveyard.
TEST_F(UndoSnapshotEntriesTest, UndoOfAMoveIsRefusedWhileTheMovedCreatureIsSacrificedForMana)
{
    Server_Player *p = active();
    Server_Card *altar = put(p, "Test Altar", ZoneNames::TABLE);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::EXILE);
    const QStringList before = dump();
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::EXILE, ZoneNames::TABLE, bear)), Response::RespOk);
    expectUndoOnlyAfterTheMana(p, altar, bear, before);
}

/// Undo mana makes a sacrificed token again as a new object, and its creation can still be undone then.
TEST_F(UndoSnapshotEntriesTest, UndoOfATokenIsRefusedWhileItIsSacrificedForManaAndTakesTheOneMadeAgain)
{
    Server_Player *p = active();
    Server_Card *altar = put(p, "Test Altar", ZoneNames::TABLE);
    const QStringList before = dump();
    ASSERT_EQ(run(p, tokenCommand("Test Bear")), Response::RespOk);
    const QList<Server_Card *> &cards = p->getZones().value(ZoneNames::TABLE)->getCards();
    ASSERT_EQ(cards.size(), 2);
    ASSERT_EQ(run(p, sacrificeForManaCommand(altar, cards.last())), Response::RespOk);
    ASSERT_EQ(cards.size(), 1);
    EXPECT_NE(undo(p), Response::RespOk);
    EXPECT_EQ(cards.size(), 1);
    ASSERT_EQ(run(p, undoManaCommand()), Response::RespOk);
    ASSERT_EQ(cards.size(), 2);
    EXPECT_EQ(undo(p), Response::RespOk);
    expectSame(before);
}

/// #3713: the undo of the cast would take the ability off the stack, and its payment could not be undone any more.
TEST_F(UndoSnapshotEntriesTest, UndoOfACastIsRefusedWhileAPaidAbilityWaitsAboveIt)
{
    Server_Player *p = active();
    Server_Card *horn = put(p, "Test Horn", ZoneNames::TABLE);
    Server_Card *spell = put(p, "Test Gain1", ZoneNames::HAND);
    const QStringList before = dump();
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, spell)), Response::RespOk);
    const int entriesBefore = entries();
    ASSERT_EQ(run(p, activateCommand(horn)), Response::RespOk);
    ASSERT_EQ(stackSize(p), 2);
    ASSERT_EQ(entries(), entriesBefore) << "a paid activation makes no entry";
    const QStringList activated = dump();

    EXPECT_NE(undo(p), Response::RespOk);
    expectSame(activated);
    ASSERT_EQ(run(p, undoManaCommand()), Response::RespOk);
    EXPECT_EQ(stackSize(p), 2) << "the ability stays, but it is no longer paid for";
    ASSERT_EQ(undo(p), Response::RespOk);
    expectSame(before);
}

/// The undo of a cast leaves another player's stack alone, so their paid ability doesn't stop it.
TEST_F(UndoSnapshotEntriesTest, UndoOfACastKeepsThePaidAbilityOfAnotherPlayer)
{
    Server_Player *p = active();
    Server_Player *other = players[1 - game->getActivePlayer()];
    Server_Card *horn = put(other, "Test Horn", ZoneNames::TABLE);
    Server_Card *spell = put(p, "Test Gain1", ZoneNames::HAND);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, spell)), Response::RespOk);
    ASSERT_EQ(run(other, activateCommand(horn)), Response::RespOk);
    ASSERT_EQ(stackSize(other), 1);

    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(stackSize(p), 0);
    EXPECT_EQ(stackSize(other), 1);
    EXPECT_EQ(run(other, undoManaCommand()), Response::RespOk);
}

/// #3713: the cast after the ability knows of it, but the rewind goes back to before it.
TEST_F(UndoSnapshotEntriesTest, ARewindIsRefusedOverAPaidAbilityThatALaterCastKnows)
{
    Server_Player *p = active();
    Server_Card *horn = put(p, "Test Horn", ZoneNames::TABLE);
    Server_Card *first = put(p, "Test Gain1", ZoneNames::HAND);
    Server_Card *second = put(p, "Test Gain1", ZoneNames::HAND);
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk); // so that no keyframe fits
    const QStringList before = dump();
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, first)), Response::RespOk);
    const int firstId = newest().id;
    ASSERT_EQ(run(p, activateCommand(horn)), Response::RespOk);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, second)), Response::RespOk);
    ASSERT_EQ(stackSize(p), 3);
    const QStringList all = dump();

    EXPECT_NE(undo(p, firstId), Response::RespOk);
    expectSame(all);
    // The order that the refusal names works.
    ASSERT_EQ(undo(p), Response::RespOk);
    ASSERT_EQ(stackSize(p), 2);
    ASSERT_EQ(run(p, undoManaCommand()), Response::RespOk);
    ASSERT_EQ(undo(p, firstId), Response::RespOk);
    expectSame(before);
}

/// #3713: an arrow from the ability names it too, without a change to the stack.
TEST_F(UndoSnapshotEntriesTest, ARewindOverAnArrowFromAPaidAbilityNamesTheRightOrder)
{
    Server_Player *p = active();
    Server_Card *horn = put(p, "Test Horn", ZoneNames::TABLE);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(p, "Test Gain1", ZoneNames::HAND);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::STACK, spell)), Response::RespOk);
    const int firstId = newest().id;
    ASSERT_EQ(run(p, activateCommand(horn)), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : p->getZones().value(ZoneNames::STACK)->getCards()) {
        ability = card == spell ? ability : card;
    }
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(run(p, aimCommand(p, ability, bear)), Response::RespOk);
    ASSERT_EQ(run(p, aimCommand(p, ability, horn)), Response::RespOk);
    const int index = game->findResolveRecord(firstId);
    ASSERT_GT(entries(), index + 1);

    const QString why = undoentries::paidAbilityInTheWay(game, index, p->getPlayerId());
    EXPECT_TRUE(why.contains(QStringLiteral("one at a time"))) << why.toStdString();
    EXPECT_NE(undo(p, firstId), Response::RespOk);
    while (entries() > index + 1) {
        ASSERT_EQ(undo(p), Response::RespOk);
    }
    ASSERT_EQ(run(p, undoManaCommand()), Response::RespOk);
    ASSERT_EQ(undo(p), Response::RespOk);
    EXPECT_EQ(stackSize(p), 0);
}

/// #3713: a rewind to a keyframe restores every player's stack.
TEST_F(UndoSnapshotEntriesTest, ARewindToAKeyframeIsRefusedWhileAnotherPlayersPaidAbilityWaits)
{
    Server_Player *p = active();
    Server_Player *other = players[1 - game->getActivePlayer()];
    Server_Card *horn = put(other, "Test Horn", ZoneNames::TABLE);
    undoentries::captureKeyframe(game);
    const QStringList before = dump();
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    const int first = newest().id;
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    ASSERT_EQ(run(other, activateCommand(horn)), Response::RespOk);
    ASSERT_EQ(stackSize(other), 1);
    const QStringList activated = dump();

    EXPECT_NE(undo(p, first), Response::RespOk);
    expectSame(activated);
    ASSERT_EQ(run(other, undoManaCommand()), Response::RespOk);
    ASSERT_EQ(undo(p, first), Response::RespOk);
    expectSame(before);
}

/// Without a keyframe the entries go one by one, and these leave the other player's stack alone.
TEST_F(UndoSnapshotEntriesTest, ARewindWithoutAKeyframeKeepsThePaidAbilityOfAnotherPlayer)
{
    Server_Player *p = active();
    Server_Player *other = players[1 - game->getActivePlayer()];
    Server_Card *horn = put(other, "Test Horn", ZoneNames::TABLE);
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    const int second = newest().id;
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    ASSERT_EQ(run(other, activateCommand(horn)), Response::RespOk);

    ASSERT_EQ(undo(p, second), Response::RespOk);
    EXPECT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(stackSize(other), 1);
    EXPECT_EQ(run(other, undoManaCommand()), Response::RespOk);
}

/// The entry changed the card and restores no zone.
TEST_F(UndoSnapshotEntriesTest, UndoOfATapIsRefusedWhileTheCreatureIsSacrificedForMana)
{
    Server_Player *p = active();
    Server_Card *altar = put(p, "Test Altar", ZoneNames::TABLE);
    Server_Card *bear = put(p, "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(run(p, sacrificeForManaCommand(altar, bear)), Response::RespOk); // Undo mana writes its P/T out
    ASSERT_EQ(run(p, undoManaCommand()), Response::RespOk);
    const QStringList before = dump();
    GameCommand tap;
    auto *attr = tap.MutableExtension(Command_SetCardAttr::ext);
    attr->set_zone(ZoneNames::TABLE);
    attr->set_card_id(bear->getId());
    attr->set_attribute(AttrTapped);
    attr->set_attr_value("1");
    ASSERT_EQ(run(p, tap), Response::RespOk);
    ASSERT_TRUE(bear->getTapped());
    expectUndoOnlyAfterTheMana(p, altar, bear, before);
}

} // namespace

TEST_F(UndoSnapshotEntriesTest, UndoingTheTurnDrawRestoresTheCardAndTheDrawStepAndNothingRedraws)
{
    Server_Player *next = players[1 - game->getActivePlayer()];
    Server_CardZone *hand = next->getZones().value(ZoneNames::HAND);
    Server_CardZone *deck = next->getZones().value(ZoneNames::DECK);
    game->nextTurn();
    const int handBefore = hand->getCards().size();
    const int deckBefore = deck->getCards().size();
    Server_Card *top = deck->getCards().first();
    GameEventStorage ges;
    game->autoPassSteps(ges, false, false, true);
    ASSERT_EQ(game->getActivePhase(), 3);
    ASSERT_EQ(hand->getCards().size(), handBefore + 1);
    EXPECT_EQ(newest().spellName, QStringLiteral("Turn draw"));
    EXPECT_TRUE(newest().casterPlayerId == undoentries::SYSTEM_ACTOR);

    ASSERT_EQ(undo(next), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 2); // the step the draw began in, not the one the server advanced to
    EXPECT_EQ(hand->getCards().size(), handBefore);
    EXPECT_EQ(deck->getCards().size(), deckBefore);
    EXPECT_EQ(deck->getCards().first(), top);

    GameEventStorage later;
    game->autoPassSteps(later, false, false, false); // nothing redraws and nothing advances after a rewind
    EXPECT_EQ(hand->getCards().size(), handBefore);
    EXPECT_EQ(game->getActivePhase(), 2);
}

TEST_F(UndoSnapshotEntriesTest, UndoingTheUntapStepRestoresTheTappedStateAndThePhase)
{
    Server_Player *next = players[1 - game->getActivePlayer()];
    Server_Card *land = put(next, "Test Meadow", ZoneNames::TABLE);
    GameEventStorage tapEvents;
    ASSERT_EQ(next->setCardAttrHelper(tapEvents, next->getPlayerId(), ZoneNames::TABLE, land->getId(), AttrTapped,
                                      QStringLiteral("1")),
              Response::RespOk);
    game->nextTurn();
    ASSERT_FALSE(land->getTapped());
    int untapId = -1;
    for (int i = 0; i < entries(); ++i) {
        if (game->resolveRecordAt(i).spellName == QStringLiteral("Untap step")) {
            untapId = game->resolveRecordAt(i).id;
        }
    }
    ASSERT_GE(untapId, 0);
    GameEventStorage ges;
    game->autoPassSteps(ges, false, false, true);
    while (game->resolveRecordCount() > 0 && game->resolveRecordAt(0).id >= untapId) { // one by one, newest first
        ASSERT_EQ(undo(next), Response::RespOk);
    }
    EXPECT_TRUE(land->getTapped());
}

TEST_F(UndoSnapshotEntriesTest, AfterARewindAutoAdvanceResumesOnlyWhenTheActivePlayerActs)
{
    Server_Player *next = players[1 - game->getActivePlayer()];
    Server_CardZone *hand = next->getZones().value(ZoneNames::HAND);
    game->nextTurn();
    GameEventStorage ges;
    game->autoPassSteps(ges, false, false, true);
    const int handBefore = hand->getCards().size() - 1;
    // Rewind to the start of the opponent's upkeep (a step entry of the server).
    int upkeepId = -1;
    for (int i = 0; i < entries(); ++i) {
        const ResolveRecord &entry = game->resolveRecordAt(i);
        if (entry.step && entry.spellName.contains(QStringLiteral("Upkeep"))) {
            upkeepId = entry.id;
        }
    }
    ASSERT_GE(upkeepId, 0);
    Server_Player *other = players[game->getActivePlayer() == 0 ? 1 : 0];
    ASSERT_EQ(undo(other, upkeepId), Response::RespOk); // the server's steps need nobody's approval
    EXPECT_EQ(game->getActivePhase(), 1);
    EXPECT_EQ(hand->getCards().size(), handBefore);

    GameEventStorage idle;
    game->autoPassSteps(idle, false, false, false);
    EXPECT_EQ(game->getActivePhase(), 1);
    EXPECT_EQ(hand->getCards().size(), handBefore);

    ASSERT_EQ(run(next, setPhaseCommand(2)), Response::RespOk); // the player passes: the server draws and carries on
    EXPECT_EQ(hand->getCards().size(), handBefore + 1);
    EXPECT_EQ(game->getActivePhase(), 3);
}

TEST_F(UndoSnapshotEntriesTest, AutoPassingStepsWithNoActionsMakesOnlyStepEntriesAndTheyAreNotCounted)
{
    game->setActivePhase(0); // turn 1 of two players: no draw, nothing to untap
    const int before = entries();
    GameEventStorage ges;
    game->autoPassSteps(ges, false, false, true);
    ASSERT_EQ(game->getActivePhase(), 3);
    ASSERT_EQ(entries(), before + 3); // untap, upkeep and draw
    for (int i = before; i < entries(); ++i) {
        const ResolveRecord &entry = game->resolveRecordAt(i);
        EXPECT_TRUE(entry.step);
        EXPECT_EQ(entry.casterPlayerId, undoentries::SYSTEM_ACTOR);
        EXPECT_EQ(entry.activePlayerId, game->getActivePlayer());
        EXPECT_TRUE(entry.spellName.startsWith(QStringLiteral("T%1 ").arg(game->getTurnNumber())));
    }
    // Fifty actions fit beside the step entries; the 51st pushes out step entries first.
    Server_Player *p = active();
    for (int i = 0; i < 25; ++i) {
        ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
        Server_Card *token = p->getZones().value(ZoneNames::TABLE)->getCards().last();
        ASSERT_EQ(run(p, moveCommand(p, ZoneNames::TABLE, ZoneNames::GRAVE, token)), Response::RespOk);
    }
    EXPECT_EQ(entries(), before + 3 + 50);
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    EXPECT_EQ(entries(), 50);
}

TEST_F(UndoSnapshotEntriesTest, NextTurnGivesTheTurnTheStepsAndTheDrawEntriesOfTheirOwn)
{
    const int before = entries();
    ASSERT_EQ(run(active(),
                  [] {
                      GameCommand command;
                      command.MutableExtension(Command_NextTurn::ext);
                      return command;
                  }()),
              Response::RespOk);
    QStringList labels;
    for (int i = before; i < entries(); ++i) {
        labels << game->resolveRecordAt(i).spellName;
    }
    const QString all = labels.join(QStringLiteral("|"));
    EXPECT_TRUE(all.contains(QStringLiteral("Next turn"))) << all.toStdString();
    EXPECT_TRUE(all.contains(QStringLiteral("Upkeep"))) << all.toStdString();
    EXPECT_TRUE(all.contains(QStringLiteral("Turn draw"))) << all.toStdString();
    EXPECT_GE(entries() - before, 3);
}

TEST_F(UndoSnapshotEntriesTest, TriggersOneEventFiredEachGetAnEntryAndShareAGroup)
{
    Server_Player *p = active();
    Server_Card *watchers[3];
    for (auto &watcher : watchers) {
        watcher = put(p, "Test Watcher", ZoneNames::TABLE);
    }
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    const auto counters = [&watchers] {
        int total = 0;
        for (const Server_Card *watcher : watchers) {
            for (int n : watcher->getCounters()) {
                total += n;
            }
        }
        return total;
    };
    const int before = entries();
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    int grouped = 0;
    int groupId = 0;
    for (int i = before; i < entries(); ++i) {
        const ResolveRecord &entry = game->resolveRecordAt(i);
        if (entry.groupSize == 3) {
            ++grouped;
            EXPECT_GT(entry.groupId, 0);
            groupId = groupId ? groupId : entry.groupId;
            EXPECT_EQ(entry.groupId, groupId);
        }
    }
    EXPECT_EQ(grouped, 3);
    EXPECT_EQ(counters(), 3);
    for (int i = 0; i < 3; ++i) { // each trigger is undone on its own
        ASSERT_EQ(undo(p), Response::RespOk);
        EXPECT_EQ(counters(), 2 - i);
    }
}

// ---- #3912: a phased-out permanent changes nothing about the turn (CR 702.26b) ----------------------------------

class PhasedOutTurnTest : public UndoSnapshotEntriesTest
{
protected:
    /// Puts a card that isn't in the deck on the battlefield of @p player (or in their zone @p to).
    Server_Card *make(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        Server_CardZone *table = player->getZones().value(to);
        auto *card = new Server_Card({name, QString()}, player->newCardId(), 0, 0);
        hand->insertCard(card, -1, 0);
        const QList<Server_Card *> before = table->getCards();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, hand, {&move}, table, 0, 0), Response::RespOk);
        for (Server_Card *moved : table->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << name.toStdString() << " did not arrive";
        return nullptr;
    }

    static void setAttr(Server_Card *card, CardAttribute attribute, bool on)
    {
        auto *player = card->getZone()->getPlayer();
        GameEventStorage ges;
        ASSERT_EQ(player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), attribute,
                                            on ? QStringLiteral("1") : QStringLiteral("0")),
                  Response::RespOk);
    }

    Response::ResponseCode passTurn()
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return run(active(), command);
    }

    QList<Server_Player *> everyone() const
    {
        return {players[0], players[1]};
    }

    /// The zone a card of @p player going from the battlefield to the graveyard is sent to instead; empty: none.
    QString sentInsteadOfGraveyard(const Server_Card *card, const Server_Player *player) const
    {
        const effectsupport::MoveVerdict verdict =
            effectsupport::moveVerdict(server.library, everyone(), card, player, player, QStringLiteral("Battlefield"),
                                       QStringLiteral("Graveyard"));
        EXPECT_EQ(verdict.blocker, nullptr);
        return verdict.zone;
    }

    /// Resolves a new spell called @p name of @p player.
    void cast(Server_Player *player, const char *name)
    {
        ASSERT_EQ(run(player, resolveCommand(make(player, QString::fromLatin1(name), ZoneNames::STACK))),
                  Response::RespOk);
    }

    static bool isIn(const Server_Player *player, const char *zone, Server_Card *card)
    {
        return player->getZones().value(zone)->getCards().contains(card);
    }

    /// What 3 noncombat damage from @p source to its own controller comes to.
    int threeDamageBecomes(const Server_Card *source) const
    {
        const Server_AbstractPlayer *controller = source->getZone()->getPlayer();
        return effectsupport::replacedDamageAmount(game, server.library, source, controller->getPlayerId(),
                                                   players[controller->getPlayerId()], nullptr, 3, false);
    }

    int lastEntryCalled(const QString &name) const
    {
        for (int i = entries() - 1; i >= 0; --i) {
            if (game->resolveRecordAt(i).spellName == name) {
                return game->resolveRecordAt(i).id;
            }
        }
        return -1;
    }
};

TEST_F(PhasedOutTurnTest, APhasedOutStasisLetsPlayersUntapAndComesBackAtItsControllersUntapStep)
{
    Server_Player *mine = active();
    Server_Player *other = players[1 - mine->getPlayerId()];
    Server_Card *stasis = make(mine, QStringLiteral("Test Stasis"));
    Server_Card *land = put(other, "Test Meadow", ZoneNames::TABLE);
    setAttr(land, AttrTapped, true);
    setAttr(stasis, AttrPhasedOut, true);
    ASSERT_TRUE(stasis->getPhasedOut());

    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), other);
    EXPECT_FALSE(land->getTapped()) << "Stasis isn't there, so the untap step happens";
    EXPECT_TRUE(stasis->getPhasedOut()) << "not its controller's untap step";
    setAttr(land, AttrTapped, true);

    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), mine);
    EXPECT_FALSE(stasis->getPhasedOut());

    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), other);
    EXPECT_TRUE(land->getTapped()) << "it is back and skips the untap step again";
}

TEST_F(PhasedOutTurnTest, NothingPhasesInWhileASecondStasisSkipsTheUntapStep)
{
    Server_Player *mine = active();
    Server_Player *other = players[1 - mine->getPlayerId()];
    Server_Card *away = make(mine, QStringLiteral("Test Stasis"));
    ASSERT_NE(make(other, QStringLiteral("Test Stasis")), nullptr);
    Server_Card *land = put(mine, "Test Meadow", ZoneNames::TABLE);
    setAttr(away, AttrPhasedOut, true);

    ASSERT_EQ(passTurn(), Response::RespOk);
    setAttr(land, AttrTapped, true);
    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), mine);
    EXPECT_TRUE(away->getPhasedOut()) << "phasing in is part of the step that was skipped (CR 502.1)";
    EXPECT_TRUE(land->getTapped());
}

TEST_F(PhasedOutTurnTest, UndoOfTheTurnChangePhasesStasisOutAgain)
{
    Server_Player *mine = active();
    Server_Player *other = players[1 - mine->getPlayerId()];
    Server_Card *stasis = make(mine, QStringLiteral("Test Stasis"));
    Server_Card *land = put(mine, "Test Meadow", ZoneNames::TABLE);
    setAttr(stasis, AttrPhasedOut, true);
    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), other);
    setAttr(land, AttrTapped, true);

    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), mine);
    ASSERT_FALSE(stasis->getPhasedOut());
    ASSERT_FALSE(land->getTapped());

    const int turn = lastEntryCalled(QStringLiteral("Next turn"));
    ASSERT_GE(turn, 0);
    ASSERT_EQ(undo(other, turn), Response::RespOk);
    EXPECT_EQ(active(), other);
    EXPECT_TRUE(stasis->getPhasedOut());
    EXPECT_TRUE(land->getTapped());

    ASSERT_EQ(passTurn(), Response::RespOk); // the same turn change again does the same
    EXPECT_EQ(active(), mine);
    EXPECT_FALSE(stasis->getPhasedOut());
    EXPECT_FALSE(land->getTapped());
}

TEST_F(PhasedOutTurnTest, APhasedOutUntapRestrictionHoldsNothing)
{
    Server_Player *mine = active();
    Server_Player *other = players[1 - mine->getPlayerId()];
    Server_Card *alarm = make(mine, QStringLiteral("Test Alarm"));
    Server_Card *land = put(other, "Test Meadow", ZoneNames::TABLE);
    setAttr(land, AttrTapped, true);
    const auto held = [&] {
        return effectsupport::untapRestrictedCards(game, server.library, other->getPlayerId())
            .contains({other->getPlayerId(), land->getId()});
    };
    EXPECT_TRUE(held());
    setAttr(alarm, AttrPhasedOut, true);
    EXPECT_FALSE(held());
    ASSERT_EQ(passTurn(), Response::RespOk);
    EXPECT_FALSE(land->getTapped());
}

TEST_F(PhasedOutTurnTest, APhasedOutPermanentLeavesExtraTurnsAndUnspentManaAlone)
{
    Server_Player *mine = active();
    Server_Card *well = make(mine, QStringLiteral("Test Well"));
    Server_Counter *pool = mine->getCounters().value(ManaTapper::counterIdFor(mine, QLatin1Char('G')), nullptr);
    ASSERT_NE(pool, nullptr);
    const auto leftAfterAStep = [&] {
        game->setActivePhase(3);
        EXPECT_TRUE(pool->setCount(2) || pool->getCount() == 2);
        game->setActivePhase(4);
        return pool->getCount();
    };
    EXPECT_EQ(leftAfterAStep(), 2);
    setAttr(well, AttrPhasedOut, true);
    EXPECT_EQ(leftAfterAStep(), 0);

    Server_Card *noExtra = make(players[1 - mine->getPlayerId()], QStringLiteral("Test No Extra Turns"));
    setAttr(noExtra, AttrPhasedOut, true);
    game->addExtraTurns(mine->getPlayerId(), 1);
    ASSERT_EQ(passTurn(), Response::RespOk);
    EXPECT_EQ(active(), mine) << "the extra turn is taken";
}

TEST_F(PhasedOutTurnTest, APhasedOutLineTheServerCantReadDoesNotHoldASkipBack)
{
    Server_Player *mine = active();
    Server_Card *odd = make(mine, QStringLiteral("Test Odd Step"));
    game->addPhaseSkip(mine->getPlayerId(), 1 << 2, Server_Game::PhaseSkipSpan::NextOne);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2) << "a line it can't read leaves the steps to the players";
    setAttr(odd, AttrPhasedOut, true);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 3);
}

// #3913: each of these read the phased-out permanent's line as if it were there.
TEST_F(PhasedOutTurnTest, APhasedOutGraveyardReplacementExilesNothing)
{
    Server_Player *mine = active();
    Server_Card *rest = make(mine, QStringLiteral("Test Rest"));
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(sentInsteadOfGraveyard(bear, mine), QString(ZoneNames::EXILE));
    setAttr(rest, AttrPhasedOut, true);
    EXPECT_EQ(sentInsteadOfGraveyard(bear, mine), QString());
    setAttr(rest, AttrPhasedOut, false);
    EXPECT_EQ(sentInsteadOfGraveyard(bear, mine), QString(ZoneNames::EXILE));
}

TEST_F(PhasedOutTurnTest, APhasedOutDamageDoublerDoublesNothing)
{
    Server_Player *mine = active();
    Server_Card *furnace = make(mine, QStringLiteral("Test Furnace"));
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(threeDamageBecomes(bear), 6);
    setAttr(furnace, AttrPhasedOut, true);
    EXPECT_EQ(threeDamageBecomes(bear), 3);
    setAttr(furnace, AttrPhasedOut, false);
    EXPECT_EQ(threeDamageBecomes(bear), 6);
}

TEST_F(PhasedOutTurnTest, APhasedOutCounterDoublerDoublesNothing)
{
    Server_Player *mine = active();
    Server_Card *season = make(mine, QStringLiteral("Test Season"));
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    const auto twoCountersBecome = [&] {
        return effectsupport::replacedCounterCount(server.library, everyone(), bear, mine, QStringLiteral("P1P1"), 2,
                                                   mine);
    };
    EXPECT_EQ(twoCountersBecome(), 4);
    setAttr(season, AttrPhasedOut, true);
    EXPECT_EQ(twoCountersBecome(), 2);
    setAttr(season, AttrPhasedOut, false);
    EXPECT_EQ(twoCountersBecome(), 4);
}

TEST_F(PhasedOutTurnTest, APhasedOutPreventionLinePreventsNothing)
{
    Server_Player *mine = active();
    Server_Card *helm = make(mine, QStringLiteral("Test Helm"));
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    const auto prevented = [&] {
        QString by;
        return effectsupport::effectPreventsDamage(game, server.library, bear, mine->getPlayerId(), mine, nullptr, 3,
                                                   false, &by);
    };
    EXPECT_TRUE(prevented());
    setAttr(helm, AttrPhasedOut, true);
    EXPECT_FALSE(prevented());
    setAttr(helm, AttrPhasedOut, false);
    EXPECT_TRUE(prevented());
}

TEST_F(PhasedOutTurnTest, APhasedOutCantBeCounteredLineShieldsNoSpellAndNoAbility)
{
    Server_Player *mine = active();
    Server_Card *defiance = make(mine, QStringLiteral("Test Defiance"));
    Server_Card *spell = put(mine, "Test Gain1", ZoneNames::STACK);
    Server_Card *elf = put(mine, "Test Elf", ZoneNames::HAND);
    ASSERT_EQ(run(mine, moveCommand(mine, ZoneNames::HAND, ZoneNames::TABLE, elf)), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : mine->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    for (const Server_Card *object : {spell, ability}) {
        const auto shielded = [&] {
            return effectsupport::counterShieldMatch(game, server.library, everyone(), object, nullptr);
        };
        EXPECT_EQ(shielded(), rules::Match::Yes);
        setAttr(defiance, AttrPhasedOut, true);
        EXPECT_EQ(shielded(), rules::Match::No);
        setAttr(defiance, AttrPhasedOut, false);
        EXPECT_EQ(shielded(), rules::Match::Yes);
    }
}

TEST_F(PhasedOutTurnTest, APhasedOutLineTheServerCantApplyLeavesNoEventToThePlayers)
{
    Server_Player *mine = active();
    Server_Card *odd = make(mine, QStringLiteral("Test Odd Draw"));
    const auto drawAllowed = [&] {
        return effectsupport::eventGate(game, server.library, everyone(), rules::ReplacementSpec::DrawEvent).allowed();
    };
    EXPECT_FALSE(drawAllowed());
    setAttr(odd, AttrPhasedOut, true);
    EXPECT_TRUE(drawAllowed());
    setAttr(odd, AttrPhasedOut, false);
    EXPECT_FALSE(drawAllowed());
}

TEST_F(PhasedOutTurnTest, APhasedOutManaBonusAddsNothing)
{
    Server_Player *mine = active();
    Server_Card *flare = make(mine, QStringLiteral("Test Flare"));
    Server_Card *forest = make(mine, QStringLiteral("Forest"));
    Server_Counter *pool = mine->getCounters().value(ManaTapper::counterIdFor(mine, QLatin1Char('G')), nullptr);
    ASSERT_NE(pool, nullptr);
    const auto tapGives = [&] {
        setAttr(forest, AttrTapped, false);
        const int before = pool->getCount();
        GameCommand command;
        auto *tap = command.MutableExtension(Command_TapForMana::ext);
        tap->set_card_id(forest->getId());
        tap->set_ability_index(0);
        EXPECT_EQ(run(mine, command), Response::RespOk);
        return pool->getCount() - before;
    };
    EXPECT_EQ(tapGives(), 2);
    setAttr(flare, AttrPhasedOut, true);
    EXPECT_EQ(tapGives(), 1);
    setAttr(flare, AttrPhasedOut, false);
    EXPECT_EQ(tapGives(), 2);
}

TEST_F(PhasedOutTurnTest, APhasedOutPermanentGivesNoExtraLandPlay)
{
    Server_Player *mine = active();
    Server_Card *explorer = make(mine, QStringLiteral("Test Explorer"));
    const auto expectLandPlays = [&](int plays) {
        EXPECT_EQ(serverrules::maxLandPlays(game, mine->getPlayerId()), plays);
        const serverrules::BoardEvalScope scope(game, server.library); // the same answer from the shared board view
        EXPECT_EQ(serverrules::maxLandPlays(game, mine->getPlayerId()), plays);
    };
    expectLandPlays(2);
    setAttr(explorer, AttrPhasedOut, true);
    expectLandPlays(1);
    setAttr(explorer, AttrPhasedOut, false);
    expectLandPlays(2);
}

// Teferi's Protection: the whole board stops acting, undo brings it back acting, and at its controller's next untap
// step it phases in, with its "phases in" trigger.
TEST_F(PhasedOutTurnTest, ABoardPhasedOutByASpellDoesNothingUntilItIsBack)
{
    Server_Player *mine = active();
    Server_Player *other = players[1 - mine->getPlayerId()];
    Server_Card *rest = make(mine, QStringLiteral("Test Rest"));
    Server_Card *furnace = make(mine, QStringLiteral("Test Furnace"));
    Server_Card *returner = make(mine, QStringLiteral("Test Returner"));
    Server_Card *theirs = put(other, "Test Bear", ZoneNames::TABLE);
    Server_Card *shelter = make(mine, QStringLiteral("Test Shelter"), ZoneNames::STACK);
    const auto expectActing = [&](bool acting) {
        for (const Server_Card *card : {rest, furnace, returner}) {
            EXPECT_EQ(card->getPhasedOut(), !acting) << card->getName().toStdString();
        }
        EXPECT_FALSE(theirs->getPhasedOut());
        EXPECT_EQ(sentInsteadOfGraveyard(theirs, other), acting ? QString(ZoneNames::EXILE) : QString());
        EXPECT_EQ(threeDamageBecomes(theirs), acting ? 6 : 3);
    };
    expectActing(true);
    GameEventStorage ges;
    game->recomputeStatics(ges); // the cards above came without a command: their P/T isn't worked out yet
    const QStringList before = dump();

    ASSERT_EQ(run(mine, resolveCommand(shelter)), Response::RespOk);
    expectActing(false);
    ASSERT_EQ(undo(mine), Response::RespOk);
    expectSame(before);
    expectActing(true);

    ASSERT_EQ(run(mine, resolveCommand(shelter)), Response::RespOk);
    expectActing(false);
    // A creature that arrived later is destroyed: it goes to the graveyard, not to exile.
    Server_Card *late = put(mine, "Test Bear", ZoneNames::TABLE);
    Server_Card *doom = put(mine, "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(run(mine, aimCommand(mine, doom, late)), Response::RespOk);
    ASSERT_EQ(run(mine, resolveCommand(doom)), Response::RespOk);
    EXPECT_TRUE(mine->getZones().value(ZoneNames::GRAVE)->getCards().contains(late));

    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), other);
    expectActing(false);
    EXPECT_EQ(stackSize(mine), 0);
    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), mine);
    expectActing(true);
    EXPECT_EQ(stackSize(mine), 1) << "its \"phases in\" trigger is offered";
}

// ---- #3916: nothing the server picks, pumps or counts by itself is phased out -----------------------------------

TEST_F(PhasedOutTurnTest, APhasedOutCreatureIsNotSacrificed)
{
    Server_Player *mine = active();
    Server_Card *hidden = put(mine, "Test Bear", ZoneNames::TABLE);
    Server_Card *shown = put(mine, "Test Bear", ZoneNames::TABLE);
    setAttr(hidden, AttrPhasedOut, true);
    cast(mine, "Test Toll"); // one creature left to pick from: nobody is asked
    EXPECT_TRUE(isIn(mine, ZoneNames::TABLE, hidden));
    EXPECT_FALSE(isIn(mine, ZoneNames::TABLE, shown));
    cast(mine, "Test Toll");
    EXPECT_TRUE(isIn(mine, ZoneNames::TABLE, hidden));
    setAttr(hidden, AttrPhasedOut, false);
    cast(mine, "Test Toll");
    EXPECT_FALSE(isIn(mine, ZoneNames::TABLE, hidden));
}

TEST_F(PhasedOutTurnTest, APhasedOutCreatureCantPayAnUnlessSacrifice)
{
    Server_Player *mine = active();
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    rules::CostPart part;
    part.kind = QStringLiteral("Sac");
    part.selector = QStringLiteral("Creature");
    part.amount = 1;
    const auto payable = [&] { return unlessOnePartPayable(part, server.library, mine, mine, nullptr); };
    EXPECT_TRUE(payable());
    setAttr(bear, AttrPhasedOut, true);
    EXPECT_FALSE(payable());
    setAttr(bear, AttrPhasedOut, false);
    EXPECT_TRUE(payable());
}

TEST_F(PhasedOutTurnTest, APhasedOutCreatureIsNotOfferedAsATarget)
{
    Server_Player *mine = active();
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    Server_Card *recall = make(mine, QStringLiteral("Test Recall"), ZoneNames::STACK);
    const auto offered = [&] {
        Command_QueryValidTargets query;
        query.set_card_id(recall->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(mine->cmdQueryValidTargets(query, rc, ges), Response::RespOk);
        const auto *answer = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
        EXPECT_NE(answer, nullptr);
        bool found = false;
        for (int i = 0; answer && i < answer->legal_cards_size(); ++i) {
            found = found || (answer->legal_cards(i).zone() == ZoneNames::TABLE &&
                              answer->legal_cards(i).card_id() == bear->getId());
        }
        return found;
    };
    EXPECT_TRUE(offered());
    setAttr(bear, AttrPhasedOut, true);
    EXPECT_FALSE(offered());
}

TEST_F(PhasedOutTurnTest, APhasedOutLandPaysForNothing)
{
    Server_Player *mine = active();
    make(mine, QStringLiteral("Forest"));
    Server_Card *hidden = make(mine, QStringLiteral("Forest"));
    const ManaTapper tapper(game, mine, server.library);
    EXPECT_EQ(tapper.sources().size(), 2);
    setAttr(hidden, AttrPhasedOut, true);
    EXPECT_EQ(tapper.sources().size(), 1);
}

TEST_F(PhasedOutTurnTest, APhasedOutCreatureGetsNoPumpAndNoCounter)
{
    Server_Player *mine = active();
    Server_Card *hidden = make(mine, QStringLiteral("Test Explorer")); // 1/1
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    setAttr(hidden, AttrPhasedOut, true);
    const QString before = hidden->getPT();
    cast(mine, "Test Rally");
    EXPECT_EQ(hidden->getPT(), before);
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
    cast(mine, "Test Train"); // bolster: the least toughness among the creatures that are there
    EXPECT_TRUE(hidden->getCounters().isEmpty());
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 1);
}

TEST_F(PhasedOutTurnTest, APhasedOutCreatureIsNotCounted)
{
    Server_Player *mine = active();
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    const auto draws = [&] {
        const qsizetype before = mine->getZones().value(ZoneNames::HAND)->getCards().size();
        cast(mine, "Test Census");
        return mine->getZones().value(ZoneNames::HAND)->getCards().size() - before;
    };
    EXPECT_EQ(draws(), 1);
    setAttr(bear, AttrPhasedOut, true);
    EXPECT_EQ(draws(), 0);
}

TEST_F(PhasedOutTurnTest, APhasedOutPermanentIsNotOfferedAsAChoice)
{
    Server_Player *mine = active();
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    cast(mine, "Test Train");
    const int counter = bear->counterIdForType(QStringLiteral("P1P1"));
    ASSERT_EQ(bear->getCounter(counter), 1);
    setAttr(bear, AttrPhasedOut, true);
    cast(mine, "Test Spread"); // nothing to proliferate: it resolves without a question
    EXPECT_EQ(stackSize(mine), 0);
    EXPECT_EQ(bear->getCounter(counter), 1);
}

// Teferi's Protection, then "each player sacrifices a creature": only the other player does. Undo gives that creature
// back and leaves the phased-out board alone, which later phases in with its Equipment still attached.
TEST_F(PhasedOutTurnTest, EachPlayerSacrificesACreatureAfterABoardPhasedOut)
{
    Server_Player *mine = active();
    Server_Player *other = players[1 - mine->getPlayerId()];
    Server_Card *bear = put(mine, "Test Bear", ZoneNames::TABLE);
    Server_Card *sword = make(mine, QStringLiteral("Test Sword"));
    sword->setParentCard(bear);
    Server_Card *theirs = put(other, "Test Bear", ZoneNames::TABLE);
    const auto expectMine = [&](bool phasedOut) {
        for (Server_Card *card : {bear, sword}) {
            ASSERT_TRUE(isIn(mine, ZoneNames::TABLE, card));
            EXPECT_EQ(card->getPhasedOut(), phasedOut) << card->getName().toStdString();
        }
        EXPECT_EQ(sword->getParentCard(), bear);
    };
    cast(mine, "Test Shelter");
    expectMine(true);

    Server_Card *toll = make(mine, QStringLiteral("Test Toll"), ZoneNames::STACK);
    const QStringList before = dump();
    ASSERT_EQ(run(mine, resolveCommand(toll)), Response::RespOk);
    expectMine(true);
    EXPECT_FALSE(isIn(other, ZoneNames::TABLE, theirs));
    EXPECT_EQ(other->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
    ASSERT_EQ(undo(mine), Response::RespOk);
    expectSame(before);
    expectMine(true);

    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(passTurn(), Response::RespOk);
    ASSERT_EQ(active(), mine);
    expectMine(false);
}
