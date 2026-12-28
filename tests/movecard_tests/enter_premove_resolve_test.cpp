/** @file enter_premove_resolve_test.cpp
 *  @brief S4-4: Pre-move automated entry planning and single-step undo.
 *         Automated resolves (permanent spells, zone_handler / Reanimate, token creation, flicker) plan EnterBatch
 *         and ask required entry prompts through PendingResolve BEFORE moving any card to TABLE, committing everything
 *         in one GameEventStorage container and one ResolveRecord so cancel aborts cleanly and undo reverts in one
 *         step. Manual Command_MoveCard continues moving to TABLE first with held triggers (Decision #1).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class CaptureUserInterface : public Server_AbstractUserInterface
{
public:
    QList<Event_GameLogNotice> notices;
    QList<GameEventContainer> containers;

    CaptureUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
    void sendProtocolItem(const GameEventContainer &gec) override
    {
        containers.append(gec);
        for (const auto &item : gec.event_list()) {
            if (item.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(item.GetExtension(Event_GameLogNotice::ext));
            }
        }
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
    int getPromptTimeoutSeconds() const override
    {
        return 5;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"envclone", "Name:Test Env Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
                 "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Enchantment.Other\n"},
    {"spirit", "Name:Test Color Spirit\nManaCost:2 W\nTypes:Creature Angel\nPT:2/2\n"
               "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
               "K:etbCounter:P1P1:1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
               "TrigGain | TriggerDescription$ enters\nSVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"shock",
     "Name:Test Shock\nManaCost:no cost\nTypes:Land Island Swamp\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ "
     "Updated | Description$ As CARDNAME enters, you may pay 2 life.\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    {"devourer", "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:0/0\nK:Devour:2\n"},
    {"twodevour", "Name:Test Two Devour\nManaCost:3 R\nTypes:Creature Dragon\nPT:2/2\nK:Devour:1\nK:Devour:2\n"},
    {"devourtap",
     "Name:Test Two Devour Tap\nManaCost:3 R\nTypes:Creature Dragon\nPT:2/2\nK:Devour:1\nK:Devour:2\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | ReplacementResult$ "
     "Updated | Description$ tapped\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self\n"
     "R:Event$ Untap | ValidCard$ Card.Self | ValidStepTurnToController$ You | Layer$ CantHappen\n"},
    {"badcopy", "Name:Test Unreadable Copy\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
                "K:ETBReplacement:Copy:DBCopy\nK:ETBReplacement:Copy:DBCopy2\n"
                "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"
                "SVar:DBCopy2:DB$ Clone | Choices$ Creature.Other\n"},
    {"opptapper", "Name:Test Opponent Tapper\nManaCost:1 W\nTypes:Enchantment\n"
                  "R:Event$ Moved | ValidCard$ Creature.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
                  "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                  "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"saga", "Name:Test Saga\nManaCost:2\nTypes:Enchantment Saga\nK:Chapter:3:DBOne,DBTwo,DBThree\n"
             "SVar:DBOne:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
             "SVar:DBTwo:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"
             "SVar:DBThree:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"season", "Name:Test Season\nManaCost:4 G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
               "ReplaceWith$ DoubleCounters | Description$ twice\n"
               "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\n"
               "SVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature,Land | "
                "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ any\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"untapper", "Name:Test Creature Untapper\nManaCost:2 G\nTypes:Enchantment\n"
                 "R:Event$ Moved | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBUntapped | "
                 "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                 "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"raise", "Name:Test Raise\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
              "Battlefield | TargetMin$ 1 | TargetMax$ 3 | ValidTgts$ Creature,Land,Enchantment\n"},
    {"raisecounters", "Name:Test Raise With Counters\nManaCost:2 B\nTypes:Sorcery\n"
                      "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 1 | TargetMax$ 1 "
                      "| ValidTgts$ Creature | WithCountersType$ P1P1 | WithCountersAmount$ 2\n"},
    {"hydra", "Name:Test Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:0/0\nK:etbCounter:P1P1:3\n"},
    {"returndfc", "Name:Test Return DFC\nManaCost:2 W\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | TargetMin$ 1 | TargetMax$ 1 | "
                  "ValidTgts$ Card | RememberChanged$ True | SubAbility$ DBReturn\n"
                  "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                  "Transformed$ True | Tapped$ True\n"},
    {"dfc", "Name:Test Seed\nManaCost:1 G\nTypes:Enchantment\n"
            "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
            "Name:Test Sprout\nManaCost:no cost\nTypes:Creature Elemental\nPT:0/0\n"
            "K:etbCounter:P1P1:2\n"
            "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"},
    {"flicker", "Name:Test Flicker\nManaCost:1 W\nTypes:Instant\n"
                "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | TargetMin$ 1 | TargetMax$ 1 | "
                "ValidTgts$ Creature | RememberChanged$ True | SubAbility$ DBReturn\n"
                "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n"},
    {"makecolor", "Name:Test Make Chooser Token\nManaCost:2 W\nTypes:Sorcery\n"
                  "A:SP$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_spirit_chooser | TokenOwner$ You\n"},
    {"maketapped", "Name:Test Make Tapped Token\nManaCost:2 G\nTypes:Sorcery\n"
                   "A:SP$ Token | TokenAmount$ 1 | TokenScript$ g_2_2_bear | TokenTapped$ True | TokenOwner$ You\n"},
    // The Siege cycles: a mode named as it enters, read by a granted trigger and a granted static.
    {"frostsiege",
     "Name:Test Frost Siege\nManaCost:1 U R\nTypes:Enchantment\n"
     "K:ETBReplacement:Other:PickMode\n"
     "SVar:PickMode:DB$ GenericChoice | Choices$ North,South | Defined$ You | SetChosenMode$ True | "
     "ShowChoice$ ExceptSelf | SpellDescription$ choose\n"
     "SVar:North:DB$ Nothing | SpellDescription$ North\nSVar:South:DB$ Nothing | SpellDescription$ South\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeNorth | AddTrigger$ HitTrig\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeSouth | AddStaticAbility$ "
     "Boost\n"
     "SVar:HitTrig:Mode$ DamageDoneOnce | CombatDamage$ True | ValidSource$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | ValidTarget$ Player | Execute$ HitGain | TriggerDescription$ hit\n"
     "SVar:HitGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
     "SVar:Boost:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddKeyword$ Trample & "
     "Haste\n"},
    // The same with a phase trigger.
    {"stepsiege", "Name:Test Step Siege\nManaCost:2 U\nTypes:Enchantment\n"
                  "K:ETBReplacement:Other:PickMode\n"
                  "SVar:PickMode:DB$ GenericChoice | Choices$ East,West | Defined$ You | SetChosenMode$ True\n"
                  "SVar:East:DB$ Nothing | SpellDescription$ East\nSVar:West:DB$ Nothing | SpellDescription$ West\n"
                  "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeEast | AddTrigger$ StepTrig\n"
                  "SVar:StepTrig:Mode$ Phase | Phase$ Draw | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ "
                  "StepDraw | TriggerDescription$ step\n"
                  "SVar:StepDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"blinkany", "Name:Test Blink Enchantment\nManaCost:1 W\nTypes:Instant\n"
                 "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | TargetMin$ 1 | TargetMax$ 1 | "
                 "ValidTgts$ Enchantment | RememberChanged$ True | SubAbility$ DBReturn\n"
                 "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n"},
    {"mirrorany", "Name:Test Mirror Enchantment\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ CopyPermanent | ValidTgts$ Enchantment\n"},
    // #4488: enter choices the server can't ask. The rest of the entry (counters, tapped) is still applied.
    {"oddnumber", "Name:Test Odd Number\nManaCost:2 G\nTypes:Creature Elf\nPT:1/1\n"
                  "K:ETBReplacement:Other:PickNumber\n"
                  "SVar:PickNumber:DB$ ChooseNumber | Defined$ You | Mystery$ True | SpellDescription$ As CARDNAME "
                  "enters, choose a number.\n"
                  "K:etbCounter:P1P1:1\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | "
                  "ReplacementResult$ Updated | Description$ tapped\n"
                  "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self\n"},
    {"vetoedchooser", "Name:Test Vetoed Chooser\nManaCost:2 G\nTypes:Creature Elf\nPT:1/1\n"
                      "K:ETBReplacement:Other:PickColor\n"
                      "SVar:PickColor:DB$ ChooseColor | Defined$ You | SpellDescription$ As CARDNAME enters, choose a "
                      "color.\n"
                      "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBMystery | "
                      "Description$ unread\n"
                      "SVar:DBMystery:DB$ Mystery\n"},
    {"choosingaura", "Name:Test Choosing Aura\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                     "K:ETBReplacement:Other:PickCard\n"
                     "SVar:PickCard:DB$ ChooseCard | Defined$ You | Mandatory$ True | Choices$ Creature.Other | "
                     "SpellDescription$ As CARDNAME enters, choose a creature.\n"},
    {"flatten", "Name:Test Flatten\nManaCost:2 W W\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | SetPower$ 1 | SetToughness$ 1\n"},
    {"reattacher",
     "Name:Test Reattacher\nManaCost:3\nTypes:Artifact Equipment\nK:Equip:1\n"
     "K:ETBReplacement:Other:PickHost\n"
     "SVar:PickHost:DB$ Attach | Object$ Self | Choices$ Creature.YouCtrl | SpellDescription$ As CARDNAME "
     "enters, choose a creature you control it could be attached to.\n"},
    {"escaper",
     "Name:Test Escaper\nManaCost:2 W\nTypes:Creature Pegasus\nPT:3/2\nK:Escape:4 W ExileFromGrave<5/Card.Other>\n"
     "K:ETBReplacement:Other:PickCounter:Mandatory::Card.Self+escaped\n"
     "SVar:PickCounter:DB$ PutCounter | ETB$ True | CounterType$ P1P1,Flying | CounterNum$ 1 | "
     "SpellDescription$ CARDNAME escapes with your choice of a +1/+1 counter or a flying counter on it.\n"},
    {"miller", "Name:Test Enter Miller\nManaCost:2 B\nTypes:Creature Leech\nPT:1/1\n"
               "K:ETBReplacement:Other:MillFour\n"
               "SVar:MillFour:DB$ Mill | Defined$ You | NumCards$ 4 | SpellDescription$ As CARDNAME enters, mill four "
               "cards.\n"},
    {"makeodd", "Name:Test Make Odd Token\nManaCost:2 W\nTypes:Sorcery\n"
                "A:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_odd | TokenOwner$ You\n"},
    {"destroyandclone", "Name:Test Destroy And Clone Token\nManaCost:3 U B\nTypes:Sorcery\n"
                        "A:SP$ Destroy | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 1 | SubAbility$ DBCloneTok\n"
                        "SVar:DBCloneTok:DB$ Token | TokenAmount$ 1 | TokenScript$ u_1_1_clone | TokenOwner$ You\n"},
};

const char *kTokenScripts[][2] = {
    {"w_1_1_spirit_chooser", "Name:Spirit\nManaCost:no cost\nColors:white\nTypes:Creature Spirit\nPT:1/1\n"
                             "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
                             "K:etbCounter:P1P1:1\n"
                             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                             "Execute$ TrigGain | TriggerDescription$ enters\n"
                             "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"g_1_1_odd", "Name:Odd Token\nManaCost:no cost\nColors:green\nTypes:Creature Elf\nPT:1/1\n"
                  "K:ETBReplacement:Other:PickNumber\n"
                  "SVar:PickNumber:DB$ ChooseNumber | Defined$ You | Mystery$ True | SpellDescription$ As CARDNAME "
                  "enters, choose a number.\n"},
    {"g_2_2_bear", "Name:Bear\nManaCost:no cost\nColors:green\nTypes:Creature Bear\nPT:2/2\n"},
    {"u_1_1_clone", "Name:Clone Token\nManaCost:no cost\nColors:blue\nTypes:Creature Shapeshifter\nPT:1/1\n"
                    "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
};

std::string makeDeck(const char *onlyCard = nullptr)
{
    DeckList deck;
    if (onlyCard) {
        for (int i = 0; i < 15; ++i) {
            deck.addCard(onlyCard, "main");
        }
        return deck.writeToString_Native().toStdString();
    }
    for (const auto &[path, text] : kScripts) {
        Q_UNUSED(path);
        const QString name = QString(text).section('\n', 0, 0).mid(5);
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnterPremoveResolveTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    CaptureUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[path, text] : kTokenScripts) {
            server.library.addTokenScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new CaptureUserInterface(&server, users[i]);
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

    void startGame(bool commander = false,
                   bool automate = true,
                   const char *p0OnlyCard = nullptr,
                   const char *p1OnlyCard = nullptr)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            const char *onlyCard = i == 0 ? p0OnlyCard : (i == 1 ? p1OnlyCard : nullptr);
            cmd.set_deck(makeDeck(onlyCard));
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(const GameCommand &command, int playerIndex = 0)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[playerIndex]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    void drag(Server_Card *card, const char *toZone)
    {
        const int player = card->getZone()->getPlayer()->getPlayerId();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player);
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player);
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ASSERT_EQ(send(command, player), Response::RespOk);
    }

    Server_Card *aim(const char *spellName, const QList<Server_Card *> &targets, int playerIndex = 0)
    {
        Server_Card *spell = put(players[playerIndex], spellName, ZoneNames::STACK);
        for (const Server_Card *target : targets) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[playerIndex]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(target->getZone()->getName().toStdString());
            arrow.set_target_card_id(target->getId());
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[playerIndex]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        return spell;
    }

    void resolve(const Server_Card *card, int playerIndex = 0)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        ASSERT_EQ(send(command, playerIndex), Response::RespOk);
    }

    Response::ResponseCode resolveRaw(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode answerRaw(const QStringList &labels)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no pending resolve";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        QSet<int> used;
        for (const QString &label : labels) {
            bool found = false;
            for (int i = 0; i < pending->spec.options.size() && !found; ++i) {
                if (pending->spec.options[i].label == label && !used.contains(i)) {
                    cmd->add_option(i);
                    used.insert(i);
                    found = true;
                }
            }
            EXPECT_TRUE(found) << label.toStdString();
        }
        return send(command, pending->responderId);
    }

    void answer(const QStringList &labels)
    {
        ASSERT_EQ(answerRaw(labels), Response::RespOk);
    }

    void cancel()
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->set_cancel(true);
        ASSERT_EQ(send(command, pending->responderId), Response::RespOk);
    }

    void letItTimeOut()
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        const int promptId = pending->promptId;
        for (int i = 0; i < 10 && game->getPendingResolve() && game->getPendingResolve()->promptId == promptId; ++i) {
            QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection);
        }
    }

    void undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(command), Response::RespOk);
    }

    /// @p card's P/T with the statics of the board applied.
    QString ptOf(const Server_Card *card)
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        return card->getPT();
    }

    void toPhase(int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        ASSERT_EQ(send(command), Response::RespOk);
    }

    /// Player 0's @p attacker hits player 1, unblocked.
    void hit(const Server_Card *attacker)
    {
        ResponseContainer rc(0);
        game->setActivePhase(5);
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(players[1]->getPlayerId());
        declare.set_defender_card_id(-1);
        GameEventStorage declareGes;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, declareGes), Response::RespOk);
        Command_ConfirmCombat attackers;
        attackers.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage attackersGes;
        ASSERT_EQ(players[0]->cmdConfirmCombat(attackers, rc, attackersGes), Response::RespOk);
        game->setActivePhase(6);
        Command_ConfirmCombat blockers;
        blockers.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage blockersGes;
        ASSERT_EQ(players[1]->cmdConfirmCombat(blockers, rc, blockersGes), Response::RespOk);
        GameEventStorage damageGes;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, damageGes), Response::RespOk);
        damageGes.sendToGame(game);
    }

    /// The refusals player 0 was shown that name the enter choice @p text.
    int choiceRefusals(const char *text) const
    {
        int found = 0;
        for (const Event_GameLogNotice &notice : noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED)) {
            const QString reason = QString::fromStdString(notice.reason());
            found += reason.startsWith(QStringLiteral("enters with a choice by hand: ")) &&
                     reason.contains(QString::fromLatin1(text));
        }
        return found;
    }

    static int counter(const Server_Card *card, const QString &type)
    {
        return card->getCounters().value(card->counterIdForType(type), 0);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                found.append(card);
            }
        }
        return found;
    }

    QList<Event_GameLogNotice> noticesOf(int player, Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        for (const auto &n : uis[player]->notices) {
            if (n.notice_type() == type) {
                out.append(n);
            }
        }
        return out;
    }
};

// 1. Permanent spell: prompts via PendingResolve BEFORE leaving STACK; cancel/timeout abort cleanly with zero board
// changes; answering commits move + copy + choice + counters + triggers in one GameEventStorage and one ResolveRecord.
TEST_F(EnterPremoveResolveTest, PermanentSpellPromptsPreMoveCancelAbortsAndUndoRevertsInOneStep)
{
    startGame();
    put(players[1], "Test Color Spirit");
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::STACK);

    resolve(clone);

    // Pre-move: still on STACK, NOT on TABLE yet, no ResolveRecord yet.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(clone));
    EXPECT_FALSE(game->hasResolveHistory());

    // Cancel aborts cleanly before any board change.
    cancel();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_FALSE(game->hasResolveHistory());

    // Timeout also aborts cleanly.
    resolve(clone);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    letItTimeOut();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());

    // Resolve again and answer Copy -> CR 616.1f re-evaluates ChooseColor while STILL on STACK.
    resolve(clone);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    uis[0]->containers.clear();
    answer({"Test Color Spirit"});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());

    // Final answer commits move + copy + choice + etbCounter + ETB trigger in ONE container and ONE ResolveRecord.
    uis[0]->containers.clear();
    answer({"Blue"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(uis[0]->containers.size(), 1);
    EXPECT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(clone));
    EXPECT_EQ(clone->getCopyOf(), QStringLiteral("Test Color Spirit"));
    EXPECT_EQ(clone->getChosenColor(), QStringLiteral("Blue"));
    EXPECT_EQ(counter(clone, QStringLiteral("P1P1")), 1);
    EXPECT_EQ(offers(players[0]).size(), 1);

    // Single-step undo reverts the entire entry in one step.
    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(clone));
    EXPECT_TRUE(clone->getCopyOf().isEmpty());
    EXPECT_TRUE(clone->getChosenColor().isEmpty());
    EXPECT_EQ(counter(clone, QStringLiteral("P1P1")), 0);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// 2. Permanent spell Devour: asks before moving, cancel leaves fodder intact, undo reverts sacrifice + counters + move.
TEST_F(EnterPremoveResolveTest, PermanentSpellDevourPreMoveAndSingleStepUndo)
{
    startGame();
    Server_Card *fodder = put(players[0], "Test Bear");
    Server_Card *devourer = put(players[0], "Test Devourer", ZoneNames::STACK);

    resolve(devourer);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(devourer));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(fodder));

    cancel();
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(devourer));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(fodder));

    resolve(devourer);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Bear"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(devourer));
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(fodder));
    EXPECT_EQ(counter(devourer, QStringLiteral("P1P1")), 2);

    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(devourer));
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(fodder));
    EXPECT_EQ(counter(devourer, QStringLiteral("P1P1")), 0);
}

// 3. Permanent spell Clone -> Saga under Season: commits copy + doubled lore + chapters in one ResolveRecord.
TEST_F(EnterPremoveResolveTest, PermanentSpellCloneSagaWithDoublerSingleStepUndo)
{
    startGame();
    put(players[0], "Test Season");
    put(players[1], "Test Saga");
    Server_Card *clone = put(players[0], "Test Env Clone", ZoneNames::STACK);

    resolve(clone);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
    answer({"Test Saga"});

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(clone));
    EXPECT_EQ(clone->getCopyOf(), QStringLiteral("Test Saga"));
    EXPECT_EQ(counter(clone, QStringLiteral("lore")), 2);
    EXPECT_EQ(offers(players[0]).size(), 2);

    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(counter(clone, QStringLiteral("lore")), 0);
}

// 4. Decision #3: Permanent spell Clone copying an unreadable ETB replacement commits copy and leaves unreadable ETB
// manual with notice + gap.
TEST_F(EnterPremoveResolveTest, PermanentSpellCloneUnreadableEtbFallbackRecordsGapAndLeavesManual)
{
    startGame();
    put(players[1], "Test Two Devour");
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::STACK);

    resolve(clone);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Two Devour"});

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(clone));
    EXPECT_EQ(clone->getCopyOf(), QStringLiteral("Test Two Devour"));
    EXPECT_FALSE(clone->getEtbReplacementApplied());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());

    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(clone));
}

// 5. zone_handler (Reanimate): asks Shock/Clone prompts BEFORE moving from GRAVE to TABLE; cancel aborts cleanly;
// answering commits in one ResolveRecord for single-step undo.
TEST_F(EnterPremoveResolveTest, ZoneHandlerReanimatePromptsPreMoveAndUndoesInOneStep)
{
    startGame();
    put(players[2], "Test Watcher");
    Server_Card *shock = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *raise = aim("Test Raise", {shock});

    resolve(raise);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Pre-move: Test Shock is STILL in GRAVE, Test Raise is STILL on STACK.
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(shock));
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(shock));
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(raise));
    EXPECT_TRUE(offers(players[2]).isEmpty());

    cancel();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(shock));
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(raise));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_FALSE(game->hasResolveHistory());

    resolve(raise);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    uis[0]->containers.clear();
    answer({"Pay 2 life"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(uis[0]->containers.size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(shock));
    EXPECT_FALSE(shock->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(offers(players[2]).size(), 1);

    // One undo reverts life, trigger, card move back to GRAVE, and Test Raise back to STACK.
    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(shock));
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(raise));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_TRUE(offers(players[2]).isEmpty());
}

// 6. zone_handler batch: WithCounters$ + Season entering together in one batch (Season does not double Hydra).
TEST_F(EnterPremoveResolveTest, ZoneHandlerBatchWithCountersExcludesEnteringDoubler)
{
    startGame();
    Server_Card *season = put(players[0], "Test Season", ZoneNames::GRAVE);
    Server_Card *hydra = put(players[0], "Test Hydra", ZoneNames::GRAVE);
    Server_Card *raise = aim("Test Raise", {season, hydra});

    resolve(raise);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 3);
}

// 7. zone_handler Flicker (Transformed$ True): asks back-face ChooseColor BEFORE exiling/moving; cancel aborts;
// answering commits flicker + choice + counters + untap override in ONE ResolveRecord and single-step undo reverts.
TEST_F(EnterPremoveResolveTest, ZoneHandlerFlickerTransformedPreMoveAndSingleStepUndo)
{
    startGame();
    put(players[0], "Test Creature Untapper");
    Server_Card *dfc = put(players[0], "Test Seed");
    Server_Card *spell = aim("Test Return DFC", {dfc});

    resolve(spell);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Pre-move: dfc has NOT transformed or moved yet; spell is still on STACK.
    EXPECT_TRUE(dfc->getActiveFace().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(dfc));
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));

    cancel();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(dfc->getActiveFace().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
    EXPECT_FALSE(game->hasResolveHistory());

    resolve(spell);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"White"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(dfc->getActiveFace(), QStringLiteral("Test Sprout"));
    EXPECT_EQ(dfc->getChosenColor(), QStringLiteral("White"));
    EXPECT_EQ(counter(dfc, QStringLiteral("P1P1")), 2);
    EXPECT_FALSE(dfc->getTapped());

    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(dfc->getActiveFace().isEmpty());
    EXPECT_TRUE(dfc->getChosenColor().isEmpty());
    EXPECT_EQ(counter(dfc, QStringLiteral("P1P1")), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
}

// 8. Token creation (DB$ Token): asks ETB ChooseColor BEFORE creating the token; cancel aborts cleanly; answering
// commits token + choice + counters + trigger in ONE ResolveRecord and single-step undo reverts all of it.
TEST_F(EnterPremoveResolveTest, TokenCreationPromptsPreMoveAndUndoesInOneStep)
{
    startGame();
    put(players[2], "Test Watcher");
    Server_Card *spell = put(players[0], "Test Make Chooser Token", ZoneNames::STACK);

    resolve(spell);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Pre-move: no token created yet; spell still on STACK; watcher has no triggers yet.
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
    EXPECT_TRUE(offers(players[2]).isEmpty());

    cancel();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
    EXPECT_FALSE(game->hasResolveHistory());

    resolve(spell);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Red"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *token = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(token->getChosenColor(), QStringLiteral("Red"));
    EXPECT_EQ(counter(token, QStringLiteral("P1P1")), 1);
    EXPECT_EQ(offers(players[2]).size(), 1);

    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
    EXPECT_TRUE(offers(players[2]).isEmpty());
}

// 9. Token creation with TokenTapped$ True under EntersUntappedLine enters untapped without asking.
TEST_F(EnterPremoveResolveTest, TokenTappedOverriddenByUntapper)
{
    startGame();
    put(players[0], "Test Creature Untapper");
    Server_Card *spell = put(players[0], "Test Make Tapped Token", ZoneNames::STACK);

    resolve(spell);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *bear = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getDestroyOnZoneChange()) {
            bear = c;
        }
    }
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(bear->getTapped());
}

// 10. Decision #1: Manual Command_MoveCard continues moving to TABLE first with held triggers, and automation off
// keeps everything manual.
TEST_F(EnterPremoveResolveTest, ManualMoveKeepsPostMoveTimingAndAutomationOffRefusesResolve)
{
    startGame();
    put(players[2], "Test Watcher");
    Server_Card *chooser = put(players[0], "Test Color Spirit", ZoneNames::HAND);
    drag(chooser, ZoneNames::TABLE);
    // Manual move placed chooser on TABLE first, holding its triggers while prompt waits.
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(chooser));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(offers(players[2]).isEmpty());
    cancel();
    EXPECT_EQ(offers(players[2]).size(), 1);

    delete game;
    game = nullptr;
    startGame(false, false);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolveRaw(players[0], bear, ges), Response::RespFunctionNotAllowed);
}

// #4337: "As this enters, choose North or South": asked before the spell leaves the stack; the granted static follows
// the mode, everyone sees it, and one undo takes the entry and the choice back.
TEST_F(EnterPremoveResolveTest, NamedModeIsAskedAsTheSpellResolvesAndItsStaticWorks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *siege = put(players[0], "Test Frost Siege", ZoneNames::STACK);

    resolve(siege);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(siege));
    cancel();
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(siege));
    EXPECT_TRUE(siege->getChosenMode().isEmpty());
    EXPECT_FALSE(game->hasResolveHistory());

    resolve(siege);
    answer({"South"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(siege));
    EXPECT_EQ(siege->getChosenMode(), QStringLiteral("South"));
    EXPECT_TRUE(siege->getAnnotation().contains(QStringLiteral("Chosen: South")));
    EXPECT_EQ(ptOf(bear), QStringLiteral("3/2"));
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Trample")));
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Haste")));
    EXPECT_EQ(ptOf(theirs), QStringLiteral("2/2"));
    ASSERT_NO_FATAL_FAILURE(hit(bear));
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the other mode's trigger";
}

TEST_F(EnterPremoveResolveTest, NamedModeGrantsItsTriggerOnly)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *siege = put(players[0], "Test Frost Siege", ZoneNames::STACK);
    resolve(siege);
    answer({"North"});
    EXPECT_EQ(siege->getChosenMode(), QStringLiteral("North"));
    EXPECT_EQ(ptOf(bear), QStringLiteral("2/2"));
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Trample")));
    ASSERT_NO_FATAL_FAILURE(hit(bear));
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), siege);
}

TEST_F(EnterPremoveResolveTest, UndoTakesTheNamedModeBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *siege = put(players[0], "Test Frost Siege", ZoneNames::STACK);
    resolve(siege);
    answer({"South"});
    EXPECT_EQ(ptOf(bear), QStringLiteral("3/2"));
    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(siege));
    EXPECT_TRUE(siege->getChosenMode().isEmpty());
    EXPECT_FALSE(siege->getAnnotation().contains(QStringLiteral("Chosen:")));
    EXPECT_EQ(ptOf(bear), QStringLiteral("2/2"));
}

// #4337: moved to the table by hand it is asked there; undoing the answer keeps the card and clears the mode.
TEST_F(EnterPremoveResolveTest, NamedModeIsAskedAfterAMoveByHand)
{
    startGame();
    Server_Card *siege = put(players[0], "Test Step Siege", ZoneNames::STACK);
    drag(siege, ZoneNames::TABLE);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(siege));
    EXPECT_TRUE(siege->getChosenMode().isEmpty());
    answer({"West"});
    EXPECT_EQ(siege->getChosenMode(), QStringLiteral("West"));
    EXPECT_TRUE(siege->getAnnotation().contains(QStringLiteral("Chosen: West")));
    undo();
    EXPECT_TRUE(siege->getChosenMode().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(siege));
}

TEST_F(EnterPremoveResolveTest, NamedModePhaseTriggerIsOfferedForItsModeOnly)
{
    startGame();
    Server_Card *east = put(players[0], "Test Step Siege", ZoneNames::STACK);
    resolve(east);
    answer({"East"});
    Server_Card *west = put(players[0], "Test Step Siege", ZoneNames::STACK);
    resolve(west);
    answer({"West"});
    toPhase(1);
    toPhase(2);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), east);
}

// #4337: a blinked permanent is a new object, so it forgets its mode and is asked again; undo restores the old one.
TEST_F(EnterPremoveResolveTest, BlinkedPermanentChoosesItsModeAgain)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *siege = put(players[0], "Test Frost Siege", ZoneNames::STACK);
    resolve(siege);
    answer({"South"});
    EXPECT_EQ(ptOf(bear), QStringLiteral("3/2"));

    resolve(aim("Test Blink Enchantment", {siege}));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"North"});
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(siege));
    EXPECT_EQ(siege->getChosenMode(), QStringLiteral("North"));
    EXPECT_FALSE(siege->getAnnotation().contains(QStringLiteral("South")));
    EXPECT_EQ(ptOf(bear), QStringLiteral("2/2"));

    undo();
    EXPECT_EQ(siege->getChosenMode(), QStringLiteral("South"));
    EXPECT_EQ(ptOf(bear), QStringLiteral("3/2"));

    drag(siege, ZoneNames::GRAVE);
    EXPECT_TRUE(siege->getChosenMode().isEmpty());
    EXPECT_EQ(ptOf(bear), QStringLiteral("2/2"));

    resolve(aim("Test Raise", {siege}));
    ASSERT_NE(game->getPendingResolve(), nullptr) << "reanimated: asked again";
    answer({"South"});
    EXPECT_EQ(siege->getChosenMode(), QStringLiteral("South"));
    EXPECT_EQ(ptOf(bear), QStringLiteral("3/2"));
}

TEST_F(EnterPremoveResolveTest, TokenCopyChoosesItsOwnMode)
{
    startGame();
    Server_Card *siege = put(players[0], "Test Frost Siege", ZoneNames::STACK);
    resolve(siege);
    answer({"North"});
    resolve(aim("Test Mirror Enchantment", {siege}));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"South"});
    Server_Card *copy = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getDestroyOnZoneChange()) {
            copy = card;
        }
    }
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->getChosenMode(), QStringLiteral("South"));
    EXPECT_EQ(siege->getChosenMode(), QStringLiteral("North"));
}

// 11. zone_handler WithCounters$ doubles under an existing Season on TABLE and reverts in one undo.
TEST_F(EnterPremoveResolveTest, ZoneHandlerWithCountersDoublesAndUndoes)
{
    startGame();
    put(players[0], "Test Season");
    Server_Card *hydra = put(players[0], "Test Hydra", ZoneNames::GRAVE);
    Server_Card *raise = aim("Test Raise With Counters", {hydra});

    resolve(raise);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(hydra));
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 10);

    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(hydra));
    EXPECT_EQ(counter(hydra, QStringLiteral("P1P1")), 0);
}

// 12. Regression: preMoveCardKey includes playerId so cards with identical cardId across players don't collide.
TEST_F(EnterPremoveResolveTest, CopyPromptKeyDistinguishesPlayersWithSameCardId)
{
    startGame(false, true, "Test Bear", "Test Color Spirit");
    Server_Card *p0Bear = put(players[0], "Test Bear");
    Server_Card *p1Spirit = put(players[1], "Test Color Spirit");
    ASSERT_EQ(p0Bear->getId(), p1Spirit->getId());

    Server_Card *clone = put(players[2], "Test Clone", ZoneNames::STACK);
    resolve(clone, 2);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    EXPECT_NE(game->getPendingResolve()->spec.options[0].key, game->getPendingResolve()->spec.options[1].key);

    // Selecting the second player's card (same cardId as players[0]'s Bear) copies Test Color Spirit, not Bear.
    answer({"Test Color Spirit"});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Blue"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(clone->getCopyOf(), QStringLiteral("Test Color Spirit"));
    EXPECT_EQ(clone->getChosenColor(), QStringLiteral("Blue"));
    EXPECT_EQ(counter(clone, QStringLiteral("P1P1")), 1);
}

// 13. Regression: Token pre-move planning excludes permanents marked leaving by an earlier link in the same resolve.
TEST_F(EnterPremoveResolveTest, TokenCreationExcludesLeavingPermanents)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = aim("Test Destroy And Clone Token", {bear});

    resolve(spell);
    // Destroy marks bear as leaving before the Token link plans, so Clone Token must NOT offer bear as a copy choice.
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(bear));
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *token = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(token->getCopyOf().isEmpty());

    undo();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell));
}

// 14. Regression (Decision #3): Unreadable Devour leaves only Devour manual and still evaluates tap/untap
// (SelfEntersTapped, SelfDoesntUntap, EntersUntappedByLine), while unreadable Copy suppresses tap/untap.
TEST_F(EnterPremoveResolveTest, UnreadableDevourStillEvaluatesTapAndUntapWhileUnreadableCopySuppresses)
{
    startGame();
    Server_Card *devourTap = put(players[0], "Test Two Devour Tap", ZoneNames::STACK);
    resolve(devourTap);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(devourTap));
    EXPECT_TRUE(devourTap->getTapped());
    EXPECT_TRUE(devourTap->getDoesntUntap());
    EXPECT_FALSE(devourTap->getEtbReplacementApplied());
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());

    // EntersUntappedByLine overrides SelfEntersTapped even when Devour is unreadable.
    put(players[0], "Test Creature Untapper");
    Server_Card *devourUntapped = put(players[0], "Test Two Devour Tap", ZoneNames::STACK);
    resolve(devourUntapped);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(devourUntapped));
    EXPECT_FALSE(devourUntapped->getTapped());
    EXPECT_TRUE(devourUntapped->getDoesntUntap());

    // Unreadable Copy suppresses downstream EntersTappedByLine because the final copied profile is unknown.
    put(players[1], "Test Opponent Tapper");
    Server_Card *badCopy = put(players[0], "Test Unreadable Copy", ZoneNames::STACK);
    resolve(badCopy);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(badCopy));
    EXPECT_FALSE(badCopy->getTapped());
    EXPECT_FALSE(badCopy->getEtbReplacementApplied());
}

// 15. Regression: When payable life drops below TapUnlessLife after answering "pay" while a later prompt in the
// batch is open, re-planning rejects the stale "pay" answer instead of desynchronizing PromptCursor; declining
// before the life drop stays synchronized for a later prompt in the batch.
TEST_F(EnterPremoveResolveTest, TapUnlessLifeReplanRejectsStalePayAndKeepsDeclineSynchronized)
{
    startGame();
    Server_Card *p0Shock1 = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *p0Shock2 = put(players[0], "Test Shock", ZoneNames::GRAVE);
    Server_Card *p1Shock = put(players[1], "Test Shock", ZoneNames::GRAVE);
    Server_Card *raiseTwo = aim("Test Raise", {p0Shock1, p0Shock2});

    resolve(raiseTwo);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Pay 2 life"});
    ASSERT_NE(game->getPendingResolve(), nullptr);

    // Drop player 0's life from 40 to 1 while the second prompt in the batch is open.
    {
        GameCommand cmd;
        auto *setLife = cmd.MutableExtension(Command_SetCounter::ext);
        setLife->set_counter_id(0);
        setLife->set_value(1);
        ASSERT_EQ(send(cmd), Response::RespOk);
    }
    ASSERT_EQ(players[0]->getLifeTotal(), 1);

    ASSERT_EQ(answerRaw({"Enter tapped"}), Response::RespContextError);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // Stale "pay" answer was rejected cleanly: nothing moved to TABLE.
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(p0Shock1));
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(p0Shock2));
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(raiseTwo));
    EXPECT_EQ(players[0]->getLifeTotal(), 1);
    EXPECT_FALSE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());

    // Conversely, declining p0Shock1 at 40 life, then dropping player 0 to 1 life before answering p1Shock keeps
    // PromptCursor synchronized so p1Shock's "Pay 2 life" answer still applies to p1Shock cleanly.
    {
        GameCommand cmd;
        auto *setLife = cmd.MutableExtension(Command_SetCounter::ext);
        setLife->set_counter_id(0);
        setLife->set_value(40);
        ASSERT_EQ(send(cmd), Response::RespOk);
    }
    Server_Card *raiseCross = aim("Test Raise", {p0Shock1, p1Shock});
    resolve(raiseCross);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Enter tapped"});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    {
        GameCommand cmd;
        auto *setLife = cmd.MutableExtension(Command_SetCounter::ext);
        setLife->set_counter_id(0);
        setLife->set_value(1);
        ASSERT_EQ(send(cmd), Response::RespOk);
    }
    answer({"Pay 2 life"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(p0Shock1));
    EXPECT_TRUE(p0Shock1->getTapped());
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().contains(p1Shock));
    EXPECT_FALSE(p1Shock->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

// #4488: an enter choice the server can't ask is refused with a notice that says what to choose. The card still
// enters, with its counters and tapped, on every way in.
TEST_F(EnterPremoveResolveTest, UnreadEnterChoiceIsRefusedAsTheSpellResolves)
{
    startGame();
    Server_Card *odd = put(players[0], "Test Odd Number", ZoneNames::STACK);
    resolve(odd);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(odd));
    EXPECT_EQ(choiceRefusals("As Test Odd Number enters, choose a number."), 1);
    EXPECT_EQ(counter(odd, QStringLiteral("P1P1")), 1);
    EXPECT_TRUE(odd->getTapped());
    undo();
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(odd));
}

TEST_F(EnterPremoveResolveTest, UnreadEnterChoiceIsRefusedAfterAMoveByHand)
{
    startGame();
    Server_Card *odd = put(players[0], "Test Odd Number", ZoneNames::STACK);
    drag(odd, ZoneNames::TABLE);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(odd));
    EXPECT_EQ(choiceRefusals("choose a number"), 1);
    EXPECT_EQ(counter(odd, QStringLiteral("P1P1")), 1);
    EXPECT_TRUE(odd->getTapped());
}

TEST_F(EnterPremoveResolveTest, UnreadEnterChoicesOfABatchAreEachRefused)
{
    startGame();
    Server_Card *first = put(players[0], "Test Odd Number", ZoneNames::GRAVE);
    Server_Card *second = put(players[0], "Test Odd Number", ZoneNames::GRAVE);
    Server_Card *spirit = put(players[0], "Test Color Spirit", ZoneNames::GRAVE);
    resolve(aim("Test Raise", {first, spirit, second}));
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the readable choice of the batch is still asked";
    answer({"Blue"});
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (Server_Card *card : {first, second, spirit}) {
        EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(card));
        EXPECT_EQ(counter(card, QStringLiteral("P1P1")), 1);
    }
    EXPECT_EQ(choiceRefusals("choose a number"), 2);
}

TEST_F(EnterPremoveResolveTest, UnreadEnterChoiceOfATokenAndOfACopyIsRefused)
{
    startGame();
    resolve(put(players[0], "Test Make Odd Token", ZoneNames::STACK));
    EXPECT_EQ(choiceRefusals("As Odd Token enters, choose a number."), 1);

    put(players[1], "Test Odd Number");
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::STACK);
    resolve(clone);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Odd Number"});
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(clone));
    EXPECT_EQ(choiceRefusals("choose a number"), 2);
}

TEST_F(EnterPremoveResolveTest, FaceDownCardAndALineThatIsNoChoiceAreNotRefused)
{
    startGame();
    Server_Card *odd = put(players[0], "Test Odd Number", ZoneNames::STACK);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    auto *move = cmd->mutable_cards_to_move()->add_card();
    move->set_card_id(odd->getId());
    move->set_face_down(true);
    ASSERT_EQ(send(command), Response::RespOk);
    drag(put(players[0], "Test Enter Miller", ZoneNames::STACK), ZoneNames::TABLE);
    resolve(put(players[0], "Test Enter Miller", ZoneNames::STACK));
    EXPECT_TRUE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
}

// #4488: "escapes with your choice of ..." is not for a card cast from the hand, and is refused for one that escaped.
TEST_F(EnterPremoveResolveTest, GatedEnterChoiceIsRefusedOnlyWhenItApplies)
{
    startGame();
    Server_Card *cast = put(players[0], "Test Escaper", ZoneNames::HAND);
    drag(cast, ZoneNames::STACK);
    resolve(cast);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(cast));
    EXPECT_TRUE(noticesOf(0, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());

    Server_Card *escaped = put(players[0], "Test Escaper", ZoneNames::GRAVE);
    drag(escaped, ZoneNames::STACK);
    resolve(escaped);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(escaped));
    EXPECT_EQ(choiceRefusals("Test Escaper escapes with your choice of"), 1);
}

// #4488: another line of the card that the server can't read keeps its whole entry manual: the choice is named too.
TEST_F(EnterPremoveResolveTest, ReadableEnterChoiceOfAVetoedCardIsRefusedNotSkipped)
{
    startGame();
    resolve(put(players[0], "Test Vetoed Chooser", ZoneNames::STACK));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(choiceRefusals("As Test Vetoed Chooser enters, choose a color."), 1);
    drag(put(players[0], "Test Vetoed Chooser", ZoneNames::STACK), ZoneNames::TABLE);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(choiceRefusals("choose a color"), 2);
}

// #4488: the refusal is about the choice alone: an Aura put onto the battlefield is still asked what it enchants.
TEST_F(EnterPremoveResolveTest, UnreadEnterChoiceOfAnAuraStillAsksForItsHost)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Choosing Aura", ZoneNames::GRAVE);
    drag(aura, ZoneNames::TABLE);
    EXPECT_EQ(choiceRefusals("As Test Choosing Aura enters, choose a creature."), 1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer({"Test Bear"});
    EXPECT_EQ(aura->getParentCard(), bear);
    EXPECT_EQ(choiceRefusals("choose a creature"), 1);
}

// #4488: a card that has lost its abilities chooses nothing, so nothing is said, whether or not the server could have
// asked it.
TEST_F(EnterPremoveResolveTest, EnterChoiceOfACardWithoutItsAbilitiesIsNotRefused)
{
    startGame();
    put(players[1], "Test Flatten");
    for (const char *name : {"Test Vetoed Chooser", "Test Odd Number"}) {
        Server_Card *cast = put(players[0], name, ZoneNames::STACK);
        resolve(cast);
        EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(cast)) << name;
        Server_Card *moved = put(players[0], name, ZoneNames::STACK);
        drag(moved, ZoneNames::TABLE);
        EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(moved)) << name;
    }
    EXPECT_EQ(choiceRefusals(""), 0);
}

// #4488: a decision without a Choose* link is refused too, on both ways in.
TEST_F(EnterPremoveResolveTest, EnterDecisionWithoutAChooseLinkIsRefused)
{
    startGame();
    put(players[0], "Test Bear");
    resolve(put(players[0], "Test Reattacher", ZoneNames::STACK));
    EXPECT_EQ(choiceRefusals("As Test Reattacher enters, choose a creature you control"), 1);
    drag(put(players[0], "Test Reattacher", ZoneNames::STACK), ZoneNames::TABLE);
    EXPECT_EQ(choiceRefusals("As Test Reattacher enters, choose a creature you control"), 2);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
