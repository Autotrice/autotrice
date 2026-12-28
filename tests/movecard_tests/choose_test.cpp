/** @file choose_test.cpp
 *  @brief Tests for ChooseType / ChooseColor (PROMPT-S4): the support check, the pick prompt, the chosen value on the
 *         card (ServerInfo_Card.chosen, annotation), a static reading `ChosenType`, and undo. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QList>
#include <QString>
#include <QTemporaryDir>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

// RNG_Abstract *rng is defined by the grouped test suite this file links with.
class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

/// Returns a different value on every draw, so a test can tell a kept draw from a new one.
class CountingRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int max) override
    {
        ++calls;
        const int span = qMax(1, max - min + 1);
        return static_cast<unsigned int>(min + (calls - 1) % span);
    }
    int calls = 0;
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"cave", "Name:Test Cave\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ ChooseType | Cost$ T | Type$ Creature | Defined$ You\n"
             "A:AB$ ChooseColor | Cost$ T | Defined$ You | Exclude$ black\n"
             "A:AB$ ChooseType | Cost$ T | Type$ Creature | ValidTypes$ Elf | Defined$ You\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl+ChosenType | AddPower$ 1 | AddToughness$ 1\n"},
    {"adaptive", "Name:Test Adaptive\nManaCost:3\nTypes:Artifact Creature Construct\nPT:2/2\n"
                 "K:ETBReplacement:Other:ChooseCT\n"
                 "SVar:ChooseCT:DB$ ChooseType | Type$ Creature | AILogic$ MostProminentInComputerDeck\n"
                 "S:Mode$ Continuous | Affected$ Creature.ChosenType+Other+YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"hue", "Name:Test Hue\nManaCost:2\nTypes:Artifact\n"
            "K:ETBReplacement:Other:ChooseColor\nSVar:ChooseColor:DB$ ChooseColor | Defined$ You | Exclude$ black\n"},
    {"solo", "Name:Test Solo\nManaCost:2\nTypes:Artifact\n"
             "K:ETBReplacement:Other:ChooseCT\nSVar:ChooseCT:DB$ ChooseType | Type$ Creature | ValidTypes$ Elf\n"},
    // The land types come from the library: a placeholder option would enter with a type nothing matches.
    {"landchooser", "Name:Test Landchooser\nManaCost:2\nTypes:Artifact\n"
                    "K:ETBReplacement:Other:ChooseLT\nSVar:ChooseLT:DB$ ChooseType | Type$ Land\n"},
    {"randomizer", "Name:Test Randomizer\nManaCost:2\nTypes:Artifact\n"
                   "A:AB$ ChooseType | Cost$ T | Type$ Creature | AtRandom$ True | SubAbility$ DBAsk\n"
                   "SVar:DBAsk:DB$ ChooseNumber | Min$ 1 | Max$ 3 | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | NumCards$ Y\nSVar:Y:Count$ChosenNumber\n"},
    // RANDOM-PICKS: a RepeatEach pass plans its links once per iteration (Lydari Druid's pass is a random basic land
    // type): each pass must draw its own type, not reuse the first pass's.
    {"repeater", "Name:Test Repeater\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ RepeatEach | Cost$ T | RepeatPlayers$ Player | RepeatSubAbility$ DBPick\n"
                 "SVar:DBPick:DB$ ChooseType | Defined$ You | Type$ Creature | AtRandom$ True\n"},
    {"fancy", "Name:Test Fancy\nManaCost:2\nTypes:Artifact\n"
              "K:ETBReplacement:Other:ChooseL\nSVar:ChooseL:DB$ ChooseType | Type$ Letter\n"},
    {"player", "Name:Test Player\nManaCost:2\nTypes:Artifact\n"
               "K:ETBReplacement:Other:ChooseP\nSVar:ChooseP:DB$ ChoosePlayer | Defined$ You\n"},
    {"badnumber", "Name:Test Bad Number\nManaCost:2\nTypes:Artifact\n"
                  "K:ETBReplacement:Other:ChooseNum\n"
                  "SVar:ChooseNum:DB$ ChooseNumber | Min$ 1 | Max$ 5 | Bogus$ 1\n"},
    {"etbpick", "Name:Test Ent Pick\nManaCost:2\nTypes:Artifact\n"
                "K:ETBReplacement:Other:Pick\n"
                "SVar:Pick:DB$ ChooseCard | Defined$ You | Choices$ Creature.YouCtrl | Mandatory$ True\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // CHOSEN-STATE: modelled on an imprint mox, a choose-a-permanent removal spell and a choose-a-colour anthem.
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"mox", "Name:Test Mox\nManaCost:0\nTypes:Artifact\n"
            "A:AB$ ChangeZone | Cost$ T | Origin$ Hand | Destination$ Exile | ChangeType$ Creature | ChangeNum$ 1 | "
            "Imprint$ True\n"
            "A:AB$ ChangeZone | Cost$ T | Defined$ Imprinted | Origin$ Exile | Destination$ Hand\n"},
    {"picker", "Name:Test Picker\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChooseCard | Cost$ T | Choices$ Creature.YouCtrl | Mandatory$ True | SubAbility$ DBDestroy\n"
               "SVar:DBDestroy:DB$ Destroy | Defined$ ChosenCard\n"
               "A:AB$ ChooseCard | Cost$ T | Defined$ You | Choices$ Creature | ChoiceZone$ Library\n"},
    // RANDOM-PICKS (#1925): the server draws the Charm modes and keeps the draw on the spell.
    {"randomcharm", "Name:Test Random Charm\nManaCost:1 B\nTypes:Sorcery\n"
                    "A:SP$ Charm | Choices$ ModeA,ModeB | Random$ True\n"
                    "SVar:ModeA:DB$ GainLife | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"
                    "SVar:ModeB:DB$ GainLife | LifeAmount$ 2 | SpellDescription$ Gain 2 life.\n"},
    // One mode has no legal target with no creature anywhere: the random pick must not offer it.
    {"randomtargetcharm", "Name:Test Random Target Charm\nManaCost:1 B\nTypes:Sorcery\n"
                          "A:SP$ Charm | Choices$ DBKill,DBGain | Random$ True\n"
                          "SVar:DBKill:DB$ Destroy | ValidTgts$ Creature | SpellDescription$ Destroy target creature.\n"
                          "SVar:DBGain:DB$ GainLife | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"},
    // MinCharmNum$ below CharmNum$: the random count is between the two, not always the most.
    {"mincharm", "Name:Test Min Charm\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ Charm | Choices$ ModeA,ModeB | MinCharmNum$ 1 | CharmNum$ 2 | Random$ True\n"
                 "SVar:ModeA:DB$ GainLife | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"
                 "SVar:ModeB:DB$ GainLife | LifeAmount$ 2 | SpellDescription$ Gain 2 life.\n"},
    // An unbounded random ChooseNumber: the range would be the engine's free-number limit, not a card rule.
    {"freechooser", "Name:Test Freechooser\nManaCost:2\nTypes:Artifact\n"
                    "A:AB$ ChooseNumber | Random$ True | SubAbility$ DBGain\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ Count$ChosenNumber\n"},
    // M3-1: the server draws the pick (AtRandom$); nobody is asked.
    {"dicer", "Name:Test Dicer\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ ChooseCard | Cost$ T | Choices$ Creature.YouCtrl | AtRandom$ True | SubAbility$ DBDestroy\n"
              "SVar:DBDestroy:DB$ Destroy | Defined$ ChosenCard\n"},
    {"handpicker",
     "Name:Test Handpicker\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ ChooseCard | Cost$ T | Choices$ Creature | ChoiceZone$ Hand | Mandatory$ True | SubAbility$ DBLife\n"
     "SVar:DBLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"handshower",
     "Name:Test Handshower\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ ChooseCard | Cost$ T | Choices$ Creature | ChoiceZone$ Hand | Mandatory$ True | Reveal$ True | "
     "SubAbility$ DBLife\n"
     "SVar:DBLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"permpicker",
     "Name:Test Permpicker\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ ChooseCard | Cost$ T | Choices$ Permanent | ChoiceZone$ Hand | Mandatory$ True | SubAbility$ DBLife\n"
     "SVar:DBLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"pol",
     "Name:Test Pol\nManaCost:4 U U\nTypes:Legendary Creature Elf Illusion Wizard\nPT:4/5\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChooseType | "
     "TriggerDescription$ choose a creature type. Draw a card for each creature you control of that type.\n"
     "SVar:TrigChooseType:DB$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$Valid Creature.ChosenType+YouCtrl\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    // G10: untargeted ChangeZone picks of `Permanent` from the hand and the graveyard.
    {"handputter", "Name:Test Handputter\nManaCost:2\nTypes:Artifact\n"
                   "A:AB$ ChangeZone | Cost$ T | Origin$ Hand | Destination$ Battlefield | ChangeType$ Permanent | "
                   "ChangeNum$ 1 | Mandatory$ True\n"},
    {"graveback", "Name:Test Graveback\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Hand | ChangeType$ Permanent | "
                  "Hidden$ True | ChangeNum$ 1 | Mandatory$ True\n"},
    {"bouncer", "Name:Test Bouncer\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ ChooseCard | Cost$ T | Choices$ Creature.YouCtrl | Mandatory$ True | SubAbility$ DBBounce\n"
                "SVar:DBBounce:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ ChosenCard\n"},
    // J6a: every player (or every opponent) chooses among their own creatures; the rest are sacrificed.
    {"sweep", "Name:Test Sweep\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ ChooseCard | Cost$ T | Defined$ Player | Choices$ Creature | ControlledByPlayer$ Chooser | "
              "Mandatory$ True | SubAbility$ DBSac\n"
              "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Creature.nonChosenCard\n"},
    {"purge", "Name:Test Purge\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ ChooseCard | Cost$ T | Defined$ Opponent | Choices$ Creature | ControlledByPlayer$ Chooser | "
              "Mandatory$ True | SubAbility$ DBSac\n"
              "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Creature.nonChosenCard+OppCtrl\n"},
    // J6a: how many to choose is counted when it resolves (the opponents' creatures).
    {"culler", "Name:Test Culler\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChooseCard | Cost$ T | Choices$ Creature.YouCtrl | Amount$ X | Mandatory$ True | "
               "SubAbility$ DBSac\n"
               "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Creature.YouCtrl+nonChosenCard\n"
               "SVar:X:Count$Valid Creature.OppCtrl\n"},
    // J6a: "target opponent chooses a creature they control" and "target player chooses a card in their hand".
    {"tgtpurge", "Name:Test Tgtpurge\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ ChooseCard | Cost$ T | ValidTgts$ Opponent | Choices$ Creature.TargetedPlayerCtrl | "
                 "Mandatory$ True | SubAbility$ DBSac\n"
                 "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Creature.nonChosenCard+OppCtrl\n"},
    {"tgthand", "Name:Test Tgthand\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ ChooseCard | Cost$ T | ValidTgts$ Player | Choices$ Card | ControlledByPlayer$ Chooser | "
                "ChoiceZone$ Hand | Mandatory$ True | SubAbility$ DBLife\n"
                "SVar:DBLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChooseColor | Cost$ T | Defined$ You\n"
               "S:Mode$ Continuous | Affected$ Creature.ChosenColor+YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    // Q8b: ChooseCard with no Choices$ takes the whole zone as its pool.
    {"barepicker", "Name:Test Barepicker\nManaCost:2\nTypes:Artifact\n"
                   "A:AB$ ChooseCard | Cost$ T | ChoiceZone$ Graveyard | Mandatory$ True | SubAbility$ DBLife\n"
                   "SVar:DBLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Q8b: ChooseCard over the cards an earlier link remembered.
    {"digpicker", "Name:Test Digpicker\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ Dig | Cost$ T | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                  "SubAbility$ DBPick\n"
                  "SVar:DBPick:DB$ ChooseCard | Choices$ Card.IsRemembered | ChoiceZone$ Exile | Mandatory$ True | "
                  "SubAbility$ DBGain\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cave",       "Test Elf",         "Test Bear",         "Test Adaptive",
                             "Test Hue",        "Test Solo",        "Test Culler",       "Test Fancy",
                             "Test Player",     "Test Goblin",      "Test Mox",          "Test Picker",
                             "Test Dicer",      "Test Handpicker",  "Test Bouncer",      "Test Banner",
                             "Test Permpicker", "Test Bolt",        "Test Pol",          "Test Handputter",
                             "Test Graveback",  "Test Sweep",       "Test Purge",        "Test Tgtpurge",
                             "Test Tgthand",    "Test Barepicker",  "Test Digpicker",    "Test Landchooser",
                             "Test Randomizer", "Test Repeater",    "Test Random Charm", "Test Random Target Charm",
                             "Test Min Charm",  "Test Freechooser", "Test Handshower",   "Test Bad Number",
                             "Test Ent Pick"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ActivateAbilityTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class ChooseTest : public ActivateAbilityTest
{
protected:
    /// Activates ability @p index of @p card and resolves its token; returns the resolve's events.
    Response::ResponseCode run(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage activated;
        const auto rcAct = players[0]->cmdActivateAbility(cmd, rc, activated);
        EXPECT_EQ(rcAct, Response::RespOk) << reasonOf(activated, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
        Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(token->getId());
        return players[0]->cmdResolveCard(resolveCmd, rc, ges);
    }

    /// Resolves a spell already on the stack.
    Response::ResponseCode resolveSpell(Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Brings the first card called @p name from the library to hand, then to the battlefield with a client's
    /// Command_MoveCard, so the server's enters hook runs. Returns the card on the battlefield.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_Card *inHand = nullptr;
        for (int i = 0; i < deck->getCards().size() && !inHand; ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                inHand = zone(player, ZoneNames::HAND)->getCards().last();
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        lastMove = std::make_unique<GameEventStorage>();
        ResponseContainer moveRc(0);
        EXPECT_EQ(player->processGameCommand(command, moveRc, *lastMove), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(inHand->getId());
    }

    std::unique_ptr<GameEventStorage> lastMove;

    Response::ResponseCode cancelPrompt(GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.set_cancel(true);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ChooseTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChooseType | Defined$ You | Type$ Creature | AILogic$ Foo")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChooseType | Type$ Card | InvalidTypes$ Creature")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChooseType | Type$ Basic Land")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChooseColor | Defined$ You | Exclude$ black")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChooseType | Type$ Creature | AtRandom$ True")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChooseType | Type$ Creature | AtRandom$ Maybe")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChooseType | Type$ Letter")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChooseColor | Defined$ Player | Random$ True")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("ChooseType")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("ChooseColor")), nullptr);
}

TEST_F(ChooseTest, ChoosingATypeStoresItAndUndoClearsIt)
{
    startGame();
    Server_Card *cave = put(players[0], QStringLiteral("Test Cave"));
    ASSERT_NE(cave, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(cave, 0, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_TRUE(cave->getChosenType().isEmpty()); // nothing changes until answered
    const int elf = pendingOptionIndex(game, QStringLiteral("Elf"));
    ASSERT_GE(elf, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(unsigned(elf), done), Response::RespOk);
    EXPECT_EQ(cave->getChosenType(), QStringLiteral("Elf"));
    EXPECT_TRUE(cave->getAnnotation().contains(QStringLiteral("Chosen: Elf")));
    ServerInfo_Card info;
    cave->getInfo(&info);
    EXPECT_EQ(info.chosen(), "Elf");

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(cave->getChosenType().isEmpty());
    EXPECT_FALSE(cave->getAnnotation().contains(QStringLiteral("Chosen:")));
}

TEST_F(ChooseTest, ARandomTypePickIsKeptForAReplan)
{
    startGame();
    CountingRng counting;
    rng = &counting;
    Server_Card *randomizer = put(players[0], QStringLiteral("Test Randomizer"));
    ASSERT_NE(randomizer, nullptr);
    // The number prompt makes the plan run again when it is answered: the type draw must not be made twice.
    GameEventStorage opened;
    ASSERT_EQ(run(randomizer, 0, opened), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(counting.calls, 1);
    GameEventStorage done;
    ASSERT_EQ(answer(0, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(counting.calls, 1) << "the replan reads the kept draw";
}

TEST_F(ChooseTest, EveryRepeatPassDrawsItsOwnRandomType)
{
    startGame();
    CountingRng counting;
    rng = &counting;
    Server_Card *repeater = put(players[0], QStringLiteral("Test Repeater"));
    ASSERT_NE(repeater, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(repeater, 0, ges), Response::RespOk);
    EXPECT_EQ(counting.calls, 2) << "each RepeatEach pass draws, instead of reusing the first pass's draw";
}

/// #1925: the random Charm's draw stays on the spell, so undo-and-redo picks the same mode again (CountingRng
/// returns a different value on every call, so a fresh draw would pick the other mode). The mode is announced.
TEST_F(ChooseTest, ARandomCharmKeepsItsModeAcrossUndo)
{
    startGame();
    CountingRng counting;
    rng = &counting;
    Server_Card *charm = put(players[0], QStringLiteral("Test Random Charm"), ZoneNames::STACK);
    ASSERT_NE(charm, nullptr);
    const int life = players[0]->getLifeTotal();
    GameEventStorage first;
    ASSERT_EQ(resolveSpell(charm, first), Response::RespOk);
    const int gained = players[0]->getLifeTotal() - life;
    EXPECT_EQ(gained, 1); // the first draw takes the first mode
    QStringList said;
    for (const auto *item : first.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameSay::ext)) {
            said.append(QString::fromStdString(event.GetExtension(Event_GameSay::ext).message()));
        }
    }
    ASSERT_EQ(said.size(), 1) << "the drawn mode is announced";
    EXPECT_TRUE(said.first().contains(QStringLiteral("at random")));

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    GameEventStorage second;
    ASSERT_EQ(resolveSpell(zone(players[0], ZoneNames::STACK)->getCards().last(), second), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + gained) << "the undone resolve kept its random mode";
    EXPECT_EQ(counting.calls, 1) << "the redo read the kept draw instead of drawing again";
}

/// #1925: with MinCharmNum$ below CharmNum$ the random count is drawn between the two (Forge's CharmEffect rule),
/// not always the most.
TEST_F(ChooseTest, ARandomCharmTakesACountBetweenMinCharmNumAndCharmNum)
{
    startGame();
    CountingRng counting;
    rng = &counting;
    Server_Card *charm = put(players[0], QStringLiteral("Test Min Charm"), ZoneNames::STACK);
    ASSERT_NE(charm, nullptr);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(charm, ges), Response::RespOk);
    // CountingRng: the count draw is 0 (the minimum, one mode), the mode draw is 1 (the second mode, +2 life).
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2) << "one mode ran; always taking the maximum would gain 3";
}

/// #1925: a random Charm never picks a mode with no legal target; with no creature anywhere only the life mode is
/// on offer (a wrong pick of the destroy mode would change no life and could refuse the resolve).
TEST_F(ChooseTest, ARandomCharmNeverPicksAModeWithNoLegalTarget)
{
    startGame();
    CountingRng counting;
    rng = &counting;
    Server_Card *charm = put(players[0], QStringLiteral("Test Random Target Charm"), ZoneNames::STACK);
    ASSERT_NE(charm, nullptr);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(charm, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);
}

/// #1925: an unbounded random number would draw from kMaxFree, an engine limit rather than a card rule; the server
/// refuses it with a gap instead of picking an arbitrary number.
TEST_F(ChooseTest, AnUnboundedRandomNumberIsRefused)
{
    startGame();
    Server_Card *chooser = put(players[0], QStringLiteral("Test Freechooser"));
    ASSERT_NE(chooser, nullptr);
    GameEventStorage ges;
    EXPECT_NE(run(chooser, 0, ges), Response::RespOk);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("random number")))
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
}

/// Autotrice/autotrice-web#410: the creature types on the chooser's own cards come first, most common first (Elf: Test
/// Elf and Test Pol), then the types one card has, then any other type, each group in the library's order.
TEST_F(ChooseTest, TheChoosersOwnCreatureTypesAreOfferedFirst)
{
    startGame();
    Server_Card *cave = put(players[0], QStringLiteral("Test Cave"));
    ASSERT_NE(cave, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(cave, 0, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    QStringList offered;
    for (const PromptOption &option : pending->spec.options) {
        offered.append(option.key);
    }
    const QStringList own = {"Elf", "Bear", "Construct", "Goblin", "Illusion", "Wizard"};
    ASSERT_GE(offered.size(), own.size()); // this library's only types are the deck's own
    EXPECT_EQ(offered.mid(0, own.size()), own);
    QStringList rest = server.library.creatureTypes();
    for (const QString &type : own) {
        rest.removeAll(type);
    }
    EXPECT_EQ(offered.mid(own.size()), rest);

    // Answering by the option's place in this list picks that type.
    const int elf = pendingOptionIndex(game, QStringLiteral("Elf"));
    EXPECT_EQ(elf, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(unsigned(elf), done), Response::RespOk);
    EXPECT_EQ(cave->getChosenType(), QStringLiteral("Elf"));
}

TEST_F(ChooseTest, ColorAndTypeAreKeptSeparately)
{
    startGame();
    Server_Card *cave = put(players[0], QStringLiteral("Test Cave"));
    GameEventStorage ges;
    ASSERT_EQ(run(cave, 1, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(3, done), Response::RespOk); // White, Blue, Red, Green: black is excluded
    EXPECT_EQ(cave->getChosenColor(), QStringLiteral("Green"));
    EXPECT_TRUE(cave->getChosenType().isEmpty());
    GameEventStorage ges2;
    ASSERT_EQ(run(cave, 2, ges2), Response::RespOk); // one option: no question
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(cave->chosenSummary(), QStringLiteral("Elf, Green"));
}

TEST_F(ChooseTest, TheChoiceClearsWhenTheCardLeavesTheBattlefield)
{
    startGame();
    Server_Card *cave = put(players[0], QStringLiteral("Test Cave"));
    GameEventStorage ges;
    ASSERT_EQ(run(cave, 2, ges), Response::RespOk);
    ASSERT_EQ(cave->getChosenType(), QStringLiteral("Elf"));
    CardToMove move;
    move.set_card_id(cave->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_TRUE(cave->getChosenType().isEmpty());
}

TEST_F(ChooseTest, ChosenTypeSelectorReadsTheSourcesChoice)
{
    rules::CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature"), QStringLiteral("Elf")};
    const rules::ValidSelector selector = rules::ValidSelector::parse(QStringLiteral("Creature.ChosenType"));
    EXPECT_TRUE(selector.isSupported());
    EXPECT_EQ(selector.matches(facts), rules::Match::Unknown); // built without a source
    facts.sourceChosenKnown = true;
    EXPECT_EQ(selector.matches(facts), rules::Match::No); // nothing chosen
    facts.sourceChosenType = QStringLiteral("Elf");
    EXPECT_EQ(selector.matches(facts), rules::Match::Yes);
    facts.sourceChosenType = QStringLiteral("Bear");
    EXPECT_EQ(selector.matches(facts), rules::Match::No);
    EXPECT_TRUE(rules::ValidSelector::parse(QStringLiteral("Creature.ChosenColor")).isSupported()); // CHOSEN-STATE
}

TEST_F(ChooseTest, AStaticReadsTheChosenType)
{
    startGame();
    Server_Card *elf = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *cave = put(players[0], QStringLiteral("Test Cave"));
    ASSERT_TRUE(elf && bear && cave);
    GameEventStorage ges;
    ASSERT_EQ(run(cave, 2, ges), Response::RespOk);
    ASSERT_EQ(cave->getChosenType(), QStringLiteral("Elf"));
    GameEventStorage recompute;
    recomputePtStatics(game, server.library, recompute);
    EXPECT_EQ(elf->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2")); // a Bear is not an Elf: printed 2/2, no bonus
}

TEST_F(ChooseTest, EntersChoiceAsksAsTheCardEntersAndStaticsReadIt)
{
    startGame();
    Server_Card *elf = enter(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear = enter(players[0], QStringLiteral("Test Bear"));
    ASSERT_TRUE(elf && bear);
    Server_Card *adaptive = enter(players[0], QStringLiteral("Test Adaptive"));
    ASSERT_NE(adaptive, nullptr);
    ASSERT_NE(pendingId(), 0u); // asked as it entered, by a hand move
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    EXPECT_TRUE(adaptive->getChosenType().isEmpty());
    GameEventStorage before;
    recomputePtStatics(game, server.library, before);
    EXPECT_EQ(elf->getPT(), QStringLiteral("1/1")); // the static is inactive until a type is chosen

    const int elfIndex = pendingOptionIndex(game, QStringLiteral("Elf"));
    ASSERT_GE(elfIndex, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(unsigned(elfIndex), done), Response::RespOk);
    EXPECT_EQ(adaptive->getChosenType(), QStringLiteral("Elf"));
    EXPECT_TRUE(adaptive->getAnnotation().contains(QStringLiteral("Chosen: Elf")));
    GameEventStorage recompute;
    recomputePtStatics(game, server.library, recompute);
    EXPECT_EQ(elf->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2")); // printed, no bonus

    ASSERT_EQ(undoResolve(), Response::RespOk); // one undo unit
    EXPECT_TRUE(adaptive->getChosenType().isEmpty());
}

TEST_F(ChooseTest, EntersChoiceOfAColor)
{
    startGame();
    Server_Card *hue = enter(players[0], QStringLiteral("Test Hue"));
    ASSERT_NE(hue, nullptr);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 4); // black is excluded
    GameEventStorage done;
    ASSERT_EQ(answer(3, done), Response::RespOk);
    EXPECT_EQ(hue->getChosenColor(), QStringLiteral("Green"));
    EXPECT_TRUE(hue->getChosenType().isEmpty());
}

TEST_F(ChooseTest, EntersLandTypeChoiceOffersTheLibrariesLandTypes)
{
    startGame();
    Server_Card *chooser = enter(players[0], QStringLiteral("Test Landchooser"));
    ASSERT_NE(chooser, nullptr);
    ASSERT_NE(pendingId(), 0u) << "land types are a real list, not a one-option placeholder";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
    const int forest = pendingOptionIndex(game, QStringLiteral("Forest"));
    ASSERT_GE(forest, 0) << "Forest is a land type of the library";
    GameEventStorage done;
    ASSERT_EQ(answer(unsigned(forest), done), Response::RespOk);
    EXPECT_EQ(chooser->getChosenType(), QStringLiteral("Forest"));
}

TEST_F(ChooseTest, DecliningLeavesTheCardWithNoChoice)
{
    startGame();
    Server_Card *adaptive = enter(players[0], QStringLiteral("Test Adaptive"));
    ASSERT_NE(adaptive, nullptr);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage done;
    ASSERT_EQ(cancelPrompt(done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(adaptive->getChosenType().isEmpty());
    EXPECT_NE(adaptive->getZone(), nullptr);
    EXPECT_EQ(adaptive->getZone()->getName(), QString(ZoneNames::TABLE)); // it stays in play
}

TEST_F(ChooseTest, EntersChoiceOfOneIsTakenWithoutAsking)
{
    startGame();
    Server_Card *solo = enter(players[0], QStringLiteral("Test Solo"));
    ASSERT_NE(solo, nullptr);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_EQ(solo->getChosenType(), QStringLiteral("Elf"));
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(solo->getChosenType().isEmpty());
}

TEST_F(ChooseTest, EntersChoiceStaysManualWhenItCannotBeRead)
{
    startGame();
    Server_Card *fancy = enter(players[0], QStringLiteral("Test Fancy"));
    ASSERT_NE(fancy, nullptr);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_FALSE(reasonOf(*lastMove, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    // T8-157: a choice of a player is read now (see t8_157_rest_of_persist_chosen_player_on_permanent_test): asked.
    Server_Card *other = enter(players[0], QStringLiteral("Test Player"));
    ASSERT_NE(other, nullptr);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickPlayer);
    EXPECT_TRUE(reasonOf(*lastMove, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
}

TEST_F(ChooseTest, EntersChoiceDoesNothingWithAutomationOff)
{
    startGame(false);
    Server_Card *adaptive = enter(players[0], QStringLiteral("Test Adaptive"));
    ASSERT_NE(adaptive, nullptr);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(adaptive->getChosenType().isEmpty());
    EXPECT_TRUE(noticesOf(*lastMove, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
}

TEST_F(ChooseTest, EntersChoiceSpecReadsOnlyTheSupportedShape)
{
    using rules::EtbChooseSpec;
    rules::CardFace face;
    face.svars.insert("A", "DB$ ChooseColor | Defined$ You");
    face.svars.insert("B", "DB$ ChooseColor | Defined$ Player.Opponent");
    face.svars.insert("C", "DB$ ChoosePlayer | Defined$ You");
    EXPECT_TRUE(EtbChooseSpec::parseLine("ETBReplacement:Other:A", face).isReadable());
    EXPECT_FALSE(EtbChooseSpec::parseLine("ETBReplacement:Other:B", face).isReadable());
    EXPECT_FALSE(EtbChooseSpec::parseLine("ETBReplacement:Other:A:Optional", face).isReadable());
    EXPECT_TRUE(EtbChooseSpec::parseLine("ETBReplacement:Other:C", face).isReadable()); // T8-157: a player choice
    face.svars.insert("D", "DB$ ChoosePlayer | Defined$ You | Choices$ Player.withMostLife");
    EXPECT_FALSE(EtbChooseSpec::parseLine("ETBReplacement:Other:D", face).isReadable());
    EXPECT_FALSE(EtbChooseSpec::parseLine("ETBReplacement:Copy:A", face).present);
}

// #4337: "As this enters, choose <one of these names>" keeps only the name.
TEST_F(ChooseTest, EntersNamedModeSpecReadsOnlyTheSupportedShape)
{
    using rules::EtbChooseSpec;
    rules::CardFace face;
    face.svars.insert("North", "DB$ Nothing | SpellDescription$ North");
    face.svars.insert("South", "DB$ Nothing | SpellDescription$ South");
    face.svars.insert("Gain", "DB$ GainLife | Defined$ You | LifeAmount$ 1");
    const auto read = [&face](const char *choice) {
        face.svars.insert("Pick", choice);
        return EtbChooseSpec::parseLine("ETBReplacement:Other:Pick", face);
    };
    const EtbChooseSpec plain = read("DB$ GenericChoice | Choices$ North,South | Defined$ You | SetChosenMode$ True | "
                                     "ShowChoice$ ExceptSelf | AILogic$ North | SpellDescription$ choose");
    EXPECT_TRUE(plain.isReadable());
    EXPECT_EQ(plain.modeSvars, QStringList({"North", "South"}));
    EXPECT_TRUE(plain.branchSvars.isEmpty());
    // Another chooser, a branch that does something, a missing branch, one choice, an unread key: by hand.
    for (const char *odd : {"DB$ GenericChoice | Choices$ North,South | Defined$ Opponent | SetChosenMode$ True",
                            "DB$ GenericChoice | Choices$ North,Gain | SetChosenMode$ True",
                            "DB$ GenericChoice | Choices$ North,Missing | SetChosenMode$ True",
                            "DB$ GenericChoice | Choices$ North | SetChosenMode$ True",
                            "DB$ GenericChoice | Choices$ North,South | SetChosenMode$ True | AtRandom$ True"}) {
        const EtbChooseSpec spec = read(odd);
        EXPECT_TRUE(spec.present) << odd;
        EXPECT_FALSE(spec.isReadable()) << odd;
    }
    // Without SetChosenMode$ nothing is kept as a mode: the choice is still an enter choice, so it is refused.
    const EtbChooseSpec noMode = read("DB$ GenericChoice | Choices$ North,South");
    EXPECT_TRUE(noMode.present);
    EXPECT_FALSE(noMode.isReadable());
    EXPECT_TRUE(noMode.unsupported.contains(QStringLiteral("etbchoose:mode-param")));
}

// #4359: every Choose*/GenericChoice ETBReplacement:Other line is present, readable or refused (never skipped);
// non-choice enter replacements stay outside this spec.
TEST_F(ChooseTest, UnreadEnterChoicesStayPresentWithAReason)
{
    using rules::EtbChooseSpec;
    rules::CardFace face;
    face.svars.insert("North", "DB$ Nothing");
    face.svars.insert("South", "DB$ Nothing");
    const QList<QPair<QString, QString>> unreads = {
        {"DB$ ChooseNumber | Min$ 1 | Max$ 5 | Bogus$ 1", "etbchoose:number-param"},
        {"DB$ ChooseNumber | Min$ 1 | Max$ 5 | Secretly$ True", "etbchoose:number-secret"},
        {"DB$ ChooseNumber | Min$ 1 | Max$ 5 | Defined$ Player.Opponent", "etbchoose:chooser"},
        {"DB$ ChooseNumber | Min$ 5 | Max$ 1 | Defined$ You", "etbchoose:choosenumber:range"},
        {"DB$ ChooseNumber | Random$ True | Defined$ You", "etbchoose:number-random"},
        {"DB$ ChooseEvenOdd | Defined$ You | Bogus$ 1", "etbchoose:evenodd-param"},
        {"DB$ ChooseEvenOdd | Defined$ Opponent", "etbchoose:chooser"},
        {"DB$ ChooseDirection | Bogus$ 1", "etbchoose:direction-param"},
        {"DB$ ChooseDirection | Defined$ Opponent", "etbchoose:chooser"},
        {"DB$ GenericChoice | Choices$ North,South", "etbchoose:mode-param"},
        {"DB$ GenericChoice | Choices$ North,South | Defined$ Opponent | SetChosenMode$ True",
         "etbchoose:chooser"},
        {"DB$ GenericChoice | Choices$ North | SetChosenMode$ True", "etbchoose:mode-choices"},
        {"DB$ ChooseCard | Defined$ You | Choices$ Creature.YouCtrl", "etbchoose:unsupported"},
        {"DB$ ChooseColor | Defined$ You | Random$ True", "etbchoose:color-random"}};
    face.svars.insert("Pick", QString());
    for (const auto &[link, reason] : unreads) {
        face.svars.insert("Pick", link);
        const EtbChooseSpec spec = EtbChooseSpec::parseLine(QStringLiteral("ETBReplacement:Other:Pick"), face);
        EXPECT_TRUE(spec.present) << link.toStdString();
        EXPECT_FALSE(spec.isReadable()) << link.toStdString();
        EXPECT_TRUE(spec.unsupported.contains(reason)) << link.toStdString();
    }
    face.svars.insert("Pick", "DB$ ChooseColor | Defined$ You");
    const EtbChooseSpec variant =
        EtbChooseSpec::parseLine(QStringLiteral("ETBReplacement:Other:Pick:Optional"), face);
    EXPECT_TRUE(variant.present);
    EXPECT_FALSE(variant.isReadable());
    EXPECT_TRUE(variant.unsupported.contains(QStringLiteral("etbchoose:variant")));
    face.svars.insert("Put", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | ETB$ True");
    face.svars.insert("Die", "DB$ RollDice | Sides$ 6 | ResultSVar$ R");
    face.svars.insert("Tap", "DB$ Tap | Defined$ Self | ETB$ True");
    for (const char *svar : {"Put", "Die", "Tap"}) {
        EXPECT_FALSE(EtbChooseSpec::parseLine(QStringLiteral("ETBReplacement:Other:%1").arg(svar), face).present)
            << svar;
    }
    // A choice after a leading link (Alhammarret's RevealHand -> NameCard) or a comma list of counter types
    // (Boot Nipper) is still an enter choice: present, with a reason so the enter path refuses it.
    face.svars.insert("RevealFirst",
                      "DB$ RevealHand | Defined$ Player.Opponent | RememberRevealed$ True | SubAbility$ HiddenName");
    face.svars.insert("HiddenName", "DB$ NameCard | Defined$ You | ValidCards$ Card.nonLand");
    face.svars.insert("CounterChoice",
                      "DB$ PutCounter | ETB$ True | CounterType$ Deathtouch,Lifelink");
    const EtbChooseSpec chained =
        EtbChooseSpec::parseLine(QStringLiteral("ETBReplacement:Other:RevealFirst"), face);
    EXPECT_TRUE(chained.present);
    EXPECT_FALSE(chained.isReadable());
    EXPECT_TRUE(chained.unsupported.contains(QStringLiteral("etbchoose:subability-choice")));
    const EtbChooseSpec counterList =
        EtbChooseSpec::parseLine(QStringLiteral("ETBReplacement:Other:CounterChoice"), face);
    EXPECT_TRUE(counterList.present);
    EXPECT_FALSE(counterList.isReadable());
    EXPECT_TRUE(counterList.unsupported.contains(QStringLiteral("etbchoose:counter-choice")));
}

TEST_F(ChooseTest, UnreadEnterChoicesAreRefusedWithANoticeAndNotShownAsAutomated)
{
    startGame();
    const auto found = server.library.find(QStringLiteral("Test Bad Number"));
    ASSERT_TRUE(found);
    const rules::CardFace &face = found.script->faces.first();
    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines.first().recognised);
    EXPECT_FALSE(support.keywordLines.first().parsed);
    EXPECT_FALSE(support.keywordLines.first().reasons.isEmpty());
    EXPECT_FALSE(rules::keywordGaps(face, support).isEmpty());

    Response_CardSupport out;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Bad Number"), QString(), out));
    EXPECT_NE(out.status(), Response_CardSupport::AUTOMATED);

    Server_Card *bad = enter(players[0], QStringLiteral("Test Bad Number"));
    ASSERT_NE(bad, nullptr);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_FALSE(reasonOf(*lastMove, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bad));

    Server_Card *pick = enter(players[0], QStringLiteral("Test Ent Pick"));
    ASSERT_NE(pick, nullptr);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_FALSE(reasonOf(*lastMove, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
}

TEST_F(ChooseTest, CreatureTypesComeFromTheCardScripts)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const QList<QPair<QString, QString>> files = {
        {"a.txt", "Name:Alpha\nManaCost:1\nTypes:Legendary Artifact Creature Golem Wizard\nPT:1/1\n"},
        {"b.txt", "Name:Beta\nManaCost:1\nTypes:Kindred Sorcery Goblin\n"},
        {"c.txt", "Name:Gamma\nManaCost:1\nTypes:Enchantment Aura\n"},
        {"d.txt", "Name:Delta\nManaCost:1\nTypes:Basic Land Forest\n"},
    };
    for (const auto &[name, text] : files) {
        QFile f(dir.filePath(name));
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        f.write(text.toUtf8());
    }
    rules::CardScriptLibrary library;
    EXPECT_EQ(library.creatureTypes(), QStringList{});
    EXPECT_EQ(library.index(dir.path()), 4);
    EXPECT_EQ(library.creatureTypes(), (QStringList{"Goblin", "Golem", "Wizard"}));

    // Without the list a creature-type choice is not offered; the other lists are fixed.
    const rules::ScriptAbility link = rules::ScriptAbility::parse("DB$ ChooseType | Type$ Creature");
    const QStringList none;
    EXPECT_EQ(rules::ChooseSpec::parse(link, &none).reasons,
              QStringList{QStringLiteral("choose:creature-types-unavailable")});
    const QStringList some = library.creatureTypes();
    EXPECT_EQ(rules::ChooseSpec::parse(link, &some).options, some);
    EXPECT_FALSE(
        rules::ChooseSpec::parse(rules::ScriptAbility::parse("DB$ ChooseType | Type$ Card"), &none).options.isEmpty());
}

// --- CHOSEN-STATE -----------------------------------------------------------------------------------------------

class ChosenStateTest : public ChooseTest
{
protected:
    /// Moves the first card called @p name from the library to the hand.
    Server_Card *toHand(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                return zone(player, ZoneNames::HAND)->getCards().last();
            }
        }
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Activates ability @p index of @p card, aims its arrow at @p target (a player) when given, and resolves it.
    Response::ResponseCode runTargetingPlayer(Server_Card *card, Server_Player *target, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage activated;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
        Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
        if (target) {
            Command_CreateArrow arrow; // no target zone: the arrow names the player
            arrow.set_start_player_id(players[0]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(token->getId());
            arrow.set_target_player_id(target->getPlayerId());
            GameEventStorage arrowEvents;
            EXPECT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        }
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(token->getId());
        return players[0]->cmdResolveCard(resolveCmd, rc, ges);
    }

    /// Answers the pending pick with the option for @p card.
    Response::ResponseCode pick(const Server_Card *card, GameEventStorage &ges)
    {
        const auto &options = game->getPendingResolve()->spec.options;
        for (int i = 0; i < options.size(); ++i) {
            if (options[i].cardId == card->getId()) {
                return answer(unsigned(i), ges);
            }
        }
        ADD_FAILURE() << "no option for " << card->getName().toStdString();
        return Response::RespContextError;
    }

    /// Resolves @p card's ability @p index, answering a pick (if any) with @p choice.
    void runPicking(Server_Card *card, int index, const Server_Card *choice)
    {
        GameEventStorage ges;
        ASSERT_EQ(run(card, index, ges), Response::RespOk);
        if (pendingId() != 0) {
            GameEventStorage done;
            ASSERT_EQ(pick(choice, done), Response::RespOk);
        }
        ASSERT_EQ(pendingId(), 0u);
        EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty())
            << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    }

    /// A monstrous creature with a chosen type and colour, chosen and imprinted cards leaves the battlefield through
    /// @p removerName's ability and comes back with undo: all of it must survive.
    void checkUndoRestoresRules(const QString &removerName)
    {
        startGame();
        Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
        Server_Card *elf = put(players[0], QStringLiteral("Test Elf"));
        Server_Card *remover = put(players[0], removerName);
        ASSERT_TRUE(bear && elf && remover);
        bear->setMonstrous(true);
        bear->setChosenType(QStringLiteral("Bear"));
        bear->setChosenColor(QStringLiteral("Green"));
        bear->setChosenCards({elf});
        bear->setImprintedCards({elf});
        bear->setEtbCountersApplied(true);
        const int bearId = bear->getId();

        runPicking(remover, 0, bear);
        EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bearId), nullptr); // it left the battlefield

        ASSERT_EQ(undoResolve(), Response::RespOk);
        Server_Card *back = nullptr;
        for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (c->getName() == QStringLiteral("Test Bear")) {
                back = c;
            }
        }
        ASSERT_NE(back, nullptr);
        EXPECT_TRUE(back->isMonstrous());
        EXPECT_EQ(back->getChosenType(), QStringLiteral("Bear"));
        EXPECT_EQ(back->getChosenColor(), QStringLiteral("Green"));
        ASSERT_EQ(back->getImprintedCards().size(), 1);
        EXPECT_EQ(back->getImprintedCards().first(), elf);
        ASSERT_EQ(back->getChosenCards().size(), 1);
        EXPECT_EQ(back->getChosenCards().first(), elf);
        EXPECT_TRUE(back->getEtbCountersApplied());
        ServerInfo_Card info;
        back->getInfo(&info);
        EXPECT_EQ(info.chosen(), "Bear, Green");
    }
};

TEST_F(ChosenStateTest, RulesReadTheNewForms)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature.YouCtrl | Mandatory$ True"))
                    .isEmpty());
    // No Choices$: the whole zone is the pool (Forge's fallback).
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | ChoiceZone$ Graveyard | Mandatory$ True")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature | ChoiceZone$ Library")).isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature | ChoiceZone$ Hand")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature | ChoiceZone$ Hand | ChoiceController$ Opponent"))
            .isEmpty());
    // J6a: every player (or opponent) may choose in turn; other player words stay manual
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | Defined$ Player | Choices$ Creature")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | Defined$ Opponent | Choices$ Creature | "
                                                      "ControlledByPlayer$ Chooser | Mandatory$ True"))
                    .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | Defined$ TriggeredPlayer | Choices$ Creature"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | Defined$ Player | Choices$ Creature | "
                                                       "ControlledByPlayer$ You"))
                     .isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Destroy | Defined$ ChosenCard")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | "
                                                      "ChangeType$ Creature | ChangeNum$ 1 | Imprint$ True"))
                    .isEmpty());
    EXPECT_TRUE(checkAbilityLink(
                    ScriptAbility::parse("DB$ ChangeZone | Defined$ Imprinted | Origin$ Exile | Destination$ Hand"))
                    .isEmpty());

    rules::CardFacts green;
    green.types = {QStringLiteral("Creature")};
    green.colorsKnown = true;
    green.colors = {QStringLiteral("green")};
    green.sourceChosenKnown = true;
    green.sourceChosenColor = QStringLiteral("Green");
    const rules::ValidSelector chosen = rules::ValidSelector::parse(QStringLiteral("Creature.ChosenColor"));
    ASSERT_TRUE(chosen.isSupported());
    EXPECT_EQ(chosen.matches(green), rules::Match::Yes);
    green.sourceChosenColor = QStringLiteral("Red");
    EXPECT_EQ(chosen.matches(green), rules::Match::No);
    green.colorsKnown = false;
    EXPECT_EQ(chosen.matches(green), rules::Match::Unknown);

    QStringList colors;
    EXPECT_TRUE(rules::faceColors(QString(), QStringLiteral("1 R G"), colors));
    EXPECT_EQ(colors.join(QLatin1Char(',')).toLower(), QStringLiteral("red,green"));
}

TEST_F(ChosenStateTest, ImprintedCardIsKeptAndReadBackAndUndone)
{
    startGame();
    Server_Card *mox = put(players[0], QStringLiteral("Test Mox"));
    Server_Card *elf = toHand(players[0], QStringLiteral("Test Elf"));
    ASSERT_TRUE(mox && elf);
    runPicking(mox, 0, elf);
    EXPECT_EQ(elf->getZone()->getName(), QString(ZoneNames::EXILE));
    ASSERT_EQ(mox->getImprintedCards().size(), 1);
    EXPECT_EQ(mox->getImprintedCards().first()->getName(), QStringLiteral("Test Elf"));

    ASSERT_EQ(undoResolve(), Response::RespOk); // the exile and the imprint are one unit
    EXPECT_TRUE(mox->getImprintedCards().isEmpty());
    EXPECT_EQ(elf->getZone()->getName(), QString(ZoneNames::HAND));

    runPicking(mox, 0, elf);
    mox->setTapped(false);
    Server_Card *exiled = mox->getImprintedCards().value(0);
    ASSERT_NE(exiled, nullptr);
    runPicking(mox, 1, nullptr); // Defined$ Imprinted reads the card back from exile
    EXPECT_EQ(exiled->getZone()->getName(), QString(ZoneNames::HAND));
}

TEST_F(ChosenStateTest, ImprintClearsWhenTheSourceLeaves)
{
    startGame();
    Server_Card *mox = put(players[0], QStringLiteral("Test Mox"));
    Server_Card *elf = toHand(players[0], QStringLiteral("Test Elf"));
    ASSERT_TRUE(mox && elf);
    runPicking(mox, 0, elf);
    ASSERT_EQ(mox->getImprintedCards().size(), 1);
    mox->resetState();
    EXPECT_TRUE(mox->getImprintedCards().isEmpty());
}

TEST_F(ChosenStateTest, ChosenCardIsReadByTheNextLinkAndUndone)
{
    startGame();
    Server_Card *elf = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *picker = put(players[0], QStringLiteral("Test Picker"));
    ASSERT_TRUE(elf && bear && picker);
    GameEventStorage ges;
    ASSERT_EQ(run(picker, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    GameEventStorage done;
    ASSERT_EQ(pick(bear, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), nullptr); // destroyed
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(elf->getId()), nullptr);
    EXPECT_EQ(picker->getChosenCards().size(), 1);

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(picker->getChosenCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 3);
}

TEST_F(ChosenStateTest, AtRandomChoiceIsDrawnByTheServerWithoutAPromptAndUndone)
{
    startGame();
    Server_Card *elf = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *dicer = put(players[0], QStringLiteral("Test Dicer"));
    ASSERT_TRUE(elf && bear && dicer);
    GameEventStorage ges;
    ASSERT_EQ(run(dicer, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    EXPECT_EQ(pendingId(), 0u); // nobody was asked
    // the lowest test RNG ranks every card alike, so the first candidate is the draw
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(elf->getId()), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    ASSERT_EQ(dicer->getChosenCards().size(), 1);

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(dicer->getChosenCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 3);
}

// CARD-STATE-LIFECYCLE: undo puts the whole rules state back, not only the copy.
TEST_F(ChosenStateTest, UndoRestoresTheFullRulesStateAfterDestroy)
{
    checkUndoRestoresRules(QStringLiteral("Test Picker"));
}

TEST_F(ChosenStateTest, UndoRestoresTheFullRulesStateAfterBounce)
{
    checkUndoRestoresRules(QStringLiteral("Test Bouncer"));
}

::testing::AssertionResult passes(const char *, const ::testing::AssertionResult &result)
{
    return result;
}

/// Answers the pending prompt as the player it is addressed to with the option for @p card.
Response::ResponseCode
pickAsResponder(Server_Game *game, Server_Player *const *players, const Server_Card *card, GameEventStorage &ges)
{
    const auto *pending = game->getPendingResolve();
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == card->getId() &&
            pending->spec.options[i].playerId == card->getZone()->getPlayer()->getPlayerId()) {
            Command_PromptResponse cmd;
            cmd.set_prompt_id(pending->promptId);
            cmd.add_option(unsigned(i));
            ResponseContainer rc(0);
            for (int p = 0; p < 2; ++p) {
                if (players[p]->getPlayerId() == pending->responderId) {
                    return players[p]->cmdPromptResponse(cmd, rc, ges);
                }
            }
        }
    }
    ADD_FAILURE() << "no option for " << card->getName().toStdString();
    return Response::RespContextError;
}

::testing::AssertionResult pickedOk(Server_Game *game, Server_Player *const *players, const Server_Card *card)
{
    GameEventStorage ges;
    const Response::ResponseCode code = pickAsResponder(game, players, card, ges);
    if (code == Response::RespOk) {
        return ::testing::AssertionSuccess();
    }
    const auto notices = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
    return ::testing::AssertionFailure() << "pick refused (" << int(code)
                                         << "): " << (notices.isEmpty() ? std::string() : notices.first().reason());
}

TEST_F(ChosenStateTest, EveryPlayerChoosesTheirOwnCreatureInTurnOrder)
{
    startGame();
    Server_Card *sweep = put(players[0], QStringLiteral("Test Sweep"));
    Server_Card *elf0 = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear0 = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *elf1 = put(players[1], QStringLiteral("Test Elf"));
    Server_Card *bear1 = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(sweep && elf0 && bear0 && elf1 && bear1);
    GameEventStorage ges;
    ASSERT_EQ(run(sweep, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_NE(pendingId(), 0u);
    // the first chooser is the active player and sees only their own creatures
    const int first = game->getActivePlayer();
    EXPECT_EQ(game->getPendingResolve()->responderId, first);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    for (const auto &option : game->getPendingResolve()->spec.options) {
        EXPECT_EQ(option.playerId, first);
    }
    Server_Player *firstPlayer = players[0]->getPlayerId() == first ? players[0] : players[1];
    Server_Player *secondPlayer = firstPlayer == players[0] ? players[1] : players[0];
    const auto cardOf = [&](Server_Player *owner, const QString &name) {
        for (Server_Card *card : zone(owner, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return static_cast<Server_Card *>(nullptr);
    };
    ASSERT_PRED_FORMAT1(passes, pickedOk(game, players, cardOf(firstPlayer, QStringLiteral("Test Elf"))));
    // then the next player answers their own prompt
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, secondPlayer->getPlayerId());
    for (const auto &option : game->getPendingResolve()->spec.options) {
        EXPECT_EQ(option.playerId, secondPlayer->getPlayerId());
    }
    ASSERT_PRED_FORMAT1(passes, pickedOk(game, players, cardOf(secondPlayer, QStringLiteral("Test Bear"))));
    ASSERT_EQ(pendingId(), 0u);
    // each player kept only the creature they chose
    EXPECT_NE(cardOf(firstPlayer, QStringLiteral("Test Elf")), nullptr);
    EXPECT_EQ(cardOf(firstPlayer, QStringLiteral("Test Bear")), nullptr);
    EXPECT_NE(cardOf(secondPlayer, QStringLiteral("Test Bear")), nullptr);
    EXPECT_EQ(cardOf(secondPlayer, QStringLiteral("Test Elf")), nullptr);
    EXPECT_EQ(sweep->getChosenCards().size(), 2);

    // the whole resolve undoes as one unit
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 3);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_TRUE(sweep->getChosenCards().isEmpty());
}

TEST_F(ChosenStateTest, OnlyOpponentsChooseWhenDefinedIsOpponent)
{
    startGame();
    Server_Card *purge = put(players[0], QStringLiteral("Test Purge"));
    Server_Card *elf0 = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear0 = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *elf1 = put(players[1], QStringLiteral("Test Elf"));
    Server_Card *bear1 = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(purge && elf0 && bear0 && elf1 && bear1);
    GameEventStorage ges;
    ASSERT_EQ(run(purge, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_PRED_FORMAT1(passes, pickedOk(game, players, elf1));
    ASSERT_EQ(pendingId(), 0u);
    // the caster's own creatures are untouched, the opponent keeps only the chosen one
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 3);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(elf1->getId()), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bear1->getId()), nullptr);
}

TEST_F(ChosenStateTest, AChooserWithOneCreatureIsNotAsked)
{
    startGame();
    Server_Card *sweep = put(players[0], QStringLiteral("Test Sweep"));
    Server_Card *elf0 = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *elf1 = put(players[1], QStringLiteral("Test Elf"));
    Server_Card *bear1 = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(sweep && elf0 && elf1 && bear1);
    GameEventStorage ges;
    ASSERT_EQ(run(sweep, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_NE(pendingId(), 0u); // only the player with two creatures is asked
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_PRED_FORMAT1(passes, pickedOk(game, players, bear1));
    ASSERT_EQ(pendingId(), 0u);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(elf0->getId()), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(elf1->getId()), nullptr);
}

TEST_F(ChosenStateTest, ChooseCardAmountIsCountedWhenItResolves)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.OppCtrl")}};
    const ScriptAbility amountX = ScriptAbility::parse("DB$ ChooseCard | Choices$ Creature | Amount$ X");
    EXPECT_FALSE(rules::ChooseCardSpec::parse(amountX, &svars).amountExpr.isEmpty());
    EXPECT_TRUE(rules::ChooseCardSpec::parse(amountX, &svars).reasons.isEmpty());
    EXPECT_FALSE(rules::ChooseCardSpec::parse(amountX).reasons.isEmpty()); // no SVars to read X from

    startGame();
    Server_Card *culler = put(players[0], QStringLiteral("Test Culler"));
    Server_Card *elf0 = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear0 = put(players[0], QStringLiteral("Test Bear"));
    put(players[1], QStringLiteral("Test Goblin"));
    ASSERT_TRUE(culler && elf0 && bear0);
    GameEventStorage ges;
    ASSERT_EQ(run(culler, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_NE(pendingId(), 0u);
    // one opposing creature: choose exactly one of the two
    const auto &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.options.size(), 2);
    EXPECT_EQ(spec.max, 1);
    ASSERT_PRED_FORMAT1(passes, pickedOk(game, players, bear0));
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(elf0->getId()), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(bear0->getId()), nullptr);
}

TEST_F(ChosenStateTest, ChooseCardFromHandOffersOnlyTheChoosersHand)
{
    startGame();
    Server_Card *handpicker = put(players[0], QStringLiteral("Test Handpicker"));
    Server_Card *onTable = put(players[0], QStringLiteral("Test Goblin"));
    Server_Card *elf = toHand(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear = toHand(players[0], QStringLiteral("Test Bear"));
    toHand(players[1], QStringLiteral("Test Goblin"));
    ASSERT_TRUE(handpicker && onTable && elf && bear);
    GameEventStorage ges;
    ASSERT_EQ(run(handpicker, 0, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    const auto &options = game->getPendingResolve()->spec.options;
    ASSERT_EQ(options.size(), 2);
    for (const auto &option : options) {
        EXPECT_EQ(option.zoneName, QString(ZoneNames::HAND));
        EXPECT_EQ(option.playerId, players[0]->getPlayerId());
    }
    GameEventStorage done;
    ASSERT_EQ(pick(bear, done), Response::RespOk) << reasonOf(done, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_EQ(handpicker->getChosenCards().size(), 1);
    EXPECT_EQ(handpicker->getChosenCards().first(), bear);
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(handpicker->getChosenCards().isEmpty());
}

// #2989: `Reveal$ True` shows the card picked from the hand to everyone, and only that card.
TEST_F(ChosenStateTest, HandChoiceRevealsOnlyThePick)
{
    startGame();
    Server_Card *shower = put(players[0], QStringLiteral("Test Handshower"));
    toHand(players[0], QStringLiteral("Test Elf"));
    toHand(players[0], QStringLiteral("Test Bear"));
    // toHand puts the card at the front of the hand and returns the last one, so the bear is looked up by name.
    const Server_Card *bear = nullptr;
    for (const Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        bear = card->getName() == QStringLiteral("Test Bear") ? card : bear;
    }
    ASSERT_TRUE(shower && bear);
    GameEventStorage ges;
    ASSERT_EQ(run(shower, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage done;
    ASSERT_EQ(pick(bear, done), Response::RespOk) << reasonOf(done, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    int shownToOthers = 0;
    for (const GameEventStorageItem *item : done.getGameEventList()) {
        if (!item->getGameEvent().HasExtension(Event_RevealCards::ext) ||
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            continue;
        }
        const Event_RevealCards &reveal = item->getGameEvent().GetExtension(Event_RevealCards::ext);
        ++shownToOthers;
        EXPECT_EQ(reveal.other_player_id(), -1);
        ASSERT_EQ(reveal.cards_size(), 1);
        EXPECT_EQ(reveal.cards(0).id(), bear->getId());
        EXPECT_EQ(QString::fromStdString(reveal.cards(0).name()), QStringLiteral("Test Bear"));
    }
    EXPECT_EQ(shownToOthers, 1);
}

TEST_F(ChosenStateTest, PermanentChoiceInHandExcludesNonPermanents)
{
    startGame();
    Server_Card *picker = put(players[0], QStringLiteral("Test Permpicker"));
    Server_Card *elf = toHand(players[0], QStringLiteral("Test Elf"));
    Server_Card *bolt = toHand(players[0], QStringLiteral("Test Bolt"));
    ASSERT_TRUE(picker && elf && bolt);
    GameEventStorage ges;
    ASSERT_EQ(run(picker, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    // The instant is not a permanent, so the elf is the only candidate and is chosen without a prompt.
    ASSERT_EQ(picker->getChosenCards().size(), 1);
    EXPECT_EQ(picker->getChosenCards().first(), elf);
}

// G10 (player report #1215): `ChangeType$ Permanent` outside the battlefield must not offer an instant.
TEST_F(ChosenStateTest, ChangeZonePermanentFromHandSkipsInstants)
{
    startGame();
    Server_Card *putter = put(players[0], QStringLiteral("Test Handputter"));
    Server_Card *elf = toHand(players[0], QStringLiteral("Test Elf"));
    Server_Card *bolt = toHand(players[0], QStringLiteral("Test Bolt"));
    ASSERT_TRUE(putter && elf && bolt);
    GameEventStorage ges;
    ASSERT_EQ(run(putter, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    EXPECT_EQ(pendingId(), 0u) << "the elf is the only permanent card in hand";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(elf->getId()), elf);
    bool boltInHand = false;
    for (const Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        boltInHand = boltInHand || card->getName() == QStringLiteral("Test Bolt");
    }
    EXPECT_TRUE(boltInHand);
}

TEST_F(ChosenStateTest, ChangeZonePermanentFromGraveyardSkipsInstants)
{
    startGame();
    Server_Card *backer = put(players[0], QStringLiteral("Test Graveback"));
    Server_Card *elf = toHand(players[0], QStringLiteral("Test Elf"));
    Server_Card *bolt = toHand(players[0], QStringLiteral("Test Bolt"));
    ASSERT_TRUE(backer && elf && bolt);
    for (const QString &name : {QStringLiteral("Test Elf"), QStringLiteral("Test Bolt")}) {
        CardToMove cardMove;
        for (const Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                cardMove.set_card_id(card->getId());
            }
        }
        GameEventStorage moved;
        ASSERT_EQ(players[0]->moveCard(moved, zone(players[0], ZoneNames::HAND), {&cardMove},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    GameEventStorage ges;
    ASSERT_EQ(run(backer, 0, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    EXPECT_EQ(pendingId(), 0u) << "the elf is the only permanent card in the graveyard";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getName(), QStringLiteral("Test Bolt"));
}

TEST_F(ChosenStateTest, TargetedChooserSpecReadsOnlyPlayerTargets)
{
    using rules::ChooseCardSpec;
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) { return ChooseCardSpec::parse(ScriptAbility::parse(line)).reasons; };
    EXPECT_TRUE(ChooseCardSpec::parse(ScriptAbility::parse("DB$ ChooseCard | ValidTgts$ Opponent | "
                                                           "Choices$ Creature.TargetedPlayerCtrl | Mandatory$ True"))
                    .targetedChooser);
    EXPECT_TRUE(reasons("DB$ ChooseCard | ValidTgts$ Player | Choices$ Card | ControlledByPlayer$ Chooser | "
                        "ChoiceZone$ Hand | Mandatory$ True")
                    .isEmpty());
    EXPECT_TRUE(rules::checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | ValidTgts$ Opponent | "
                                                             "Choices$ Creature.TargetedPlayerCtrl | Mandatory$ True"))
                    .isEmpty());
    // a card target, a second chooser and a target count stay manual
    EXPECT_TRUE(reasons("DB$ ChooseCard | ValidTgts$ Creature | Choices$ Creature").contains("choosecard:validtgts"));
    EXPECT_TRUE(reasons("DB$ ChooseCard | ValidTgts$ Opponent | Defined$ Player | Choices$ Creature")
                    .contains("choosecard:validtgts"));
    EXPECT_FALSE(rules::checkAbilityLink(ScriptAbility::parse("DB$ ChooseCard | ValidTgts$ Opponent | TargetMin$ 0 | "
                                                              "TargetMax$ 2 | Choices$ Creature.TargetedPlayerCtrl"))
                     .isEmpty());
}

TEST_F(ChosenStateTest, TargetedOpponentChoosesACreatureTheyControl)
{
    startGame();
    Server_Card *purge = put(players[0], QStringLiteral("Test Tgtpurge"));
    Server_Card *elf0 = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *elf1 = put(players[1], QStringLiteral("Test Elf"));
    Server_Card *bear1 = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(purge && elf0 && elf1 && bear1);
    GameEventStorage ges;
    ASSERT_EQ(runTargetingPlayer(purge, players[1], ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_NE(pendingId(), 0u);
    // the targeted opponent is asked, and sees only the creatures they control
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    for (const auto &option : game->getPendingResolve()->spec.options) {
        EXPECT_EQ(option.playerId, players[1]->getPlayerId());
    }
    ASSERT_PRED_FORMAT1(passes, pickedOk(game, players, bear1));
    ASSERT_EQ(pendingId(), 0u);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(elf0->getId()), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(bear1->getId()), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(elf1->getId()), nullptr);
    ASSERT_EQ(purge->getChosenCards().size(), 1);

    // the whole resolve undoes as one unit
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(elf1->getId()), nullptr);
    EXPECT_TRUE(purge->getChosenCards().isEmpty());
}

TEST_F(ChosenStateTest, TargetedPlayerChoosesACardInTheirOwnHand)
{
    startGame();
    Server_Card *picker = put(players[0], QStringLiteral("Test Tgthand"));
    Server_Card *mine = toHand(players[0], QStringLiteral("Test Goblin"));
    Server_Card *elf = toHand(players[1], QStringLiteral("Test Elf"));
    Server_Card *bear = toHand(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(picker && mine && elf && bear);
    GameEventStorage ges;
    ASSERT_EQ(runTargetingPlayer(picker, players[1], ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_NE(pendingId(), 0u);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2); // the target's hand, not the caster's
    for (const auto &option : game->getPendingResolve()->spec.options) {
        EXPECT_EQ(option.zoneName, QString(ZoneNames::HAND));
        EXPECT_EQ(option.playerId, players[1]->getPlayerId());
    }
    ASSERT_PRED_FORMAT1(passes, pickedOk(game, players, elf));
    ASSERT_EQ(picker->getChosenCards().size(), 1);
    EXPECT_EQ(picker->getChosenCards().first(), elf);
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_TRUE(picker->getChosenCards().isEmpty());
}

TEST_F(ChosenStateTest, TargetedChooserWithoutAnArrowAsksTheCasterNotTheOpponent)
{
    startGame();
    Server_Card *purge = put(players[0], QStringLiteral("Test Tgtpurge"));
    Server_Card *elf1 = put(players[1], QStringLiteral("Test Elf"));
    Server_Card *bear1 = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_TRUE(purge && elf1 && bear1);
    GameEventStorage ges;
    runTargetingPlayer(purge, nullptr, ges);
    // without an arrow the caster is asked who to target; the opponent is not asked to choose and nothing changes
    if (pendingId() != 0u) {
        EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    }
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(elf1->getId()), nullptr);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(bear1->getId()), nullptr);
    EXPECT_TRUE(purge->getChosenCards().isEmpty());
}

TEST_F(ChosenStateTest, ChooseCardFromLibraryStaysManual)
{
    startGame();
    Server_Card *picker = put(players[0], QStringLiteral("Test Picker"));
    ASSERT_NE(picker, nullptr);
    Command_ActivateAbility cmd; // the server doesn't automate it: no prompt, no state
    cmd.set_card_id(picker->getId());
    cmd.set_ability_index(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->cmdActivateAbility(cmd, rc, ges);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_TRUE(picker->getChosenCards().isEmpty());
}

TEST_F(ChosenStateTest, AnEmptyChoicePoolAsksNothingAndContinues)
{
    startGame();
    Server_Card *picker = put(players[0], QStringLiteral("Test Picker"));
    ASSERT_NE(picker, nullptr);
    GameEventStorage ges;
    // Choices$ Creature.YouCtrl matches nothing on the empty battlefield: no prompt, and the chain goes on.
    ASSERT_EQ(run(picker, 0, ges), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u) << "nobody is asked when there is nothing to choose";
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_TRUE(picker->getChosenCards().isEmpty());
}

TEST_F(ChosenStateTest, ChooseCardWithoutChoicesOffersTheWholeZone)
{
    startGame();
    const auto toGrave = [&](const QString &name) {
        Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, deck, {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
                          Response::RespOk);
                return zone(players[0], ZoneNames::GRAVE)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return static_cast<Server_Card *>(nullptr);
    };
    ASSERT_NE(toGrave(QStringLiteral("Test Bear")), nullptr);
    ASSERT_NE(toGrave(QStringLiteral("Test Goblin")), nullptr);
    Server_Card *picker = put(players[0], QStringLiteral("Test Barepicker"));
    ASSERT_NE(picker, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(picker, 0, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "both graveyard cards are offered";
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    const int life = players[0]->getLifeTotal();
    GameEventStorage done;
    ASSERT_EQ(answer(1, done), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1) << "the next link ran";
    ASSERT_EQ(picker->getChosenCards().size(), 1);
}

TEST_F(ChosenStateTest, ChooseCardReadsWhatTheDigRemembered)
{
    startGame();
    Server_Card *picker = put(players[0], QStringLiteral("Test Digpicker"));
    ASSERT_NE(picker, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(run(picker, 0, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "the remembered cards are offered";
    const auto &options = game->getPendingResolve()->spec.options;
    ASSERT_EQ(options.size(), 2) << "the two exiled cards the dig remembered";
    QStringList labels;
    for (const PromptOption &option : options) {
        labels.append(option.label);
    }
    const int life = players[0]->getLifeTotal();
    GameEventStorage done;
    ASSERT_EQ(answer(1, done), Response::RespOk);
    ASSERT_EQ(picker->getChosenCards().size(), 1);
    EXPECT_TRUE(labels.contains(picker->getChosenCards().first()->getName()));
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1) << "the next link ran after the choice";
}

TEST_F(ChosenStateTest, ChosenColorAnthem)
{
    startGame();
    Server_Card *elf = put(players[0], QStringLiteral("Test Elf"));
    Server_Card *goblin = put(players[0], QStringLiteral("Test Goblin"));
    Server_Card *banner = put(players[0], QStringLiteral("Test Banner"));
    ASSERT_TRUE(elf && goblin && banner);
    GameEventStorage ges;
    ASSERT_EQ(run(banner, 0, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage done;
    ASSERT_EQ(answer(3, done), Response::RespOk); // White, Blue, Black, Red, Green: Red
    ASSERT_EQ(banner->getChosenColor(), QStringLiteral("Red"));
    GameEventStorage recompute;
    recomputePtStatics(game, server.library, recompute);
    EXPECT_EQ(goblin->getPT(), QStringLiteral("2/2"));
    EXPECT_NE(elf->getPT(), QStringLiteral("2/2"));
}

/// Pol Jamaar's shape. The type is asked once, and the draw counts the creatures of that type.
TEST_F(ChooseTest, EntersTriggerChoosesATypeOnceThenDrawsForEachCreatureOfIt)
{
    startGame();
    Server_Card *elf = enter(players[0], QStringLiteral("Test Elf"));
    Server_Card *bear = enter(players[0], QStringLiteral("Test Bear"));
    ASSERT_TRUE(elf && bear);
    Server_Card *pol = enter(players[0], QStringLiteral("Test Pol"));
    ASSERT_NE(pol, nullptr);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr) << "the enters trigger is offered";
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolveCmd, rc, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "the type is asked";
    int elfIndex = -1;
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        elfIndex = options[i].key == QStringLiteral("Elf") ? i : elfIndex;
    }
    ASSERT_GE(elfIndex, 0);
    GameEventStorage done;
    const Response::ResponseCode code = answer(unsigned(elfIndex), done);
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(pendingId(), 0u) << "the type prompt is not asked again";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2)
        << "the Elf and Pol itself are two creatures of the chosen type";
    EXPECT_EQ(pol->getChosenType(), QStringLiteral("Elf")) << "the type is still stored on the source";
    // Undo takes back the draw and the stored type as one unit.
    Command_UndoResolve undoCmd;
    ResponseContainer urc(0);
    GameEventStorage uges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, urc, uges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_TRUE(pol->getChosenType().isEmpty());
}

} // namespace
