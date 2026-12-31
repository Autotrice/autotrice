/** @file fix_2579_mana_ability_facts_test.cpp
 *  @brief #2579: the mana-ability predicates (hasManaAbility, canProduceManaColor, hasAbility Activated[.hasTapCost])
 *  see mana made by a SubAbility$, activated abilities that come from keywords, and what the board grants or takes
 *  away. Each scenario resolves a targeting spell or ability, or reads a static's result. Made-up scripts, each the
 *  shape of the Forge card its comment names.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <utility>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wall", "Name:Test Wall\nManaCost:2\nTypes:Artifact\n"},
    // Nyx Lotus
    {"lotus", "Name:Test Lotus\nManaCost:4\nTypes:Artifact\n"
              "A:AB$ ChooseColor | Cost$ T | SubAbility$ DBMana\n"
              "SVar:DBMana:DB$ Mana | Produced$ Chosen | Amount$ X | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearChosenColor$ True\nSVar:X:Count$Devotion.Chosen\n"},
    // Victory Chimes
    {"chimes", "Name:Test Chimes\nManaCost:3\nTypes:Artifact\n"
               "A:AB$ ChoosePlayer | Cost$ T | Defined$ You | Choices$ Player | SubAbility$ DBMana\n"
               "SVar:DBMana:DB$ Mana | Produced$ C | Defined$ ChosenPlayer\n"},
    // Mana Screw
    {"coin", "Name:Test Coin\nManaCost:1\nTypes:Artifact\n"
             "A:AB$ FlipCoin | Cost$ 1 | WinSubAbility$ DBMana\nSVar:DBMana:DB$ Mana | Produced$ C | Amount$ 2\n"},
    // The Warring Triad: it targets, so it is no mana ability (CR 605.1a)
    {"gift", "Name:Test Gift\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ G\n"},
    // Herald of Anafenza
    {"outlaster", "Name:Test Outlaster\nManaCost:W\nTypes:Creature Human\nPT:1/2\nK:Outlast:2 W\n"},
    {"sword", "Name:Test Sword\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:2\n"},
    {"crewed", "Name:Test Wagon\nManaCost:2\nTypes:Artifact Vehicle\nPT:3/3\nK:Crew:2\n"},
    {"flyer", "Name:Test Flyer\nManaCost:2\nTypes:Creature Bird\nPT:1/1\nK:Flying\nK:Ward:2\n"},
    // Cryptolith Rite
    {"rite", "Name:Test Rite\nManaCost:1 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ AnyMana\n"
             "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    // Tazri, Stalwart Survivor, without an ability of its own; and a creature that prints the same gate
    {"survivor", "Name:Test Survivor\nManaCost:2 W\nTypes:Creature Human\nPT:3/3\n"
                 "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Mana\n"
                 "SVar:Mana:AB$ ManaReflected | Cost$ T | Valid$ Defined.Self | ColorOrType$ Color | ReflectProperty$ "
                 "Is | IsPresent$ Card.Self+hasAbility Activated.otherAbility\n"},
    {"asker", "Name:Test Asker\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | IsPresent$ Card.Self+hasAbility Activated.otherAbility\n"},
    {"able", "Name:Test Able Asker\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nK:Outlast:2 G\n"
             "A:AB$ Mana | Cost$ T | Produced$ G | IsPresent$ Card.Self+hasAbility Activated.otherAbility\n"},
    // A soulbond creature that makes mana while it is paired
    {"mate", "Name:Test Mate\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
             "S:Mode$ Continuous | Affected$ Creature.Self+Paired | AddAbility$ AnyMana\n"
             "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    // Spectral Gateguards, Frondland Felidar
    {"gateguards", "Name:Test Gateguards\nManaCost:4 W\nTypes:Creature Spirit Soldier\nPT:2/5\nK:Soulbond\n"
                   "S:Mode$ Continuous | Affected$ Creature.PairedWith,Creature.Self+Paired | AddKeyword$ Vigilance\n"},
    {"felidar", "Name:Test Felidar\nManaCost:2 G W\nTypes:Creature Cat Beast\nPT:3/5\nK:Vigilance\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl+withVigilance | AddAbility$ ABTap\n"
                "SVar:ABTap:AB$ Tap | Cost$ 1 T | ValidTgts$ Creature\n"},
    // Mana for flyers only, and a static that takes flying away
    {"nest", "Name:Test Nest\nManaCost:1 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl+withFlying | AddAbility$ AnyMana\n"
             "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    {"net", "Name:Test Net\nManaCost:1 G\nTypes:Enchantment\n"
            "S:Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Flying\n"},
    // Galazeth Prismari
    {"galazeth", "Name:Test Galazeth\nManaCost:2 U R\nTypes:Creature Dragon\nPT:3/4\n"
                 "S:Mode$ Continuous | Affected$ Artifact.YouCtrl | AddAbility$ AnyMana\n"
                 "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    // A selector no reader knows: it may reach any card.
    {"riddle", "Name:Test Riddle\nManaCost:2\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Artifact.bogusProperty | AddAbility$ AnyMana\n"
               "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    // An activated ability that isn't mana, for artifacts
    {"drill", "Name:Test Drill\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Ping\n"
              "SVar:Ping:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1\n"},
    // Raggadragga, Goreguts Boss
    {"boss", "Name:Test Boss\nManaCost:2 R G\nTypes:Creature Boar\nPT:4/4\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl+hasManaAbility | AddPower$ 2 | AddToughness$ 2\n"},
    // Humility for creatures, the size kept
    {"hush", "Name:Test Hush\nManaCost:2 W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"dork", "Name:Test Dork\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    // Ancient Tomb, Blood Moon
    {"tomb", "Name:Test Tomb\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"moon", "Name:Test Moon\nManaCost:2 R\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Land.nonBasic | AddType$ Mountain | RemoveLandTypes$ True\n"},
    // Song of the Dryads, as a static that needs no attaching
    {"song", "Name:Test Song\nManaCost:2 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Artifact | AddType$ Land & Forest | RemoveCardTypes$ True | "
             "RemoveLandTypes$ True\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C\n"},
    // Contamination, Damping Sphere, Mana Reflection
    {"taint", "Name:Test Taint\nManaCost:2 B\nTypes:Enchantment\n"
              "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ ProduceB\n"
              "SVar:ProduceB:DB$ ReplaceMana | ReplaceMana$ B\n"},
    {"double", "Name:Test Double\nManaCost:4 G G\nTypes:Enchantment\n"
               "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidActivator$ You | ValidCard$ Permanent | "
               "ReplaceWith$ ProduceTwice\nSVar:ProduceTwice:DB$ ReplaceMana | ReplaceAmount$ 2\n"},
    // Blood Sun, and a land with an ability that makes no mana
    {"sun", "Name:Test Sun\nManaCost:2 R\nTypes:Enchantment\n"
            "S:Mode$ Continuous | Affected$ Land | RemoveNonManaAbilities$ True\n"},
    {"mill", "Name:Test Mill\nTypes:Land\nA:AB$ Draw | Cost$ 2 T | NumCards$ 1\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    // Song of the Dryads for enchantments only; Urborg; Prismatic Omen; Phantasmal Terrain
    {"grove", "Name:Test Grove Song\nManaCost:2 G\nTypes:Artifact\n"
              "S:Mode$ Continuous | Affected$ Enchantment | AddType$ Land & Forest | RemoveCardTypes$ True | "
              "RemoveLandTypes$ True\n"},
    {"tree", "Name:Test Tree\nTypes:Land\nS:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ AnyMana\n"
             "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    {"urborg", "Name:Test Urborg\nTypes:Legendary Land\nS:Mode$ Continuous | Affected$ Land | AddType$ Swamp\n"},
    {"omen", "Name:Test Omen\nManaCost:1 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Island\n"},
    {"terrain", "Name:Test Terrain\nManaCost:U U\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Land | AddType$ ChosenType | RemoveLandTypes$ True\n"},
    // Paradise Mantle, Squirrel Nest
    {"mantle", "Name:Test Mantle\nManaCost:0\nTypes:Artifact Equipment\nK:Equip:1\n"
               "S:Mode$ Continuous | Affected$ Creature.EquippedBy | AddAbility$ AnyMana\n"
               "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    {"cage", "Name:Test Cage\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | RemoveAllAbilities$ True\n"},
    // An Animate that makes a land a Swamp
    {"mire", "Name:Test Mire\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ Animate | ValidTgts$ Land | Types$ Swamp | RemoveLandTypes$ True | Duration$ UntilEndOfTurn\n"},
    // Ashiok, Dream Render's static, with a keyword no list has
    {"gag", "Name:Test Gag\nManaCost:2\nTypes:Enchantment\n"
            "S:Mode$ Continuous | Affected$ Opponent | AddKeyword$ NobodyKnowsThis\n"},
    // A keyword lord, so that keyword walks read every creature's facts
    {"banner", "Name:Test Banner\nManaCost:3\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Haste\n"},
    // Magewright's Stone
    {"stone", "Name:Test Stone\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Untap | Cost$ 1 T | ValidTgts$ Creature.hasAbility Activated.hasTapCost\n"},
    // Midnight Arsonist's effect, Break the Ice
    {"arson", "Name:Test Arson\nManaCost:3 R\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Artifact.!hasManaAbility\n"},
    {"thaw", "Name:Test Thaw\nManaCost:B B\nTypes:Sorcery\n"
             "A:SP$ Destroy | ValidTgts$ Land.Snow,Land.canProduceManaColor Colorless\n"},
    {"awaken", "Name:Test Awaken\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ Animate | ValidTgts$ Creature | Abilities$ ABMana | Duration$ UntilEndOfTurn\n"
               "SVar:ABMana:AB$ Mana | Cost$ T | Produced$ G\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[path, text] : kScripts) {
        const QString name = QString::fromUtf8(text).section(QLatin1Char('\n'), 0, 0).mid(5);
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ManaAbilityFactsTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame()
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
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    rules::Match match(const rules::ValidSelector &selector, const Server_Card *card, bool youControl = true)
    {
        return selector.matches(serverrules::factsOf(server.library, card, youControl));
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// The first mana ability of @p card, activated through the tap-for-mana command.
    Response::ResponseCode tapForMana(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        ResponseContainer answer(0);
        GameEventStorage ges;
        return player->processGameCommand(command, answer, ges);
    }

    static int greenPool(Server_Player *player)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String("g")) {
                return counter->getCount();
            }
        }
        return -1;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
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
        return send(from, command);
    }

    /// @p caster's @p name spell, aimed at @p target (a permanent of @p owner) and resolved.
    Response::ResponseCode castAt(Server_Player *caster, const QString &name, Server_Player *owner, Server_Card *target)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        if (!spell) {
            return Response::RespInternalError;
        }
        if (const auto aimed = arrowCmd(caster, spell, owner, target); aimed != Response::RespOk) {
            return aimed;
        }
        return resolveCmd(caster, spell);
    }

    void attach(Server_Card *attachment, Server_Card *host)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_card_id(attachment->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(host->getId());
        ASSERT_EQ(send(players[0], command), Response::RespOk);
        ASSERT_EQ(attachment->getParentCard(), host);
    }

    /// The first ability of @p source aimed at @p target (a permanent of @p owner) and resolved.
    Response::ResponseCode
    activateAt(Server_Player *player, Server_Card *source, Server_Player *owner, Server_Card *target)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility()) {
                if (const auto aimed = arrowCmd(player, card, owner, target); aimed != Response::RespOk) {
                    return aimed;
                }
                return resolveCmd(player, card);
            }
        }
        ADD_FAILURE() << "no ability on the stack";
        return Response::RespInternalError;
    }

    static bool onTable(Server_Player *player, const Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(const_cast<Server_Card *>(card));
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    rules::Match is(const char *selector, const Server_Card *card)
    {
        const rules::ValidSelector parsed = rules::ValidSelector::parse(QString::fromLatin1(selector));
        EXPECT_TRUE(parsed.isSupported()) << selector;
        return match(parsed, card);
    }
};

// Nyx Lotus and Victory Chimes make their mana in a SubAbility$: Midnight Arsonist can't destroy them.
TEST_F(ManaAbilityFactsTest, SubAbilityManaIsAManaAbility)
{
    startGame();
    for (const char *name : {"Test Lotus", "Test Chimes", "Test Coin"}) {
        Server_Card *rock = put(players[1], name);
        ASSERT_NE(rock, nullptr);
        EXPECT_EQ(is("Artifact.hasManaAbility", rock), rules::Match::Yes) << name;
        EXPECT_NE(castAt(players[0], "Test Arson", players[1], rock), Response::RespOk) << name;
        EXPECT_TRUE(onTable(players[1], rock)) << name;
    }
}

TEST_F(ManaAbilityFactsTest, ArtifactWithoutManaIsStillDestroyed)
{
    startGame();
    for (const char *name : {"Test Wall", "Test Sword", "Test Gift"}) {
        Server_Card *artifact = put(players[1], name);
        ASSERT_NE(artifact, nullptr);
        EXPECT_EQ(castAt(players[0], "Test Arson", players[1], artifact), Response::RespOk) << name;
        EXPECT_FALSE(onTable(players[1], artifact)) << name;
    }
}

TEST_F(ManaAbilityFactsTest, SubAbilityManaListsWhatItCanName)
{
    startGame();
    Server_Card *lotus = put(players[0], "Test Lotus");
    Server_Card *chimes = put(players[0], "Test Chimes");
    EXPECT_EQ(is("Card.canProduceManaColor Colorless", chimes), rules::Match::Yes);
    EXPECT_EQ(is("Card.canProduceManaColor Green", chimes), rules::Match::No);
    EXPECT_EQ(is("Card.canProduceManaColor Green", lotus), rules::Match::Unknown); // a chosen colour
}

// Magewright's Stone untaps a creature whose only {T} ability is its Outlast keyword.
TEST_F(ManaAbilityFactsTest, OutlastIsATapAbility)
{
    startGame();
    Server_Card *stone = put(players[0], "Test Stone");
    Server_Card *outlaster = put(players[0], "Test Outlaster");
    ASSERT_EQ(tapCmd(players[0], outlaster, true), Response::RespOk);
    ASSERT_TRUE(outlaster->getTapped());
    EXPECT_EQ(activateAt(players[0], stone, players[0], outlaster), Response::RespOk);
    EXPECT_FALSE(outlaster->getTapped());
}

TEST_F(ManaAbilityFactsTest, CreatureWithNoTapAbilityIsRefused)
{
    startGame();
    Server_Card *stone = put(players[0], "Test Stone");
    Server_Card *flyer = put(players[0], "Test Flyer");
    ASSERT_EQ(tapCmd(players[0], flyer, true), Response::RespOk);
    EXPECT_NE(activateAt(players[0], stone, players[0], flyer), Response::RespOk);
    EXPECT_TRUE(flyer->getTapped());
}

// Tazri, Stalwart Survivor: "Activate only if this creature has another activated ability." The granted ability is an
// activated one, but not another one.
TEST_F(ManaAbilityFactsTest, AGrantedAbilityIsNotItsOwnOtherAbility)
{
    const char *other = "Card.hasAbility Activated.otherAbility";
    startGame();
    Server_Card *survivor = put(players[0], "Test Survivor");
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_EQ(is("Card.hasAbility Activated", bear), rules::Match::Yes);
    EXPECT_EQ(is(other, bear), rules::Match::No);
    EXPECT_EQ(is(other, survivor), rules::Match::No);
    EXPECT_EQ(is(other, put(players[0], "Test Dork")), rules::Match::Yes);
    EXPECT_EQ(is(other, put(players[0], "Test Outlaster")), rules::Match::Yes);
    put(players[0], "Test Survivor");
    EXPECT_EQ(is(other, bear), rules::Match::Yes); // each of the two is the other's "another"
}

// The same gate, run by a real tap for mana.
TEST_F(ManaAbilityFactsTest, AGateOnAnotherAbilityDecidesTheTap)
{
    startGame();
    Server_Card *asker = put(players[0], "Test Asker");
    Server_Card *able = put(players[0], "Test Able Asker");
    ASSERT_TRUE(asker && able);
    asker->setSummoningSick(false);
    able->setSummoningSick(false);
    EXPECT_EQ(tapForMana(players[0], asker), Response::RespContextError); // a firm No, not "tap it by hand"
    EXPECT_FALSE(asker->getTapped());
    EXPECT_EQ(greenPool(players[0]), 0);

    EXPECT_EQ(tapForMana(players[0], able), Response::RespOk);
    EXPECT_TRUE(able->getTapped());
    EXPECT_EQ(greenPool(players[0]), 1);

    put(players[0], "Test Drill"); // now it has another one
    EXPECT_EQ(tapForMana(players[0], asker), Response::RespOk);
    EXPECT_TRUE(asker->getTapped());
    EXPECT_EQ(greenPool(players[0]), 2);
}

TEST_F(ManaAbilityFactsTest, EquipAndCrewAreActivatedAbilities)
{
    startGame();
    for (const char *name : {"Test Sword", "Test Wagon"}) {
        Server_Card *card = put(players[0], name);
        EXPECT_EQ(is("Card.hasAbility Activated", card), rules::Match::Yes) << name;
        EXPECT_EQ(is("Card.hasAbility Activated.hasTapCost", card), rules::Match::No) << name;
        EXPECT_EQ(is("Card.hasManaAbility", card), rules::Match::No) << name;
    }
    EXPECT_EQ(is("Card.hasAbility Activated", put(players[0], "Test Flyer")), rules::Match::No);
}

// Cryptolith Rite and Raggadragga: each creature you control has a mana ability, so each gets +2/+2.
TEST_F(ManaAbilityFactsTest, GrantedManaAbilityFeedsAStatic)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *boss = put(players[0], "Test Boss");
    Server_Card *theirs = put(players[1], "Test Bear");
    recompute();
    EXPECT_EQ(bear->getPT(), "2/2");
    Server_Card *rite = put(players[0], "Test Rite");
    recompute();
    EXPECT_EQ(bear->getPT(), "4/4");
    EXPECT_EQ(boss->getPT(), "6/6");
    EXPECT_EQ(theirs->getPT(), "2/2");
    CardToMove move;
    move.set_card_id(rite->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    recompute();
    EXPECT_EQ(bear->getPT(), "2/2"); // the ability went with the Rite
}

// Galazeth Prismari and Midnight Arsonist: the grant covers its controller's artifacts only.
TEST_F(ManaAbilityFactsTest, GrantedManaAbilityProtectsFromArson)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Galazeth"), nullptr);
    Server_Card *covered = put(players[1], "Test Wall");
    Server_Card *open = put(players[2], "Test Wall");
    EXPECT_NE(castAt(players[0], "Test Arson", players[1], covered), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], covered));
    EXPECT_EQ(castAt(players[0], "Test Arson", players[2], open), Response::RespOk);
    EXPECT_FALSE(onTable(players[2], open));
}

// Cryptolith Rite and Magewright's Stone.
TEST_F(ManaAbilityFactsTest, GrantedTapAbilityIsALegalTarget)
{
    startGame();
    Server_Card *stone = put(players[0], "Test Stone");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(put(players[0], "Test Rite"), nullptr);
    ASSERT_EQ(tapCmd(players[0], bear, true), Response::RespOk);
    EXPECT_EQ(activateAt(players[0], stone, players[0], bear), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
}

// A grant whose selector can't be read leaves the artifact undecided: nothing is destroyed on a guess.
TEST_F(ManaAbilityFactsTest, UnreadableGrantStaysManual)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Riddle"), nullptr);
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *chimes = put(players[1], "Test Chimes");
    EXPECT_EQ(is("Artifact.hasManaAbility", wall), rules::Match::Unknown);
    EXPECT_EQ(is("Artifact.hasManaAbility", chimes), rules::Match::Yes);
    EXPECT_NE(castAt(players[0], "Test Arson", players[1], wall), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], wall));
}

TEST_F(ManaAbilityFactsTest, GrantedNonManaAbilityIsNoManaAbility)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Drill"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_EQ(is("Creature.hasAbility Activated.hasTapCost", bear), rules::Match::Yes);
    EXPECT_EQ(is("Creature.hasManaAbility", bear), rules::Match::No);
}

// An Animate's Abilities$ is a grant too, for as long as it lasts.
TEST_F(ManaAbilityFactsTest, AnimateGrantIsRead)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(put(players[0], "Test Boss"), nullptr);
    ASSERT_EQ(is("Creature.hasManaAbility", bear), rules::Match::No);
    ASSERT_EQ(castAt(players[0], "Test Awaken", players[0], bear), Response::RespOk);
    EXPECT_EQ(is("Creature.hasManaAbility", bear), rules::Match::Yes);
    recompute();
    EXPECT_EQ(bear->getPT(), "4/4");
}

// A creature that lost its abilities has no mana ability; a grant newer than the loss still counts (CR 613.7).
TEST_F(ManaAbilityFactsTest, LostAbilitiesAreNotCounted)
{
    startGame();
    Server_Card *dork = put(players[0], "Test Dork");
    EXPECT_EQ(is("Creature.hasManaAbility", dork), rules::Match::Yes);
    ASSERT_NE(put(players[1], "Test Hush"), nullptr);
    EXPECT_EQ(is("Creature.hasManaAbility", dork), rules::Match::No);
    EXPECT_EQ(is("Creature.hasAbility Activated", dork), rules::Match::No);
    ASSERT_NE(put(players[0], "Test Rite"), nullptr);
    EXPECT_EQ(is("Creature.hasManaAbility", dork), rules::Match::Yes);
}

// Blood Moon and Break the Ice: Ancient Tomb is a Mountain that makes only {R}.
TEST_F(ManaAbilityFactsTest, BloodMoonTakesThePrintedManaAbility)
{
    startGame();
    Server_Card *first = put(players[1], "Test Tomb");
    Server_Card *second = put(players[1], "Test Tomb");
    EXPECT_EQ(castAt(players[0], "Test Thaw", players[1], first), Response::RespOk);
    EXPECT_FALSE(onTable(players[1], first));
    ASSERT_NE(put(players[1], "Test Moon"), nullptr);
    EXPECT_EQ(is("Land.canProduceManaColor Red", second), rules::Match::Yes);
    EXPECT_EQ(is("Land.canProduceManaColor Colorless", second), rules::Match::No);
    EXPECT_NE(castAt(players[0], "Test Thaw", players[1], second), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], second));
}

// Song of the Dryads and Break the Ice: Sol Ring is a Forest that makes only {G}.
TEST_F(ManaAbilityFactsTest, BecomingALandTakesThePrintedManaAbility)
{
    startGame();
    Server_Card *rock = put(players[1], "Test Rock");
    EXPECT_EQ(is("Card.canProduceManaColor Colorless", rock), rules::Match::Yes);
    ASSERT_NE(put(players[1], "Test Song"), nullptr);
    EXPECT_EQ(is("Land.canProduceManaColor Green", rock), rules::Match::Yes);
    EXPECT_EQ(is("Land.canProduceManaColor Colorless", rock), rules::Match::No);
    EXPECT_NE(castAt(players[0], "Test Thaw", players[1], rock), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], rock));
}

// Contamination (CR 106.7): what the land's own text makes says nothing, so nothing is destroyed on a guess.
TEST_F(ManaAbilityFactsTest, ReplacedManaTypeStaysManual)
{
    startGame();
    Server_Card *tomb = put(players[1], "Test Tomb");
    ASSERT_NE(put(players[1], "Test Double"), nullptr);
    EXPECT_EQ(is("Land.canProduceManaColor Colorless", tomb), rules::Match::Yes); // more of it is the same type
    EXPECT_EQ(is("Land.canProduceManaColor Black", tomb), rules::Match::No);
    ASSERT_NE(put(players[2], "Test Taint"), nullptr);
    EXPECT_EQ(is("Land.canProduceManaColor Colorless", tomb), rules::Match::Unknown);
    EXPECT_EQ(is("Land.canProduceManaColor Black", tomb), rules::Match::Unknown);
    EXPECT_EQ(is("Land.hasManaAbility", tomb), rules::Match::Yes);
    EXPECT_NE(castAt(players[0], "Test Thaw", players[1], tomb), Response::RespOk);
    EXPECT_TRUE(onTable(players[1], tomb));
}

// Blood Sun: a land keeps its mana abilities; the others are not claimed any more.
TEST_F(ManaAbilityFactsTest, LostNonManaAbilitiesAreNotClaimed)
{
    startGame();
    Server_Card *mill = put(players[0], "Test Mill");
    Server_Card *forest = put(players[0], "Test Forest");
    Server_Card *dork = put(players[0], "Test Dork");
    EXPECT_EQ(is("Land.hasAbility Activated", mill), rules::Match::Yes);
    ASSERT_NE(put(players[1], "Test Sun"), nullptr);
    EXPECT_EQ(is("Land.hasAbility Activated", mill), rules::Match::Unknown);
    EXPECT_EQ(is("Land.hasManaAbility", mill), rules::Match::No);
    EXPECT_EQ(is("Land.hasAbility Activated.hasTapCost", forest), rules::Match::Yes);
    EXPECT_EQ(is("Land.hasManaAbility", forest), rules::Match::Yes);
    EXPECT_EQ(is("Creature.hasAbility Activated", dork), rules::Match::Yes);
}

// Song of the Dryads on Cryptolith Rite: the Rite is a Forest with no other ability, so it grants nothing.
TEST_F(ManaAbilityFactsTest, SourceThatLostItsTextGrantsNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(put(players[0], "Test Boss"), nullptr);
    ASSERT_NE(put(players[0], "Test Rite"), nullptr);
    recompute();
    EXPECT_EQ(bear->getPT(), "4/4");
    ASSERT_NE(put(players[1], "Test Grove Song"), nullptr);
    recompute();
    EXPECT_EQ(is("Creature.hasManaAbility", bear), rules::Match::No);
    EXPECT_EQ(bear->getPT(), "2/2");
}

// The World Tree under Blood Moon grants nothing; under Blood Sun it isn't claimed.
TEST_F(ManaAbilityFactsTest, LandSourceThatLostItsText)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Tree"), nullptr);
    Server_Card *forest = put(players[0], "Test Forest");
    EXPECT_EQ(is("Land.canProduceManaColor Blue", forest), rules::Match::Yes);
    Server_Card *sun = put(players[1], "Test Sun");
    EXPECT_EQ(is("Land.canProduceManaColor Blue", forest), rules::Match::Unknown);
    CardToMove move;
    move.set_card_id(sun->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_NE(put(players[1], "Test Moon"), nullptr);
    EXPECT_EQ(is("Land.canProduceManaColor Blue", forest), rules::Match::No);
    EXPECT_EQ(is("Land.canProduceManaColor Green", forest), rules::Match::Yes);
}

// Urborg under Blood Moon gives no Swamps, but the type walk still adds them: nothing is claimed.
TEST_F(ManaAbilityFactsTest, TypeSourceThatLostItsTextStaysManual)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Urborg"), nullptr);
    Server_Card *forest = put(players[0], "Test Forest");
    EXPECT_EQ(is("Land.canProduceManaColor Black", forest), rules::Match::Yes);
    ASSERT_NE(put(players[1], "Test Moon"), nullptr);
    EXPECT_EQ(is("Land.canProduceManaColor Black", forest), rules::Match::Unknown);
}

// Prismatic Omen and Blood Moon: the timestamps decide, not the seats.
TEST_F(ManaAbilityFactsTest, TwoLandTypeChangesStayManual)
{
    startGame();
    Server_Card *tomb = put(players[0], "Test Tomb");
    Server_Card *forest = put(players[0], "Test Forest");
    ASSERT_NE(put(players[1], "Test Moon"), nullptr);
    EXPECT_EQ(is("Land.canProduceManaColor Red", tomb), rules::Match::Yes);
    ASSERT_NE(put(players[0], "Test Omen"), nullptr);
    EXPECT_EQ(is("Land.canProduceManaColor Blue", tomb), rules::Match::Unknown);
    EXPECT_EQ(is("Land.canProduceManaColor Blue", forest), rules::Match::Yes); // the Moon leaves basics alone
}

TEST_F(ManaAbilityFactsTest, UnrecordedChosenTypeStaysManual)
{
    startGame();
    Server_Card *mill = put(players[0], "Test Mill");
    EXPECT_EQ(is("Land.hasManaAbility", mill), rules::Match::No);
    Server_Card *terrain = put(players[1], "Test Terrain");
    ASSERT_NE(terrain, nullptr);
    ASSERT_TRUE(terrain->getChosenType().isEmpty());
    EXPECT_EQ(is("Land.hasManaAbility", mill), rules::Match::Unknown);
}

// Paradise Mantle and an Aura that takes abilities: only the permanent each is attached to changes.
TEST_F(ManaAbilityFactsTest, AttachedLinesReachTheirHostOnly)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *dork = put(players[0], "Test Dork");
    Server_Card *otherDork = put(players[0], "Test Dork");
    attach(put(players[0], "Test Mantle"), bear);
    attach(put(players[0], "Test Cage"), dork);
    EXPECT_EQ(is("Creature.hasManaAbility", bear), rules::Match::Yes);
    EXPECT_EQ(is("Creature.hasManaAbility", other), rules::Match::No);
    EXPECT_EQ(is("Creature.hasManaAbility", dork), rules::Match::No);
    EXPECT_EQ(is("Creature.hasManaAbility", otherDork), rules::Match::Yes);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(is("Creature.hasManaAbility", otherDork), rules::Match::Yes);
    EXPECT_EQ(is("Creature.hasManaAbility", bear), rules::Match::Yes);
    EXPECT_EQ(is("Creature.hasManaAbility", other), rules::Match::No);
    EXPECT_EQ(is("Creature.hasManaAbility", dork), rules::Match::No);
}

TEST_F(ManaAbilityFactsTest, AnimateToABasicTypeTakesThePrintedAbilities)
{
    startGame();
    Server_Card *tomb = put(players[0], "Test Tomb");
    ASSERT_EQ(castAt(players[0], "Test Mire", players[0], tomb), Response::RespOk);
    EXPECT_EQ(is("Land.canProduceManaColor Black", tomb), rules::Match::Yes);
    EXPECT_EQ(is("Land.canProduceManaColor Colorless", tomb), rules::Match::No);
}

TEST_F(ManaAbilityFactsTest, PlayerKeywordLeavesCardsKnown)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Gag"), nullptr);
    EXPECT_EQ(is("Artifact.hasManaAbility", put(players[1], "Test Wall")), rules::Match::No);
}

// The removal's selector reads the flyer while it still has flying: an answer about the grant from that moment must not
// be the one the read ends with.
TEST_F(ManaAbilityFactsTest, AGrantForFlyersEndsWithTheirFlying)
{
    startGame();
    Server_Card *flyer = put(players[0], "Test Flyer");
    ASSERT_NE(put(players[0], "Test Nest"), nullptr);
    EXPECT_EQ(is("Creature.hasManaAbility", flyer), rules::Match::Yes);
    ASSERT_NE(put(players[1], "Test Net"), nullptr);
    EXPECT_EQ(is("Creature.withFlying", flyer), rules::Match::No);
    EXPECT_EQ(is("Creature.hasManaAbility", flyer), rules::Match::No);
    {
        const serverrules::BoardEvalScope scope(game, server.library);
        EXPECT_EQ(is("Creature.hasManaAbility", flyer), rules::Match::No);
    }
    const serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_FALSE(combatKeywordsOf(server.library, flyer).contains(QStringLiteral("Flying"))); // the walk comes first
    EXPECT_EQ(is("Creature.hasManaAbility", flyer), rules::Match::No);
}

// The pair check reads both cards as if they were still paired: that answer isn't kept when the pair has ended.
TEST_F(ManaAbilityFactsTest, AGrantForAPairIsNotCertainOnceThePartnerIsNoCreature)
{
    startGame();
    for (const auto &[partnerName, answer] :
         {std::pair{"Test Bear", rules::Match::Yes}, std::pair{"Test Wall", rules::Match::Unknown}}) {
        Server_Card *mate = put(players[0], "Test Mate");
        Server_Card *partner = put(players[0], partnerName);
        ASSERT_TRUE(mate && partner);
        mate->setPairedWith(partner);
        partner->setPairedWith(mate);
        EXPECT_EQ(is("Creature.hasManaAbility", mate), answer) << partnerName;
        const serverrules::BoardEvalScope scope(game, server.library);
        EXPECT_EQ(is("Creature.hasManaAbility", mate), answer) << partnerName;
    }
}

// Spectral Gateguards with Frondland Felidar: vigilance read during the pair check isn't kept either. The read must not
// ask for keywords itself, or it would work them out before the pair is checked.
TEST_F(ManaAbilityFactsTest, AKeywordOfAPairIsNotCertainOnceThePartnerIsNoCreature)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Felidar"), nullptr);
    const rules::ValidSelector activated = rules::ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated"));
    const auto answerFor = [&](const Server_Card *card) {
        return activated.matches(serverrules::factsOf(server.library, card, true, false, false, nullptr, false));
    };
    for (const auto &[partnerName, answer] :
         {std::pair{"Test Bear", rules::Match::Yes}, std::pair{"Test Wall", rules::Match::Unknown}}) {
        Server_Card *guards = put(players[0], "Test Gateguards");
        Server_Card *partner = put(players[0], partnerName);
        ASSERT_TRUE(guards && partner);
        guards->setPairedWith(partner);
        partner->setPairedWith(guards);
        EXPECT_EQ(answerFor(guards), answer) << partnerName;
        const serverrules::BoardEvalScope scope(game, server.library);
        EXPECT_EQ(answerFor(guards), answer) << partnerName;
        EXPECT_EQ(combatKeywordsOf(server.library, guards).contains(QStringLiteral("Vigilance")),
                  answer == rules::Match::Yes)
            << partnerName;
    }
}

// The answer doesn't depend on the cache, nor on a keyword walk reading the same card first.
TEST_F(ManaAbilityFactsTest, CachedAndUncachedAgree)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Banner"), nullptr);
    ASSERT_NE(put(players[0], "Test Rite"), nullptr);
    ASSERT_NE(put(players[1], "Test Riddle"), nullptr);
    ASSERT_NE(put(players[1], "Test Moon"), nullptr);
    QList<Server_Card *> cards;
    for (Server_Player *player : {players[0], players[1]}) {
        for (const char *name : {"Test Bear", "Test Dork", "Test Outlaster", "Test Wall", "Test Lotus", "Test Tomb"}) {
            cards.append(put(player, name));
        }
    }
    const auto answers = [&](bool keywordsFirst) {
        QList<rules::Match> out;
        for (Server_Card *card : cards) {
            const bool mine = card->getZone()->getPlayer() == players[0];
            if (keywordsFirst) {
                serverrules::factsOf(server.library, card, mine);
            }
            for (const char *selector : {"Card.hasManaAbility", "Card.!hasManaAbility", "Card.canProduceManaColor Red",
                                         "Card.hasAbility Activated", "Card.hasAbility Activated.hasTapCost"}) {
                out.append(
                    rules::ValidSelector::parse(QString::fromLatin1(selector))
                        .matches(serverrules::factsOf(server.library, card, mine, false, false, nullptr, false)));
            }
        }
        return out;
    };
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    serverrules::setEvalCacheEnabledForTest(false);
    const QList<rules::Match> uncached = answers(false);
    serverrules::setEvalCacheEnabledForTest(true);
    EXPECT_EQ(answers(false), uncached); // a cache per read
    {
        serverrules::BoardEvalScope scope(game, server.library);
        EXPECT_EQ(answers(true), uncached);
        EXPECT_EQ(answers(false), uncached);
    }
    EXPECT_EQ(uncached.first(), rules::Match::Yes); // the bear under the Rite
}

} // namespace
