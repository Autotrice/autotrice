/** @file effect_static_test.cpp
 *  @brief Tests for Effect statics until end of turn (FX-S1): support check, P/T, keyword grants, combat
 *         restrictions, turn-end expiry, undo, unsupported refusals, and controller concession. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/land_play_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"roam", "Name:Test Roam\nManaCost:G\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ More\nSVar:More:Mode$ "
             "Continuous | Affected$ You | AdjustLandPlays$ 1\n"},
    {"rally", "Name:Test Rally\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Pump\nSVar:Pump:Mode$ "
              "Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"martyr",
     "Name:Test Martyr\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ TrigPump\n"
     "SVar:TrigPump:DB$ Effect | StaticAbilities$ Pump\nSVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | "
     "AddPower$ 1 | AddToughness$ 1\n"},
    {"gust", "Name:Test Gust\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Wings\nSVar:Wings:Mode$ "
             "Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Trample\n"},
    {"smoke", "Name:Test Smoke\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ "
              "NoBlock\nSVar:NoBlock:Mode$ CantBlockBy | ValidAttacker$ Creature.YouCtrl\n"},
    {"bond",
     "Name:Test Bond\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Pump | Duration$ "
     "UntilYourNextTurn\nSVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"charter", "Name:Test Charter\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Pump | Duration$ "
                "Permanent\nSVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"junk", "Name:Test Junk\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Hand | Duration$ "
             "Permanent\nSVar:Hand:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | MayLookAt$ Top\n"},
    // FX-S3: an Effect with a trigger, until end of turn (Vow) and for good (Seal, an emblem).
    {"vow", "Name:Test Vow\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Effect | Triggers$ Upkeep | Duration$ EOT\n"
            "SVar:Upkeep:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ Heal | "
            "TriggerDescription$ At the beginning of your upkeep, you gain 2 life.\nSVar:Heal:DB$ GainLife | Defined$ "
            "You | LifeAmount$ 2\n"},
    {"seal", "Name:Test Seal\nManaCost:3 W\nTypes:Sorcery\nA:SP$ Effect | Name$ Test Seal Emblem | Triggers$ Upkeep | "
             "Duration$ Permanent\n"
             "SVar:Upkeep:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ Heal | "
             "TriggerDescription$ At the beginning of your upkeep, you gain 2 life.\nSVar:Heal:DB$ GainLife | Defined$ "
             "You | LifeAmount$ 2\n"},
    // R4a: SetChosenNumber stamps a number the effect's cost reduction reads.
    {"toll", "Name:Test Toll\nManaCost:W\nTypes:Instant\nA:SP$ Effect | SetChosenNumber$ 2 | StaticAbilities$ Cut | "
             "Duration$ Permanent\nSVar:Cut:Mode$ ReduceCost | ValidCard$ Card | Activator$ You | Type$ Spell | "
             "Amount$ Count$ChosenNumber\n"},
    {"heft", "Name:Test Heft\nManaCost:3 W\nTypes:Instant\n"},
    {"odd", "Name:Test Odd\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Effect | Triggers$ Odd | Duration$ EOT\n"
            "SVar:Odd:Mode$ OddMode | ValidCard$ Creature.YouCtrl | TriggerZones$ Command | Execute$ "
            "Heal\nSVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // FX-REPL: an Effect that redirects graveyard moves to exile until end of turn, and one with two statics.
    {"pall", "Name:Test Pall\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Effect | ReplacementEffects$ Void | Duration$ EOT\n"
             "SVar:Void:Event$ Moved | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Exiled | Description$ "
             "Cards go to exile instead.\n"
             "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"twin", "Name:Test Twin\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Pump,Wings\n"
             "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"
             "SVar:Wings:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Trample\n"},
    // FX-S4: an effect that remembers what it targets, and ends or forgets when that card moves.
    {"boon", "Name:Test Boon\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
             "Targeted | ExileOnMoved$ Battlefield | StaticAbilities$ Big\n"
             "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2\n"},
    {"gift", "Name:Test Gift\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
             "Targeted | ForgetOnMoved$ Battlefield | StaticAbilities$ Big\n"
             "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2\n"},
    {"hush", "Name:Test Hush\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ Stop | Duration$ EOT\n"
             "SVar:Stop:Event$ DamageDone | Prevent$ True | ActiveZones$ Command | ValidTarget$ Creature.YouCtrl | "
             "Description$ Prevent all damage to your creatures.\n"},
    {"muzzle", "Name:Test Muzzle\nManaCost:W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
               "Targeted | ExileOnMoved$ Battlefield | ReplacementEffects$ Mute\n"
               "SVar:Mute:Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsRemembered\n"},
    {"spark", "Name:Test Spark\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    // W13: the targeted player owns the effect, a ThisTargetedCard remember, and a ConditionPresent$ gate.
    {"lend", "Name:Test Lend\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Player | EffectOwner$ Targeted | "
             "StaticAbilities$ Pump\n"
             "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"mark", "Name:Test Mark\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
             "ThisTargetedCard | StaticAbilities$ Big\n"
             "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2\n"},
    {"link", "Name:Test Link\nManaCost:1 G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | NumDef$ 1 | "
             "SubAbility$ DBFx\n"
             "SVar:DBFx:DB$ Effect | RememberObjects$ ParentTarget | StaticAbilities$ Big | ForgetOnMoved$ Battlefield "
             "| Duration$ EndOfTurn\n"
             "SVar:Big:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2\n"},
    {"pack", "Name:Test Pack\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Pump | ConditionPresent$ "
             "Creature.YouCtrl | ConditionCompare$ GE2\n"
             "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"imprint", "Name:Test Imprint\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | ImprintCards$ "
                "ThisTargetedCard | StaticAbilities$ Big\n"
                "SVar:Big:Mode$ Continuous | Affected$ Card.IsImprinted | AddPower$ 2 | AddToughness$ 2\n"},
    // F3-12: a Moved line that judges the moving card against the effect's remembered set.
    {"ward", "Name:Test Ward\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Effect | ReplacementEffects$ Void | Duration$ EOT\n"
             "SVar:Void:Event$ Moved | ValidCard$ Card.IsRemembered | Destination$ Graveyard | ReplaceWith$ Exiled\n"
             "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    // I7a: the owner of the targeted card / the one opponent controls the effect.
    {"loan", "Name:Test Loan\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | EffectOwner$ "
             "TargetedOwner | Duration$ Permanent | StaticAbilities$ Pump\n"
             "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"tithe", "Name:Test Tithe\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | EffectOwner$ Opponent | Duration$ "
              "Permanent | StaticAbilities$ Pump\n"
              "SVar:Pump:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    // EFFECT-GRANTS / EFFECT-GOAD: an Effect that gives the targeted creature abilities, a trigger, or a goad.
    {"lode", "Name:Test Lode\nManaCost:1 G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
             "Targeted | Duration$ Permanent | StaticAbilities$ Gift\n"
             "SVar:Gift:Mode$ Continuous | Affected$ Card.IsRemembered | AddAbility$ Tap | AddTrigger$ Watch\n"
             "SVar:Tap:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n"
             "SVar:Watch:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ "
             "Heal | TriggerDescription$ At the beginning of your upkeep, you gain 1 life.\n"
             "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"taunt", "Name:Test Taunt\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
              "Targeted | Duration$ Permanent | StaticAbilities$ Lure\n"
              "SVar:Lure:Mode$ Continuous | Affected$ Card.IsRemembered | Goad$ True\n"},
    // R4a: a boon (a one-shot trigger whose Effect is removed once it resolves), an effect watching a remembered
    // spell leave the stack, and one watching its source leave the battlefield (nothing remembered).
    {"bounty",
     "Name:Test Bounty\nManaCost:W\nTypes:Instant\nA:SP$ Effect | Boon$ True | Duration$ Permanent | Triggers$ "
     "Upkeep\nSVar:Upkeep:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ "
     "Heal | TriggerDescription$ At the beginning of your upkeep, you gain 2 life.\n"
     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"summoner", "Name:Test Summoner\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\nT:Mode$ SpellCast | ValidCard$ "
                 "Creature | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigEffect | "
                 "TriggerDescription$ Whenever you cast a creature spell, it gets +1/+1.\n"
                 "SVar:TrigEffect:DB$ Effect | RememberObjects$ TriggeredCard | ExileOnMoved$ Stack | StaticAbilities$ "
                 "Watch\nSVar:Watch:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 1 | AddToughness$ 1\n"},
    {"anchor", "Name:Test Anchor\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\nT:Mode$ Phase | Phase$ Upkeep | "
               "ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ DBEffect | TriggerDescription$ At the "
               "beginning of your upkeep, you can't be blocked by more than one creature this turn.\n"
               "SVar:DBEffect:DB$ Effect | StaticAbilities$ Limited | ExileOnMoved$ Battlefield\n"
               "SVar:Limited:Mode$ MinMaxBlocker | ValidCard$ Card.EffectSource | Max$ 1\n"},
    {"picker", "Name:Test Picker\nManaCost:W\nTypes:Sorcery\nA:SP$ ChooseCard | Amount$ 1 | Mandatory$ True | Choices$ "
               "Card | ChoiceZone$ Exile | SubAbility$ DBEffect\n"
               "SVar:DBEffect:DB$ Effect | ExileOnMoved$ Exile | StaticAbilities$ Play\n"
               "SVar:Play:Mode$ Continuous | Affected$ Card.ChosenCard | AffectedZone$ Exile | MayPlay$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // EFFECT-TYPES: an Effect whose static adds a type (and drops the land subtypes) until end of turn.
    {"mire", "Name:Test Mire\nManaCost:1 B\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Bog\nSVar:Bog:Mode$ "
             "Continuous | Affected$ Land.YouCtrl | AddType$ Swamp | RemoveLandTypes$ True\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ Gear\nSVar:Gear:Mode$ "
              "Continuous | Affected$ Land.YouCtrl | AddType$ Artifact\n"},
    // An Effect made by a permanent grants the type that permanent chose.
    {"tidecaller",
     "Name:Test Tidecaller\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\nT:Mode$ SpellCast | ValidCard$ Creature | "
     "ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigEffect | TriggerDescription$ Whenever you "
     "cast a creature spell, lands you control become the chosen type until end of turn.\n"
     "SVar:TrigEffect:DB$ Effect | StaticAbilities$ Tide\nSVar:Tide:Mode$ Continuous | Affected$ Land.YouCtrl | "
     "AddType$ ChosenType | RemoveLandTypes$ True\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land Forest\n"},
};

/// IMPULSE: the real Forge scripts the tests read (FORGE_CARDSFOLDER); the tests skip when the folder is not set.
const char *kForgeCards[][2] = {
    {"a/act_on_impulse.txt", "Act on Impulse"},
    {"r/reckless_impulse.txt", "Reckless Impulse"},
    {"j/jeskas_will.txt", "Jeska's Will"},
    {"e/escape_to_the_wilds.txt", "Escape to the Wilds"},
    {"e/embrace_the_unknown.txt", "Embrace the Unknown"},
    {"e/exploration.txt", "Exploration"},
    {"a/azusa_lost_but_seeking.txt", "Azusa, Lost but Seeking"},
    {"d/dryad_of_the_ilysian_grove.txt", "Dryad of the Ilysian Grove"},
    {"r/rites_of_flourishing.txt", "Rites of Flourishing"},
    {"f/fastbond.txt", "Fastbond"},
};

bool loadForgeScript(rules::CardScriptLibrary &library, const char *relative)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    QFile file(QDir(folder).filePath(QString::fromLatin1(relative)));
    if (folder.isEmpty() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    library.addScript(QString::fromLatin1(relative), QString::fromUtf8(file.readAll()));
    return true;
}

std::string makeDeck()
{
    DeckList deck;
    for (const auto &forge : kForgeCards) {
        deck.addCard(forge[1], "main");
        deck.addCard(forge[1], "main");
    }
    for (const char *name :
         {"Test Rally",  "Test Rally", "Test Rally", "Test Bond",   "Test Bond",   "Test Charter",  "Test Vow",
          "Test Seal",   "Test Odd",   "Test Smoke", "Test Junk",   "Test Gust",   "Test Boon",     "Test Gift",
          "Test Pall",   "Test Twin",  "Test Hush",  "Test Lend",   "Test Mark",   "Test Link",     "Test Imprint",
          "Test Pack",   "Test Pack",  "Test Ward",  "Test Spark",  "Test Spark",  "Test Spark",    "Test Spark",
          "Test Spark",  "Test Spark", "Test Toll",  "Test Heft",   "Test Roam",   "Test Muzzle",   "Test Loan",
          "Test Tithe",  "Test Lode",  "Test Taunt", "Test Bounty", "Test Bounty", "Test Summoner", "Test Anchor",
          "Test Picker", "Test Martyr"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Mire", "Test Relic", "Test Mire", "Test Meadow", "Test Meadow", "Test Tidecaller"}) {
        deck.addCard(name, "main"); // EFFECT-TYPES
    }
    return deck.writeToString_Native().toStdString();
}

class EffectStaticTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    bool forgeLoaded = false;

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    void SetUp() override
    {
        rng = &testRng; // grouped test: the group binary defines the shared RNG_Abstract *rng
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        forgeLoaded = true;
        for (const auto &forge : kForgeCards) {
            forgeLoaded = loadForgeScript(server.library, forge[0]) && forgeLoaded;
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static std::string priced(Server_Player *player, const Server_Card *spell)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(true);
        EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? response->cost() : "<none>";
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// A client's move of @p card from @p from to @p to, its events sent: trigger offers come from those events.
    Response::ResponseCode moveCardCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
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
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

namespace
{
/// F1: the chain check's reasons for a one-link face (`A:` line plus SVars); a targets:none reason means it is refused.
QStringList chainReasons(const QString &link, const QString &svars)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + link + QLatin1Char('\n') + svars;
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no-ability")};
}
} // namespace

TEST_F(EffectStaticTest, SupportCheck)
{
    using rules::EffectStaticSpec;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars = {
        {"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1"},
        {"Hand", "Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | MayLookAt$ Top"},
    };
    EXPECT_TRUE(EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Pump"), svars).supported());
    EXPECT_TRUE(
        EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Pump | Duration$ EOT"), svars)
            .supported());
    EXPECT_TRUE(
        EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Pump | Duration$ Permanent"), svars)
            .supported());
    EXPECT_TRUE(EffectStaticSpec::parse(
                    ScriptAbility::parse("SP$ Effect | StaticAbilities$ Pump | Duration$ UntilYourNextTurn"), svars)
                    .supported());
    EXPECT_FALSE(EffectStaticSpec::parse(
                     ScriptAbility::parse("SP$ Effect | StaticAbilities$ Pump | Duration$ UntilEndOfNextTurn"), svars)
                     .supported());
    EXPECT_FALSE(
        EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Pump | Triggers$ T"), svars)
            .supported());
    // F1: kept from the parent link; the chain check (not the spec) refuses it without an earlier target.
    EXPECT_TRUE(EffectStaticSpec::parse(
                    ScriptAbility::parse("SP$ Effect | StaticAbilities$ Pump | RememberObjects$ Targeted"), svars)
                    .remembersParentTarget);
    // Standalone (no earlier targeted link): the chain check refuses it.
    EXPECT_TRUE(chainReasons("SP$ Effect | StaticAbilities$ Pump | RememberObjects$ Targeted",
                             "SVar:Pump:Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 1")
                    .contains("targets:none"));
    EXPECT_FALSE(
        EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Hand"), svars).supported());
    EXPECT_FALSE(
        EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Missing"), svars).supported());
}

TEST_F(EffectStaticTest, RememberObjectsSupportCheck)
{
    using rules::EffectStaticSpec;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars = {
        {"Big", "Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 2 | AddToughness$ 2"},
        {"Plain", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1"},
        {"Limited", "Mode$ MinMaxBlocker | ValidCard$ Card.EffectSource | Max$ 1"},
    };
    auto parse = [&](const char *text) { return EffectStaticSpec::parse(ScriptAbility::parse(text), svars); };
    const EffectStaticSpec boon = parse("SP$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ExileOnMoved$ "
                                        "Battlefield | StaticAbilities$ Big");
    EXPECT_TRUE(boon.supported()) << boon.reasons.join(",").toStdString();
    EXPECT_EQ(boon.exileOnMoved, QString("Battlefield"));
    EXPECT_TRUE(
        parse("AB$ Effect | RememberObjects$ Self | ExileOnMoved$ Battlefield | StaticAbilities$ Big").supported());
    EXPECT_TRUE(parse("SP$ Effect | RememberObjects$ RememberedCard | ForgetOnMoved$ Exile | StaticAbilities$ Big")
                    .supported());
    // R4a: a remembered spell may be watched on the stack.
    EXPECT_TRUE(parse("AB$ Effect | RememberObjects$ Self | ExileOnMoved$ Stack | StaticAbilities$ Big").supported());
    // automated by #1941: RememberObjects$ reads the shared DefinedSpec, so the LKI trigger forms are remembered.
    EXPECT_FALSE(parse("SP$ Effect | RememberObjects$ TriggeredCardLKICopy | StaticAbilities$ Big")
                     .reasons.contains("param:Effect.RememberObjects.TriggeredCardLKICopy"));
    // Forms the server can't read name themselves.
    EXPECT_TRUE(parse("SP$ Effect | RememberObjects$ DiscardedCards | StaticAbilities$ Big")
                    .reasons.contains("param:Effect.RememberObjects.DiscardedCards"));
    // F1: no ValidTgts keeps the parent link's target; the chain check refuses it when no earlier link targets.
    EXPECT_TRUE(parse("SP$ Effect | RememberObjects$ Targeted | StaticAbilities$ Big").remembersParentTarget);
    EXPECT_TRUE(parse("SP$ Effect | StaticAbilities$ Big").reasons.contains("static:remembered"));
    // R4a: with nothing remembered, the effect can watch the card its lines name as EffectSource.
    EXPECT_TRUE(parse("SP$ Effect | ExileOnMoved$ Battlefield | StaticAbilities$ Limited").supported());
    EXPECT_TRUE(parse("SP$ Effect | ExileOnMoved$ Battlefield | StaticAbilities$ Plain")
                    .reasons.contains("param:Effect.ExileOnMoved.nothing-remembered"));
}

TEST_F(EffectStaticTest, ARememberedCardIsBuffedAndMovingItEndsTheEffect)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), QString("4/4"));
    EXPECT_NE(other->getPT(), QString("4/4"));
    // The remembered card leaves: the effect ends.
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(mine->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, BoonTriggerResolvesOnceAndTheEffectIsRemovedWithUndo)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bounty", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].boon);
    game->setActivePhase(1);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offer, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "a boon is removed once its trigger resolved";
    // Undo puts the spent boon back with the life it gained; it was already offered, so it offers no second time.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].boon);
    EXPECT_TRUE(game->getEffectStatics()[0].fired);
}

// #4660: the effect a dies trigger makes reads its departed source from a snapshot; the record names that snapshot by
// the snapshot's own serial (the source's card is another object now), not by an address a later card could take.
TEST_F(EffectStaticTest, ADepartedSourcesSnapshotIsNamedByItsOwnSerial)
{
    startGame();
    Server_Card *martyr = put(players[0], "Test Martyr", ZoneNames::TABLE);
    ASSERT_NE(martyr, nullptr);
    ASSERT_EQ(moveCardCmd(players[0], martyr, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const EffectStatic &entry = game->getEffectStatics().first();
    ASSERT_NE(entry.spellCopy, nullptr) << "a departed source is held as a snapshot";
    EXPECT_NE(entry.sourceSerial, 0u);
    EXPECT_EQ(entry.sourceSerial, entry.spellCopy->getSerial());
}

TEST_F(EffectStaticTest, ExileOnMovedStackEndsTheEffectWhenTheRememberedSpellLeaves)
{
    startGame();
    put(players[0], "Test Summoner", ZoneNames::TABLE);
    Server_Card *bearSpell = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCardCmd(players[0], bearSpell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    // The remembered spell is still on the stack: the effect stays.
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    // It leaves the stack: the effect ends.
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    CardToMove move;
    move.set_card_id(bearSpell->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, stack, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, ExileOnMovedWithNothingRememberedWatchesTheEffectSource)
{
    startGame();
    Server_Card *anchor = put(players[0], "Test Anchor", ZoneNames::TABLE);
    game->setActivePhase(1);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].exileOnMovedSource);
    // The source is still on the battlefield: the effect stays.
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    // It leaves: the effect ends.
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(anchor->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, ExileOnMovedWithNothingRememberedWatchesTheChosenCard)
{
    startGame();
    Server_Card *chosen = put(players[0], "Test Bear", ZoneNames::EXILE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Picker", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(game->getEffectStatics()[0].remembered.size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].remembered[0].card, chosen);
    // Still in exile: the effect stays.
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    // It leaves: the effect ends.
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    CardToMove move;
    move.set_card_id(chosen->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, exile, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, ForgettingAMovedCardKeepsTheEffectAndUndoTakesItBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Gift", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), QString("4/4"));
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(mine->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    game->recomputeStatics(ges3);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].remembered.isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, ReplacementAndMultiStaticSupportCheck)
{
    using rules::EffectStaticSpec;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars = {
        {"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1"},
        {"Wings", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Trample"},
        {"Hand", "Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | MayLookAt$ Top"},
        {"Cost", "Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Amount$ 1"},
        {"Void", "Event$ Moved | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Exiled"},
        {"Self", "Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Exiled"},
        {"Exiled", "DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard"},
        {"Shield", "Event$ DamageDone | Prevent$ True | ValidTarget$ You"},
    };
    auto parse = [&](const char *text) { return EffectStaticSpec::parse(ScriptAbility::parse(text), svars); };
    const EffectStaticSpec twin = parse("SP$ Effect | StaticAbilities$ Pump,Wings");
    EXPECT_TRUE(twin.supported()) << twin.reasons.join(",").toStdString().c_str();
    EXPECT_EQ(twin.statics, (QStringList{"Pump", "Wings"}));
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Pump,Hand").supported());
    // I2 (#1491): an effect-hosted RaiseCost is priced by the server, so it can stand beside a P/T static.
    EXPECT_TRUE(parse("SP$ Effect | StaticAbilities$ Pump,Cost").supported());
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Pump,Pump").supported());
    const EffectStaticSpec pall = parse("SP$ Effect | ReplacementEffects$ Void | IsCurse$ True");
    EXPECT_TRUE(pall.supported()) << pall.reasons.join(",").toStdString().c_str();
    EXPECT_EQ(pall.replacements, QStringList{"Void"});
    EXPECT_TRUE(parse("SP$ Effect | ReplacementEffects$ Void | Duration$ Permanent").permanent);
    EXPECT_TRUE(parse("SP$ Effect | ReplacementEffects$ Void | StaticAbilities$ Pump").supported());
    // R1: UntilHostLeavesPlay is a source-tied duration for statics, triggers and replacements alike
    EXPECT_TRUE(parse("SP$ Effect | ReplacementEffects$ Void | Duration$ UntilHostLeavesPlay").asLongAsInPlay);
    const EffectStaticSpec self = parse("SP$ Effect | ReplacementEffects$ Self");
    EXPECT_FALSE(self.supported());
    const EffectStaticSpec shield = parse("SP$ Effect | ReplacementEffects$ Shield");
    EXPECT_TRUE(shield.supported()) << shield.reasons.join(",").toStdString().c_str();
    EXPECT_TRUE(parse("SP$ Effect | ReplacementEffects$ Void,Shield").supported());
    const QMap<QString, QString> odd = {
        {"Fog", "Event$ DamageDone | Prevent$ True | IsCombat$ True"},
        {"Mine", "Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsRemembered"},
        {"Turn", "Event$ DamageDone | Prevent$ True | PlayerTurn$ True | ValidTarget$ Creature.YouCtrl"},
        {"Next", "Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Shield | PreventionEffect$ True"},
        {"Color", "Event$ DamageDone | Prevent$ True | ValidSource$ Card.Red"},
        {"OddProp", "Event$ DamageDone | Prevent$ True | ValidSource$ Card.nonPurple"},
    };
    auto parseOdd = [&](const char *text) { return EffectStaticSpec::parse(ScriptAbility::parse(text), odd); };
    EXPECT_TRUE(parseOdd("SP$ Effect | ReplacementEffects$ Fog").supported());
    EXPECT_FALSE(parseOdd("SP$ Effect | ReplacementEffects$ Mine").supported());
    EXPECT_TRUE(parseOdd("SP$ Effect | ReplacementEffects$ Turn").reasons.contains("replacement:prevent:PlayerTurn"));
    EXPECT_FALSE(parseOdd("SP$ Effect | ReplacementEffects$ Next").supported());
    EXPECT_TRUE(parseOdd("SP$ Effect | ReplacementEffects$ Color").supported());
    EXPECT_FALSE(parseOdd("SP$ Effect | ReplacementEffects$ OddProp").supported());
    EXPECT_FALSE(parse("SP$ Effect | ReplacementEffects$ Missing").supported());
}

TEST_F(EffectStaticTest, PreventEffectStopsSpellDamageToMyCreaturesUntilUndone)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Hush", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *bolt = put(players[0], "Test Spark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, mine), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(mine->getDamage(), 0);
    Server_Card *bolt2 = put(players[0], "Test Spark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt2, theirs), Response::RespOk);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], bolt2, ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    EXPECT_EQ(theirs->getDamage(), 1) << "the effect only covers the controller's creatures";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    Server_Card *bolt3 = put(players[0], "Test Spark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt3, mine), Response::RespOk);
    GameEventStorage ges4;
    ASSERT_EQ(resolve(players[0], bolt3, ges4), Response::RespOk) << refusalOf(ges4).toStdString();
    EXPECT_EQ(mine->getDamage(), 1);
}
TEST_F(EffectStaticTest, PreventEffectCoversOnlyTheRememberedCreature)
{
    startGame();
    Server_Card *chosen = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *muzzle = put(players[0], "Test Muzzle", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], muzzle, chosen), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], muzzle, ges), Response::RespOk) << refusalOf(ges).toStdString();
    for (Server_Card *target : {chosen, other}) {
        Server_Card *bolt = put(players[0], "Test Spark", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], bolt, target), Response::RespOk);
        GameEventStorage boltGes;
        ASSERT_EQ(resolve(players[0], bolt, boltGes), Response::RespOk) << refusalOf(boltGes).toStdString();
    }
    EXPECT_EQ(chosen->getDamage(), 0);
    EXPECT_EQ(other->getDamage(), 1);
}

TEST_F(EffectStaticTest, TwoStaticsBothApplyAndUndoRemovesBoth)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Twin", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_EQ(serverrules::effectStaticSources(game, server.library).size(), 2);
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, mine).keywords.contains("Trample"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, mine).keywords.contains("Trample"));
}

TEST_F(EffectStaticTest, EffectReplacementSendsLaterGraveyardMovesToExileUntilUndone)
{
    startGame();
    GameEventStorage ges;
    Server_Card *pall = put(players[0], "Test Pall", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], pall, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(serverrules::effectDescriptions(game, server.library).isEmpty());
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Rally", ZoneNames::STACK), ges2), Response::RespOk)
        << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Rally"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Rally"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Rally"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, TriggersSupportCheck)
{
    using rules::EffectStaticSpec;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars = {
        {"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1"},
        {"Hand", "Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | MayLookAt$ Top"},
        {"Up", "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ Heal"},
        {"Bad", "Mode$ OddMode | ValidCard$ Creature.YouCtrl | TriggerZones$ Command | Execute$ Heal"},
        {"Elsewhere", "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Graveyard | Execute$ Heal"},
        {"NoChain", "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ Missing"},
        {"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"},
    };
    auto parse = [&](const char *text) { return EffectStaticSpec::parse(ScriptAbility::parse(text), svars); };
    const EffectStaticSpec plain = parse("SP$ Effect | Triggers$ Up");
    EXPECT_TRUE(plain.supported()) << plain.reasons.join(",").toStdString().c_str();
    EXPECT_EQ(plain.triggers, QStringList{"Up"});
    EXPECT_FALSE(plain.permanent);
    const EffectStaticSpec emblem = parse("SP$ Effect | Name$ Emblem | Triggers$ Up | Duration$ Permanent");
    EXPECT_TRUE(emblem.supported());
    EXPECT_TRUE(emblem.permanent);
    EXPECT_TRUE(parse("SP$ Effect | StaticAbilities$ Pump | Triggers$ Up").supported());
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Hand | Triggers$ Up").supported());
    EXPECT_TRUE(parse("SP$ Effect | StaticAbilities$ Pump | Duration$ Permanent")
                    .supported()); // a permanent static is run now (DURATIONS)
    EXPECT_FALSE(parse("SP$ Effect | Triggers$ Bad").supported());
    EXPECT_FALSE(parse("SP$ Effect | Triggers$ Elsewhere").supported());
    EXPECT_FALSE(parse("SP$ Effect | Triggers$ NoChain").supported());
    EXPECT_TRUE(parse("SP$ Effect | Triggers$ Up | RememberObjects$ Targeted").remembersParentTarget);
    // Standalone (no earlier targeted link): the chain check refuses it.
    EXPECT_FALSE(chainReasons("SP$ Effect | Triggers$ Up | RememberObjects$ Targeted",
                              "SVar:Up:Mode$ Phase | Phase$ Upkeep | Execute$ Go\nSVar:Go:DB$ Draw")
                     .isEmpty());
    EXPECT_FALSE(parse("SP$ Effect | Triggers$ Up,Bad").supported());
}

TEST_F(EffectStaticTest, EffectTriggerIsOfferedWhileItLastsAndStopsWhenTheTurnEnds)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Vow", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_FALSE(serverrules::effectDescriptions(game, server.library).isEmpty());

    game->setActivePhase(1);
    QList<Server_Card *> offers;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offers.append(card);
        }
    }
    ASSERT_EQ(offers.size(), 1);
    EXPECT_EQ(offers[0]->getName(), "Test Vow");
    EXPECT_TRUE(rules::isEffectTriggerOffer(offers[0]->getOfferedTrigger()));
    EXPECT_EQ(offers[0]->getOfferedTriggerSource(), nullptr);
    EXPECT_TRUE(players[1]->getZones().value(ZoneNames::STACK)->getCards().isEmpty());

    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offers[0], ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);

    // The turn ends: the effect is gone and the next upkeep of the same player offers nothing.
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    game->setActivePlayer(0);
    game->setActivePhase(1);
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger()) << "an ended effect offered a trigger";
    }
}

TEST_F(EffectStaticTest, AnOfferLeftOnTheStackAfterTheEffectEndedIsRefused)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Vow", ZoneNames::STACK), ges), Response::RespOk);
    game->setActivePhase(1);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    game->setActivePlayer(1);
    const int before = life(players[0]);
    GameEventStorage ges2;
    EXPECT_NE(resolve(players[0], offer, ges2), Response::RespOk);
    EXPECT_NE(refusalOf(ges2).indexOf("ended"), -1) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(EffectStaticTest, EmblemKeepsOfferingAndUndoTakesItBack)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Seal", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].isPermanent());
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "an emblem outlasts the turn";
    game->setActivePhase(1);
    int offers = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offers += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offers, 1);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, ChosenNumberFeedsTheEffectsCostReductionAndUndoTakesItBack)
{
    startGame();
    Server_Card *heft = put(players[0], "Test Heft", ZoneNames::STACK);
    EXPECT_EQ(priced(players[0], heft), "3 W");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Toll", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].chosenNumber, std::optional<int>(2));
    EXPECT_EQ(priced(players[0], heft), "1 W");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(priced(players[0], heft), "3 W");
}

TEST_F(EffectStaticTest, UnsupportedTriggerModeIsRefused)
{
    startGame();
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], put(players[0], "Test Odd", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, AnAdditionalLandPlayLastsUntilTheTurnEnds)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Roam", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 2);
    EXPECT_EQ(serverrules::maxLandPlays(game, players[1]->getPlayerId()), 1);
    game->setActivePlayer(1);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);
}

TEST_F(EffectStaticTest, PumpsMyCreaturesUntilTheTurnEndsAndUndoTakesItBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Rally", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    // The command path recomputes after every command; do it here as the participant would.
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), QString("3/3"));
    EXPECT_NE(theirs->getPT(), QString("3/3"));
    // A new creature that arrives later is covered too (the static is read live).
    Server_Card *late = put(players[0], "Test Bear", ZoneNames::TABLE);
    game->recomputeStatics(ges2);
    EXPECT_EQ(late->getPT(), QString("3/3"));
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(mine->getPT(), QString("2/2"));

    Server_Card *spell2 = put(players[0], "Test Rally", ZoneNames::STACK);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], spell2, ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    game->recomputeStatics(ges3);
    EXPECT_EQ(mine->getPT(), QString("3/3"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(mine->getPT(), QString("2/2"));
}

TEST_F(EffectStaticTest, UntilYourNextTurnSurvivesTheTurnEndsAndLapsesAtYourNextTurnAndUndoTakesItBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bond", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(mine->getPT(), QString("3/3"));
    game->setActivePlayer(1); // the opponent's turn: the pump is still there
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->recomputeStatics(ges);
    EXPECT_EQ(mine->getPT(), QString("3/3"));
    game->setActivePlayer(0); // their next turn begins: it lapses
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(mine->getPT(), QString("2/2"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // undo of a lapsed effect leaves nothing behind
    EXPECT_TRUE(game->getEffectStatics().isEmpty());

    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bond", ZoneNames::STACK), ges2), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, PermanentStaticNeverLapses)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Charter", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    for (int turn : {1, 0, 1, 0}) {
        game->setActivePlayer(turn);
    }
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->recomputeStatics(ges);
    EXPECT_EQ(mine->getPT(), QString("3/3"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, GrantsKeywordsAndRestrictsCombat)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Gust", ZoneNames::STACK), ges), Response::RespOk);
    const rules::CardScriptLibrary &library = server.library;
    EXPECT_TRUE(grantedKeywordsOf(game, library, mine).keywords.contains("Trample"));
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Smoke", ZoneNames::STACK), ges), Response::RespOk);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = mine->getId();
    attack.blockers.append({1, blocker->getId()});
    EXPECT_FALSE(combatRestrictionIssues(game, library, {attack}, true).isEmpty());
    game->setActivePlayer(1);
    EXPECT_FALSE(grantedKeywordsOf(game, library, mine).keywords.contains("Trample"));
    EXPECT_TRUE(combatRestrictionIssues(game, library, {attack}, true).isEmpty());
}

TEST_F(EffectStaticTest, UnsupportedStaticIsRefusedAndPlayStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Junk", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, EndsWhenItsControllerLeaves)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Rally", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    players[0]->setConceded(true);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, MayPlaySupportCheckReadsRealForgeCards)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    using rules::EffectStaticSpec;
    using rules::ScriptAbility;
    auto parse = [&](const char *card, const char *link) {
        const auto script = server.library.find(QString::fromUtf8(card)).script;
        EXPECT_NE(script, nullptr) << card;
        const rules::CardFace *face = &script->faces[0];
        return EffectStaticSpec::parse(ScriptAbility::parse(face->svars.value(QString::fromLatin1(link))), face->svars);
    };
    const EffectStaticSpec act = parse("Act on Impulse", "DBEffect");
    EXPECT_TRUE(act.supported()) << act.reasons.join(",").toStdString();
    EXPECT_EQ(act.mayPlay, QStringList{"Play"});
    EXPECT_FALSE(act.untilEndOfNextTurn);
    const EffectStaticSpec reckless = parse("Reckless Impulse", "DBEffect");
    EXPECT_TRUE(reckless.supported()) << reckless.reasons.join(",").toStdString();
    EXPECT_TRUE(reckless.untilEndOfNextTurn);
    const EffectStaticSpec jeska = parse("Jeska's Will", "DBEffect");
    EXPECT_TRUE(jeska.supported()) << jeska.reasons.join(",").toStdString();
    // Escape to the Wilds: the permission runs, and so does its sister effect (an extra land play).
    EXPECT_TRUE(parse("Escape to the Wilds", "DBEffect").supported());
    EXPECT_TRUE(parse("Escape to the Wilds", "DBEffect2").supported());
    // An unremembered selector stays manual with its own reason; price words no longer do.
    const QMap<QString, QString> svars = {
        {"Free", "Mode$ Continuous | MayPlay$ True | MayPlayWithoutManaCost$ True | Affected$ Card.IsRemembered | "
                 "AffectedZone$ Exile"},
        {"Alt", "Mode$ Continuous | MayPlay$ True | MayPlayAltManaCost$ 1 | Affected$ Card.IsRemembered | "
                "AffectedZone$ Exile"},
        {"All", "Mode$ Continuous | MayPlay$ True | Affected$ Card.YouOwn | AffectedZone$ Graveyard"},
        {"Gated", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | IsPresent$ "
                  "Creature.YouCtrl"},
        {"GatedByCard", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
                        "IsPresent$ Card.IsRemembered"},
    };
    auto link = [&](const char *name) {
        return EffectStaticSpec::parse(
            ScriptAbility::parse(
                QStringLiteral("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ %1").arg(name)),
            svars);
    };
    // Price words are read, not applied: the permission is stored and the player pays by hand.
    EXPECT_TRUE(link("Free").supported()) << link("Free").reasons.join(",").toStdString();
    EXPECT_TRUE(link("Alt").supported()) << link("Alt").reasons.join(",").toStdString();
    // MAYPLAY-LIVE: a selector over the whole zone is no stored grant; it stays a static the server lists live.
    EXPECT_TRUE(link("All").supported()) << link("All").reasons.join(",").toStdString();
    EXPECT_TRUE(link("All").mayPlay.isEmpty());
    EXPECT_EQ(link("All").statics, QStringList{"All"});
    // FLASHBACK-GRANT: a gate that reads only the table is judged each time the permissions are listed; one that reads
    // the remembered card can't be, so it stays manual.
    EXPECT_TRUE(link("Gated").supported()) << link("Gated").reasons.join(",").toStdString();
    EXPECT_TRUE(link("GatedByCard").reasons.contains("static:MayPlay:effect-condition"));
}

TEST_F(EffectStaticTest, ImpulseThisTurnGrantsAdvisoryPermissionsThatEndWithTheTurnAndUndoTakesBack)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    startGame();
    const int me = players[0]->getPlayerId();
    Server_Card *spell = put(players[0], "Act on Impulse", ZoneNames::STACK);
    const int libraryBefore = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), libraryBefore - 3);
    const auto granted = permissions(me);
    ASSERT_EQ(granted.size(), 3);
    for (const auto &p : granted) {
        EXPECT_EQ(p.zone, QString(ZoneNames::EXILE));
        EXPECT_EQ(p.duration, serverrules::PlayDuration::ThisTurn);
    }
    EXPECT_TRUE(permissions(players[1]->getPlayerId()).isEmpty());
    EXPECT_TRUE(game->getEffectStatics().isEmpty()); // permission-only: no entry the computes read

    // Advisory: a card leaving the zone loses its permission, nothing blocks the move itself.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(permissions(me).isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());

    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], put(players[0], "Act on Impulse", ZoneNames::STACK), ges2), Response::RespOk);
    EXPECT_EQ(permissions(me).size(), 3);
    game->setActivePlayer(1); // the turn ends
    EXPECT_TRUE(permissions(me).isEmpty());
}

TEST_F(EffectStaticTest, ImpulseUntilEndOfYourNextTurnLastsThroughThatTurn)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Embrace the Unknown", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(permissions(me).size(), 2);
    EXPECT_EQ(permissions(me)[0].duration, serverrules::PlayDuration::UntilEndOfYourNextTurn);
    game->setActivePlayer(1); // this turn ends: still there
    EXPECT_EQ(permissions(me).size(), 2);
    game->setActivePlayer(0); // your next turn begins: still there
    EXPECT_EQ(permissions(me).size(), 2);
    // A card that leaves exile takes only its own permission.
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    CardToMove move;
    move.set_card_id(permissions(me)[0].cardId);
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, exile, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(permissions(me).size(), 1);
    game->setActivePlayer(1); // your next turn ends
    EXPECT_TRUE(permissions(me).isEmpty());
}

} // namespace

TEST(LandPlayStaticParser, ReadsPlayerWordsAmountsAndKeepsOtherLinesManual)
{
    using rules::LandPlayStatic;
    using rules::ScriptAbility;
    auto parse = [](const char *text) {
        return LandPlayStatic::parse(ScriptAbility::parse(QString::fromLatin1(text)));
    };
    const LandPlayStatic you = parse("Mode$ Continuous | Affected$ You | AdjustLandPlays$ 2 | Description$ Two more.");
    EXPECT_TRUE(you.isSupported());
    EXPECT_EQ(you.extra, 2);
    EXPECT_TRUE(you.affects(true));
    EXPECT_FALSE(you.affects(false));
    EXPECT_EQ(parse("Mode$ Continuous | Affected$ Player | AdjustLandPlays$ 1").target.base,
              rules::ValidSelector::PlayerTerm::Base::Player);
    EXPECT_TRUE(parse("Mode$ Continuous | Affected$ Player | AdjustLandPlays$ 1").affects(false));
    EXPECT_TRUE(parse("Mode$ Continuous | Affected$ Opponent | AdjustLandPlays$ 1").affects(false));
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Opponent | AdjustLandPlays$ 1").affects(true));
    // `Opponent.withMoreLandsThanYou` is read, but without a land count it never restricts (Unknown is not Yes).
    const LandPlayStatic moreLands = parse("Mode$ CantPlayLand | Player$ Opponent.withMoreLandsThanYou");
    EXPECT_TRUE(moreLands.isSupported());
    EXPECT_FALSE(moreLands.affects(false));
    EXPECT_FALSE(moreLands.affects(false, false));
    EXPECT_TRUE(moreLands.affects(false, true));
    EXPECT_FALSE(moreLands.affects(true, true));
    EXPECT_TRUE(parse("Mode$ Continuous | Affected$ You | AdjustLandPlays$ Unlimited").unlimited);
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ You | AdjustLandPlays$ Z").isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Player.NotedForGreenAnchor | AdjustLandPlays$ 1").isSupported());
    // automated by #2103: an IsPresent$ gate is read (the line applies while it holds).
    const LandPlayStatic gated =
        parse("Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1 | IsPresent$ Elf.YouCtrl+Other");
    EXPECT_TRUE(gated.isSupported());
    EXPECT_TRUE(gated.condition.conditional);
    // automated by #2168: a command-zone line (a conspiracy) is read from the command zone.
    const LandPlayStatic command = parse("Mode$ Continuous | Affected$ You | EffectZone$ Command | AdjustLandPlays$ 1");
    EXPECT_TRUE(command.isSupported());
    EXPECT_TRUE(command.commandZone);
    // Other zones and unknown keys stay manual.
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ You | EffectZone$ Graveyard | AdjustLandPlays$ 1").isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1 | AffectedZone$ Hand").isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Forest").present);
}

TEST_F(EffectStaticTest, LandPlayStaticsRaiseTheReportedLimitFromRealForgeCards)
{
    if (!forgeLoaded) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    // The reason codes are gone for the named cards.
    for (const char *name : {"Exploration", "Azusa, Lost but Seeking", "Fastbond", "Rites of Flourishing"}) {
        const auto script = server.library.find(QString::fromUtf8(name)).script;
        ASSERT_NE(script, nullptr) << name;
        const rules::FaceSupport support = rules::checkSupport(script->faces[0]);
        EXPECT_FALSE(support.vetoedByStatic) << name << ": " << support.vetoReasons.join(",").toStdString();
    }
    startGame();
    const int me = players[0]->getPlayerId();
    const int them = players[1]->getPlayerId();
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);

    Server_Card *exploration = put(players[0], "Exploration", ZoneNames::TABLE);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 2);
    EXPECT_EQ(serverrules::maxLandPlays(game, them), 1); // "You" is the controller only
    put(players[0], "Azusa, Lost but Seeking", ZoneNames::TABLE);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 4);
    put(players[0], "Dryad of the Ilysian Grove", ZoneNames::TABLE);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 5);

    ServerInfo_PlayerProperties props;
    players[0]->getProperties(props, false);
    EXPECT_EQ(props.play_state().max_land_plays(), 5);

    put(players[1], "Rites of Flourishing", ZoneNames::TABLE); // "Player": both
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 6);
    EXPECT_EQ(serverrules::maxLandPlays(game, them), 2);

    // The source leaving takes its plays with it (nothing is stored, so undo and removal agree).
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(exploration->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 5);

    put(players[0], "Fastbond", ZoneNames::TABLE);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), serverrules::kUnlimitedLandPlays);
    players[0]->getProperties(props, false);
    EXPECT_EQ(props.play_state().max_land_plays(), -1);
    EXPECT_EQ(serverrules::maxLandPlays(game, them), 2);
}

TEST_F(EffectStaticTest, TheTargetedPlayerOwnsTheEffectAndUndoTakesItBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Lend", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].controllerId, players[1]->getPlayerId());
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(theirs->getPT(), QString("3/3"));
    EXPECT_NE(mine->getPT(), QString("3/3"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, ThisTargetedCardIsRememberedLikeTargeted)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), QString("4/4"));
}

TEST_F(EffectStaticTest, AConditionPresentGateDecidesWhetherTheEffectIsMade)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *early = put(players[0], "Test Pack", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], early, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *late = put(players[0], "Test Pack", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], late, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(EffectStaticTest, EffectOwnerSupportCheck)
{
    const QMap<QString, QString> svars = {
        {"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1"}};
    auto parse = [&](const char *text) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(text), svars);
    };
    const char *owned = "SP$ Effect | ValidTgts$ Opponent | EffectOwner$ Targeted | StaticAbilities$ Pump";
    EXPECT_TRUE(parse(owned).supported());
    EXPECT_TRUE(parse(owned).ownedByTarget);
    EXPECT_TRUE(parse("SP$ Effect | ValidTgts$ Creature | EffectOwner$ Targeted | StaticAbilities$ Pump")
                    .reasons.contains("param:Effect.EffectOwner"));
    // With no target of its own the link names the player an earlier link targeted (Moonhold's second Effect).
    const char *earlier = "DB$ Effect | EffectOwner$ Targeted | StaticAbilities$ Pump";
    EXPECT_TRUE(parse(earlier).supported());
    EXPECT_FALSE(parse(earlier).ownedByTarget);
    // Duration$ is judged by the Effect family, not the owner word.
    EXPECT_TRUE(parse("SP$ Effect | ValidTgts$ Player | EffectOwner$ Targeted | Duration$ UntilEndOfCombat | "
                      "StaticAbilities$ Pump")
                    .supported());
}

TEST_F(EffectStaticTest, ParentTargetIsRememberedLikeTargetedOnALinkWithoutItsOwnTarget)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Link", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), QString("5/5")); // the Pump's +1/+1 and the effect's +2/+2
    EXPECT_EQ(other->getPT(), QString("2/2"));
}

TEST(EffectStaticRememberForms, ParentTargetAndTriggeredAttackerLKICopyParse)
{
    const QMap<QString, QString> svars = {{"Big", "Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 1"}};
    auto parse = [&](const char *text) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(text), svars);
    };
    const auto parent = parse("DB$ Effect | RememberObjects$ ParentTarget | StaticAbilities$ Big");
    EXPECT_TRUE(parent.supported()) << parent.reasons.join(",").toStdString();
    EXPECT_TRUE(parent.remembersParentTarget);
    // With a target of its own the link's target is not the parent's; automated by #1941: the shared Defined reader
    // names the parent link's target (ctx.parentTargets), so it is no longer refused.
    const auto ownTarget =
        parse("DB$ Effect | ValidTgts$ Creature | RememberObjects$ ParentTarget | StaticAbilities$ Big");
    EXPECT_FALSE(ownTarget.reasons.contains("param:Effect.RememberObjects.ParentTarget"));
    EXPECT_FALSE(ownTarget.remembersParentTarget);
    const auto attacker = parse("DB$ Effect | RememberObjects$ TriggeredAttackerLKICopy | StaticAbilities$ Big");
    EXPECT_TRUE(attacker.supported()) << attacker.reasons.join(",").toStdString();
    EXPECT_TRUE(attacker.remembersTriggeredAttacker);
    // automated by #1941: without a target of its own, `Targeted & Self` is a combined Defined value (the chain's
    // targets and the source), read by the shared Defined reader.
    EXPECT_FALSE(parse("DB$ Effect | RememberObjects$ Targeted & Self | StaticAbilities$ Big")
                     .reasons.contains("param:Effect.RememberObjects.Targeted & Self"));
    const auto both =
        parse("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted & Self | StaticAbilities$ Big");
    EXPECT_TRUE(both.supported()) << both.reasons.join(",").toStdString();
    EXPECT_TRUE(both.remembersSelfToo);
}

TEST(EffectStaticParamForms, EffectOwnerTargetedOwnerAndOpponent)
{
    const QMap<QString, QString> svars = {{"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"}};
    auto parse = [&](const char *text) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(text), svars);
    };
    const auto owner = parse(
        "SP$ Effect | ValidTgts$ Creature | EffectOwner$ TargetedOwner | Duration$ Permanent | StaticAbilities$ Pump");
    EXPECT_TRUE(owner.supported()) << owner.reasons.join(",").toStdString();
    EXPECT_EQ(owner.ownerWord, QString("TargetedOwner"));
    const auto opp = parse("DB$ Effect | EffectOwner$ Opponent | Duration$ Permanent | StaticAbilities$ Pump");
    EXPECT_TRUE(opp.supported()) << opp.reasons.join(",").toStdString();
    EXPECT_EQ(opp.ownerWord, QString("Opponent"));
    // CE7: with no target of its own the word reads the parent link's target (the server refuses when it has none).
    EXPECT_TRUE(parse("DB$ Effect | EffectOwner$ TargetedOwner | StaticAbilities$ Pump").supported());
    for (const char *text : {"SP$ Effect | ValidTgts$ Player | EffectOwner$ TargetedOwner | StaticAbilities$ Pump",
                             "SP$ Effect | ValidTgts$ Creature | EffectOwner$ Opponent | StaticAbilities$ Pump"}) {
        EXPECT_TRUE(parse(text).reasons.contains("param:Effect.EffectOwner")) << text;
    }
    // Duration$ is judged by the Effect family, not the owner word.
    EXPECT_TRUE(parse("SP$ Effect | ValidTgts$ Creature | EffectOwner$ TargetedOwner | Duration$ UntilEndOfCombat | "
                      "StaticAbilities$ Pump")
                    .supported());
    EXPECT_TRUE(
        parse("SP$ Effect | EffectOwner$ Opponent | Duration$ UntilEndOfCombat | StaticAbilities$ Pump").supported());
}

TEST_F(EffectStaticTest, TheOwnerOfTheTargetedCardControlsTheEffectAndUndoTakesItBack)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Loan", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].controllerId, players[1]->getPlayerId());
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(theirs->getPT(), QString("3/3"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, TheOneOpponentControlsTheEffect)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tithe", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].controllerId, players[1]->getPlayerId());
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(theirs->getPT(), QString("3/3"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectStaticTest, ImprintedTargetIsReadAsIsImprinted)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Imprint", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    game->recomputeStatics(ges2);
    EXPECT_EQ(mine->getPT(), QString("4/4"));
    EXPECT_EQ(other->getPT(), QString("2/2"));
}

TEST(EffectStaticImprintForms, ParseSupportsTheBoundedFormsAndRefusesTheRest)
{
    const QMap<QString, QString> svars = {
        {"Big", "Mode$ Continuous | Affected$ Card.IsImprinted | AddPower$ 1"},
        {"Rem", "Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 1"},
        {"Trig", "Mode$ Attacks | ValidCard$ Card.IsImprinted | Execute$ Go | TriggerZones$ Battlefield"},
        {"Go", "DB$ Draw | Defined$ You"},
        {"Pre", "Event$ DamageDone | Prevent$ True | ValidSource$ Card.IsImprinted | ActiveZones$ Command"}};
    auto parse = [&](const char *text) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(text), svars);
    };
    const auto self = parse("SP$ Effect | ImprintCards$ Self | StaticAbilities$ Big");
    EXPECT_TRUE(self.supported()) << self.reasons.join(",").toStdString();
    EXPECT_EQ(self.imprintObjects, QString("Self"));
    const auto parent = parse("DB$ Effect | ImprintCards$ ParentTarget | StaticAbilities$ Big");
    EXPECT_TRUE(parent.supported()) << parent.reasons.join(",").toStdString();
    EXPECT_EQ(parent.imprintObjects, QString("Targeted"));
    EXPECT_TRUE(parent.remembersParentTarget);
    EXPECT_TRUE(
        parse("SP$ Effect | ValidTgts$ Creature | ImprintCards$ ThisTargetedCard | StaticAbilities$ Big").supported());
    EXPECT_TRUE(parse("DB$ Effect | ImprintCards$ Imprinted | StaticAbilities$ Big").supported());
    EXPECT_TRUE(parse("SP$ Effect | ImprintCards$ Self | Triggers$ Trig").supported());
    // The card the source is attached to is read from the effect's own context.
    const auto enchanted = parse("DB$ Effect | ImprintCards$ Enchanted | StaticAbilities$ Big");
    EXPECT_TRUE(enchanted.supported()) << enchanted.reasons.join(",").toStdString();
    EXPECT_EQ(enchanted.imprintObjects, QString("Enchanted"));
    // Other forms, a second memory on the same link, and readers of an imprint the link never made stay manual.
    EXPECT_TRUE(parse("DB$ Effect | ImprintCards$ NoSuchForm | StaticAbilities$ Big")
                    .reasons.contains("param:Effect.ImprintCards.NoSuchForm"));
    // CE5: Self/Targeted imprints beside a remembered set are supported now; an imprint read from an earlier link
    // beside a remembered set still is not.
    EXPECT_TRUE(parse("DB$ Effect | ImprintCards$ Self | RememberObjects$ Self | StaticAbilities$ Big").supported());
    EXPECT_TRUE(
        parse("DB$ Effect | ImprintCards$ Imprinted | RememberObjects$ Self | StaticAbilities$ Big").supported());
    EXPECT_TRUE(parse("DB$ Effect | StaticAbilities$ Big").reasons.contains("static:imprinted"));
    EXPECT_TRUE(parse("DB$ Effect | ImprintCards$ Self | StaticAbilities$ Rem").reasons.contains("static:remembered"));
    // CE5: a `Prevent$ True` line reading `IsImprinted` runs now, but only on a link that keeps an imprinted set.
    EXPECT_TRUE(parse("SP$ Effect | ImprintCards$ Self | ReplacementEffects$ Pre").supported());
    EXPECT_TRUE(parse("SP$ Effect | ReplacementEffects$ Pre").reasons.contains("replacement:imprinted"));
    EXPECT_FALSE(parse("DB$ Effect | Triggers$ Trig").supported());
}

TEST_F(EffectStaticTest, ReplacementSourceCarriesTheRememberedCardsPlayersAndMovedCardNeed)
{
    startGame();
    Server_Card *host = put(players[0], "Test Ward", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EffectStatic entry;
    entry.controllerId = players[0]->getPlayerId();
    entry.sourcePlayerId = players[0]->getPlayerId();
    entry.sourceCardId = host->getId();
    entry.sourceCard = host;
    entry.replacements = {"Void"};
    entry.remembers = true;
    entry.remembered.append({bear, bear->getId(), ZoneNames::TABLE, bear->getZoneChanges()});
    entry.rememberedPlayers = {players[1]->getPlayerId()};
    game->addEffectStatic(entry);

    const auto sources = serverrules::effectReplacementSources(game, server.library);
    ASSERT_EQ(sources.size(), 1);
    ASSERT_EQ(sources[0].needsRememberedCard.size(), 1);
    EXPECT_TRUE(sources[0].needsRememberedCard[0]);
    EXPECT_FALSE(sources[0].needsRemembered[0].first);
    EXPECT_EQ(sources[0].remembered, QList<const Server_Card *>{bear});
    EXPECT_EQ(sources[0].rememberedPlayers, QList<int>{players[1]->getPlayerId()});
}

TEST_F(EffectStaticTest, AnUnconditionalMovedLineNeedsNoRememberedCard)
{
    startGame();
    Server_Card *host = put(players[0], "Test Pall", ZoneNames::GRAVE);
    EffectStatic entry;
    entry.controllerId = players[0]->getPlayerId();
    entry.sourcePlayerId = players[0]->getPlayerId();
    entry.sourceCardId = host->getId();
    entry.sourceCard = host;
    entry.replacements = {"Void"};
    game->addEffectStatic(entry);
    const auto sources = serverrules::effectReplacementSources(game, server.library);
    ASSERT_EQ(sources.size(), 1);
    EXPECT_FALSE(sources[0].needsRememberedCard[0]);
    EXPECT_TRUE(sources[0].rememberedPlayers.isEmpty());
}

TEST_F(EffectStaticTest, AConcededRememberedPlayerIsDroppedFromTheReplacementSource)
{
    startGame();
    Server_Card *host = put(players[0], "Test Ward", ZoneNames::GRAVE);
    EffectStatic entry;
    entry.controllerId = players[0]->getPlayerId();
    entry.sourcePlayerId = players[0]->getPlayerId();
    entry.sourceCardId = host->getId();
    entry.sourceCard = host;
    entry.replacements = {"Void"};
    entry.remembersPlayer = true;
    entry.rememberedPlayers = {players[1]->getPlayerId()};
    game->addEffectStatic(entry);
    players[1]->setConceded(true);
    const auto sources = serverrules::effectReplacementSources(game, server.library);
    ASSERT_EQ(sources.size(), 1);
    EXPECT_TRUE(sources[0].rememberedPlayers.isEmpty());
}

TEST_F(EffectStaticTest, PermanentMemoryIsUnknownUntilWrittenAndThenReturnsItsCards)
{
    startGame();
    Server_Card *holder = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    // Nothing automated wrote it: unknown, which is not the empty set.
    EXPECT_FALSE(serverrules::permanentMemoryOf(holder).known);
    EXPECT_FALSE(serverrules::permanentMemoryOf(nullptr).known);

    holder->setRemembered({}, {}, true); // known and empty
    serverrules::PermanentMemory empty = serverrules::permanentMemoryOf(holder);
    EXPECT_TRUE(empty.known);
    EXPECT_TRUE(empty.cards.isEmpty());

    holder->setRemembered({other}, {players[1]->getPlayerId()}, true);
    serverrules::PermanentMemory memory = serverrules::permanentMemoryOf(holder);
    EXPECT_TRUE(memory.known);
    EXPECT_EQ(memory.cards, QList<const Server_Card *>{other});
    EXPECT_EQ(memory.players, QList<int>{players[1]->getPlayerId()});

    holder->markRememberedMissed(); // a write was missed: unknown again
    EXPECT_FALSE(serverrules::permanentMemoryOf(holder).known);
}

TEST(EffectStaticParamForms, TargetedPlayerWordsAreTheTargetedForm)
{
    const QMap<QString, QString> svars = {
        {"Hold", "Mode$ CantAttack | ValidCard$ Creature | Target$ Player.IsRemembered"},
        {"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"}};
    auto parse = [&](const char *text) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(text), svars);
    };
    for (const char *word : {"TargetedPlayer", "ThisTargetedPlayer"}) {
        const rules::EffectStaticSpec spec =
            parse(QStringLiteral("SP$ Effect | ValidTgts$ Player | RememberObjects$ %1 | StaticAbilities$ Pump")
                      .arg(word)
                      .toUtf8()
                      .constData());
        EXPECT_FALSE(spec.reasons.contains("param:Effect.ValidTgts")) << word;
        EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.%1").arg(word))) << word;
        EXPECT_TRUE(spec.remembersPlayer) << word;
    }
    // A card target keeps the word refused.
    EXPECT_TRUE(parse("SP$ Effect | ValidTgts$ Creature | RememberObjects$ TargetedPlayer | StaticAbilities$ Pump")
                    .reasons.contains("param:Effect.RememberObjects.TargetedPlayer"));
}

TEST(EffectStaticParamForms, EffectOwnerTargetedPlayerIsTargeted)
{
    const QMap<QString, QString> svars = {{"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"}};
    const rules::EffectStaticSpec spec = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse("SP$ Effect | ValidTgts$ Opponent | EffectOwner$ TargetedPlayer | "
                                    "StaticAbilities$ Pump"),
        svars);
    EXPECT_TRUE(spec.supported());
    EXPECT_TRUE(spec.ownedByTarget);
}

TEST(EffectStaticParamForms, ForgetOnCastFalseIsTheDefaultAndARememberedSelectorStaysManual)
{
    const QMap<QString, QString> svars = {{"Pump", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1"}};
    auto parse = [&](const char *text) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(text), svars);
    };
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Pump | ForgetOnCast$ False")
                     .reasons.contains("param:Effect.ForgetOnCast"));
    EXPECT_TRUE(parse("SP$ Effect | StaticAbilities$ Pump | ForgetOnCast$ Card.IsRemembered")
                    .reasons.contains("param:Effect.ForgetOnCast.IsRemembered"));
}

TEST_F(EffectStaticTest, AnAddTypeEffectChangesMyLandsUntilTheTurnEndsAndUndoTakesItBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Mire", ZoneNames::STACK);
    const auto typesOf = [&](const Server_Card *c) { return serverrules::factsOf(server.library, c, true).types; };
    EXPECT_TRUE(typesOf(mine).contains("Forest"));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(typesOf(mine).contains("Swamp"));
    EXPECT_FALSE(typesOf(mine).contains("Forest"));
    EXPECT_TRUE(typesOf(mine).contains("Land"));
    EXPECT_TRUE(typesOf(theirs).contains("Forest"));
    EXPECT_FALSE(typesOf(theirs).contains("Swamp"));
    {
        // Cached and uncached reads agree.
        serverrules::BoardEvalScope evalScope(game, server.library);
        const QStringList cached = typesOf(mine);
        serverrules::setEvalCacheEnabledForTest(false);
        const QStringList uncached = typesOf(mine);
        serverrules::setEvalCacheEnabledForTest(true);
        EXPECT_EQ(cached, uncached);
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(typesOf(mine).contains("Forest"));
    EXPECT_FALSE(typesOf(mine).contains("Swamp"));

    Server_Card *spell2 = put(players[0], "Test Mire", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_TRUE(typesOf(mine).contains("Swamp"));
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_TRUE(typesOf(mine).contains("Forest"));
    EXPECT_FALSE(typesOf(mine).contains("Swamp"));
}

TEST_F(EffectStaticTest, AnAddCardTypeEffectKeepsCardTypeTestsHonest)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Relic", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QStringList types = serverrules::factsOf(server.library, mine, true).types;
    EXPECT_TRUE(types.contains("Artifact"));
    EXPECT_TRUE(types.contains("Land"));
    EXPECT_TRUE(types.contains("Forest"));
}

TEST_F(EffectStaticTest, AnEffectGrantsTheTypeItsSourceChose)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Meadow", ZoneNames::TABLE);
    put(players[0], "Test Tidecaller", ZoneNames::TABLE)->setChosenType(QStringLiteral("Swamp"));
    Server_Card *bearSpell = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCardCmd(players[0], bearSpell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QStringList types = serverrules::factsOf(server.library, mine, true).types;
    EXPECT_TRUE(types.contains("Swamp"));
    EXPECT_FALSE(types.contains("Forest"));
}

TEST(EffectStaticTypeForms, ParseSupportsPlainTypeLinesAndRefusesTheRest)
{
    const auto reasons = [](const QString &line) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse("DB$ Effect | StaticAbilities$ G"),
                                              QMap<QString, QString>{{"G", line}})
            .reasons;
    };
    EXPECT_TRUE(
        reasons("Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Swamp | RemoveLandTypes$ True").isEmpty());
    // The type the effect's source chose is read from that card (typeGrantsOf). A spell keeps its choice only while it
    // resolves, so a spell that chooses and then makes such an effect stays manual.
    EXPECT_TRUE(reasons("Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ ChosenType").isEmpty());
    const rules::CardScript charm = rules::CardScript::parse(
        "Name:Test Type Charm\nManaCost:U\nTypes:Instant\nA:SP$ ChooseType | Type$ Basic Land | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | StaticAbilities$ G\n"
        "SVar:G:Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ ChosenType\n");
    const rules::FaceSupport support = rules::checkSupport(charm.faces.first());
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities.first().reasons.isEmpty());
    EXPECT_FALSE(reasons("Mode$ Continuous | AffectedDefined$ Self | AddType$ Artifact").isEmpty());
    // automated by #1863: the server measures the gate when it applies the grant (typeGrantsOf).
    EXPECT_TRUE(
        reasons("Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Artifact | Condition$ PlayerTurn").isEmpty());
}

TEST_F(EffectStaticTest, AnEffectGivesTheTargetedCreatureAnAbilityAndATriggerAndUndoTakesThemBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Lode", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const rules::CardScriptLibrary &library = server.library;
    EXPECT_EQ(grantedManaOf(game, library, mine).lines.size(), 1);
    EXPECT_EQ(grantedTriggersOf(game, library, mine).lines.size(), 1);
    EXPECT_TRUE(grantedManaOf(game, library, other).lines.isEmpty());
    EXPECT_TRUE(grantedTriggersOf(game, library, other).lines.isEmpty());
    EXPECT_TRUE(grantedAbilitiesOf(game, library, mine).isEmpty()); // a mana ability is not an activated one
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_TRUE(grantedManaOf(game, library, mine).lines.isEmpty());
    EXPECT_TRUE(grantedTriggersOf(game, library, mine).lines.isEmpty());
}

TEST_F(EffectStaticTest, AnEffectGoadsTheTargetedCreatureAndUndoTakesItBack)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bystander = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Taunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(1);
    // Only the bystander attacks: the goaded creature should have, and the report says so.
    auto report = [&]() {
        CombatAttack attack;
        attack.attackerPlayerId = 1;
        attack.attackerCardId = bystander->getId();
        attack.defenderPlayerId = 0;
        QStringList reasons;
        for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, {attack}, false)) {
            reasons.append(issue.reason);
        }
        return reasons.join("|");
    };
    EXPECT_TRUE(report().contains("is goaded and must attack if able"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(report().contains("goaded"));
}
