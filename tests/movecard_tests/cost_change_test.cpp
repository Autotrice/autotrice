/** @file cost_change_test.cpp
 *  @brief COST-S1: ReduceCost / RaiseCost statics priced by the server in PayCost: counted amounts ("for each
 *         ..."), activated-ability costs, and the shapes it can't read staying manual with a veto.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_lost_abilities.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <QFile>
#include <QProcessEnvironment>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"charm", "Name:Test Charm\nManaCost:2 W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"crowd", "Name:Test Crowd\nManaCost:3\nTypes:Artifact\n"
              "S:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Activator$ You | Amount$ X\n"
              "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"pricey", "Name:Test Pricey\nManaCost:3\nTypes:Artifact\n"
               "S:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Activator$ You | Amount$ X\n"
               "SVar:X:Count$xPaid\n"},
    {"tool", "Name:Test Tool\nManaCost:1\nTypes:Artifact\n"
             "S:Mode$ ReduceCost | ValidCard$ Artifact | Type$ Ability | Activator$ You | Amount$ 1\n"
             "A:AB$ Draw | Cost$ 2 | NumCards$ 1\n"},
    {"lchan", "Name:Test Channel\nManaCost:no cost\nTypes:Legendary Land\n"
              "A:AB$ Draw | Cost$ 3 U Discard<1/CARDNAME> | ActivationZone$ Hand | NumCards$ 1 | ReduceCost$ X\n"
              "SVar:X:Count$Valid Creature.Legendary+YouCtrl\n"},
    {"lking", "Name:Test King\nManaCost:2\nTypes:Legendary Creature Human\nPT:1/1\n"},
    {"ltgt", "Name:Test Targeted Reducer\nManaCost:no cost\nTypes:Land\n"
             "A:AB$ Draw | Cost$ 3 U | NumCards$ 1 | ReduceCost$ X\n"
             "SVar:X:Targeted$CardPower\n"},
    {"hag", "Name:Test Hag\nManaCost:1\nTypes:Artifact\n"
            "S:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Activator$ Hexed | Amount$ 1\n"},
    {"demon", "Name:Test Demon\nManaCost:5 B R\nTypes:Legendary Creature Demon\nPT:7/5\n"
              "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
              "SVar:X:PlayerCount$SacrificedThisTurn Permanent\n"},
    {"wrecker", "Name:Test Wrecker\nManaCost:6 R\nTypes:Creature Giant\nPT:7/5\n"
                "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All\n"
                "SVar:X:PlayerCountPropertyYou$SacrificedThisTurn Creature/Times.2\n"},
    {"ifbear", "Name:Test Ifbear\nManaCost:2 W\nTypes:Instant\n"
               "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | EffectZone$ All | IsPresent$ "
               "Bear.YouCtrl\n"},
    {"chk", "Name:Test Chk\nManaCost:2 W\nTypes:Instant\n"
            "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | EffectZone$ All | CheckSVar$ X | "
            "SVarCompare$ GE2\n"
            "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"unk", "Name:Test Unk\nManaCost:2 W\nTypes:Instant\n"
            "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | EffectZone$ All | CheckSVar$ X | "
            "SVarCompare$ GE1\n"
            "SVar:X:Count$xPaid\n"},
    {"yourturn", "Name:Test Your Turn\nManaCost:2 W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"
                 "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | PlayerTurn$ You | "
                 "EffectZone$ All\n"},
    {"yourend", "Name:Test Your End\nManaCost:3 W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"
                "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | Phases$ End of Turn | "
                "PlayerTurn$ You | EffectZone$ All\n"},
    {"advocate", "Name:Test Advocate\nManaCost:2\nTypes:Artifact\n"
                 "S:Mode$ RaiseCost | ValidCard$ Instant | ValidTarget$ Creature.YouCtrl+inZoneBattlefield | "
                 "UnlessValidTarget$ True | Activator$ You | Type$ Spell | Amount$ 8\n"},
    {"nudge", "Name:Test Nudge\nManaCost:W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1\n"},
    {"drought", "Name:Test Drought\nManaCost:2 W W\nTypes:Enchantment\n"
                "S:Mode$ RaiseCost | Type$ Spell | ForEachShard$ Black | Cost$ Sac<1/Swamp> | EffectZone$ All\n"
                "S:Mode$ RaiseCost | Type$ Ability | ForEachShard$ Black | Cost$ Sac<1/Swamp> | EffectZone$ All\n"},
    {"inkwell", "Name:Test Inkwell\nManaCost:1\nTypes:Artifact\n"
                "A:AB$ Draw | Cost$ B | NumCards$ 1\nA:AB$ Draw | Cost$ 2 | NumCards$ 1\n"},
    {"madeup", "Name:Test Made Up\nManaCost:1\nTypes:Artifact\n"
               "S:Mode$ RaiseCost | ValidCard$ Instant | Type$ Spell | Activator$ You | Amount$ 1 | OnlyIfRaining$ "
               "True\n"},
    {"aimed", "Name:Test Aimed\nManaCost:3 W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1\n"
              "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | EffectZone$ All | ValidTarget$ "
              "Creature.Bear\n"},
    {"taxed", "Name:Test Taxed\nManaCost:W\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1\n"
              "S:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | EffectZone$ All | ValidTarget$ "
              "Creature.Bear\n"},
    {"lender", "Name:Test Lender\nManaCost:1\nTypes:Artifact\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Cheap\n"
               "SVar:Cheap:Mode$ ReduceCost | ValidCard$ Instant | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"dressdown", "Name:Test Dress Down\nManaCost:1 U\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"toll", "Name:Test Toll\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
             "S:Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Opponent | Amount$ 1\n"},
    // Humility and March of the Machines: March's type grant makes Humility's "Creature" unreadable, so both
    // permanents' ability loss is unclear. Neither Continuous line changes a cost.
    {"humility",
     "Name:Test Humility\nManaCost:2 W W\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1 | RemoveAllAbilities$ True\n"},
    {"march", "Name:Test March\nManaCost:3 U\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Artifact.nonCreature | AddType$ Creature | SetPower$ AffectedX | "
              "SetToughness$ AffectedX\nSVar:AffectedX:Count$CardManaCost\n"},
    {"warrior", "Name:Test Warrior\nManaCost:1\nTypes:Creature Orc Warrior\nPT:3/1\n"},
    {"shifter", "Name:Test Shifter\nManaCost:1\nTypes:Creature Shapeshifter\nPT:1/2\nK:Changeling\n"},
    {"wiz", "Name:Test Wizard\nManaCost:1\nTypes:Creature Human Wizard\nPT:1/1\n"},
    {"petal", "Name:Test Petal\nManaCost:0\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ R\n"},
    {"edict", "Name:Test Edict\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Sacrifice | Defined$ Opponent | SacValid$ Creature | Amount$ 1\n"},
    {"masssac", "Name:Test Mass Sac\nManaCost:3 B\nTypes:Sorcery\n"
                "A:SP$ SacrificeAll | ValidCards$ Creature\n"},
    // Relative$ True: the amount is read against the spell being priced, from its caster's side of the table.
    {"taxer", "Name:Test Taxer\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ RaiseCost | Activator$ Player | Type$ Spell | Amount$ X | Relative$ True\n"
              "SVar:X:Count$ThisTurnCast_Card.YouCtrl\n"},
    {"radix",
     "Name:Test Radix\nManaCost:2\nTypes:Artifact\n"
     "S:Mode$ ReduceCost | ValidCard$ Artifact | Activator$ Player | Type$ Spell | Amount$ X | Relative$ True\n"
     "SVar:X:Count$Valid Artifact.YouCtrl\n"},
    {"morphtax", "Name:Test Morph Tax\nManaCost:1 W\nTypes:Creature Cleric\nPT:1/2\n"
                 "S:Mode$ RaiseCost | ValidCard$ Creature.faceDown | ValidSpell$ Static.MorphUp | Amount$ 2\n"},
    {"dasher", "Name:Test Dasher\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Dash | Activator$ You | Amount$ 2\n"},
    {"blitzer", "Name:Test Blitzer\nManaCost:2\nTypes:Artifact\n"
                "S:Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Blitz | Activator$ You | Amount$ 1\n"},
    // Tithe Taker's own line: a tax on the opponents' spells and abilities.
    {"tither", "Name:Test Tither\nManaCost:1 W\nTypes:Creature Human\nPT:2/1\n"
               "S:Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | ValidSpell$ Spell,Activated.!ManaAbility | "
               "Amount$ 1 | Condition$ PlayerTurn\n"},
    // Curse of Silence, without the chosen name.
    {"curse", "Name:Test Curse\nManaCost:W\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
              "S:Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Player.EnchantedBy | Amount$ 2\n"},
    // Hinata, Dawn-Crowned.
    {"counter", "Name:Test Target Counter\nManaCost:1 U R W\nTypes:Creature Spirit\nPT:4/4\n"
                "S:Mode$ ReduceCost | Activator$ You | Type$ Spell | Amount$ X | Relative$ True\n"
                "S:Mode$ RaiseCost | Activator$ Opponent | Type$ Spell | Amount$ X | Relative$ True\n"
                "SVar:X:TargetedObjectsDistinct$Amount\n"},
    // Fireball's and Officious Interrogation's own raises.
    {"beyond", "Name:Test Beyond\nManaCost:3 R\nTypes:Sorcery\n"
               "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | TargetMin$ 0 | TargetMax$ 5\n"
               "S:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ IncreaseCost | Relative$ True | "
               "EffectZone$ All\nSVar:IncreaseCost:TargetedObjects$Amount/Minus.1\n"},
    {"colored", "Name:Test Colored Beyond\nManaCost:W U\nTypes:Sorcery\n"
                "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | TargetMin$ 0 | TargetMax$ 5\n"
                "S:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ IncreaseCost | Relative$ True | "
                "Cost$ W U | EffectZone$ All\nSVar:IncreaseCost:TargetedObjects$Amount/Minus.1\n"},
    // Urza's Incubator's own lines, with a spell of two types and one of another type to price.
    {"incubator", "Name:Test Incubator\nManaCost:3\nTypes:Artifact\nK:ETBReplacement:Other:ChooseCT\n"
                  "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Creature\n"
                  "S:Mode$ ReduceCost | ValidCard$ Creature.ChosenType | Type$ Spell | Amount$ 2\n"},
    {"crafter", "Name:Test Crafter\nManaCost:3 U\nTypes:Creature Bird Wizard\nPT:3/3\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
    // Monastery Siege, Dragons.
    {"siege", "Name:Test Siege\nManaCost:2 U\nTypes:Enchantment\n"
              "S:Mode$ RaiseCost | ValidTarget$ You,Card.YouCtrl+inZoneBattlefield | Activator$ Opponent | "
              "Type$ Spell | Amount$ 2\n"},
    // The same tax as one of two modes named as it enters (#4337).
    {"modesiege", "Name:Test Mode Siege\nManaCost:2 U\nTypes:Enchantment\nK:ETBReplacement:Other:PickMode\n"
                  "SVar:PickMode:DB$ GenericChoice | Choices$ East,West | Defined$ You | SetChosenMode$ True\n"
                  "SVar:East:DB$ Nothing | SpellDescription$ East\nSVar:West:DB$ Nothing | SpellDescription$ West\n"
                  "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeWest | AddStaticAbility$ Tax\n"
                  "SVar:Tax:Mode$ RaiseCost | ValidTarget$ You,Card.YouCtrl+inZoneBattlefield | Activator$ Opponent | "
                  "Type$ Spell | Amount$ 2 | Secondary$ True\n"},
};

std::string makeDeck(bool withBanner)
{
    DeckList deck;
    if (withBanner) {
        deck.setBannerCard(CardRef{"Test Leader"});
    }
    for (const char *name : {"Test Charm",
                             "Test Bear",
                             "Test Crowd",
                             "Test Pricey",
                             "Test Tool",
                             "Test Hag",
                             "Test Demon",
                             "Test Wrecker",
                             "Test Channel",
                             "Test King",
                             "Test Targeted Reducer",
                             "Otawara, Soaring City",
                             "Gideon's Memorial",
                             "Test Petal",
                             "Test Edict",
                             "Test Mass Sac",
                             "Test Ifbear",
                             "Test Chk",
                             "Test Unk",
                             "Test Aimed",
                             "Test Your Turn",
                             "Test Your End",
                             "Test Advocate",
                             "Test Nudge",
                             "Test Drought",
                             "Test Inkwell",
                             "Test Made Up",
                             "Test Taxed",
                             "Test Wizard",
                             "Test Warrior",
                             "Test Shifter",
                             "Test Lender",
                             "Test Dress Down",
                             "Test Toll",
                             "Test Humility",
                             "Test March",
                             "Test Taxer",
                             "Test Radix",
                             "Coveted Prize",
                             "Ghalta, Primal Hunger",
                             "Academy Journeymage",
                             "Ajani's Response",
                             "Frogmite",
                             "Thoughtcast",
                             "Diamond Weapon",
                             "Shadow of Mortality",
                             "Nightscape Familiar",
                             "Divination",
                             "Urza's Incubator",
                             "Curiosity Crafter",
                             "Test Morph Tax",
                             "Test Dasher",
                             "Test Blitzer",
                             "Test Tither",
                             "Test Curse",
                             "Test Target Counter",
                             "Test Beyond",
                             "Test Colored Beyond",
                             "Test Siege",
                             "Test Mode Siege",
                             "Test Incubator",
                             "Test Crafter",
                             "Test Ogre"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Plains", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class CostChangeTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
            cmd.set_deck(makeDeck(commander));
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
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
};

TEST_F(CostChangeTest, CountedReductionIsCountedWhenPriced)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Crowd");
    put(p, "Test Bear");
    put(p, "Test Bear");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    GameEventStorage preview;
    Paid planned = pay(p, charm, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.cost(), "W");
    EXPECT_EQ(planned.response.base_cost(), "2 W");
    ASSERT_EQ(planned.response.adjustments_size(), 1);
    EXPECT_FALSE(planned.hasIssueContaining("may be changed"));
}

/// #3913: a phased-out permanent changes no costs.
TEST_F(CostChangeTest, APhasedOutCostStaticChangesNoCost)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *crowd = put(p, "Test Crowd");
    put(p, "Test Bear");
    put(p, "Test Bear");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    for (const bool phasedOut : {false, true, false}) {
        crowd->setPhasedOut(phasedOut);
        GameEventStorage preview;
        const Paid planned = pay(p, charm, preview, Pay{.preview = true});
        ASSERT_EQ(planned.code, Response::RespOk);
        EXPECT_EQ(planned.response.cost(), phasedOut ? "2 W" : "W");
    }
}

/// GRANT-COST: a cost static a permanent grants (`AddStaticAbility$ ReduceCost`) prices spells while a receiver is out.
TEST_F(CostChangeTest, AGrantedCostStaticReducesWhileAReceiverIsOnTheBattlefield)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Lender");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    GameEventStorage none;
    Paid before = pay(p, charm, none, Pay{.preview = true});
    ASSERT_EQ(before.code, Response::RespOk);
    EXPECT_EQ(before.response.cost(), "2 W"); // no creature: nothing receives the line
    put(p, "Test Bear");
    GameEventStorage with;
    Paid after = pay(p, charm, with, Pay{.preview = true});
    ASSERT_EQ(after.code, Response::RespOk);
    EXPECT_EQ(after.response.cost(), "1 W");
    EXPECT_EQ(after.response.base_cost(), "2 W");
    EXPECT_FALSE(after.hasIssueContaining("may be changed"));
}

/// GRANT-COST: "Creature.YouCtrl" is the grantor's controller, so an opponent's creature does not receive it, and the
/// receiver's "You" (Activator$ You) is the receiver's controller, so the grantor's controller does not gain it.
TEST_F(CostChangeTest, AGrantedCostStaticIsTheReceiversOwn)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Lender");
    put(players[1], "Test Bear");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    GameEventStorage ges;
    Paid planned = pay(p, charm, ges, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.cost(), "2 W");
}

TEST_F(CostChangeTest, ReductionNeverGoesBelowTheGenericPart)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Crowd");
    for (int i = 0; i < 4; ++i) {
        put(p, "Test Bear");
    }
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    GameEventStorage preview;
    Paid planned = pay(p, charm, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.cost(), "W");
}

TEST_F(CostChangeTest, ACountTheServerCannotKnowVetoesAutoPay)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Pricey"); // Count$xPaid: no X was paid for a spell
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    GameEventStorage preview;
    Paid planned = pay(p, charm, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_TRUE(planned.hasIssueContaining("Test Pricey"));
}

TEST_F(CostChangeTest, AnUnreadableActivatorVetoesAutoPay)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Hag");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    GameEventStorage preview;
    Paid planned = pay(p, charm, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_TRUE(planned.hasIssueContaining("Test Hag"));
}

TEST_F(CostChangeTest, AbilityCostReducedByAStaticThatNamesAbilities)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *tool = put(p, "Test Tool");
    Command_ActivateAbility act;
    act.set_card_id(tool->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    GameEventStorage preview;
    Paid planned = pay(p, stack.last(), preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_FALSE(planned.hasIssueContaining("may be changed"));
    EXPECT_EQ(planned.response.cost(), "1");
    EXPECT_EQ(planned.response.base_cost(), "2");
    EXPECT_GE(planned.response.adjustments_size(), 1);
}

/// REDUCE-COST: an ability's own ReduceCost$ counted from the board when it is paid.
TEST_F(CostChangeTest, AbilityOwnReduceCostCountsTheBoardAndIsShown)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *chan = put(p, "Test Channel", ZoneNames::HAND);
    ASSERT_NE(chan, nullptr);
    put(p, "Test King");
    Command_ActivateAbility act;
    act.set_card_id(chan->getId());
    act.set_zone(ZoneNames::HAND);
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    GameEventStorage preview;
    Paid planned = pay(p, stack.last(), preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_FALSE(planned.hasIssueContaining("may be changed"));
    // The discard is the card itself (paid as it is discarded), so the cost shown is the mana alone.
    EXPECT_EQ(planned.response.base_cost(), "3 U");
    EXPECT_EQ(planned.response.cost(), "2 U");
    EXPECT_EQ(planned.response.adjustments_size(), 1);
}

TEST_F(CostChangeTest, AbilityOwnReduceCostReadingTheTargetStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *land = put(p, "Test Targeted Reducer");
    Command_ActivateAbility act;
    act.set_card_id(land->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
}

TEST_F(CostChangeTest, RealChannelLandReducedPerLegendaryCreature)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/o/otawara_soaring_city.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("o/otawara_soaring_city.txt", QString::fromUtf8(f.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *land = put(p, "Otawara, Soaring City", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    put(p, "Test King");
    Server_Card *target = put(players[1], "Test Bear");
    ASSERT_NE(target, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(land->getId());
    act.set_zone(ZoneNames::HAND);
    act.set_ability_index(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    GameEventStorage preview;
    Paid planned = pay(p, stack.last(), preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.cost(), "2 U");
}

/// DanFLewis/webatrice#278: Gideon's Memorial's "{1}{W}, Discard this card: 4 damage to target attacking or blocking
/// creature" is activated from the hand (ActivationZone$ Hand), after its mana ability, and the card discards itself as
/// part of the payment instead of leaving the whole cost to be paid by hand.
TEST_F(CostChangeTest, RealGideonsMemorialActivatesFromTheHandAndDiscardsItself)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/g/gideons_memorial.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("g/gideons_memorial.txt", QString::fromUtf8(f.readAll()));
    server.library.addScript("plains", "Name:Plains\nTypes:Basic Land Plains\nA:AB$ Mana | Cost$ T | Produced$ W\n");
    startGame();
    Server_Player *p = players[0];
    Server_Card *memorial = put(p, "Gideon's Memorial", ZoneNames::HAND);
    Server_Card *plains1 = put(p, "Plains");
    Server_Card *plains2 = put(p, "Plains");
    ASSERT_TRUE(memorial && plains1 && plains2);
    Command_ActivateAbility act;
    act.set_card_id(memorial->getId());
    act.set_zone(ZoneNames::HAND);
    act.set_ability_index(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk) << "the hand ability can be activated";
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());

    GameEventStorage preview;
    Paid planned = pay(p, stack.last(), preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_FALSE(planned.hasIssueContaining("pay by hand")) << "the discard is paid by the card itself";

    GameEventStorage paying;
    Paid paid = pay(p, stack.last(), paying, Pay{.sources = {plains1->getId(), plains2->getId()}});
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().contains(memorial)) << "discarded as the cost";
    EXPECT_FALSE(zone(p, ZoneNames::HAND)->getCards().contains(memorial));
}

/// The self-discard is only for a card activated from the hand: a "Discard this card" ability can't be paid by a copy
/// that is somewhere else.
TEST_F(CostChangeTest, MemorialManaAbilityStaysOnTheBattlefield)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/g/gideons_memorial.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("g/gideons_memorial.txt", QString::fromUtf8(f.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *memorial = put(p, "Gideon's Memorial", ZoneNames::HAND);
    ASSERT_NE(memorial, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(memorial->getId());
    act.set_zone(ZoneNames::HAND);
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(p->cmdActivateAbility(act, rc, ges), Response::RespOk)
        << "its mana ability works only on the battlefield";
}

/// DanFLewis/cockatrice-commander#1151: Nightscape Familiar ("Blue spells and red spells you cast cost {1} less") on
/// the battlefield takes {1} off a blue spell its controller casts.
TEST_F(CostChangeTest, RealNightscapeFamiliarReducesABlueSpell)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile familiar(folder + "/n/nightscape_familiar.txt");
    QFile divination(folder + "/d/divination.txt");
    if (folder.isEmpty() || !familiar.open(QIODevice::ReadOnly) || !divination.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("n/nightscape_familiar.txt", QString::fromUtf8(familiar.readAll()));
    server.library.addScript("d/divination.txt", QString::fromUtf8(divination.readAll()));
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Nightscape Familiar"), nullptr);
    Server_Card *spell = put(p, "Divination", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage preview;
    Paid planned = pay(p, spell, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.base_cost(), "2 U");
    EXPECT_EQ(planned.response.cost(), "1 U");
}

/// DanFLewis/cockatrice-commander#1191: Urza's Incubator ("Creature spells of the chosen type cost {2} less") naming
/// Wizard takes {2} off Curiosity Crafter (Bird Wizard, {3}{U}), and nothing off it when it names another type.
TEST_F(CostChangeTest, RealUrzasIncubatorReducesACreatureOfTheChosenType)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile incubator(folder + "/u/urzas_incubator.txt");
    QFile crafter(folder + "/c/curiosity_crafter.txt");
    if (folder.isEmpty() || !incubator.open(QIODevice::ReadOnly) || !crafter.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("u/urzas_incubator.txt", QString::fromUtf8(incubator.readAll()));
    server.library.addScript("c/curiosity_crafter.txt", QString::fromUtf8(crafter.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *inc = put(p, "Urza's Incubator");
    ASSERT_NE(inc, nullptr);
    Server_Card *spell = put(p, "Curiosity Crafter", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    inc->setChosenType(QStringLiteral("Wizard"));
    GameEventStorage preview;
    Paid planned = pay(p, spell, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.base_cost(), "3 U");
    EXPECT_EQ(planned.response.cost(), "1 U");

    inc->setChosenType(QStringLiteral("Goblin"));
    GameEventStorage other;
    Paid unreduced = pay(p, spell, other, Pay{.preview = true});
    ASSERT_EQ(unreduced.code, Response::RespOk);
    EXPECT_EQ(unreduced.response.cost(), "3 U");
}

TEST_F(CostChangeTest, SpellStaticsDoNotPriceAbilities)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Crowd"); // Type$ Spell only
    Server_Card *tool = put(p, "Test Tool");
    Command_ActivateAbility act;
    act.set_card_id(tool->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    GameEventStorage preview;
    Paid planned = pay(p, stack.last(), preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_FALSE(planned.hasIssueContaining("Test Crowd"));
}

TEST_F(CostChangeTest, ReduceCostCountsSacrificesFromManaTapAndEffectsWithUndo)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];

    Server_Card *demon = put(p0, "Test Demon", ZoneNames::STACK);
    Server_Card *petal = put(p0, "Test Petal");
    put(p1, "Test Bear");

    auto previewCost = [&]() {
        GameEventStorage preview;
        Paid planned = pay(p0, demon, preview, Pay{.preview = true});
        EXPECT_EQ(planned.code, Response::RespOk);
        EXPECT_FALSE(planned.hasIssueContaining("Test Demon"));
        return planned.response.cost();
    };

    // 0 sacrifices this turn: base cost 5 B R.
    EXPECT_EQ(previewCost(), "5 B R");

    // Sacrifice Test Petal via Command_TapForMana -> 1 sacrifice -> 4 B R.
    {
        Command_TapForMana tap;
        tap.set_card_id(petal->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p0->cmdTapForMana(tap, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(previewCost(), "4 B R");

    // Resolve Test Edict so opponent sacrifices Test Bear -> 2 sacrifices -> 3 B R.
    Server_Card *edict = put(p0, "Test Edict", ZoneNames::STACK);
    {
        game->markCommandStart();
        Command_ResolveCard res;
        res.set_card_id(edict->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p0->cmdResolveCard(res, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(previewCost(), "3 B R");

    // Undo Test Edict -> back to 1 sacrifice -> 4 B R.
    {
        Command_UndoResolve undo;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p0->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(previewCost(), "4 B R");

    // Undo Test Petal sacrifice -> back to 0 sacrifices -> 5 B R.
    {
        Command_UndoMana undoMana;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p0->cmdUndoMana(undoMana, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(previewCost(), "5 B R");

    // Re-sacrifice Test Petal, then end turn -> TurnHistory resets -> back to 5 B R.
    Server_Card *petal2 = put(p0, "Test Petal");
    {
        Command_TapForMana tap;
        tap.set_card_id(petal2->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p0->cmdTapForMana(tap, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(previewCost(), "4 B R");
    game->nextTurn();
    EXPECT_EQ(previewCost(), "5 B R");
}

TEST_F(CostChangeTest, ReduceCostYouScopeIgnoresOpponentSacrificesAndTracksSacrificeAll)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];

    Server_Card *wrecker = put(p0, "Test Wrecker", ZoneNames::STACK);
    put(p0, "Test Bear");
    put(p1, "Test Bear");
    Server_Card *massSac = put(p0, "Test Mass Sac", ZoneNames::STACK);

    Command_ResolveCard res;
    res.set_card_id(massSac->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p0->cmdResolveCard(res, rc, ges), Response::RespOk);

    // P0 sacrificed 1 creature (1 * 2 = 2 reduction) and P1 sacrificed 1 creature (ignored by You scope).
    GameEventStorage preview;
    Paid planned = pay(p0, wrecker, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.cost(), "4 R");
}

Response::ResponseCode aimAt(Server_Player *player, Server_Card *spell, Server_Card *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(target->getZone()->getName().toStdString());
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

TEST_F(CostChangeTest, IsPresentConditionIsEvaluatedAtCastTime)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Ifbear", ZoneNames::STACK);
    GameEventStorage g1;
    Paid without = pay(p, spell, g1, Pay{.preview = true});
    ASSERT_EQ(without.code, Response::RespOk);
    EXPECT_EQ(without.response.cost(), "2 W");
    EXPECT_FALSE(without.hasIssueContaining("may be changed"));
    put(p, "Test Bear");
    GameEventStorage g2;
    Paid with = pay(p, spell, g2, Pay{.preview = true});
    EXPECT_EQ(with.response.cost(), "1 W");
    EXPECT_EQ(with.response.adjustments_size(), 1);
    EXPECT_FALSE(with.hasIssueContaining("may be changed"));
}

TEST_F(CostChangeTest, CheckSVarConditionIsEvaluatedAtCastTime)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Chk", ZoneNames::STACK);
    put(p, "Test Bear");
    GameEventStorage g1;
    EXPECT_EQ(pay(p, spell, g1, Pay{.preview = true}).response.cost(), "2 W");
    put(p, "Test King");
    GameEventStorage g2;
    Paid two = pay(p, spell, g2, Pay{.preview = true});
    EXPECT_EQ(two.response.cost(), "W");
    EXPECT_FALSE(two.hasIssueContaining("may be changed"));
}

TEST_F(CostChangeTest, AConditionTheServerCannotMeasureVetoesAutoPay)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Unk", ZoneNames::STACK);
    GameEventStorage g;
    EXPECT_TRUE(pay(p, spell, g, Pay{.preview = true}).hasIssueContaining("Test Unk"));
}

// #4455: "during your turn" and "during your end step" are conditions of the discount.
TEST_F(CostChangeTest, ADiscountOnYourTurnOrInYourEndStepNeedsThatTurnAndStep)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *turn = put(p, "Test Your Turn", ZoneNames::STACK);
    Server_Card *end = put(p, "Test Your End", ZoneNames::STACK);
    const auto price = [&](const Server_Card *spell) {
        GameEventStorage g;
        const Paid planned = pay(p, spell, g, Pay{.preview = true});
        EXPECT_FALSE(planned.hasIssueContaining("may be changed"));
        return planned.response.cost();
    };
    game->setActivePlayer(p->getPlayerId());
    game->setActivePhase(3);
    EXPECT_EQ(price(turn), "1 W");
    EXPECT_EQ(price(end), "3 W");
    game->setActivePhase(10);
    EXPECT_EQ(price(turn), "1 W");
    EXPECT_EQ(price(end), "1 W");
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(10);
    EXPECT_EQ(price(turn), "2 W");
    EXPECT_EQ(price(end), "3 W");
}

// `UnlessValidTarget$ True`: {8} more unless the spell targets a creature you control.
TEST_F(CostChangeTest, ATaxUnlessTheSpellTargetsYourCreature)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Advocate");
    Server_Card *mine = put(p, "Test King");
    Server_Card *theirs = put(players[1], "Test King");
    Server_Card *spell = put(p, "Test Nudge", ZoneNames::STACK);
    GameEventStorage g1;
    EXPECT_TRUE(pay(p, spell, g1, Pay{.preview = true}).hasIssueContaining("Test Advocate")); // no target yet
    ASSERT_EQ(aimAt(p, spell, theirs), Response::RespOk);
    GameEventStorage g2;
    const Paid away = pay(p, spell, g2, Pay{.preview = true});
    EXPECT_EQ(away.response.cost(), "8 W");
    EXPECT_FALSE(away.hasIssueContaining("may be changed"));

    Server_Card *second = put(p, "Test Nudge", ZoneNames::STACK);
    ASSERT_EQ(aimAt(p, second, mine), Response::RespOk);
    GameEventStorage g3;
    const Paid home = pay(p, second, g3, Pay{.preview = true});
    EXPECT_EQ(home.response.cost(), "W");
    EXPECT_FALSE(home.hasIssueContaining("may be changed"));

    // A spell that never has a target doesn't target a creature you control.
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    GameEventStorage g4;
    EXPECT_EQ(pay(p, charm, g4, Pay{.preview = true}).response.cost(), "10 W");
}

// Drought: only a cost with a black symbol is touched, and that one is paid by hand.
TEST_F(CostChangeTest, ACostWithoutTheSymbolALineCountsIsNormal)
{
    startGame();
    Server_Player *p = players[0];
    put(players[1], "Test Drought");
    GameEventStorage g1;
    const Paid white = pay(p, put(p, "Test Charm", ZoneNames::STACK), g1, Pay{.preview = true});
    EXPECT_EQ(white.response.cost(), "2 W");
    EXPECT_FALSE(white.hasIssueContaining("may be changed"));
    GameEventStorage g2;
    EXPECT_TRUE(pay(p, put(p, "Test Edict", ZoneNames::STACK), g2, Pay{.preview = true})
                    .hasIssueContaining("changed by Test Drought"));
    Server_Card *inkwell = put(p, "Test Inkwell");
    for (const int ability : {0, 1}) {
        Command_ActivateAbility act;
        act.set_card_id(inkwell->getId());
        act.set_ability_index(ability);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
        GameEventStorage g3;
        const Paid planned = pay(p, zone(p, ZoneNames::STACK)->getCards().last(), g3, Pay{.preview = true});
        EXPECT_EQ(planned.hasIssueContaining("changed by Test Drought"), ability == 0);
    }
}

// A parameter nobody reads may be a condition: the line isn't applied without it, and only the costs it can be about
// are left to the payer.
TEST_F(CostChangeTest, AnUnreadParameterLeavesOnlyTheCostsItMayTouch)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Made Up");
    GameEventStorage g1;
    const Paid mine = pay(p, put(p, "Test Charm", ZoneNames::STACK), g1, Pay{.preview = true});
    EXPECT_EQ(mine.response.cost(), "2 W");
    EXPECT_TRUE(mine.hasIssueContaining("changed by Test Made Up"));
    GameEventStorage g2;
    const Paid sorcery = pay(p, put(p, "Test Edict", ZoneNames::STACK), g2, Pay{.preview = true});
    EXPECT_FALSE(sorcery.hasIssueContaining("may be changed")); // the line is about instants
    GameEventStorage g3;
    Server_Player *other = players[1];
    const Paid theirs = pay(other, put(other, "Test Charm", ZoneNames::STACK), g3, Pay{.preview = true});
    EXPECT_FALSE(theirs.hasIssueContaining("may be changed")); // and about its controller's spells
}

TEST_F(CostChangeTest, ValidTargetReductionIsPricedOnceTargetsAreChosen)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *king = put(players[1], "Test King");
    Server_Card *spell = put(p, "Test Aimed", ZoneNames::STACK);
    GameEventStorage g1;
    Paid noTarget = pay(p, spell, g1, Pay{.preview = true});
    EXPECT_EQ(noTarget.response.cost(), "3 W");
    EXPECT_TRUE(noTarget.hasIssueContaining("Test Aimed")); // no target yet: the cost may still change
    ASSERT_EQ(aimAt(p, spell, king), Response::RespOk);
    GameEventStorage g2;
    Paid wrong = pay(p, spell, g2, Pay{.preview = true});
    EXPECT_EQ(wrong.response.cost(), "3 W");
    EXPECT_FALSE(wrong.hasIssueContaining("may be changed"));
    // Retarget at the bear: the arrow is replaced.
    for (const auto &entry : p->getArrows()) {
        Command_DeleteArrow del;
        del.set_arrow_id(entry->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdDeleteArrow(del, rc, ges), Response::RespOk);
        break;
    }
    ASSERT_EQ(aimAt(p, spell, bear), Response::RespOk);
    GameEventStorage g3;
    Paid right = pay(p, spell, g3, Pay{.preview = true});
    EXPECT_EQ(right.response.cost(), "1 W");
    EXPECT_EQ(right.response.adjustments_size(), 1);
    EXPECT_FALSE(right.hasIssueContaining("may be changed"));
}

TEST_F(CostChangeTest, ValidTargetRaiseAddsGenericWhenTargetMatches)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(p, "Test Taxed", ZoneNames::STACK);
    ASSERT_EQ(aimAt(p, spell, bear), Response::RespOk);
    GameEventStorage g;
    Paid planned = pay(p, spell, g, Pay{.preview = true});
    EXPECT_EQ(planned.response.cost(), "2 W");
    EXPECT_EQ(planned.response.base_cost(), "W");
}

/// REDUCE-COST-X: `Relative$ True` reads the amount from the spell being priced: the caster's earlier spells, not the
/// static controller's, and the spell itself is not one of its own "other spells".
TEST_F(CostChangeTest, RelativeRaiseCostCountsTheCastersEarlierSpells)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    put(p0, "Test Taxer");
    auto price = [](Server_Player *player, Server_Card *spell) {
        GameEventStorage ges;
        return pay(player, spell, ges, Pay{.preview = true}).response.cost();
    };
    // Two spells cast by the Taxer's controller are not P1's.
    put(p0, "Test Bear", ZoneNames::STACK);
    put(p0, "Test Bear", ZoneNames::STACK);
    EXPECT_EQ(price(p1, put(p1, "Test Bear", ZoneNames::STACK)), "1 G");
    EXPECT_EQ(price(p1, put(p1, "Test Bear", ZoneNames::STACK)), "2 G");
}

/// REDUCE-COST-X: a relative reduction of every player's spells counts the caster's permanents.
TEST_F(CostChangeTest, RelativeReduceCostCountsArtifactsTheCasterControls)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    put(p0, "Test Radix");
    put(p0, "Test Petal");
    put(p0, "Test Petal");
    put(p1, "Test Petal");
    GameEventStorage ges;
    Paid planned = pay(p1, put(p1, "Test Pricey", ZoneNames::STACK), ges, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    // P1 controls one artifact: {3} less one. P0's three would make it free.
    EXPECT_EQ(planned.response.cost(), "2");
}

TEST_F(CostChangeTest, RealCardsIsPresentAndValidTargetReductions)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile a(folder + "/a/academy_journeymage.txt");
    QFile b(folder + "/a/ajanis_response.txt");
    if (folder.isEmpty() || !a.open(QIODevice::ReadOnly) || !b.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("a/academy_journeymage.txt", QString::fromUtf8(a.readAll()));
    server.library.addScript("a/ajanis_response.txt", QString::fromUtf8(b.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *mage = put(p, "Academy Journeymage", ZoneNames::STACK);
    ASSERT_NE(mage, nullptr);
    GameEventStorage g1;
    EXPECT_EQ(pay(p, mage, g1, Pay{.preview = true}).response.cost(), "4 U");
    put(p, "Test Wizard");
    GameEventStorage g2;
    Paid reduced = pay(p, mage, g2, Pay{.preview = true});
    EXPECT_EQ(reduced.response.cost(), "3 U");
    EXPECT_FALSE(reduced.hasIssueContaining("may be changed"));

    Server_Card *victim = put(players[1], "Test Bear");
    Server_Card *response = put(p, "Ajani's Response", ZoneNames::STACK);
    ASSERT_EQ(aimAt(p, response, victim), Response::RespOk);
    GameEventStorage g3;
    EXPECT_EQ(pay(p, response, g3, Pay{.preview = true}).response.cost(), "4 W");
    victim->setTapped(true);
    GameEventStorage g4;
    EXPECT_EQ(pay(p, response, g4, Pay{.preview = true}).response.cost(), "1 W");
    // Pricing is a read: nothing was spent or moved.
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 2);
}

TEST_F(CostChangeTest, RealPartyAndTotalPowerReductionsAreCountedByTheServer)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile a(folder + "/c/coveted_prize.txt");
    QFile b(folder + "/g/ghalta_primal_hunger.txt");
    if (folder.isEmpty() || !a.open(QIODevice::ReadOnly) || !b.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("c/coveted_prize.txt", QString::fromUtf8(a.readAll()));
    server.library.addScript("g/ghalta_primal_hunger.txt", QString::fromUtf8(b.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *prize = put(p, "Coveted Prize", ZoneNames::STACK);
    Server_Card *ghalta = put(p, "Ghalta, Primal Hunger", ZoneNames::STACK);
    ASSERT_NE(prize, nullptr);
    ASSERT_NE(ghalta, nullptr);
    auto price = [&](Server_Card *c) {
        GameEventStorage preview;
        return pay(p, c, preview, Pay{.preview = true}).response.cost();
    };
    EXPECT_EQ(price(prize), "4 B");
    EXPECT_EQ(price(ghalta), "10 G G");
    put(p, "Test Wizard");
    put(p, "Test Wizard"); // a second Wizard fills no new role
    EXPECT_EQ(price(prize), "3 B");
    EXPECT_EQ(price(ghalta), "8 G G"); // powers 1 + 1
    put(p, "Test Warrior");
    put(players[1], "Test Bear"); // an opponent's creature is neither in the party nor in the total
    EXPECT_EQ(price(prize), "2 B");
    EXPECT_EQ(price(ghalta), "5 G G");
    put(p, "Test Shifter"); // a changeling fills a role nothing else does
    EXPECT_EQ(price(prize), "1 B");
    // Pricing is a read: nothing was spent or moved.
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 2);
}

TEST_F(CostChangeTest, RealAffinityForArtifactsCostsLessAndFloorsAtTheColouredPart)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile a(folder + "/f/frogmite.txt");
    QFile b(folder + "/t/thoughtcast.txt");
    if (folder.isEmpty() || !a.open(QIODevice::ReadOnly) || !b.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("f/frogmite.txt", QString::fromUtf8(a.readAll()));
    server.library.addScript("t/thoughtcast.txt", QString::fromUtf8(b.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *frog = put(p, "Frogmite", ZoneNames::STACK);
    Server_Card *cast = put(p, "Thoughtcast", ZoneNames::STACK);
    ASSERT_NE(frog, nullptr);
    ASSERT_NE(cast, nullptr);
    auto price = [&](Server_Card *c) {
        GameEventStorage preview;
        Paid planned = pay(p, c, preview, Pay{.preview = true});
        EXPECT_FALSE(planned.hasIssueContaining("may be changed"));
        return planned.response.cost();
    };
    EXPECT_EQ(price(frog), "4");
    EXPECT_EQ(price(cast), "4 U");
    put(p, "Test Petal");
    put(p, "Test Petal");
    put(players[1], "Test Petal"); // an opponent's artifact doesn't count
    put(p, "Test Bear");           // neither does a non-artifact
    EXPECT_EQ(price(frog), "2");
    EXPECT_EQ(price(cast), "2 U");
    put(p, "Test Petal");
    put(p, "Test Petal");
    EXPECT_EQ(price(frog), "0"); // four artifacts: never below zero
    EXPECT_EQ(price(cast), "U"); // the coloured part stays
    // Pricing is a read: nothing was spent or moved.
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 2);
}

TEST_F(CostChangeTest, AffinityWithAutomationOffLeavesTheCostManual)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile b(folder + "/t/thoughtcast.txt");
    if (folder.isEmpty() || !b.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("t/thoughtcast.txt", QString::fromUtf8(b.readAll()));
    startGame(false, false);
    Server_Player *p = players[0];
    put(p, "Test Petal");
    Server_Card *cast = put(p, "Thoughtcast", ZoneNames::STACK);
    ASSERT_NE(cast, nullptr);
    GameEventStorage g;
    pay(p, cast, g, Pay{.preview = true});
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(CostChangeTest, AutomationOffPricingDoesNotChangeTheBoard)
{
    startGame(false, false);
    Server_Player *p = players[0];
    put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Ifbear", ZoneNames::STACK);
    GameEventStorage g;
    pay(p, spell, g, Pay{.preview = true});
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1);
}

// REDUCECOST-X: real cards whose reduction counts permanent cards in the graveyard, or the life lost.
TEST_F(CostChangeTest, RealDiamondWeaponCountsPermanentCardsInYourGraveyard)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile a(folder + "/d/diamond_weapon.txt");
    if (folder.isEmpty() || !a.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("d/diamond_weapon.txt", QString::fromUtf8(a.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *weapon = put(p, "Diamond Weapon", ZoneNames::STACK);
    ASSERT_NE(weapon, nullptr);
    auto price = [&]() {
        GameEventStorage preview;
        return pay(p, weapon, preview, Pay{.preview = true});
    };
    EXPECT_EQ(price().response.cost(), "7 G G");
    put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Bear", ZoneNames::GRAVE);
    const Paid two = price();
    EXPECT_EQ(two.response.cost(), "5 G G");
    EXPECT_FALSE(two.hasIssueContaining("may be changed"));
}

TEST_F(CostChangeTest, RealShadowOfMortalityCostsTheLifeLostLess)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile a(folder + "/s/shadow_of_mortality.txt");
    if (folder.isEmpty() || !a.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("s/shadow_of_mortality.txt", QString::fromUtf8(a.readAll()));
    startGame();
    Server_Player *p = players[0];
    Server_Card *shadow = put(p, "Shadow of Mortality", ZoneNames::STACK);
    ASSERT_NE(shadow, nullptr);
    auto price = [&]() {
        GameEventStorage preview;
        return pay(p, shadow, preview, Pay{.preview = true});
    };
    EXPECT_EQ(price().response.cost(), "13 B B"); // at the starting life total: no reduction
    Server_Counter *life = p->getCounters().value(Server_Player::LIFE_COUNTER_ID);
    ASSERT_NE(life, nullptr);
    (void)life->setCount(game->getStartingLifeTotal() - 5);
    const Paid hurt = price();
    EXPECT_EQ(hurt.response.cost(), "8 B B");
    EXPECT_FALSE(hurt.hasIssueContaining("may be changed"));
}

} // namespace

/// #2564: a price for turning a morph face up is no spell's or ability's business: neither is changed nor put in doubt.
TEST_F(CostChangeTest, AMorphCostStaticLeavesAbilitiesAndSpellsAlone)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Morph Tax"), nullptr);
    Server_Card *tool = put(p, "Test Tool"); // its {2} ability costs {1} with its own static
    Command_ActivateAbility act;
    act.set_card_id(tool->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    GameEventStorage abilityGes;
    const Paid ability = pay(p, stack.last(), abilityGes, Pay{.preview = true});
    ASSERT_EQ(ability.code, Response::RespOk);
    EXPECT_FALSE(ability.hasIssueContaining("may be changed"));
    EXPECT_EQ(ability.response.cost(), "1");

    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    GameEventStorage spellGes;
    const Paid spell = pay(p, charm, spellGes, Pay{.preview = true});
    ASSERT_EQ(spell.code, Response::RespOk);
    EXPECT_FALSE(spell.hasIssueContaining("may be changed"));
    EXPECT_EQ(spell.response.adjustments_size(), 0);
}

/// #2564: a dash or blitz discount is read from how the spell is cast, so an ordinary cast neither gets it nor is
/// left to the payer.
TEST_F(CostChangeTest, ADashOrBlitzDiscountDoesNotApplyToAnOrdinaryCast)
{
    for (const char *source : {"Test Dasher", "Test Blitzer"}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Player *p = players[0];
        ASSERT_NE(put(p, source), nullptr);
        Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
        GameEventStorage preview;
        const Paid planned = pay(p, charm, preview, Pay{.preview = true});
        ASSERT_EQ(planned.code, Response::RespOk);
        EXPECT_FALSE(planned.hasIssueContaining("may be changed")) << source;
        EXPECT_EQ(planned.response.adjustments_size(), 0) << source;
    }
}

/// #2598: Tithe Taker taxes an opponent's spell, but nothing charges its tax on an ability: that payment is left to the
/// payer instead of being priced without it.
TEST_F(CostChangeTest, AUnionTaxPricesSpellsAndLeavesAbilitiesToThePayer)
{
    startGame();
    Server_Player *owner = players[0]->getPlayerId() == game->getActivePlayer() ? players[0] : players[1];
    Server_Player *opponent = owner == players[0] ? players[1] : players[0];
    put(owner, "Test Tither");
    auto preview = [](Server_Player *player, Server_Card *priced) {
        GameEventStorage ges;
        return pay(player, priced, ges, Pay{.preview = true});
    };
    const Paid taxed = preview(opponent, put(opponent, "Test Charm", ZoneNames::STACK));
    ASSERT_EQ(taxed.code, Response::RespOk);
    EXPECT_EQ(taxed.response.cost(), "3 W");
    EXPECT_EQ(taxed.response.base_cost(), "2 W");
    EXPECT_FALSE(taxed.hasIssueContaining("Test Tither"));
    const Paid own = preview(owner, put(owner, "Test Charm", ZoneNames::STACK));
    ASSERT_EQ(own.code, Response::RespOk);
    EXPECT_EQ(own.response.cost(), "2 W");

    Server_Card *tool = put(opponent, "Test Tool");
    Command_ActivateAbility act;
    act.set_card_id(tool->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(opponent->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const Paid ability = preview(opponent, zone(opponent, ZoneNames::STACK)->getCards().last());
    ASSERT_EQ(ability.code, Response::RespOk);
    EXPECT_TRUE(ability.hasIssueContaining("Test Tither"));
}

Response::ResponseCode aimAtPlayer(Server_Player *player, Server_Card *spell, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(player->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

/// `Activator$ Player.EnchantedBy`: only the enchanted player pays more, whoever controls the Aura.
TEST_F(CostChangeTest, ACurseRaisesOnlyTheEnchantedPlayersSpells)
{
    startGame();
    Server_Card *curse = put(players[0], "Test Curse");
    const auto cost = [](Server_Player *player, Server_Card *spell) {
        GameEventStorage ges;
        return pay(player, spell, ges, Pay{.preview = true}).response.cost();
    };
    Server_Card *own = put(players[0], "Test Charm", ZoneNames::STACK);
    Server_Card *other = put(players[1], "Test Charm", ZoneNames::STACK);
    curse->setEnchantedPlayerId(players[1]->getPlayerId());
    EXPECT_EQ(cost(players[0], own), "2 W");
    EXPECT_EQ(cost(players[1], other), "4 W");
    curse->setEnchantedPlayerId(players[0]->getPlayerId());
    EXPECT_EQ(cost(players[0], own), "4 W");
    EXPECT_EQ(cost(players[1], other), "2 W");
}

/// `TargetedObjectsDistinct$Amount`: {1} less for your spells and {1} more for an opponent's, for each target.
TEST_F(CostChangeTest, APriceByTargetsFollowsTheArrows)
{
    startGame();
    put(players[0], "Test Target Counter");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *king = put(players[1], "Test King");
    for (int i = 0; i < 2; ++i) {
        Server_Player *p = players[i];
        Server_Card *spell = put(p, "Test Aimed", ZoneNames::STACK);
        ASSERT_EQ(aimAt(p, spell, king), Response::RespOk);
        GameEventStorage g1;
        const Paid one = pay(p, spell, g1, Pay{.preview = true});
        EXPECT_EQ(one.response.cost(), i == 0 ? "2 W" : "4 W");
        EXPECT_FALSE(one.hasIssueContaining("may be changed"));
    }
    // The raise of Test Beyond itself counts the same two targets: 3 R + 1 beyond the first, then -2 or +2.
    for (int i = 0; i < 2; ++i) {
        Server_Player *p = players[i];
        Server_Card *spell = put(p, "Test Beyond", ZoneNames::STACK);
        ASSERT_EQ(aimAt(p, spell, king), Response::RespOk);
        ASSERT_EQ(aimAt(p, spell, bear), Response::RespOk);
        GameEventStorage g2;
        EXPECT_EQ(pay(p, spell, g2, Pay{.preview = true}).response.cost(), i == 0 ? "2 R" : "6 R");
    }
}

/// `TargetedObjects$Amount/Minus.1`: nothing for the first target, one more (or one more `Cost$`) for each after it.
TEST_F(CostChangeTest, TargetsBeyondTheFirstRaiseTheCost)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *king = put(players[1], "Test King");
    const auto preview = [p](Server_Card *spell) {
        GameEventStorage ges;
        return pay(p, spell, ges, Pay{.preview = true});
    };
    Server_Card *generic = put(p, "Test Beyond", ZoneNames::STACK);
    EXPECT_TRUE(preview(generic).hasIssueContaining("Test Beyond")); // no target yet: the cost isn't known
    const char *genericCosts[] = {"3 R", "4 R", "5 R"};
    Server_Card *colored = put(p, "Test Colored Beyond", ZoneNames::STACK);
    const char *coloredCosts[] = {"W U", "W U W U", "W U W U W U"};
    for (int i = 0; i < 3; ++i) {
        for (Server_Card *spell : {generic, colored}) {
            ASSERT_EQ(i == 0   ? aimAt(p, spell, bear)
                      : i == 1 ? aimAt(p, spell, king)
                               : aimAtPlayer(p, spell, players[1]),
                      Response::RespOk);
            const Paid priced = preview(spell);
            EXPECT_EQ(priced.response.cost(), spell == generic ? genericCosts[i] : coloredCosts[i]) << i;
            EXPECT_FALSE(priced.hasIssueContaining("may be changed")) << i;
        }
    }
}

/// `ValidTarget$ You,Card.YouCtrl+inZoneBattlefield`: an opponent's spell aimed at you or your permanent costs {2}
/// more.
TEST_F(CostChangeTest, ATaxOnSpellsAimedAtYouReadsPlayerTargets)
{
    startGame();
    put(players[0], "Test Siege");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    const auto cost = [this](auto aim, int caster) {
        Server_Card *spell = put(players[caster], "Test Beyond", ZoneNames::STACK);
        EXPECT_EQ(aim(players[caster], spell), Response::RespOk);
        GameEventStorage ges;
        return pay(players[caster], spell, ges, Pay{.preview = true}).response.cost();
    };
    const auto at = [](Server_Card *card) {
        return [card](Server_Player *p, Server_Card *spell) { return aimAt(p, spell, card); };
    };
    const auto atPlayer = [](Server_Player *target) {
        return [target](Server_Player *p, Server_Card *spell) { return aimAtPlayer(p, spell, target); };
    };
    EXPECT_EQ(cost(atPlayer(players[0]), 1), "5 R");
    EXPECT_EQ(cost(at(mine), 1), "5 R");
    EXPECT_EQ(cost(atPlayer(players[1]), 1), "3 R");
    EXPECT_EQ(cost(at(theirs), 1), "3 R");
    EXPECT_EQ(cost(atPlayer(players[0]), 0), "3 R"); // your own spell
}

/// #4337: the granted tax counts only once the mode that grants it was named as the card entered.
TEST_F(CostChangeTest, ATaxGrantedByAModeNamedAsItEntersFollowsTheMode)
{
    startGame();
    Server_Player *p = players[0];
    const auto enterChoosing = [&](const QString &mode) {
        Server_Card *inHand = put(p, "Test Mode Siege", ZoneNames::HAND);
        ASSERT_NE(inHand, nullptr);
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(p->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(p->getPlayerId());
        move->set_target_zone(ZoneNames::TABLE);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        ResponseContainer moveRc(0);
        GameEventStorage moveGes;
        ASSERT_EQ(p->processGameCommand(command, moveRc, moveGes), Response::RespOk);
        const int option = pendingOptionIndex(game, mode);
        ASSERT_GE(option, 0) << "the mode is asked as the card enters";
        Command_PromptResponse pick;
        pick.set_prompt_id(static_cast<quint32>(game->getPendingResolve()->promptId));
        pick.add_option(static_cast<quint32>(option));
        ResponseContainer pickRc(0);
        GameEventStorage pickGes;
        ASSERT_EQ(p->cmdPromptResponse(pick, pickRc, pickGes), Response::RespOk);
    };
    const auto cost = [&] {
        Server_Card *spell = put(players[1], "Test Beyond", ZoneNames::STACK);
        EXPECT_EQ(aimAtPlayer(players[1], spell, p), Response::RespOk);
        GameEventStorage ges;
        return pay(players[1], spell, ges, Pay{.preview = true}).response.cost();
    };
    ASSERT_NO_FATAL_FAILURE(enterChoosing(QStringLiteral("East")));
    EXPECT_EQ(cost(), "3 R");
    ASSERT_NO_FATAL_FAILURE(enterChoosing(QStringLiteral("West")));
    EXPECT_EQ(cost(), "5 R");
}

/// #1191: the type picked in the prompt as the card enters is the one the card shows and the one that is priced.
TEST_F(CostChangeTest, TheTypePickedAsItEntersIsShownAndReducesOnlyThatType)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *inHand = put(p, "Test Incubator", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    const int incubatorId = inHand->getId();
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(p->getPlayerId());
    move->set_start_zone(ZoneNames::HAND);
    move->set_target_player_id(p->getPlayerId());
    move->set_target_zone(ZoneNames::TABLE);
    move->set_x(0);
    move->set_y(0);
    move->mutable_cards_to_move()->add_card()->set_card_id(incubatorId);
    ResponseContainer moveRc(0);
    GameEventStorage moveGes;
    ASSERT_EQ(p->processGameCommand(command, moveRc, moveGes), Response::RespOk);
    Server_Card *incubator = zone(p, ZoneNames::TABLE)->getCard(incubatorId);
    ASSERT_NE(incubator, nullptr);

    const int bird = pendingOptionIndex(game, QStringLiteral("Bird"));
    ASSERT_GE(bird, 0) << "the type is asked as the card enters";
    Command_PromptResponse pick;
    pick.set_prompt_id(static_cast<quint32>(game->getPendingResolve()->promptId));
    pick.add_option(static_cast<quint32>(bird));
    ResponseContainer pickRc(0);
    GameEventStorage pickGes;
    ASSERT_EQ(p->cmdPromptResponse(pick, pickRc, pickGes), Response::RespOk);
    EXPECT_EQ(incubator->getChosenType(), QStringLiteral("Bird"));
    EXPECT_TRUE(incubator->getAnnotation().contains(QStringLiteral("Chosen: Bird")));

    Server_Card *crafter = put(p, "Test Crafter", ZoneNames::STACK);
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::STACK);
    ASSERT_NE(crafter, nullptr);
    ASSERT_NE(ogre, nullptr);
    const auto cost = [p](const Server_Card *spell) {
        GameEventStorage ges;
        const Paid planned = pay(p, spell, ges, Pay{.preview = true});
        EXPECT_EQ(planned.code, Response::RespOk);
        return planned.response.cost();
    };
    EXPECT_EQ(cost(crafter), "1 U") << "a Bird costs {2} less";
    EXPECT_EQ(cost(ogre), "3 R") << "not a Bird";

    Command_UndoResolve undo;
    ResponseContainer undoRc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(p->cmdUndoResolve(undo, undoRc, undoGes), Response::RespOk);
    EXPECT_TRUE(incubator->getChosenType().isEmpty());
    EXPECT_FALSE(incubator->getAnnotation().contains(QStringLiteral("Chosen:")));
    EXPECT_EQ(cost(crafter), "3 U") << "no type is chosen any more";
    EXPECT_EQ(cost(ogre), "3 R");
}

/// A cost static another permanent granted to a creature (`AddStaticAbility$`): a later Dress Down takes the
/// creature's abilities, and the granted static with them (CR 613.1f).
TEST_F(CostChangeTest, AGrantedCostStaticIsLostWhenTheReceiverLosesAbilities)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Lender");
    put(p, "Test Bear");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    ASSERT_NE(charm, nullptr);
    auto price = [&]() {
        GameEventStorage ges;
        return pay(p, charm, ges, Pay{.preview = true});
    };
    const Paid before = price();
    ASSERT_EQ(before.code, Response::RespOk);
    EXPECT_EQ(before.response.cost(), "1 W");
    ASSERT_NE(put(p, "Test Dress Down"), nullptr);
    const Paid after = price();
    ASSERT_EQ(after.code, Response::RespOk);
    EXPECT_EQ(after.response.cost(), "2 W");
    EXPECT_FALSE(after.hasIssueContaining("may be changed"));
}

/// A cost static on a creature (printed or granted): once the creature loses all abilities, the static no longer
/// changes any cost.
TEST_F(CostChangeTest, ACostStaticOnACreatureStopsWhenItLosesAbilities)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    put(opponent, "Test Toll");
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    ASSERT_NE(charm, nullptr);
    auto price = [&]() {
        GameEventStorage ges;
        return pay(p, charm, ges, Pay{.preview = true});
    };
    const Paid before = price();
    ASSERT_EQ(before.code, Response::RespOk);
    EXPECT_EQ(before.response.cost(), "3 W");
    ASSERT_NE(put(opponent, "Test Dress Down"), nullptr);
    const Paid after = price();
    ASSERT_EQ(after.code, Response::RespOk);
    EXPECT_EQ(after.response.cost(), "2 W");
    EXPECT_FALSE(after.hasIssueContaining("may be changed"));
}

/// A permanent whose ability loss is unclear does not put a cost in doubt when none of its statics could change that
/// cost: Humility and March of the Machines only have plain Continuous lines, so a plain spell is still auto-paid.
TEST_F(CostChangeTest, AnUnclearAbilityLossWithoutACostStaticLeavesTheCostAlone)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *humility = put(p, "Test Humility");
    Server_Card *march = put(p, "Test March");
    ASSERT_TRUE(humility && march);
    ASSERT_EQ(abilityLossOf(game, server.library, humility).kind, AbilityLossKind::Unknown);
    ASSERT_EQ(abilityLossOf(game, server.library, march).kind, AbilityLossKind::Unknown);
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    ASSERT_NE(charm, nullptr);
    GameEventStorage preview;
    const Paid planned = pay(p, charm, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_EQ(planned.response.cost(), "2 W");
    EXPECT_FALSE(planned.hasIssueContaining("may be changed"));

    setPool(p, "w", 3);
    GameEventStorage ges;
    const Paid paid = pay(p, charm, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid()) << "the exact pool pays the spell automatically";
    EXPECT_FALSE(paid.hasIssueContaining("may be changed"));
}

/// The same unclear loss still leaves a cost in doubt when the permanent's static could change it.
TEST_F(CostChangeTest, AnUnclearAbilityLossWithACostStaticStillRaisesTheDoubt)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Humility"), nullptr);
    ASSERT_NE(put(p, "Test March"), nullptr);
    ASSERT_NE(put(players[1], "Test Toll"), nullptr);
    Server_Card *charm = put(p, "Test Charm", ZoneNames::STACK);
    ASSERT_NE(charm, nullptr);
    GameEventStorage preview;
    const Paid planned = pay(p, charm, preview, Pay{.preview = true});
    ASSERT_EQ(planned.code, Response::RespOk);
    EXPECT_TRUE(planned.hasIssueContaining("Test Toll"));
}
