/** @file delayed_trigger_test.cpp
 *  @brief Tests for delayed triggers (DELAY-S1): support check, one-shot offer at the named phase, carried cards,
 *         ThisTurn lapse, NextTurn arming, undo and refusals. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    {"tide", "Name:Test Tide\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
             "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ Heal | "
             "TriggerDescription$ At your next upkeep, gain 2 life.\n"
             "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"lull",
     "Name:Test Lull\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
     "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | ThisTurn$ True | Execute$ Heal\n"
     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"later", "Name:Test Later\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
              "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | NextTurn$ True | "
              "Execute$ Heal\n"
              "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Tap | ValidTgts$ Creature | SubAbility$ Delay\n"
             "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ Targeted | Execute$ "
             "Kill | TriggerDescription$ Destroy it at end of turn.\n"
             "SVar:Kill:DB$ Destroy | Defined$ DelayTriggerRememberedLKI\n"},
    {"odd", "Name:Test Odd\nManaCost:1 B\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
            "SVar:Delay:DB$ DelayedTrigger | Mode$ ChangesZone | Origin$ Any | Destination$ Graveyard | Execute$ Heal\n"
            "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // T8-653: an effect's own trigger offer carries no source card; Defined$ CorrectedSelf is the effect's source.
    {"efreet", "Name:Test Efreet\nManaCost:3 R\nTypes:Creature Efreet\nPT:5/2\n"
               "A:AB$ DelayedTrigger | Cost$ 0 | Mode$ Phase | Phase$ End of Turn | Execute$ Give\n"
               "SVar:Give:DB$ GainControl | Defined$ CorrectedSelf | NewController$ Opponent\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // DELAYED-TRIGGER: Forge-syntax scripts with a delayed `Mode$ ChangesZone` trigger.
    {"a good day to die",
     "Name:Test Instant Alpha\nManaCost:B\nTypes:Instant\n"
     "A:SP$ Pump | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target creature you control | NumAtt$ +2 | "
     "SubAbility$ DBDelayedTrigger | SpellDescription$ Target creature gets +2/+0 until end of turn.\n"
     "SVar:DBDelayedTrigger:DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | ValidCard$ "
     "Card.IsTriggerRemembered | Origin$ Battlefield | Destination$ Graveyard | ThisTurn$ True | Execute$ TrigDraw | "
     "SpellDescription$ When that creature dies this turn, you draw a card.\n"
     "SVar:TrigDraw:DB$ Draw\n"},
    {"searing blood", "Name:Test Instant Bravo\nManaCost:R R\nTypes:Instant\n"
                      "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | SubAbility$ DBDelayedTrigger | "
                      "SpellDescription$ CARDNAME deals 2 damage to target creature.\n"
                      "SVar:DBDelayedTrigger:DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | "
                      "ValidCard$ Card.IsTriggerRemembered | Origin$ Battlefield | Destination$ Graveyard | ThisTurn$ "
                      "True | Execute$ TrigDealDamage | StackDescription$ When that creature dies this turn, CARDNAME "
                      "deals 3 damage to {p:TargetedController}. | SpellDescription$ When that creature dies this "
                      "turn, CARDNAME deals 3 damage to the creature's controller.\n"
                      "SVar:TrigDealDamage:DB$ DealDamage | Defined$ TriggeredCardController | NumDmg$ 3\n"},
    {"desperate measures",
     "Name:Test Instant Charlie\nManaCost:B\nTypes:Instant\n"
     "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ -1 | SubAbility$ DBDelayedTrigger | SpellDescription$ "
     "Target creature gets +1/-1 until end of turn. When it dies under your control this turn, draw two cards.\n"
     "SVar:DBDelayedTrigger:DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | ValidCard$ "
     "Card.IsTriggerRemembered+YouCtrl | Origin$ Battlefield | Destination$ Graveyard | ThisTurn$ True | Execute$ "
     "DBDraw | SpellDescription$ When it dies under your control this turn, draw two cards.\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ 2\n"},
    // DELAYED-ORIGIN: the remembered card is watched from a zone other than the battlefield.
    {"grave mark",
     "Name:Grave Mark\nManaCost:B\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | SubAbility$ "
     "DBDelayedTrigger\n"
     "SVar:DBDelayedTrigger:DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | ValidCard$ "
     "Card.IsTriggerRemembered | Origin$ Exile | Destination$ Hand | ThisTurn$ True | Execute$ TrigDraw\n"
     "SVar:TrigDraw:DB$ Draw\n"},
    // P3c: the condition reads the cards the chain remembered; the trigger itself carries none.
    // P3c: the watched card is the link's own source ("when this leaves the battlefield, destroy that creature").
    {"leash",
     "Name:Test Leash\nManaCost:2 B\nTypes:Sorcery\n"
     "A:SP$ Tap | ValidTgts$ Creature | SubAbility$ Delay\n"
     "SVar:Delay:DB$ DelayedTrigger | Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Graveyard | Destination$ "
     "Any | Execute$ Kill | RememberObjects$ Targeted | ThisTurn$ True\n"
     "SVar:Kill:DB$ Destroy | Defined$ DelayTriggerRememberedLKI\n"},
    // P5f: DelayedTriggerDefinedPlayer$ makes the Phase trigger wait for a named player's phase.
    {"defined delay", "Name:Test Defined Delay\nManaCost:1 W\nTypes:Sorcery\n"
                      "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
                      "SVar:Delay:DB$ DelayedTrigger | DelayedTriggerDefinedPlayer$ You | Mode$ Phase | Phase$ End of "
                      "Turn | Execute$ Heal\n"
                      "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"target delay", "Name:Test Target Delay\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ GainLife | LifeAmount$ 1 | ValidTgts$ Player | SubAbility$ Delay\n"
                     "SVar:Delay:DB$ DelayedTrigger | DelayedTriggerDefinedPlayer$ Targeted | Mode$ Phase | Phase$ "
                     "Upkeep | Execute$ Heal\n"
                     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"bounce then heal",
     "Name:Bounce Then Heal\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | RememberChanged$ True | "
     "SubAbility$ Delay\n"
     "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Heal | ConditionDefined$ Remembered "
     "| "
     "ConditionPresent$ Card | SubAbility$ Clean\n"
     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"
     "SVar:Clean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"wizard", "Name:Test Wizard\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/3\n"},
    // DELAYED-CONDITION: the condition is judged when the delayed link resolves, not when the trigger is offered.
    {"wizard delay", "Name:Test Wizard Delay\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
                     "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Heal | "
                     "RememberObjects$ Valid Creature | ConditionPresent$ Wizard\n"
                     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // The Valid scan of a delayed RememberObjects$ reads face-down permanents as what they show.
    {"imp delay", "Name:Test Imp Delay\nManaCost:2 B\nTypes:Sorcery\n"
                  "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
                  "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Heal | "
                  "RememberObjects$ Valid Creature.ActivePlayerCtrl+nonWall\n"
                  "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"wall delay", "Name:Test Wall Delay\nManaCost:2 B\nTypes:Sorcery\n"
                   "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
                   "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Heal | "
                   "RememberObjects$ Valid Creature.Wall\n"
                   "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // A bare compare with nothing carried reads the battlefield (#2267): "if there is a card on the battlefield".
    {"empty set", "Name:Test Empty Set\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
                  "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Heal | "
                  "ConditionPresent$ Card | ConditionCompare$ GE1\n"
                  "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // The Phase filter reads a remembered player: a card target carries none, a player target does.
    {"card target delay", "Name:Test Card Target Delay\nManaCost:1 U\nTypes:Sorcery\n"
                          "A:SP$ Tap | ValidTgts$ Creature | SubAbility$ Delay\n"
                          "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Heal | "
                          "RememberObjects$ Targeted | ValidPlayer$ Player.IsTriggerRemembered\n"
                          "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"player target delay", "Name:Test Player Target Delay\nManaCost:1 U\nTypes:Sorcery\n"
                            "A:SP$ GainLife | LifeAmount$ 1 | ValidTgts$ Player | SubAbility$ Delay\n"
                            "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Heal | "
                            "RememberObjects$ Targeted | ValidPlayer$ Player.IsTriggerRemembered\n"
                            "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // DELAYED-PARTS: ChosenCard carries the card a ChooseCard link of the same resolve chose.
    {"chosen delay", "Name:Test Chosen Delay\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBPick\n"
                     "SVar:DBPick:DB$ ChooseCard | DefinedCards$ Targeted | Mandatory$ True | Amount$ 1 | "
                     "SubAbility$ Delay\n"
                     "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ ChosenCard | "
                     "Execute$ Heal\n"
                     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // DELAYED-PARTS: SacrificedCards carries the card paid as the ability's cost.
    {"sac guardian", "Name:Test Sac Guardian\nManaCost:3\nTypes:Creature Guardian\nPT:2/2\n"
                     "A:AB$ DelayedTrigger | Cost$ Sac<1/CARDNAME> | Mode$ Phase | Phase$ End of Turn | "
                     "RememberObjects$ SacrificedCards | Execute$ Heal\n"
                     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // DELAYED-CONDITION: ConditionZone judges the carried card in its zone when the delayed link resolves.
    {"zone delay", "Name:Test Zone Delay\nManaCost:1 B\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Graveyard | "
                   "SubAbility$ Delay\n"
                   "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ Targeted | "
                   "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionZone$ Battlefield | "
                   "Execute$ Heal\n"
                   "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"zone grave delay", "Name:Test Zone Grave Delay\nManaCost:1 B\nTypes:Sorcery\n"
                         "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Graveyard | "
                         "SubAbility$ Delay\n"
                         "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                         "RememberObjects$ Targeted | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                         "ConditionZone$ Graveyard | Execute$ Heal\n"
                         "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // DELAYED-PARTS: a card part and a player part are both carried on the one delayed trigger.
    {"owner delay", "Name:Test Owner Delay\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | SubAbility$ Delay\n"
                    "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | "
                    "RememberObjects$ Targeted & TargetedOwner | ValidPlayer$ Player.IsTriggerRemembered | "
                    "Execute$ Heal\n"
                    "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // DELAYED-MODES: a delayed trigger whose mode is neither Phase nor ChangesZone is offered like its trigger.
    {"watcher", "Name:Test Watcher\nManaCost:1\nTypes:Artifact\n"
                "A:AB$ DelayedTrigger | Cost$ 0 | Mode$ AbilityCast | ValidActivatingPlayer$ You | "
                "ValidSA$ SpellAbility.!ManaAbility | ThisTurn$ True | Execute$ Heal\n"
                "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // #4643: a token whose ability registers a delayed dies-trigger on its target; the token is gone before the
    // target dies.
    {"mourner", "Name:Test Mourner\nManaCost:1 B\nTypes:Creature Spirit\nPT:1/1\n"
                "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ +1 | SubAbility$ Delay\n"
                "SVar:Delay:DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | "
                "ValidCard$ Card.IsTriggerRemembered | Origin$ Battlefield | Destination$ Graveyard | Execute$ Heal\n"
                "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"tapper", "Name:Test Tapper\nManaCost:1\nTypes:Artifact\n"
               "A:AB$ Draw | Cost$ 0 | NumCards$ 1\n"},
    {"attack delay", "Name:Test Attack Delay\nManaCost:1 R\nTypes:Sorcery\n"
                     "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
                     "SVar:Delay:DB$ DelayedTrigger | Mode$ AttackersDeclared | AttackingPlayer$ You | "
                     "TriggerZones$ Battlefield | ThisTurn$ True | Execute$ Heal\n"
                     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tide",
                             "Test Tide",
                             "Test Lull",
                             "Test Later",
                             "Test Doom",
                             "Test Odd",
                             "Test Instant Alpha",
                             "Test Instant Alpha",
                             "Test Instant Bravo",
                             "Test Instant Charlie",
                             "Test Instant Charlie",
                             "Grave Mark",
                             "Bounce Then Heal",
                             "Test Leash",
                             "Test Defined Delay",
                             "Test Target Delay",
                             "Test Wizard",
                             "Test Wall",
                             "Test Wizard Delay",
                             "Test Wizard Delay",
                             "Test Imp Delay",
                             "Test Wall Delay",
                             "Test Empty Set",
                             "Test Empty Set",
                             "Test Card Target Delay",
                             "Test Player Target Delay",
                             "Test Chosen Delay",
                             "Test Sac Guardian",
                             "Test Zone Delay",
                             "Test Zone Grave Delay",
                             "Test Owner Delay",
                             "Test Watcher",
                             "Test Tapper",
                             "Test Attack Delay",
                             "Test Efreet"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DelayedTriggerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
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

    /// The reason of a partial resolve: a later link of the chain was left to the players.
    static QString partialOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_Card *offeredAbility(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    static int triggerOffersOn(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() && !card->isOfferedAbility() ? 1 : 0;
        }
        return n;
    }

    static Server_Card *firstTriggerOffer(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode activate(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        cmd->set_pay_cost(true);
        return send(player, command);
    }

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmAttackers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

int offersOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

Server_Card *firstOffer(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

TEST_F(DelayedTriggerTest, SupportCheck)
{
    using rules::DelayedTriggerSpec;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars = {
        {"Ok", "DB$ DelayedTrigger | Mode$ Phase | Phase$ End Of Turn | Execute$ Heal"},
        {"Carry", "DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | RememberObjects$ Remembered | Execute$ Kill"},
        {"Odd", "DB$ DelayedTrigger | Mode$ ChangesZone | Execute$ Heal"},
        {"Triggered",
         "DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | RememberObjects$ TriggeredCardLKICopy | Execute$ Kill"},
        {"Clean", "DB$ DelayedTrigger | Mode$ Phase | Phase$ Cleanup | Execute$ Heal"},
        {"Param", "DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | Bogus$ X | Execute$ Heal"},
        {"Defined",
         "DB$ DelayedTrigger | DelayedTriggerDefinedPlayer$ You | Mode$ Phase | Phase$ Upkeep | Execute$ Heal"},
        {"DefinedTargeted",
         "DB$ DelayedTrigger | DelayedTriggerDefinedPlayer$ Targeted | Mode$ Phase | Phase$ Upkeep | Execute$ Heal"},
        {"BadDefined",
         "DB$ DelayedTrigger | DelayedTriggerDefinedPlayer$ Bogus | Mode$ Phase | Phase$ Upkeep | Execute$ Heal"},
        {"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"},
        {"Kill", "DB$ Destroy | Defined$ Remembered"},
    };
    auto parse = [&](const char *name) {
        return DelayedTriggerSpec::parse(ScriptAbility::parse(svars.value(name)), svars);
    };
    const DelayedTriggerSpec ok = parse("Ok");
    EXPECT_TRUE(ok.supported()) << ok.reasons.join(",").toStdString();
    EXPECT_EQ(ok.svar, QString("Ok"));
    EXPECT_TRUE(parse("Carry").supported());
    EXPECT_TRUE(parse("Odd").reasons.contains("delayed:ChangesZone.ValidCard")) << "it carries no card to watch";
    EXPECT_TRUE(parse("Odd").reasons.contains("delayed:ChangesZone.Origin"));
    const DelayedTriggerSpec triggered = parse("Triggered");
    EXPECT_TRUE(triggered.supported()) << triggered.reasons.join(",").toStdString();
    EXPECT_EQ(triggered.triggeredObject, DelayedTriggerSpec::TriggeredObject::Card);
    EXPECT_TRUE(parse("Clean").supported()) << "t8-500: the cleanup step runs its triggers";
    EXPECT_TRUE(parse("Param").reasons.contains("param:DelayedTrigger.Bogus"));
    const DelayedTriggerSpec defined = parse("Defined");
    EXPECT_TRUE(defined.supported()) << defined.reasons.join(",").toStdString();
    EXPECT_EQ(defined.definedPlayer, QString("You"));
    const DelayedTriggerSpec definedTargeted = parse("DefinedTargeted");
    EXPECT_TRUE(definedTargeted.supported()) << definedTargeted.reasons.join(",").toStdString();
    EXPECT_EQ(definedTargeted.definedPlayer, QString("Targeted"));
    EXPECT_TRUE(parse("BadDefined").reasons.contains("param:DelayedTrigger.DelayedTriggerDefinedPlayer"));
    // A link that is not an SVar (an A: line) names its reason.
    EXPECT_TRUE(DelayedTriggerSpec::parse(
                    ScriptAbility::parse("SP$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | Execute$ Heal"), svars)
                    .reasons.contains("delayed:ability-line"));
}

TEST_F(DelayedTriggerTest, FiresOnceAtTheNamedPhaseAndIsThenGone)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Tide", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].delayed);
    EXPECT_EQ(offersOn(players[0]), 0);

    game->setActivePhase(1);
    ASSERT_EQ(offersOn(players[0]), 1);
    EXPECT_EQ(offersOn(players[1]), 0);
    game->setActivePhase(1); // the same phase again offers nothing more
    EXPECT_EQ(offersOn(players[0]), 1);

    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
    GameEventStorage ges3;
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "a fired trigger is removed once its offer is dealt with";
}

TEST_F(DelayedTriggerTest, SurvivesTheTurnUnlessThisTurnOnlyAndNextTurnWaits)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Tide", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Lull", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Later", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 3);
    // NextTurn$ does not fire this turn.
    game->setActivePhase(1);
    EXPECT_EQ(offersOn(players[0]), 2) << "Tide and Lull fire; Later is not armed yet";
    game->setActivePlayer(1);
    // The ThisTurn one lapsed; Tide's offer is still on the stack so it stays; Later is armed.
    int delayedLeft = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        delayedLeft += entry.delayed ? 1 : 0;
        EXPECT_TRUE(entry.armed);
    }
    EXPECT_EQ(delayedLeft, 2);
}

TEST_F(DelayedTriggerTest, UndoRemovesTheRegistration)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Tide", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DelayedTriggerTest, CarriesTheTargetedCardIntoTheTrigger)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].remembered.size(), 1);
    game->setActivePhase(10);
    ASSERT_EQ(offersOn(players[0]), 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(DelayedTriggerTest, AnUnreadModeStaysManual)
{
    startGame();
    GameEventStorage ges;
    // Resolving stays manual: nothing is registered either way.
    resolve(players[0], put(players[0], "Test Odd", ZoneNames::STACK), ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

// DELAYED-TRIGGER: `Mode$ ChangesZone` delayed triggers on the cards the link remembers ("when that creature dies").

/// Moves @p card from its zone to @p player's @p zone, then makes the offers the move set off.
void moveTo(Server_Game *game, Server_Player *player, Server_Card *card, const char *zone)
{
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    Server_CardZone *from = card->getZone();
    EXPECT_EQ(qobject_cast<Server_Player *>(from->getPlayer())
                  ->moveCard(ges, from, {&move}, player->getZones().value(zone), 0, 0),
              Response::RespOk);
    game->offerTriggers(ges);
}

int cardsIn(Server_Player *player, const char *zone)
{
    return int(player->getZones().value(zone)->getCards().size());
}

TEST_F(DelayedTriggerTest, ChangesZoneSupportCheck)
{
    using rules::DelayedTriggerSpec;
    using rules::ScriptAbility;
    for (const char *name : {"a good day to die", "searing blood", "desperate measures"}) {
        // #2346: the delayed trigger's line (without SpellDescription$ and the other ability keys) is read from the
        // synthetic SVar CardScript::parse adds, so the face's SVars are taken from the parsed script, not the raw
        // SVar: lines.
        QMap<QString, QString> faceSvars;
        for (const auto &script : kScripts) {
            if (QString(script[0]) == name) {
                faceSvars = rules::CardScript::parse(QString(script[1])).faces[0].svars;
            }
        }
        const DelayedTriggerSpec spec =
            DelayedTriggerSpec::parse(ScriptAbility::parse(faceSvars.value("DBDelayedTrigger")), faceSvars);
        EXPECT_TRUE(spec.supported()) << name << ": " << spec.reasons.join(",").toStdString();
    }
    const QMap<QString, QString> svars = {
        {"Self", "DB$ DelayedTrigger | Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ "
                 "Graveyard | Execute$ Heal"},
        {"FromGrave", "DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | ValidCard$ "
                      "Card.IsTriggerRemembered | Origin$ Graveyard | Destination$ Exile | Execute$ Heal"},
        {"FromAny", "DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | ValidCard$ "
                    "Card.IsTriggerRemembered | Origin$ Any | Destination$ Exile | Execute$ Heal"},
        {"FromLibrary", "DB$ DelayedTrigger | Mode$ ChangesZone | RememberObjects$ Targeted | ValidCard$ "
                        "Card.IsTriggerRemembered | Origin$ Library | Destination$ Exile | Execute$ Heal"},
        {"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"},
    };
    auto parse = [&](const char *name) {
        return DelayedTriggerSpec::parse(ScriptAbility::parse(svars.value(name)), svars);
    };
    EXPECT_TRUE(parse("Self").reasons.contains("delayed:ChangesZone.ValidCard"));
    EXPECT_TRUE(parse("FromGrave").supported()) << parse("FromGrave").reasons.join(",").toStdString();
    // #2411 made `Origin$ Any` supported (the offer matches the remembered card at either end of the move); a zone the
    // server does not track the remembered card in stays manual.
    EXPECT_TRUE(parse("FromAny").supported()) << parse("FromAny").reasons.join(",").toStdString();
    EXPECT_TRUE(parse("FromLibrary").reasons.contains("delayed:ChangesZone.Origin"));
}

TEST_F(DelayedTriggerTest, ExileOriginWatchesTheRememberedCardLeaveExile)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Grave Mark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);

    ASSERT_EQ(players[0]->getZones().value(ZoneNames::EXILE)->getCards().size(), 1);
    bear = players[0]->getZones().value(ZoneNames::EXILE)->getCards().value(0);
    moveTo(game, players[0], bear, ZoneNames::HAND);
    ASSERT_EQ(offersOn(players[0]), 1) << "the remembered card left exile";
}

TEST_F(DelayedTriggerTest, ExileOriginUndoneRegistersNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Grave Mark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DelayedTriggerTest, AGoodDayToDieDrawsWhenThatCreatureDies)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].delayed);

    moveTo(game, players[0], other, ZoneNames::GRAVE);
    EXPECT_EQ(offersOn(players[0]), 0) << "another creature dying does not set it off";
    moveTo(game, players[0], bear, ZoneNames::GRAVE);
    ASSERT_EQ(offersOn(players[0]), 1);
    EXPECT_EQ(offersOn(players[1]), 0);

    const int hand = cardsIn(players[0], ZoneNames::HAND);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(cardsIn(players[0], ZoneNames::HAND), hand + 1);
    GameEventStorage ges3;
    game->recomputeStatics(ges3);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "it fires once";

    // Undo of the drawn card's resolve puts the card back; the trigger stays spent.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(cardsIn(players[0], ZoneNames::HAND), hand);
}

TEST_F(DelayedTriggerTest, AGoodDayToDieUndoneRegistersNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    bear = players[0]->getZones().value(ZoneNames::TABLE)->getCards().value(0);
    ASSERT_NE(bear, nullptr);
    moveTo(game, players[0], bear, ZoneNames::GRAVE);
    EXPECT_EQ(offersOn(players[0]), 0);
}

TEST_F(DelayedTriggerTest, AGoodDayToDieLapsesAndIgnoresANewObject)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // Flickered: the creature that comes back is a new object, so its death is not "that creature" dying.
    moveTo(game, players[0], bear, ZoneNames::EXILE);
    EXPECT_EQ(offersOn(players[0]), 0) << "exile is not the graveyard";
    moveTo(game, players[0], bear, ZoneNames::TABLE);
    moveTo(game, players[0], bear, ZoneNames::GRAVE);
    EXPECT_EQ(offersOn(players[0]), 0);

    // ThisTurn$: a second one lapses when the turn ends.
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell2 = put(players[0], "Test Instant Alpha", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, bear2), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    game->setActivePlayer(1);
    bool anyDelayed = false;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        anyDelayed = anyDelayed || entry.delayed;
    }
    EXPECT_FALSE(anyDelayed);
    moveTo(game, players[0], bear2, ZoneNames::GRAVE);
    EXPECT_EQ(offersOn(players[0]), 0);
}

TEST_F(DelayedTriggerTest, SearingBloodHitsTheDeadCreaturesController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Bravo", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->offerTriggers(ges);
    if (bear->getZone() && bear->getZone()->getName() == ZoneNames::TABLE) {
        moveTo(game, players[1], bear, ZoneNames::GRAVE);
    }
    ASSERT_EQ(offersOn(players[0]), 1) << "the caster controls the delayed trigger";
    EXPECT_EQ(offersOn(players[1]), 0);
    const int before = life(players[1]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[1]), before - 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(DelayedTriggerTest, DesperateMeasuresNeedsItToDieUnderYourControl)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Instant Charlie", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    moveTo(game, players[1], theirs, ZoneNames::GRAVE);
    EXPECT_EQ(offersOn(players[0]), 0) << "it died under its owner's control, not the caster's";

    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell2 = put(players[0], "Test Instant Charlie", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, mine), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    moveTo(game, players[0], mine, ZoneNames::GRAVE);
    ASSERT_EQ(offersOn(players[0]), 1);
    const int hand = cardsIn(players[0], ZoneNames::HAND);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    EXPECT_EQ(cardsIn(players[0], ZoneNames::HAND), hand + 2);
}

} // namespace

TEST_F(DelayedTriggerTest, ConditionOnTheChainsRememberedCardsRegistersOnlyWhenSomethingMoved)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Bounce Then Heal", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "a card was put in hand: the trigger is registered";
    // Since #2898 it carries what the chain remembered, for an Execute$ that reads it (Illusionist's Gambit). This one
    // doesn't, so it still works once the bear has left the hand, and leaves the bear alone.
    ASSERT_EQ(game->getEffectStatics()[0].remembered.size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].remembered[0].card, bear);
    moveTo(game, players[0], bear, ZoneNames::GRAVE);
    const int graveBefore = cardsIn(players[0], ZoneNames::GRAVE);
    game->setActivePhase(10);
    ASSERT_EQ(offersOn(players[0]), 1);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
    EXPECT_EQ(cardsIn(players[0], ZoneNames::GRAVE), graveBefore) << "the bear stays where it went";
}

TEST_F(DelayedTriggerTest, ConditionOnTheChainUndoneRegistersNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Bounce Then Heal", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DelayedTriggerTest, TheSourceLeavingTheBattlefieldSetsOffTheCarryingTrigger)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Leash", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *host = game->getEffectStatics()[0].sourceCard
                            ? const_cast<Server_Card *>(game->getEffectStatics()[0].sourceCard)
                            : nullptr;
    ASSERT_NE(host, nullptr);
    EXPECT_EQ(offersOn(players[0]), 0) << "the carried creature has not moved; only the source leaving counts";
    ASSERT_EQ(host->getZone()->getName(), QString(ZoneNames::GRAVE));
    moveTo(game, players[0], host, ZoneNames::EXILE);
    ASSERT_EQ(offersOn(players[0]), 1) << "the source left the zone it was watched in";
}

// P5f: DelayedTriggerDefinedPlayer$ You keeps the delayed Phase trigger to your own end step.
TEST_F(DelayedTriggerTest, DefinedPlayerYouWaitsForYourOwnEndStep)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Defined Delay", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(1);
    game->setActivePhase(10);
    EXPECT_EQ(offersOn(players[0]), 0) << "the opponent's end step is not yours";
    game->setActivePlayer(0);
    game->setActivePhase(10);
    EXPECT_EQ(offersOn(players[0]), 1);
}

// P5f: DelayedTriggerDefinedPlayer$ Targeted waits for the phase of the player the link targeted.
TEST_F(DelayedTriggerTest, DefinedPlayerTargetedWaitsForThatPlayersPhase)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Target Delay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_TRUE(game->getEffectStatics().first().remembersPlayer) << "the targeted player is carried";
    EXPECT_EQ(game->getEffectStatics().first().rememberedPlayers, QList<int>{players[1]->getPlayerId()});
    game->setActivePlayer(0);
    game->setActivePhase(1);
    EXPECT_EQ(offersOn(players[0]), 0) << "it waits for the targeted player's upkeep";
    game->setActivePlayer(1);
    game->setActivePhase(1);
    EXPECT_EQ(offersOn(players[0]), 1) << "the delayed trigger belongs to the caster";
}

// DELAYED-CONDITION: a bare ConditionPresent$ is judged when the delayed link resolves, not when it fires.
TEST_F(DelayedTriggerTest, AConditionTrueAtResolveStillFiresAfterItTurnsFalse)
{
    startGame();
    Server_Card *wizard = put(players[0], "Test Wizard", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Wizard Delay", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the Wizard was there when the delayed link resolved";
    ASSERT_EQ(game->getEffectStatics()[0].remembered.size(), 1);

    moveTo(game, players[0], wizard, ZoneNames::GRAVE);
    game->setActivePhase(10);
    ASSERT_EQ(offersOn(players[0]), 1) << "the condition is not judged again when the trigger is offered";
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}

TEST_F(DelayedTriggerTest, AConditionFalseAtResolveDoesNotFireWhenItTurnsTrue)
{
    startGame();
    // No creature at all: the carried set is empty and the condition fails.
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Wizard Delay", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "nothing is registered once the condition fails";

    put(players[0], "Test Wizard", ZoneNames::TABLE);
    game->setActivePhase(10);
    EXPECT_EQ(offersOn(players[0]), 0) << "the trigger is not offered on a later truth";
}

// DELAYED-REFS: the Valid scan of RememberObjects$ reads a face-down permanent as the 2/2 it shows, not its face.
TEST_F(DelayedTriggerTest, AFaceDownCreatureMatchesTheValidScanAsATwoByTwo)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall", ZoneNames::TABLE);
    wall->setFaceDown(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Imp Delay", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(game->getEffectStatics()[0].remembered.size(), 1) << "a face-down 2/2 is a Creature, and it is no Wall";
    EXPECT_EQ(game->getEffectStatics()[0].remembered[0].cardId, wall->getId());

    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Wall Delay", ZoneNames::STACK), ges2), Response::RespOk)
        << partialOf(ges2).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    EXPECT_TRUE(game->getEffectStatics()[1].remembered.isEmpty()) << "its face stays hidden: it is no Wall";
}

// DELAYED-CONDITION (#2267): a bare compare with nothing carried reads the battlefield, as Forge does.
TEST_F(DelayedTriggerTest, ABareConditionWithNothingCarriedReadsTheBattlefield)
{
    startGame();
    for (auto *each : game->getPlayers()) {
        ASSERT_TRUE(each->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Empty Set", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString() << partialOf(ges).toStdString();
    EXPECT_TRUE(partialOf(ges).isEmpty()) << partialOf(ges).toStdString();
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "no card on the battlefield: nothing is registered";

    put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Empty Set", ZoneNames::STACK), ges2), Response::RespOk)
        << refusalOf(ges2).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "any card on the battlefield meets the condition";
    EXPECT_TRUE(game->getEffectStatics()[0].remembered.isEmpty()) << "the trigger carries nothing";
}

// DELAYED-CONDITION: ValidPlayer$ Remembered beside a Targeted part that targets only a card is refused.
TEST_F(DelayedTriggerTest, ACardTargetDoesNotCarryARememberedPlayer)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Card Target Delay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    const QString why = refusalOf(ges).isEmpty() ? partialOf(ges) : refusalOf(ges);
    EXPECT_TRUE(why.contains("remembered player"))
        << "the trigger could never read the player it waits for: " << why.toStdString();
}

// DELAYED-CONDITION: a player target is carried, so the Phase filter that reads it is registered.
TEST_F(DelayedTriggerTest, APlayerTargetCarriesARememberedPlayer)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Player Target Delay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << partialOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].remembersPlayer);
    EXPECT_EQ(game->getEffectStatics()[0].rememberedPlayers, QList<int>{players[1]->getPlayerId()});
}

// T8-653: the delayed trigger's offer has no source card, yet `Defined$ CorrectedSelf` is the permanent that set it up.
TEST_F(DelayedTriggerTest, AnOpponentTakesTheSourceWhenItsDelayedTriggerResolves)
{
    startGame();
    // The opening hand may already hold it; the library is searched only when it does not.
    Server_Card *efreet = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::HAND)->getCards()) {
        if (card->getName() == QLatin1String("Test Efreet")) {
            efreet = card;
        }
    }
    if (efreet) {
        moveTo(game, players[0], efreet, ZoneNames::TABLE);
    } else {
        efreet = put(players[0], "Test Efreet", ZoneNames::TABLE);
    }
    ASSERT_NE(efreet, nullptr);
    Command_ActivateAbility activate;
    activate.set_card_id(efreet->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage actGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, actGes), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        token = card;
    }
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);

    game->setActivePlayer(0);
    game->setActivePhase(10);
    Server_Card *offer = firstOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offer, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(refusalOf(ges2), QString());
    EXPECT_EQ(efreet->getZone()->getPlayer(), players[1]) << "the opponent gained control of the source";
}

TEST_F(DelayedTriggerTest, LinkTargetsFallsBackToTheSingleTarget)
{
    startGame();
    EffectPlanContext ctx;
    EXPECT_TRUE(effectsupport::linkTargets(ctx).isEmpty());

    ctx.targetPlayer = players[1];
    ctx.targetController = players[1];
    const QList<EffectTarget> single = effectsupport::linkTargets(ctx);
    ASSERT_EQ(single.size(), 1);
    EXPECT_EQ(single[0].player, players[1]);
    EXPECT_EQ(single[0].card, nullptr);
    EXPECT_EQ(single[0].controller, players[1]);

    ctx.targets.append({players[0], nullptr, players[0]});
    const QList<EffectTarget> listed = effectsupport::linkTargets(ctx);
    ASSERT_EQ(listed.size(), 1);
    EXPECT_EQ(listed[0].player, players[0]) << "the list wins over the single target";
}

// DELAYED-PARTS: `RememberObjects$ ChosenCard` carries the card an earlier ChooseCard link chose.
TEST_F(DelayedTriggerTest, ChosenCardCarriesThePickedCardIntoTheTrigger)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chosen Delay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getPendingResolve(), nullptr) << "a lone candidate is chosen without a prompt";
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(game->getEffectStatics()[0].remembered.size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].remembered[0].card, bear);

    game->setActivePhase(10);
    ASSERT_EQ(offersOn(players[0]), 1);
    const int before = life(players[0]);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}

// DELAYED-PARTS: `RememberObjects$ SacrificedCards` carries the card paid as the ability's sacrifice cost.
TEST_F(DelayedTriggerTest, SacrificedCardsCarriesTheCardPaidAsACost)
{
    startGame();
    Server_Card *guardian = put(players[0], "Test Sac Guardian", ZoneNames::TABLE);
    ASSERT_EQ(activate(players[0], guardian), Response::RespOk);
    EXPECT_EQ(guardian->getZone()->getName(), QString(ZoneNames::GRAVE)) << "the sacrifice cost was paid";
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(game->getEffectStatics()[0].remembered.size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].remembered[0].card, guardian);

    game->setActivePhase(10);
    ASSERT_EQ(triggerOffersOn(players[0]), 1);
    const int before = life(players[0]);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], firstTriggerOffer(players[0]), done), Response::RespOk)
        << refusalOf(done).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}

// DELAYED-CONDITION: `ConditionZone$` is judged on the carried card where it is when the delayed link resolves.
TEST_F(DelayedTriggerTest, ConditionZoneFailsWhenTheCarriedCardMovedOutOfIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Zone Delay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE)) << "the target moved before the condition ran";
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "it is no longer on the battlefield: nothing is registered";

    game->setActivePhase(10);
    EXPECT_EQ(offersOn(players[0]), 0);
}

TEST_F(DelayedTriggerTest, ConditionZoneHoldsWhenTheCarriedCardMovedIntoIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Zone Grave Delay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the moved card is in the named zone";
    ASSERT_EQ(game->getEffectStatics()[0].remembered.size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].remembered[0].card, bear);

    game->setActivePhase(10);
    ASSERT_EQ(offersOn(players[0]), 1);
    const int before = life(players[0]);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}

// DELAYED-PARTS: `Targeted & TargetedOwner` carries both the card and the player, and the phase filter reads the
// player.
TEST_F(DelayedTriggerTest, CombinedCardAndPlayerPartsAreBothCarried)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Owner Delay", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk)
        << refusalOf(ges).toStdString() << partialOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].remembers);
    EXPECT_TRUE(game->getEffectStatics()[0].remembersPlayer);
    ASSERT_EQ(game->getEffectStatics()[0].remembered.size(), 1);
    EXPECT_EQ(game->getEffectStatics()[0].remembered[0].card, bear);
    EXPECT_EQ(game->getEffectStatics()[0].rememberedPlayers, QList<int>{players[1]->getPlayerId()});

    game->setActivePlayer(0);
    game->setActivePhase(1);
    EXPECT_EQ(offersOn(players[0]), 0) << "the phase filter waits for the carried owner";
    game->setActivePlayer(1);
    game->setActivePhase(1);
    ASSERT_EQ(offersOn(players[0]), 1);
    const int before = life(players[0]);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}

// DELAYED-MODES: a `Mode$ AbilityCast` delayed trigger is offered on the next matching activation, fires once and
// lapses.
TEST_F(DelayedTriggerTest, AbilityCastModeFiresOnceAndLapses)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *tapper = put(players[0], "Test Tapper", ZoneNames::TABLE);
    ASSERT_EQ(activate(players[0], watcher), Response::RespOk);
    Server_Card *watcherAbility = offeredAbility(players[0]);
    ASSERT_NE(watcherAbility, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], watcherAbility, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics()[0].delayed);

    ASSERT_EQ(activate(players[0], tapper), Response::RespOk);
    ASSERT_EQ(triggerOffersOn(players[0]), 1) << "the activation sets the delayed trigger off";
    const int before = life(players[0]);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], firstTriggerOffer(players[0]), done), Response::RespOk)
        << refusalOf(done).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
    GameEventStorage rec;
    game->recomputeStatics(rec);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "the trigger fired once";

    Server_Card *tapperAbility = offeredAbility(players[0]);
    ASSERT_NE(tapperAbility, nullptr);
    GameEventStorage drawn;
    ASSERT_EQ(resolve(players[0], tapperAbility, drawn), Response::RespOk) << refusalOf(drawn).toStdString();
    ASSERT_EQ(activate(players[0], tapper), Response::RespOk);
    EXPECT_EQ(triggerOffersOn(players[0]), 0) << "a second activation finds the trigger spent";
    tapperAbility = offeredAbility(players[0]);
    ASSERT_NE(tapperAbility, nullptr);
    GameEventStorage cleanup;
    ASSERT_EQ(resolve(players[0], tapperAbility, cleanup), Response::RespOk) << refusalOf(cleanup).toStdString();

    ASSERT_EQ(activate(players[0], watcher), Response::RespOk);
    watcherAbility = offeredAbility(players[0]);
    ASSERT_NE(watcherAbility, nullptr);
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], watcherAbility, again), Response::RespOk) << refusalOf(again).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePlayer(1);
    bool anyDelayed = false;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        anyDelayed = anyDelayed || entry.delayed;
    }
    EXPECT_FALSE(anyDelayed) << "ThisTurn$ lapses at end of turn";
}

// DELAYED-MODES: a `Mode$ AttackersDeclared` delayed trigger is offered when its player attacks, then spent.
TEST_F(DelayedTriggerTest, AttackersDeclaredModeFiresOnce)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Attack Delay", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);

    game->setActivePhase(5);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    ASSERT_EQ(offersOn(players[0]), 1) << "declaring an attacker sets the delayed trigger off";
    const int before = life(players[0]);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
    GameEventStorage rec;
    game->recomputeStatics(rec);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "it fires once";
}

// #4643: a delayed trigger outlives the token that registered it. When another creature dies, offerTriggers asks
// whether the mover is the delayed trigger's own source: it compares the stored serial and never reads the deleted
// token through sourceCard.
TEST_F(DelayedTriggerTest, ADelayedTriggerWhoseTokenSourceWasDeletedComparesBySerial)
{
    int argc = 1;
    char name[] = "delayed_trigger_test";
    char *argv[] = {name, nullptr};
    QCoreApplication app(argc, argv); // deleteLater is only carried out while there is one
    startGame();
    Command_CreateToken tokenCmd;
    tokenCmd.set_zone(ZoneNames::TABLE);
    tokenCmd.set_card_name("Test Mourner");
    tokenCmd.set_pt("1/1");
    tokenCmd.set_destroy_on_zone_change(true);
    ResponseContainer rc(0);
    GameEventStorage setup;
    ASSERT_EQ(players[0]->cmdCreateToken(tokenCmd, rc, setup), Response::RespOk);
    QPointer<Server_Card> token = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(token->getName(), QStringLiteral("Test Mourner"));
    const quintptr tokenSerial = token->getSerial();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);

    ASSERT_EQ(activate(players[0], token), Response::RespOk);
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_TRUE(game->getEffectStatics()[0].delayed);
    EXPECT_EQ(game->getEffectStatics()[0].sourceSerial, tokenSerial) << "the delayed trigger records its source";

    game->clearResolveHistory();                       // no undo snapshot left to park the token: it is deleted
    moveTo(game, players[0], token, ZoneNames::EXILE); // a token leaving the battlefield ceases to exist
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ASSERT_TRUE(token.isNull()) << "the token is really gone";
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the delayed trigger outlives its source";
    ASSERT_EQ(offersOn(players[0]), 0);

    moveTo(game, players[0], bear, ZoneNames::GRAVE);
    ASSERT_EQ(offersOn(players[0]), 1) << "the Bear dying sets the delayed trigger off";
    const int before = life(players[0]);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], firstOffer(players[0]), done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(life(players[0]), before + 2);
}
