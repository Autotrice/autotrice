/** @file mana_test.cpp
 *  @brief Tests for Command_TapForMana and Command_UndoMana (docs/forge-rules.md, "Mana and costs"): tapping a
 *         permanent by its Forge mana ability adds mana to the six stock pool counters in one batch, and
 *         the player can undo it. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_life_statics.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_text_box_swap.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/life_static.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"tundra", "Name:Test Tundra\nTypes:Land Plains Island\n"},
    {"tower",
     "Name:Test Tower\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W U | SpellDescription$ Add W or U.\n"},
    {"twins", "Name:Test Twins\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W U | Amount$ 2\n"},
    {"ring", "Name:Test Ring\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"prism", "Name:Test Prism\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ Combo Any\n"},
    {"dual", "Name:Test Dual\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ W U\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"cabal", "Name:Test Cabal\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C | RestrictValid$ Spell.Creature\n"},
    {"vault", "Name:Test Vault\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Chosen\n"},
    {"ward", "Name:Test Ward\nTypes:Artifact\nR:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You "
             "| ReplaceWith$ Odd | Description$ x\nSVar:Odd:DB$ RollDice | Sides$ 6\n"},
    {"pain", "Name:Test Pain\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
             "A:AB$ Mana | Cost$ T | Produced$ Combo W U | SubAbility$ DBPain\n"
             "SVar:DBPain:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"},
    {"drawland", "Name:Test Drawland\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
                 "A:AB$ Mana | Cost$ T | Produced$ U | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Sacrifice | SacValid$ Self\n"},
    {"daylight",
     "Name:Test Daylight\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | CheckSVar$ X | SVarCompare$ GE1\n"
     "SVar:X:PlayerCountPropertyYou$HasPropertyActive\n"},
    {"verge", "Name:Test Verge\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ W\n"
              "A:AB$ Mana | Cost$ T | Produced$ U | IsPresent$ Plains.YouCtrl,Island.YouCtrl\n"},
    {"brass", "Name:Test Brass\nTypes:Land\n"
              "T:Mode$ Taps | ValidCard$ Card.Self | Execute$ TrigDamage | "
              "TriggerDescription$ Whenever CARDNAME becomes tapped, it deals 1 damage to you.\n"
              "SVar:TrigDamage:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"
              "A:AB$ Mana | Cost$ T | Produced$ Any\n"},
    {"furnace", "Name:Test Furnace\nManaCost:1 R R R\nTypes:Enchantment\n"
                "R:Event$ DamageDone | ReplaceWith$ DmgTwice | Description$ Double damage.\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"},
    {"torment", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
    // #1985: a damage floor (Worship): it applies to damage, not to life paid.
    {"worship", "Name:Test Worship\nManaCost:2 W\nTypes:Enchantment\n"
                "R:Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You.lifeGE1 | Result$ LT1 | "
                "IsDamage$ True | ReplaceWith$ ReduceLoss | "
                "Description$ Damage that would reduce your life total to less than 1 reduces it to 1 instead.\n"
                "SVar:ReduceLoss:DB$ ReplaceEffect | VarName$ Amount | VarValue$ X\n"
                "SVar:X:ReplaceCount$Amount/LimitMax.Difference\n"
                "SVar:Difference:Count$YourLifeTotal/Minus.1\n"},
    // #1985: a DamageDone watcher that sees any source damaging its controller.
    {"watcher", "Name:Test Damage Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ DamageDone | ValidSource$ Card | ValidTarget$ You | CombatDamage$ False | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"fount", "Name:Test Fount\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ 1 T | Produced$ C | Amount$ 2\n"},
    {"dimirsignet", "Name:Test Dimir Signet\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ 1 T | Produced$ U B | "
                    "SpellDescription$ Add {U}{B}.\n"},
    {"bauble", "Name:Test Bauble\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ Sac<1/CARDNAME> | Produced$ C\n"},
    {"mill", "Name:Test Mill\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ T tapXType<2/Creature> | Produced$ C\n"},
    {"discardland", "Name:Test Discardland\nTypes:Land\nA:AB$ Mana | Cost$ Discard<1/Card> | Produced$ C\n"},
    {"graveexile", "Name:Test GraveExile\nTypes:Land\nA:AB$ Mana | Cost$ T ExileFromGrave<1/Card> | Produced$ C\n"},
    {"handexile", "Name:Test HandExile\nTypes:Land\nA:AB$ Mana | Cost$ T ExileFromHand<1/Card> | Produced$ C\n"},
    {"charger", "Name:Test Charger\nTypes:Artifact\nA:AB$ Mana | Cost$ T AddCounter<1/CHARGE> | Produced$ C\n"},
    {"altar",
     "Name:Test Altar\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ C | Amount$ 3\n"},
    {"ashnod",
     "Name:Test Ashnod\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C | Amount$ 2\n"},
    {"ptower", "Name:Test PTower\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
               "A:AB$ Mana | Cost$ T Sac<1/Creature> | Produced$ B | Amount$ 2\n"},
    {"paltar", "Name:Test PAltar\nManaCost:3\nTypes:Artifact\nA:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ Any\n"},
    {"prospector", "Name:Test Prospector\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
                   "A:AB$ Mana | Cost$ Sac<1/Goblin> | Produced$ C\n"},
    {"gate", "Name:Test Gate\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo ColorIdentity\n"},
    {"leader", "Name:Test Leader\nManaCost:1 W U\nTypes:Legendary Creature Human\nPT:2/2\n"},
    {"moon", "Name:Test Moon\nManaCost:2 R\nTypes:Enchantment\n"
             // Losing abilities on top of the Blood Moon shape stays unsupported (#1193 made the plain pair supported).
             "S:Mode$ Continuous | Affected$ Land.nonBasic | RemoveAllAbilities$ True | AddType$ Mountain | "
             "RemoveLandTypes$ True\n"},
    {"blood", "Name:Test Blood\nManaCost:2 R\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Land.nonBasic | AddType$ Mountain | RemoveLandTypes$ True\n"},
    {"dune", "Name:Test Dune\nManaCost:2\nTypes:Enchantment Aura\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Swamp | RemoveLandTypes$ True\n"},
    {"fog", "Name:Test Fog\nManaCost:2 B\nTypes:Enchantment\n"
            "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp | Description$ Each land is a Swamp too.\n"},
    {"reflector",
     "Name:Test Reflector\nManaCost:2\nTypes:Artifact\n"
     "A:AB$ ManaReflected | Cost$ T | ColorOrType$ Color | Valid$ Land.OppCtrl | ReflectProperty$ Produce\n"},
    {"cradle", "Name:Test Cradle\nTypes:Legendary Land\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | Amount$ X\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"crypt", "Name:Test Crypt\nManaCost:2 B\nTypes:Creature Zombie\nPT:2/2\n"
              "T:Mode$ TapsForMana | ValidCard$ Swamp | Activator$ You | Execute$ TrigMana | TriggerZones$ Battlefield "
              "| Static$ True\n"
              "SVar:TrigMana:DB$ Mana | Produced$ B | Amount$ 1\n"},
    {"marsh", "Name:Test Marsh\nTypes:Land Swamp\n"},
    {"gift", "Name:Test Gift\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana | Static$ True | IsPresent$ Creature.YouCtrl\n"
             "SVar:TrigMana:DB$ Mana | Produced$ G\n"},
    {"counting", "Name:Test Counting\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ TapsForMana | ValidCard$ Forest | Execute$ TrigMana | Static$ True\n"
                 "SVar:TrigMana:DB$ Mana | Produced$ G | Amount$ X\nSVar:X:Count$Valid Forest.YouCtrl\n"},
    // t8-433: a bonus held by a card in the command zone (Sisay, a plane), and one that watches from the battlefield.
    {"vanguard", "Name:Test Vanguard\nTypes:Vanguard\n"
                 "T:Mode$ TapsForMana | TriggerZones$ Command | ValidCard$ Land | Activator$ You | Execute$ TrigMana | "
                 "Static$ True\n"
                 "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ You\n"},
    {"banneret", "Name:Test Banneret\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ TrigMana | Static$ True\n"
                 "SVar:TrigMana:DB$ Mana | Produced$ G\n"},
    {"scorch", "Name:Test Scorch\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ TapsForMana | ValidCard$ Land | TriggerZones$ Battlefield | Execute$ TrigDmg\n"
               "SVar:TrigDmg:DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 2\n"},
    {"brand", "Name:Test Brand\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<2> | Produced$ Any\n"},
    // Karn's Sylex shape: it stops activated abilities' life costs but not a mana ability's.
    {"sylex", "Name:Test Sylex\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Activated.!ManaAbility | ForCost$ True\n"},
    {"shockland", "Name:Test Shockland\nTypes:Land\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                  "ReplaceWith$ DBTap\n"
                  "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You | "
                  "StackDescription$ enters tapped.\n"},
    {"lifeact", "Name:Test Life Act\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ GainLife | Cost$ PayLife<2> | LifeAmount$ 1\n"},
    {"heart", "Name:Test Heart\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ Chosen | "
              "SpellDescription$ Add one mana of the chosen color.\n"},
    {"banner", "Name:Test Banner\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ Combo W Chosen\n"},
    {"urn", "Name:Test Urn\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ "
            "X\nSVar:X:Count$BogusCount\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"},
    {"solring", "Name:Test Sol Ring\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"hasteelf",
     "Name:Test Haste Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nK:Haste\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tundra",       "Test Tower",        "Test Twins",      "Test Ring",
                             "Test Prism",        "Test Dual",         "Test Elf",        "Test Cabal",
                             "Test Vault",        "Test Pain",         "Test Ward",       "Test Drawland",
                             "Test Verge",        "Test Daylight",     "Test Brass",      "Test Furnace",
                             "Test Altar",        "Test Gate",         "Test Leader",     "Test Moon",
                             "Test Urn",          "Test Fog",          "Test Reflector",  "Test Blood",
                             "Test Dune",         "Test Cradle",       "Test Crypt",      "Test Marsh",
                             "Test Scorch",       "Test Brand",        "Test Gift",       "Test Counting",
                             "Test Fount",        "Test Dimir Signet", "Test Worship",    "Test Damage Watcher",
                             "Test Dimir Signet", "Test Bauble",       "Test Mill",       "Test Heart",
                             "Test Banner",       "Test Ashnod",       "Test PTower",     "Test PAltar",
                             "Test Prospector",   "Test Discardland",  "Test GraveExile", "Test HandExile",
                             "Test Charger",      "Test Sylex",        "Test Shockland",  "Test Life Act",
                             "Test Vanguard",     "Test Banneret",     "Test Torment",    "Test Clone",
                             "Test Clone",        "Test Clone",        "Test Sol Ring",   "Test Haste Elf",
                             "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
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

class ManaTest : public ::testing::Test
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

    void startGame(bool automate = true, bool commander = false)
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

    /// Moves the first @p name from the library to the hand, when it is still there.
    static void draw(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, ZoneNames::HAND), 0, 0), Response::RespOk);
                return;
            }
        }
    }

    /// Moves @p card from one zone to another as a client's Command_MoveCard would.
    static Response::ResponseCode
    moveOne(Server_Player *player, Server_Card *card, const char *from, const char *to, GameEventStorage &ges)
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
        return player->processGameCommand(command, rc, ges);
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

    /// Moves @p card between two zones of @p player (from/to are ZoneNames).
    static void moveZone(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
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
                      const QStringList &choice = {},
                      int sacrifice = -1,
                      const ServerInfo_ManaPool *spend = nullptr)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        if (sacrifice >= 0) {
            cmd.set_sacrifice_card_id(sacrifice);
        }
        if (spend) {
            *cmd.mutable_spend() = *spend;
        }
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

TEST(ManaAbilityTest, ParsesTheForgeProducedForms)
{
    using rules::manaAbilities;
    const auto abilities = [](const char *text) { return manaAbilities(rules::CardScript::parse(text).faces[0]); };

    auto forest = abilities("Name:Forest\nTypes:Basic Land Forest\n");
    ASSERT_EQ(forest.size(), 1);
    EXPECT_EQ(forest[0].fixed, "G");
    EXPECT_FALSE(forest[0].choose);

    auto tundra = abilities("Name:Test Dual Land\nTypes:Land Plains Island\n");
    ASSERT_EQ(tundra.size(), 2);
    EXPECT_EQ(tundra[0].fixed, "W");
    EXPECT_EQ(tundra[1].fixed, "U");

    auto ring = abilities("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n");
    ASSERT_EQ(ring.size(), 1);
    EXPECT_EQ(ring[0].fixed, "CC");
    EXPECT_EQ(ring[0].amount, 2);

    auto combo = abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W B\n");
    ASSERT_EQ(combo.size(), 1);
    EXPECT_TRUE(combo[0].choose);
    EXPECT_EQ(combo[0].options, "WB");

    EXPECT_EQ(abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Any\n")[0].options, "WUBRG");
    EXPECT_EQ(abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo Any\n")[0].options, "WUBRG");
    EXPECT_TRUE(
        abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo ColorIdentity\n")[0].commanderIdentity);
    EXPECT_TRUE(abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Chosen\n")[0].isSupported());
    EXPECT_FALSE(abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ X\n")[0].isSupported());
    EXPECT_TRUE(
        abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C | RestrictValid$ Spell\n")[0].restricted);
    // MANA-S9: a sacrifice of itself or a mana cost is part of the ability; another cost still is not.
    EXPECT_EQ(abilities("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ C\n").size(), 1);
    EXPECT_EQ(abilities("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ 1 T | Produced$ C\n").size(), 1);
    // MANA-TAPX: tapping several permanents is one cost shape (the picks are asked when it is used).
    EXPECT_EQ(abilities("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ T tapXType<2/Creature> | Produced$ C\n").size(), 1);
    // MANA-S8: paying a fixed amount of life is part of a mana ability the server runs.
    const auto life = abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<2> | Produced$ Any\n");
    ASSERT_EQ(life.size(), 1);
    EXPECT_EQ(life[0].lifeCost, 2);
    EXPECT_TRUE(abilities("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<X> | Produced$ Any\n").isEmpty());
    EXPECT_TRUE(abilities("Name:R\nTypes:Creature Elf\nA:AB$ Pump | Cost$ T\n").isEmpty());
}

TEST(ManaAbilityTest, ColorIdentityReadsCostColorsAndOracleSymbols)
{
    EXPECT_EQ(rules::colorIdentity(rules::CardScript::parse("Name:A\nManaCost:2 W U\nTypes:Creature\n")), "WU");
    EXPECT_EQ(
        rules::colorIdentity(rules::CardScript::parse("Name:A\nManaCost:no cost\nColors:red,green\nTypes:Creature\n")),
        "RG");
    EXPECT_EQ(
        rules::colorIdentity(rules::CardScript::parse("Name:A\nManaCost:1\nTypes:Creature\nOracle:{T}: Add {B}.\n")),
        "B");
    EXPECT_EQ(rules::colorIdentity(rules::CardScript::parse("Name:A\nManaCost:3\nTypes:Artifact\n")), "");
}

TEST_F(ManaTest, BasicLandTapsForManaInOneBatchAndUndoReversesIt)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    const Tapped t = tap(players[0], forest, ges);
    EXPECT_EQ(t.code, Response::RespOk);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
    ASSERT_EQ(noticesOf(ges, Event_GameLogNotice::MANA_ADDED).size(), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::MANA_ADDED).first().value(), 1);
    EXPECT_EQ(reasonOf(ges, Event_GameLogNotice::MANA_ADDED), "G");

    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(noticesOf(undo, Event_GameLogNotice::MANA_UNDONE).size(), 1);

    GameEventStorage again;
    EXPECT_EQ(undoMana(players[0], again), Response::RespContextError);
    EXPECT_EQ(noticesOf(again, Event_GameLogNotice::UNDO_MANA_FAILED).size(), 1);
}

TEST_F(ManaTest, DualLandWithTwoBasicTypesHasTwoAbilities)
{
    startGame();
    Server_Card *tundra = put(players[0], "Test Tundra");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], tundra, ges, 1).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "w"), 0);
    GameEventStorage bad;
    Server_Card *forest = put(players[0], "Forest");
    EXPECT_EQ(tap(players[0], forest, bad, 3).code, Response::RespContextError);
    EXPECT_FALSE(forest->getTapped());
}

TEST_F(ManaTest, ChoiceIsAskedForAndNothingChangesUntilGiven)
{
    startGame();
    Server_Card *tower = put(players[0], "Test Tower");
    GameEventStorage ask;
    const Tapped asked = tap(players[0], tower, ask);
    EXPECT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.hasResponse);
    EXPECT_TRUE(asked.response.needs_choice());
    ASSERT_EQ(asked.response.options_size(), 2);
    EXPECT_EQ(asked.response.options(0), "W");
    EXPECT_EQ(asked.response.options(1), "U");
    EXPECT_EQ(asked.response.amount(), 1);
    EXPECT_FALSE(tower->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_TRUE(ask.getGameEventList().isEmpty());

    GameEventStorage wrong;
    EXPECT_EQ(tap(players[0], tower, wrong, 0, {"R"}).code, Response::RespContextError);
    EXPECT_FALSE(tower->getTapped());
    EXPECT_EQ(noticesOf(wrong, Event_GameLogNotice::MANA_REFUSED).size(), 1);

    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], tower, ges, 0, {"U"}).code, Response::RespOk);
    EXPECT_TRUE(tower->getTapped());
    EXPECT_EQ(pool(players[0], "u"), 1);
}

TEST_F(ManaTest, AmountAndPerManaChoices)
{
    startGame();
    Server_Card *ring = put(players[0], "Test Ring");
    GameEventStorage g1;
    EXPECT_EQ(tap(players[0], ring, g1).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2);

    Server_Card *twins = put(players[0], "Test Twins");
    GameEventStorage g2;
    EXPECT_EQ(tap(players[0], twins, g2).response.amount(), 2);
    EXPECT_FALSE(twins->getTapped());
    GameEventStorage g3;
    EXPECT_EQ(tap(players[0], twins, g3, 0, {"W"}).code, Response::RespOk); // one letter applies to every mana
    EXPECT_EQ(pool(players[0], "w"), 2);

    Server_Card *prism = put(players[0], "Test Prism");
    GameEventStorage g4;
    EXPECT_EQ(tap(players[0], prism, g4).response.options_size(), 5);
    GameEventStorage g5;
    EXPECT_EQ(tap(players[0], prism, g5, 0, {"R"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
}

TEST_F(ManaTest, SymbolListAddsEveryMana)
{
    startGame();
    Server_Card *dual = put(players[0], "Test Dual");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], dual, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::MANA_ADDED).first().value(), 2);
}

TEST_F(ManaTest, RestrictedManaIsAddedPlainAndSaysSo)
{
    startGame();
    Server_Card *cabal = put(players[0], "Test Cabal");
    GameEventStorage ges;
    const Tapped t = tap(players[0], cabal, ges);
    EXPECT_EQ(t.code, Response::RespOk);
    EXPECT_TRUE(t.response.restriction_not_tracked());
    EXPECT_EQ(pool(players[0], "x"), 1);
}

TEST_F(ManaTest, UnsupportedAbilitiesAreRefusedWithAReasonAndChangeNothing)
{
    startGame();
    for (const char *name : {"Test Vault", "Test Urn"}) {
        Server_Card *card = put(players[0], name);
        GameEventStorage ges;
        const Tapped t = tap(players[0], card, ges);
        EXPECT_EQ(t.code, Response::RespFunctionNotAllowed) << name;
        EXPECT_FALSE(card->getTapped()) << name;
        EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::MANA_REFUSED).size(), 1) << name;
        EXPECT_FALSE(t.response.reason().empty()) << name;
    }
    // A second ability with an unsupported SubAbility is refused while the plain one still works.
    Server_Card *drawland = put(players[0], "Test Drawland");
    GameEventStorage bad;
    EXPECT_EQ(tap(players[0], drawland, bad, 1).code, Response::RespFunctionNotAllowed);
    EXPECT_FALSE(drawland->getTapped());
    GameEventStorage plain;
    EXPECT_EQ(tap(players[0], drawland, plain, 0).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 1);
}

TEST_F(ManaTest, TappedCreatureOrMissingCardOrFaceDownIsRefused)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Elf");
    elf->setSummoningSick(false);
    GameEventStorage g1;
    EXPECT_EQ(tap(players[0], elf, g1).code, Response::RespOk);
    GameEventStorage g2;
    EXPECT_EQ(tap(players[0], elf, g2).code, Response::RespContextError);
    EXPECT_EQ(pool(players[0], "g"), 1);
    GameEventStorage g3;
    EXPECT_EQ(tap(players[0], nullptr, g3).code, Response::RespNameNotFound);
    // A card in the opponent's battlefield is not in the sender's table.
    Server_Card *theirs = put(players[1], "Forest");
    GameEventStorage g4;
    Command_TapForMana cmd;
    cmd.set_card_id(theirs->getId());
    ResponseContainer rc(0);
    // Same id may exist on the sender's side; the point is the sender never taps the opponent's card.
    players[0]->cmdTapForMana(cmd, rc, g4);
    EXPECT_FALSE(theirs->getTapped());
}

TEST_F(ManaTest, RefusedWhenTheGameDoesNotAutomateOrHasNoLibrary)
{
    startGame(false);
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], forest, ges).code, Response::RespFunctionNotAllowed);
    EXPECT_EQ(undoMana(players[0], ges), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(forest->getTapped());
}

TEST_F(ManaTest, RefusedWithoutACardsfolder)
{
    server.hasLibrary = false;
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], forest, ges).code, Response::RespFunctionNotAllowed);
}

// CONT-GRANTS: a type-changing static on any battlefield is evaluated, not just stepped aside for: a basic land it
// does not affect still taps normally (Land.nonBasic never matches a Forest).
TEST_F(ManaTest, ATypeChangingPermanentOnAnyBattlefieldChangesWhatItAffects)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    put(players[1], "Test Moon");
    GameEventStorage basic;
    EXPECT_EQ(tap(players[0], forest, basic).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST(ManaAbilityTest, LandStaticsParse)
{
    const auto face = [](const char *text) { return rules::CardScript::parse(text).faces[0]; };
    const rules::CardFace fog =
        face("Name:F\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land | AddType$ Swamp\n");
    const rules::TypeGrant grant = rules::TypeGrant::parse(fog.statics[0]);
    EXPECT_TRUE(grant.supported());
    EXPECT_EQ(grant.types, QStringList{"Swamp"});
    // Removing types or setting more than types is not a plain grant.
    EXPECT_FALSE(
        rules::TypeGrant::parse(
            face("Name:F\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land.nonBasic | AddType$ Mountain | "
                 "RemoveLandTypes$ True\n")
                .statics[0])
            .supported());
    EXPECT_EQ(
        rules::TypeGrant::parse(
            face("Name:F\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ AllBasicLandType\n")
                .statics[0])
            .types.size(),
        5);
    // A granted basic land type adds its intrinsic ability once.
    const rules::CardFace land = face("Name:L\nTypes:Land Swamp\n");
    EXPECT_EQ(rules::manaAbilities(land, {"Swamp", "Forest"}).size(), 2);
    // Counted and reflected abilities.
    const auto cradle = rules::manaAbilities(face("Name:C\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | Amount$ X\n"
                                                  "SVar:X:Count$Valid Creature.YouCtrl\n"));
    ASSERT_EQ(cradle.size(), 1);
    EXPECT_TRUE(cradle[0].isSupported());
    EXPECT_TRUE(cradle[0].counted);
    const auto orchard = rules::manaAbilities(face("Name:O\nTypes:Land\nA:AB$ ManaReflected | Cost$ T | ColorOrType$ "
                                                   "Color | Valid$ Land.OppCtrl | ReflectProperty$ Produce\n"));
    ASSERT_EQ(orchard.size(), 1);
    EXPECT_TRUE(orchard[0].isSupported());
    EXPECT_TRUE(orchard[0].reflected);
    // MANA-REFLECT-IMPRINT: the colours of the card imprinted on the source (Chrome Mox) are read at tap time.
    const auto mox =
        rules::manaAbilities(face("Name:O\nTypes:Land\nA:AB$ ManaReflected | Cost$ T | ColorOrType$ Color | "
                                  "Valid$ Defined.Imprinted | ReflectProperty$ Is\n"));
    ASSERT_EQ(mox.size(), 1);
    EXPECT_TRUE(mox[0].isSupported());
    EXPECT_TRUE(mox[0].reflectImprinted);
    // TapsForMana bonuses: only mana effects are listed.
    const auto bonuses = rules::manaBonuses(face(
        "Name:B\nTypes:Creature\nT:Mode$ TapsForMana | ValidCard$ Swamp | Activator$ You | Execute$ M | Static$ True\n"
        "T:Mode$ TapsForMana | ValidCard$ Land | Execute$ D\nSVar:M:DB$ Mana | Produced$ B\nSVar:D:DB$ DealDamage | "
        "NumDmg$ 1\n"));
    ASSERT_EQ(bonuses.size(), 1);
    EXPECT_TRUE(bonuses[0].unsupported.isEmpty());
    EXPECT_EQ(bonuses[0].fixed, "B");
    EXPECT_TRUE(bonuses[0].activatorYou);
}

TEST_F(ManaTest, ALandTypeStaticGivesTheLandTheIntrinsicAbility)
{
    startGame();
    Server_Card *tower = put(players[0], "Test Tower");
    Server_Card *forest = put(players[0], "Forest");
    put(players[1], "Test Fog"); // any battlefield's static counts
    GameEventStorage g1;
    EXPECT_EQ(tap(players[0], tower, g1, 1).code, Response::RespOk); // 0 is its own W/U, 1 the granted Swamp
    EXPECT_EQ(pool(players[0], "b"), 1);
    GameEventStorage g2;
    EXPECT_EQ(tap(players[0], forest, g2, 0).code, Response::RespOk); // Swamp sorts before Forest
    EXPECT_EQ(pool(players[0], "b"), 2);
    EXPECT_TRUE(forest->getTapped());
}

// CONT-GRANTS: `AddType$ Mountain | RemoveLandTypes$ True` on nonbasic lands (Blood Moon shape) is a supported static:
// the land is a Mountain only, taps for R through the intrinsic ability, and a basic land is left alone.
TEST_F(ManaTest, ARemoveLandTypesStaticMakesNonbasicLandsTheNewTypeOnly)
{
    startGame();
    const rules::CardFace *blood = serverrules::faceOf(server.library, put(players[1], "Test Blood"));
    ASSERT_NE(blood, nullptr);
    EXPECT_FALSE(rules::checkSupport(*blood).vetoed);
    Server_Card *tower = put(players[0], "Test Tower");
    Server_Card *forest = put(players[0], "Forest");
    EXPECT_EQ(serverrules::grantedTypesOf(server.library, tower), QStringList{"Mountain"});
    ASSERT_EQ(serverrules::typeGrantsOf(server.library, tower).size(), 1);
    EXPECT_TRUE(serverrules::typeGrantsOf(server.library, tower).first().removesLand);
    EXPECT_TRUE(serverrules::factsOf(server.library, tower, true).types.contains("Mountain"));
    EXPECT_TRUE(serverrules::typeGrantsOf(server.library, forest).isEmpty());
    GameEventStorage bad;
    EXPECT_EQ(tap(players[0], tower, bad, 1).code, Response::RespContextError); // its own W/U ability is gone
    GameEventStorage g1;
    EXPECT_EQ(tap(players[0], tower, g1, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(pool(players[0], "w"), 0);
    GameEventStorage u1;
    ASSERT_EQ(undoMana(players[0], u1), Response::RespOk);
    EXPECT_FALSE(tower->getTapped());
    GameEventStorage g2;
    EXPECT_EQ(tap(players[0], forest, g2, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
}

// Printed basic subtypes of a dual land go with RemoveLandTypes$ (Blood Moon): Plains and Island leave Test Tundra.
TEST_F(ManaTest, RemoveLandTypesStripsPrintedBasicSubtypesFromADualLand)
{
    startGame();
    Server_Card *tundra = put(players[0], "Test Tundra");
    EXPECT_TRUE(serverrules::factsOf(server.library, tundra, true).types.contains("Island"));
    put(players[1], "Test Blood");
    const QStringList types = serverrules::factsOf(server.library, tundra, true).types;
    EXPECT_TRUE(types.contains("Mountain"));
    EXPECT_TRUE(types.contains("Land"));
    EXPECT_FALSE(types.contains("Plains"));
    EXPECT_FALSE(types.contains("Island"));
    GameEventStorage bad;
    EXPECT_EQ(tap(players[0], tundra, bad, 1).code, Response::RespContextError); // only the Mountain ability is left
    GameEventStorage ok;
    EXPECT_EQ(tap(players[0], tundra, ok, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(pool(players[0], "w") + pool(players[0], "u"), 0);
}

// CR 305.7: a land that became a basic type loses its printed tap trigger too, so the auto-payer may spend it.
TEST_F(ManaTest, ABasicLandTypeDropsASelfTapTriggerFromTheAutoPayer)
{
    startGame();
    Server_Card *brass = put(players[0], "Test Brass");
    EXPECT_TRUE(ManaTapper(game, players[0], server.library).sources().isEmpty());
    put(players[1], "Test Blood");
    EXPECT_TRUE(serverrules::losesIntrinsicAbilities(server.library, brass));
    const QList<ManaSource> sources = ManaTapper(game, players[0], server.library).sources();
    ASSERT_EQ(sources.size(), 1);
    EXPECT_EQ(sources.first().cardId, brass->getId());
    GameEventStorage ok;
    EXPECT_EQ(tap(players[0], brass, ok, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
}

// An aura's "enchanted land is a Swamp" (AffectedDefined$ Enchanted | RemoveLandTypes$ True) runs on attach and detach.
TEST_F(ManaTest, AnAuraThatMakesTheEnchantedLandASwampTapsForBlackAndUndoesOnDetach)
{
    startGame();
    Server_Card *tundra = put(players[0], "Test Tundra");
    Server_Card *dune = put(players[0], "Test Dune");
    dune->setParentCard(tundra);
    EXPECT_EQ(serverrules::grantedTypesOf(server.library, tundra), QStringList{"Swamp"});
    EXPECT_FALSE(serverrules::factsOf(server.library, tundra, true).types.contains("Plains"));
    GameEventStorage g1;
    EXPECT_EQ(tap(players[0], tundra, g1, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 1);
    GameEventStorage u1;
    ASSERT_EQ(undoMana(players[0], u1), Response::RespOk);
    EXPECT_FALSE(tundra->getTapped());
    EXPECT_EQ(pool(players[0], "b"), 0);
    dune->setParentCard(nullptr);
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, tundra).isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, tundra, true).types.contains("Plains"));
    GameEventStorage g2;
    EXPECT_EQ(tap(players[0], tundra, g2, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 0);
    EXPECT_EQ(pool(players[0], "w"), 1);
}

// Grants layer in battlefield order: an additive Swamp after Blood Moon stays, one before it is cleared.
TEST_F(ManaTest, TypeGrantsLayerInOrderAndRemovalClearsEarlierLandTypes)
{
    startGame();
    Server_Card *tundra = put(players[0], "Test Tundra");
    put(players[1], "Test Blood");
    put(players[1], "Test Fog"); // each land is a Swamp too, applied after Blood
    QStringList after = serverrules::factsOf(server.library, tundra, true).types;
    EXPECT_TRUE(after.contains("Mountain"));
    EXPECT_TRUE(after.contains("Swamp"));
    EXPECT_FALSE(after.contains("Island"));
    EXPECT_EQ(serverrules::typeGrantsOf(server.library, tundra).size(), 2);
}

TEST_F(ManaTest, ALaterRemovingGrantClearsAnEarlierAdditiveLandType)
{
    startGame();
    Server_Card *tundra = put(players[0], "Test Tundra");
    put(players[1], "Test Fog");
    put(players[1], "Test Blood"); // after Fog: the land is a Mountain only
    const QStringList types = serverrules::factsOf(server.library, tundra, true).types;
    EXPECT_TRUE(types.contains("Mountain"));
    EXPECT_FALSE(types.contains("Swamp"));
    EXPECT_FALSE(types.contains("Island"));
}

TEST(ManaAbilityTest, RemoveLandTypesRunsBesideOtherLayersButNotAdditivePT)
{
    const auto vetoes = [](const char *text) { return rules::checkSupport(rules::CardScript::parse(text).faces[0]); };
    // An aura's "enchanted land is a Swamp" and the nonbasic form are plain grants.
    EXPECT_FALSE(vetoes("Name:D\nTypes:Enchantment Aura\nS:Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ "
                        "Swamp | RemoveLandTypes$ True\n")
                     .vetoReasons.contains("static-param:Continuous.RemoveLandTypes"));
    // CONT-BECOMES: one line may change several layers at once, so losing abilities, other Remove keys and a granted
    // ability run beside the land-type change.
    EXPECT_FALSE(vetoes("Name:X\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land | AddType$ Swamp | "
                        "RemoveLandTypes$ True | RemoveAllAbilities$ True\n")
                     .vetoed);
    EXPECT_FALSE(vetoes("Name:X\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land | AddType$ Swamp | "
                        "RemoveLandTypes$ True | RemoveCardTypes$ True\n")
                     .vetoed);
    EXPECT_FALSE(
        vetoes("Name:X\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land | RemoveLandTypes$ True\n").vetoed);
    EXPECT_FALSE(vetoes("Name:X\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land | AddType$ Swamp | "
                        "RemoveLandTypes$ True | AddAbility$ ABMana\nSVar:ABMana:AB$ Mana | Cost$ T | Produced$ C\n")
                     .vetoReasons.contains("static-param:Continuous.RemoveLandTypes"));
    EXPECT_FALSE(vetoes("Name:X\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land | AddType$ Swamp | "
                        "RemoveLandTypes$ True | RemoveCreatureTypes$ True\n")
                     .vetoed);
    // Additive P/T on the same line is still not applied end-to-end with a land-type change.
    EXPECT_TRUE(vetoes("Name:X\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land | AddType$ Swamp | "
                       "RemoveLandTypes$ True | AddPower$ 1 | AddToughness$ 1\n")
                    .vetoReasons.contains("static-param:Continuous.RemoveLandTypes"));
}

// CONT-GRANTS-4: an Animate that makes a land "a Swamp" (Types$ Swamp | RemoveLandTypes$ True) changes its intrinsic
// mana ability with its land type (CR 305.7); once the Animate is gone the old one is back.
TEST_F(ManaTest, AnAnimateLandTypeChangeReplacesTheIntrinsicAbility)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    EndOfTurnBuff buff;
    buff.targetPlayerId = players[0]->getPlayerId();
    buff.targetCardId = forest->getId();
    buff.removeLandTypes = true;
    buff.addTypes = {QStringLiteral("Swamp")};
    game->addEotBuffs({buff});
    GameEventStorage bad;
    EXPECT_EQ(tap(players[0], forest, bad, 1).code, Response::RespContextError); // only one intrinsic ability now
    GameEventStorage g1;
    EXPECT_EQ(tap(players[0], forest, g1, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(pool(players[0], "g"), 0);
    GameEventStorage u1;
    ASSERT_EQ(undoMana(players[0], u1), Response::RespOk);

    game->removeEotBuffs({buff});
    GameEventStorage g2;
    EXPECT_EQ(tap(players[0], forest, g2, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "b"), 0);
}

TEST_F(ManaTest, AReflectingPermanentOffersWhatTheMatchingLandsCouldProduce)
{
    startGame();
    Server_Card *reflector = put(players[0], "Test Reflector");
    GameEventStorage none;
    EXPECT_NE(tap(players[0], reflector, none).code, Response::RespOk); // the opponent has no land
    EXPECT_FALSE(reflector->getTapped());
    put(players[1], "Forest");
    put(players[0], "Test Tower"); // mine: not counted by Land.OppCtrl
    GameEventStorage one;
    EXPECT_EQ(tap(players[0], reflector, one).code, Response::RespOk); // only G: no choice to make
    EXPECT_EQ(pool(players[0], "g"), 1);
    Server_Card *second = reflector;
    GameEventStorage untap;
    players[0]->setCardAttrHelper(untap, players[0]->getPlayerId(), ZoneNames::TABLE, reflector->getId(), AttrTapped,
                                  QStringLiteral("0"));
    put(players[1], "Test Tower");
    GameEventStorage two;
    const Tapped t = tap(players[0], second, two);
    EXPECT_EQ(t.code, Response::RespOk);
    ASSERT_TRUE(t.hasResponse);
    EXPECT_FALSE(second->getTapped()); // asks which colour: W, U or G
    EXPECT_EQ(t.response.options_size(), 3);
    GameEventStorage three;
    EXPECT_EQ(tap(players[0], second, three, 0, {"U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
}

TEST_F(ManaTest, ManaCountedFromTheBoard)
{
    startGame();
    Server_Card *cradle = put(players[0], "Test Cradle");
    put(players[0], "Test Elf");
    put(players[0], "Test Crypt");
    put(players[1], "Test Leader"); // not mine
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], cradle, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
    // Undo takes all of it back.
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_FALSE(cradle->getTapped());
}

TEST_F(ManaTest, ATapsForManaBonusIsAddedToTheTap)
{
    startGame();
    put(players[0], "Test Crypt");
    Server_Card *mine = put(players[0], "Test Marsh");
    Server_Card *theirs = put(players[1], "Test Marsh");
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage g1;
    EXPECT_EQ(tap(players[0], mine, g1).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 2); // the Swamp's own B and the additional B
    GameEventStorage g2;
    EXPECT_EQ(tap(players[1], theirs, g2).code, Response::RespOk);
    EXPECT_EQ(pool(players[1], "b"), 1); // "you tap": the opponent's Swamp gets no bonus
    GameEventStorage g3;
    EXPECT_EQ(tap(players[0], forest, g3).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1); // not a Swamp
    EXPECT_EQ(pool(players[0], "b"), 2);
}

TEST_F(ManaTest, ATapsForManaBonusAppliesOnlyWhileItsGateHolds)
{
    startGame();
    put(players[0], "Test Gift");
    Server_Card *first = put(players[0], "Forest");
    GameEventStorage g1;
    EXPECT_EQ(tap(players[0], first, g1).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1); // no creature: the IsPresent$ gate holds nothing
    put(players[0], "Test Elf");
    Server_Card *second = put(players[0], "Forest");
    GameEventStorage g2;
    EXPECT_EQ(tap(players[0], second, g2).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1 + 2); // the Forest's own G and the additional G
}

TEST_F(ManaTest, ATapsForManaBonusRepeatsACountedAmount)
{
    startGame();
    put(players[0], "Test Counting");
    put(players[0], "Forest");
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 3); // the Forest's own G and one more per Forest
}

// t8-433: a `TriggerZones$ Command` bonus (Sisay, a plane) applies while its card sits in the command zone, and stops
// once it is on the battlefield; a battlefield trigger held by a command-zone card never applies from there.
TEST_F(ManaTest, ACommandZoneBonusAppliesOnlyFromTheCommandZone)
{
    startGame(true, true); // command-zone cards need commander rules to be moved there
    Server_Card *vanguard = put(players[0], "Test Vanguard", ZoneNames::COMMAND);
    ASSERT_NE(vanguard, nullptr);
    Server_Card *first = put(players[0], "Forest");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], first, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2); // the Forest's own G and the reflected G

    moveZone(players[0], vanguard, ZoneNames::COMMAND, ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Forest");
    ASSERT_EQ(tap(players[0], second, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 3); // on the battlefield the Command-zone bonus does not apply

    Server_Card *banneret = put(players[0], "Test Banneret", ZoneNames::COMMAND);
    ASSERT_NE(banneret, nullptr);
    Server_Card *third = put(players[0], "Forest");
    ASSERT_EQ(tap(players[0], third, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 4); // a battlefield trigger in the command zone adds nothing
}

TEST_F(ManaTest, CommandTowerUsesTheCommandersIdentity)
{
    startGame();
    Server_Card *gate = put(players[0], "Test Gate");
    GameEventStorage none;
    EXPECT_EQ(tap(players[0], gate, none).code, Response::RespFunctionNotAllowed); // no commander
    Server_Card *leader = put(players[0], "Test Leader");
    players[0]->registerCommander(leader, nullptr, false);
    GameEventStorage ask;
    const Tapped asked = tap(players[0], gate, ask);
    EXPECT_EQ(asked.code, Response::RespOk);
    ASSERT_EQ(asked.response.options_size(), 2);
    EXPECT_EQ(asked.response.options(0), "W");
    EXPECT_EQ(asked.response.options(1), "U");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], gate, ges, 0, {"R"}).code, Response::RespContextError);
    EXPECT_EQ(tap(players[0], gate, ges, 0, {"W"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
}

TEST_F(ManaTest, UndoIsLastInFirstOutAndPerPlayer)
{
    startGame();
    Server_Card *a1 = put(players[0], "Forest");
    Server_Card *a2 = put(players[0], "Test Ring");
    Server_Card *b1 = put(players[1], "Forest");
    GameEventStorage g;
    ASSERT_EQ(tap(players[0], a1, g).code, Response::RespOk);
    ASSERT_EQ(tap(players[0], a2, g).code, Response::RespOk);
    ASSERT_EQ(tap(players[1], b1, g).code, Response::RespOk);

    // The opponent's later tap does not block this player's undo, and undoes newest first.
    GameEventStorage u1;
    EXPECT_EQ(undoMana(players[0], u1), Response::RespOk);
    EXPECT_FALSE(a2->getTapped());
    EXPECT_TRUE(a1->getTapped());
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_TRUE(b1->getTapped());
    EXPECT_EQ(pool(players[1], "g"), 1);
    GameEventStorage u2;
    EXPECT_EQ(undoMana(players[0], u2), Response::RespOk);
    EXPECT_FALSE(a1->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(totalPool(players[1]), 1);
}

TEST_F(ManaTest, UndoRefusesWhenThePermanentUntappedOrTheManaWasSpent)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage g;
    ASSERT_EQ(tap(players[0], forest, g).code, Response::RespOk);

    // The player untaps it by hand: undoing would double the mana, so it is refused.
    Command_SetCardAttr untap;
    untap.set_zone(ZoneNames::TABLE);
    untap.set_card_id(forest->getId());
    untap.set_attribute(AttrTapped);
    untap.set_attr_value("0");
    ResponseContainer rc(0);
    GameEventStorage g2;
    ASSERT_EQ(players[0]->cmdSetCardAttr(untap, rc, g2), Response::RespOk);
    GameEventStorage u1;
    EXPECT_EQ(undoMana(players[0], u1), Response::RespContextError);
    EXPECT_EQ(noticesOf(u1, Event_GameLogNotice::UNDO_MANA_FAILED).size(), 1);
    EXPECT_EQ(pool(players[0], "g"), 1);

    // Tap again by hand, spend the mana by hand: the pool no longer holds it.
    untap.set_attr_value("1");
    GameEventStorage g3;
    ASSERT_EQ(players[0]->cmdSetCardAttr(untap, rc, g3), Response::RespOk);
    for (Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == "g") {
            EXPECT_TRUE(c->setCount(0));
        }
    }
    GameEventStorage u2;
    EXPECT_EQ(undoMana(players[0], u2), Response::RespContextError);
    EXPECT_TRUE(forest->getTapped());
}

TEST_F(ManaTest, TapAndPoolChangeShareOneEventBatch)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    int attrEvents = 0;
    int counterEvents = 0;
    for (const auto *item : ges.getGameEventList()) {
        attrEvents += item->getGameEvent().HasExtension(Event_SetCardAttr::ext) ? 1 : 0;
        counterEvents += item->getGameEvent().HasExtension(Event_SetCounter::ext) ? 1 : 0;
    }
    EXPECT_EQ(attrEvents, 1);
    EXPECT_EQ(counterEvents, 1);
}

TEST(ManaAbilityTest, ReasonsNameTheCostOrTheForm)
{
    const auto reasons = [](const char *text) {
        const rules::CardScript script = rules::CardScript::parse(text);
        return rules::manaAbilityReasons(script.faces[0], 0);
    };
    EXPECT_TRUE(reasons("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G\n").isEmpty());
    EXPECT_TRUE(reasons("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<1> | Produced$ Any\n").isEmpty());
    EXPECT_TRUE(reasons("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ C\n").isEmpty());
    EXPECT_TRUE(reasons("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ T tapXType<2/Creature> | Produced$ C\n").isEmpty());
    // MANA-SAC: sacrificing one other permanent the player picks is runnable; X of them is not.
    EXPECT_TRUE(
        reasons("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C | Amount$ 2\n").isEmpty());
    EXPECT_TRUE(
        reasons("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T Sac<1/Creature> | Produced$ B | Amount$ 2\n").isEmpty());
    EXPECT_EQ(reasons("Name:R\nTypes:Artifact\nA:AB$ Mana | Cost$ T Sac<X/Artifact> | Produced$ C\n").size(), 1);
    EXPECT_TRUE(reasons("Name:R\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Chosen\n").isEmpty());
    EXPECT_TRUE(reasons("Name:R\nTypes:Creature Elf\nA:AB$ Pump | Cost$ T\n").isEmpty());
}

TEST_F(ManaTest, PayingLifeIsPartOfTheTapAndUndoGivesItBack)
{
    startGame();
    Server_Card *brand = put(players[0], "Test Brand");
    const int before = players[0]->getLifeTotal();
    GameEventStorage ges;
    const Tapped t = tap(players[0], brand, ges, 0, {"R"});
    ASSERT_EQ(t.code, Response::RespOk);
    EXPECT_TRUE(brand->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), before - 2);
    EXPECT_EQ(totalPool(players[0]), 1);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(brand->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), before);
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST(ManaAbilityTest, PainAndConditionalManaAbilitiesParse)
{
    const auto parse = [](const char *text) { return rules::manaAbilities(rules::CardScript::parse(text).faces[0]); };

    const auto pain = parse("Name:P\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W U | SubAbility$ DBPain\n"
                            "SVar:DBPain:DB$ DealDamage | NumDmg$ 1 | Defined$ You\n");
    ASSERT_EQ(pain.size(), 1);
    EXPECT_TRUE(pain[0].isSupported());
    EXPECT_EQ(pain[0].selfDamage, 1);

    const auto badSub = parse("Name:P\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ U | SubAbility$ DBDraw\n"
                              "SVar:DBDraw:DB$ Sacrifice | SacValid$ Self\n");
    ASSERT_EQ(badSub.size(), 1);
    EXPECT_FALSE(badSub[0].isSupported());
    EXPECT_TRUE(badSub[0].unsupported.contains(QStringLiteral("param:Mana.SubAbility")));

    const auto targetedDamage = parse("Name:P\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R | SubAbility$ DBPing\n"
                                      "SVar:DBPing:DB$ DealDamage | NumDmg$ 1 | ValidTgts$ Player\n");
    // With a target it is no mana ability (CR 605.1a): it resolves on the stack (#3080).
    EXPECT_TRUE(targetedDamage.isEmpty());

    const auto verge = parse("Name:V\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ U | "
                             "IsPresent$ Plains.YouCtrl,Island.YouCtrl\n");
    ASSERT_EQ(verge.size(), 1);
    EXPECT_TRUE(verge[0].isSupported());
    EXPECT_TRUE(verge[0].condition.conditional);

    const auto badCond = parse("Name:V\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ U | "
                               "IsPresent$ Card.Self+Unreadable\n");
    ASSERT_EQ(badCond.size(), 1);
    EXPECT_FALSE(badCond[0].isSupported());
}

TEST_F(ManaTest, PainlandDealsDamageUndoesSkipsAutoPayAndRespectsDamageReplacement)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");

    // Auto-payer exposes only ability 0 ({C}), never the painful ability 1.
    const QList<ManaSource> srcs = ManaTapper(game, players[0], server.library).sources();
    ASSERT_EQ(srcs.size(), 1);
    EXPECT_EQ(srcs[0].abilityIndex, 0);
    EXPECT_EQ(srcs[0].produces, QStringLiteral("C"));

    // Explicit tap on ability 1 asks for W/U, then adds W and deals 1 damage; undo restores life and untaps.
    GameEventStorage ask;
    const Tapped choice = tap(players[0], pain, ask, 1);
    EXPECT_EQ(choice.code, Response::RespOk);
    EXPECT_TRUE(choice.response.needs_choice());
    EXPECT_FALSE(pain->getTapped());

    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage tapped;
    EXPECT_EQ(tap(players[0], pain, tapped, 1, {"W"}).code, Response::RespOk);
    EXPECT_TRUE(pain->getTapped());
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);

    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_FALSE(pain->getTapped());
    EXPECT_EQ(pool(players[0], "w"), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);

    // Another player's line about damage to that player is not about this damage.
    put(players[1], "Test Ward");
    GameEventStorage beside;
    EXPECT_EQ(tap(players[0], pain, beside, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);
    GameEventStorage back;
    EXPECT_EQ(undoMana(players[0], back), Response::RespOk);

    // A damage-replacing permanent on the table blocks the painful ability while plain {C} still works
    // (the damage path cannot apply its replacement, so the tap is still refused rather than dealt unreplaced).
    put(players[1], "Test Furnace");
    GameEventStorage blocked;
    EXPECT_EQ(tap(players[0], pain, blocked, 1, {"W"}).code, Response::RespFunctionNotAllowed);
    EXPECT_FALSE(pain->getTapped());
    GameEventStorage ok;
    EXPECT_EQ(tap(players[0], pain, ok, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
}

// t8-1010 (CR 615): the painland's 1 damage meets the controller's prevention shields.
TEST_F(ManaTest, PainlandDamageIsPreventedByAShieldOnTheController)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    EndOfTurnBuff shield;
    shield.targetPlayerId = players[0]->getPlayerId();
    shield.targetCardId = -1;
    shield.preventAmount = 3;
    shield.sourceName = "Test Salve";

    // The coloured half spends the shield: no life lost, 1 of 3 used.
    game->addEotBuffs({shield});
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage tapped;
    ASSERT_EQ(tap(players[0], pain, tapped, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().preventAmount, 2);

    // Undo gives the shield back whole.
    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().preventAmount, 3);
}

// CR 615.12: damage that can't be prevented ignores the shield, which stays whole.
TEST_F(ManaTest, PainlandUnpreventableDamageLeavesTheShieldAlone)
{
    startGame();
    put(players[0], "Test Torment");
    Server_Card *pain = put(players[0], "Test Pain");
    EndOfTurnBuff shield;
    shield.targetPlayerId = players[0]->getPlayerId();
    shield.targetCardId = -1;
    shield.preventAmount = 3;
    shield.sourceName = "Test Salve";
    game->addEotBuffs({shield});
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage tapped;
    ASSERT_EQ(tap(players[0], pain, tapped, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().preventAmount, 3);
}

TEST_F(ManaTest, PainlandColourlessHalfLeavesTheShieldAlone)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    EndOfTurnBuff shield;
    shield.targetPlayerId = players[0]->getPlayerId();
    shield.targetCardId = -1;
    shield.preventAmount = 1;
    shield.preventOnce = true;
    shield.sourceName = "Test Salve";
    game->addEotBuffs({shield});
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage ok;
    ASSERT_EQ(tap(players[0], pain, ok, 0).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().preventAmount, 1);
}

// #1985: the painland's 1 is damage, so `IsDamage$ True` life-loss replacements (Worship) apply to it.
TEST_F(ManaTest, PainlandSelfDamageIsDamageForLifeLossReplacements)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    put(players[0], "Test Worship");
    GameEventStorage setup;
    players[0]->changeLife(1 - players[0]->getLifeTotal(), setup); // 40 -> 1
    ASSERT_EQ(players[0]->getLifeTotal(), 1);

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pain, ges, 1, {"W"}).code, Response::RespOk);
    EXPECT_TRUE(pain->getTapped());
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), 1) << "1 damage at 1 life is limited by the damage floor";

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(pain->getTapped());
    EXPECT_EQ(pool(players[0], "w"), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 1);
}

// #1985: a mana ability's own PayLife cost is not damage, so the damage floor leaves it alone.
TEST_F(ManaTest, ManaLifeCostIsNotDamage)
{
    startGame();
    Server_Card *brand = put(players[0], "Test Brand");
    put(players[0], "Test Worship");
    GameEventStorage setup;
    players[0]->changeLife(2 - players[0]->getLifeTotal(), setup); // 40 -> 2
    ASSERT_EQ(players[0]->getLifeTotal(), 2);

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], brand, ges, 0, {"R"}).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 0) << "paying 2 life is not damage, so the floor does not hold it at 1";
}

// #2114: Karn's Sylex names Activated.!ManaAbility, so the life cost of a mana ability is not stopped by it.
TEST_F(ManaTest, ManaAbilityLifeCostIsNotStoppedByASylexThatExcludesManaAbilities)
{
    startGame();
    put(players[0], "Test Sylex");
    Server_Card *brand = put(players[0], "Test Brand");
    const int lifeBefore = players[0]->getLifeTotal();
    EXPECT_EQ(serverrules::payableLife(players[0], rules::LifePayment::ManaAbility), lifeBefore);
    EXPECT_EQ(serverrules::payableLife(players[0], rules::LifePayment::Activated), 0);
    EXPECT_EQ(serverrules::payableLife(players[0], rules::LifePayment::NotACost), lifeBefore);

    GameEventStorage ges;
    const Tapped t = tap(players[0], brand, ges, 0, {"R"});
    EXPECT_EQ(t.code, Response::RespOk);
    EXPECT_TRUE(brand->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 2);
}

// #2114: the shockland's "pay 2 life or it enters tapped" is no spell or ability cost, so the choice is still offered.
TEST_F(ManaTest, ShocklandStillOffersItsLifeChoiceUnderASylex)
{
    startGame();
    put(players[0], "Test Sylex");
    draw(players[0], "Test Shockland");
    const rules::CardScriptLibrary::Lookup lookup = server.library.find(QStringLiteral("Test Shockland"));
    ASSERT_TRUE(lookup) << "the shockland script is in the library";
    ASSERT_GE(lookup.face, 0);
    EXPECT_FALSE(lookup.script->faces[lookup.face].replacements.isEmpty());
    Server_Card *inHand = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == QStringLiteral("Test Shockland")) {
            inHand = card;
        }
    }
    ASSERT_NE(inHand, nullptr);
    GameEventStorage moveGes;
    ASSERT_EQ(moveOne(players[0], inHand, ZoneNames::HAND, ZoneNames::TABLE, moveGes), Response::RespOk);
    Server_Card *shock = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(shock->getName(), QStringLiteral("Test Shockland"));
    ASSERT_NE(shock, nullptr);
    EXPECT_FALSE(shock->getTapped());
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the pay-or-enter-tapped choice is still offered";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);

    Command_PromptResponse resp;
    resp.set_prompt_id(game->getPendingResolve()->promptId);
    resp.add_option(0); // pay 2 life
    ResponseContainer rc(0);
    GameEventStorage answer;
    ASSERT_EQ(players[0]->cmdPromptResponse(resp, rc, answer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(shock->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
}

// #2114: a normal activated ability's life cost is still refused by a matching CantPayLife.
TEST_F(ManaTest, SylexStopsAnOrdinaryActivatedLifeCost)
{
    startGame();
    put(players[0], "Test Sylex");
    Server_Card *lifeact = put(players[0], "Test Life Act");
    const int lifeBefore = players[0]->getLifeTotal();
    EXPECT_EQ(serverrules::payableLife(players[0], rules::LifePayment::Activated), 0);

    Command_ActivateAbility cmd;
    cmd.set_card_id(lifeact->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore) << "the activated life cost is not paid";
}

TEST_F(ManaTest, AnOrdinaryActivatedLifeCostIsPaidWithoutASylex)
{
    startGame();
    Server_Card *lifeact = put(players[0], "Test Life Act");
    const int lifeBefore = players[0]->getLifeTotal();

    Command_ActivateAbility cmd;
    cmd.set_card_id(lifeact->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 2);
}

// #1985: the self-damage is a DamageDone event from the land, offered to watchers and withdrawn on undo.
TEST_F(ManaTest, PainlandSelfDamageIsOfferedToDamageWatchers)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    put(players[0], "Test Damage Watcher");
    const int lifeBefore = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pain, ges, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the watcher is offered";
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getOfferedEvent().damagedPlayer,
              players[0]->getPlayerId());

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << "the offer goes with the tap";
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);

    // Tapping again and resolving the offer: the watcher saw the damage and gains 1 life.
    GameEventStorage again;
    ASSERT_EQ(tap(players[0], pain, again, 1, {"W"}).code, Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().first();
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage resolveGes;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, resolveGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

/// DanFLewis/cockatrice-commander#1154 (Underground River): with a damage replacement on the battlefield the painful
/// ability is left to the player, and a plain "tap for mana" (no ability chosen) used to quietly add {C}: the coloured
/// half was never offered and nothing said why. It now steps aside the same way, naming the permanent.
TEST_F(ManaTest, PainlandTappedWithoutAnAbilityStepsAsideWhenDamageIsReplaced)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");

    GameEventStorage ask;
    const Tapped choice = tap(players[0], pain, ask, -1);
    ASSERT_EQ(choice.code, Response::RespOk);
    EXPECT_TRUE(choice.response.needs_choice()) << "{C}, {W} and {U} are all offered";
    EXPECT_FALSE(pain->getTapped());

    put(players[1], "Test Furnace");
    GameEventStorage blocked;
    const Tapped refused = tap(players[0], pain, blocked, -1);
    EXPECT_NE(refused.code, Response::RespOk);
    EXPECT_FALSE(pain->getTapped()) << "no {C} is added in place of the colour the player may want";
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_TRUE(QString::fromStdString(refused.response.reason()).contains("Test Furnace"))
        << refused.response.reason();
}

TEST_F(ManaTest, TurnConditionOnAManaAbilityHoldsOnlyOnItsControllersTurn)
{
    startGame();
    // CR 500.1: the active player is the player whose turn it is; a "your turn" count reads it for the ability's
    // controller.
    const int active = game->getActivePlayer();
    Server_Player *mine = players[0]->getPlayerId() == active ? players[0] : players[1];
    Server_Player *theirs = mine == players[0] ? players[1] : players[0];
    Server_Card *ours = put(mine, "Test Daylight");
    Server_Card *notOurs = put(theirs, "Test Daylight");
    GameEventStorage denied;
    EXPECT_EQ(tap(theirs, notOurs, denied).code, Response::RespContextError);
    EXPECT_FALSE(notOurs->getTapped());
    GameEventStorage ok;
    EXPECT_EQ(tap(mine, ours, ok).code, Response::RespOk);
    EXPECT_EQ(pool(mine, "g"), 1);
}

TEST_F(ManaTest, VergeChecksIsPresentUpdatesAutoPayAndReflector)
{
    startGame();
    Server_Card *verge = put(players[0], "Test Verge");
    Server_Card *reflector = put(players[1], "Test Reflector");

    // Without a Plains or Island, ability 1 is refused, auto-pay sees only {W}, and reflector sees only {W}.
    GameEventStorage denied;
    EXPECT_EQ(tap(players[0], verge, denied, 1).code, Response::RespContextError);
    EXPECT_FALSE(verge->getTapped());
    EXPECT_EQ(ManaTapper(game, players[0], server.library).sources().size(), 1);

    GameEventStorage reflBefore;
    const Tapped r1 = tap(players[1], reflector, reflBefore, 0);
    EXPECT_EQ(r1.code, Response::RespOk);
    EXPECT_FALSE(r1.response.needs_choice()) << "only W is available before the verge condition is met";
    EXPECT_EQ(pool(players[1], "w"), 1);
    GameEventStorage undoR1;
    ASSERT_EQ(undoMana(players[1], undoR1), Response::RespOk);

    // Put a Plains/Island onto player 0's battlefield: now ability 1 works, auto-pay sees both, reflector sees W and U.
    put(players[0], "Test Tundra");
    EXPECT_EQ(ManaTapper(game, players[0], server.library).sources().size(), 4); // Verge(W,U) + Tundra(W,U)
    GameEventStorage ok;
    EXPECT_EQ(tap(players[0], verge, ok, 1).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);

    GameEventStorage reflAfter;
    const Tapped r2 = tap(players[1], reflector, reflAfter, 0);
    EXPECT_EQ(r2.code, Response::RespOk);
    EXPECT_TRUE(r2.response.needs_choice());
    ASSERT_EQ(r2.response.options_size(), 2);
}

TEST_F(ManaTest, SacrificingItselfIsPartOfTheTapAndUndoBringsItBack)
{
    startGame();
    Server_Card *altar = put(players[0], "Test Altar");
    const int id = altar->getId();
    GameEventStorage ges;
    const Tapped t = tap(players[0], altar, ges);
    ASSERT_EQ(t.code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr);
    bool inGrave = false;
    for (const Server_Card *c : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        inGrave = inGrave || c->getName() == "Test Altar";
    }
    EXPECT_TRUE(inGrave);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    bool back = false;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        back = back || (c->getName() == "Test Altar" && !c->getTapped());
    }
    EXPECT_TRUE(back);
}

TEST_F(ManaTest, SacrificeWithoutTapWorksOnATappedPermanent)
{
    startGame();
    Server_Card *bauble = put(players[0], "Test Bauble");
    GameEventStorage tapIt;
    players[0]->setCardAttrHelper(tapIt, players[0]->getPlayerId(), ZoneNames::TABLE, bauble->getId(), AttrTapped,
                                  QStringLiteral("1"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], bauble, ges).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 1);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(ManaTest, ManaCostIsPaidFromThePoolAndUndoRestoresIt)
{
    startGame();
    Server_Card *fount = put(players[0], "Test Fount");
    GameEventStorage empty;
    const Tapped refused = tap(players[0], fount, empty);
    EXPECT_EQ(refused.code, Response::RespContextError); // the pool is empty: nothing changed
    EXPECT_FALSE(fount->getTapped());
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage g1;
    ASSERT_EQ(tap(players[0], forest, g1).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    GameEventStorage g2;
    ASSERT_EQ(tap(players[0], fount, g2).code, Response::RespOk);
    EXPECT_TRUE(fount->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(pool(players[0], "x"), 2);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(fount->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "x"), 0);
}

TEST_F(ManaTest, AutoAbilityIndexOffersPainlandAndVergeOptionsWithSecondaryEffects)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");

    // Passing ability_index = -1 on a painland offers {C} (free) alongside {W} and {U} (1 self-damage).
    GameEventStorage ask;
    const Tapped choice = tap(players[0], pain, ask, -1);
    ASSERT_EQ(choice.code, Response::RespOk);
    EXPECT_TRUE(choice.response.needs_choice());
    ASSERT_EQ(choice.response.detailed_options_size(), 3);
    EXPECT_EQ(choice.response.detailed_options(0).ability_index(), 0);
    EXPECT_EQ(choice.response.detailed_options(0).mana(), "C");
    EXPECT_EQ(choice.response.detailed_options(0).self_damage(), 0);
    EXPECT_EQ(choice.response.detailed_options(1).ability_index(), 1);
    EXPECT_EQ(choice.response.detailed_options(1).mana(), "W");
    EXPECT_EQ(choice.response.detailed_options(1).self_damage(), 1);
    EXPECT_EQ(choice.response.detailed_options(2).ability_index(), 1);
    EXPECT_EQ(choice.response.detailed_options(2).mana(), "U");
    EXPECT_EQ(choice.response.detailed_options(2).self_damage(), 1);
    EXPECT_FALSE(pain->getTapped());

    // Picking {W} via its reported ability_index adds {W} and deals 1 damage.
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage painTap;
    ASSERT_EQ(tap(players[0], pain, painTap, choice.response.detailed_options(1).ability_index(), {"W"}).code,
              Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);
    GameEventStorage undoPain;
    ASSERT_EQ(undoMana(players[0], undoPain), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);

    // Test Brand (PayLife<2>) reports life_cost = 2 on every detailed option.
    Server_Card *brand = put(players[0], "Test Brand");
    GameEventStorage askBrand;
    const Tapped brandChoice = tap(players[0], brand, askBrand, -1);
    ASSERT_EQ(brandChoice.code, Response::RespOk);
    EXPECT_TRUE(brandChoice.response.needs_choice());
    ASSERT_GT(brandChoice.response.detailed_options_size(), 0);
    for (int i = 0; i < brandChoice.response.detailed_options_size(); ++i) {
        EXPECT_EQ(brandChoice.response.detailed_options(i).life_cost(), 2);
    }

    // Verge with ability_index = -1 taps immediately for {W} before condition, and prompts {W}/{U} once met.
    Server_Card *verge = put(players[0], "Test Verge");
    GameEventStorage v1;
    const Tapped beforeCond = tap(players[0], verge, v1, -1);
    ASSERT_EQ(beforeCond.code, Response::RespOk);
    EXPECT_FALSE(beforeCond.response.needs_choice());
    EXPECT_EQ(pool(players[0], "w"), 1);
    GameEventStorage undoV1;
    ASSERT_EQ(undoMana(players[0], undoV1), Response::RespOk);

    put(players[0], "Test Tundra");
    GameEventStorage v2;
    const Tapped afterCond = tap(players[0], verge, v2, -1);
    ASSERT_EQ(afterCond.code, Response::RespOk);
    EXPECT_TRUE(afterCond.response.needs_choice());
    ASSERT_EQ(afterCond.response.detailed_options_size(), 2);
    EXPECT_EQ(afterCond.response.detailed_options(0).ability_index(), 0);
    EXPECT_EQ(afterCond.response.detailed_options(0).mana(), "W");
    EXPECT_EQ(afterCond.response.detailed_options(1).ability_index(), 1);
    EXPECT_EQ(afterCond.response.detailed_options(1).mana(), "U");
}

TEST_F(ManaTest, TapForManaOffersSelfTapTriggerAndUndoWithdrawsIt)
{
    startGame();
    Server_Card *brass = put(players[0], "Test Brass");

    // Auto-payer skips a land whose self-tap trigger deals damage to its controller.
    EXPECT_TRUE(ManaTapper(game, players[0], server.library).sources().isEmpty());

    // Prompting reports trigger_damage = 1 on every option.
    GameEventStorage ask;
    const Tapped choice = tap(players[0], brass, ask, -1);
    ASSERT_EQ(choice.code, Response::RespOk);
    EXPECT_TRUE(choice.response.needs_choice());
    ASSERT_EQ(choice.response.detailed_options_size(), 5);
    for (int i = 0; i < choice.response.detailed_options_size(); ++i) {
        EXPECT_EQ(choice.response.detailed_options(i).trigger_damage(), 1);
    }

    // Tapping for G through processGameCommand adds G and offers the self-damage trigger on the stack.
    auto runCommand = [](Server_Player *p, const GameCommand &cmd, GameEventStorage &ges) {
        ResponseContainer rc(0);
        return p->processGameCommand(cmd, rc, ges);
    };
    GameCommand tapCmd;
    auto *tapExt = tapCmd.MutableExtension(Command_TapForMana::ext);
    tapExt->set_card_id(brass->getId());
    tapExt->set_ability_index(0);
    tapExt->add_choice("G");
    GameEventStorage tapGes;
    ASSERT_EQ(runCommand(players[0], tapCmd, tapGes), Response::RespOk);
    EXPECT_TRUE(brass->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(noticesOf(tapGes, Event_GameLogNotice::TRIGGER_OFFERED).size(), 1);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);

    // Undoing the mana tap withdraws the offered trigger token, untaps City of Brass, and removes G.
    GameCommand undoCmd;
    undoCmd.MutableExtension(Command_UndoMana::ext);
    GameEventStorage undoGes;
    ASSERT_EQ(runCommand(players[0], undoCmd, undoGes), Response::RespOk);
    EXPECT_FALSE(brass->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());

    // Tapping again and resolving the offered trigger deals 1 damage to the controller.
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage tapGes2;
    ASSERT_EQ(runCommand(players[0], tapCmd, tapGes2), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    Server_Card *triggerToken = zone(players[0], ZoneNames::STACK)->getCards().first();
    GameCommand resolveCmd;
    resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(triggerToken->getId());
    GameEventStorage resolveGes;
    ASSERT_EQ(runCommand(players[0], resolveCmd, resolveGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);
}

// PLAYER-SUBJECTS S2: Defined$ TriggeredActivator on a TapsForMana trigger is the player who tapped, not the watcher.
TEST_F(ManaTest, TapsForManaTriggeredActivatorIsThePlayerWhoTapped)
{
    startGame();
    put(players[1], "Test Scorch");
    Server_Card *forest = put(players[0], "Forest");
    GameCommand tapCmd;
    auto *tapExt = tapCmd.MutableExtension(Command_TapForMana::ext);
    tapExt->set_card_id(forest->getId());
    tapExt->set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage tapGes;
    ASSERT_EQ(players[0]->processGameCommand(tapCmd, rc, tapGes), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1) << "the watcher's trigger is on its stack";
    Server_Card *offer = zone(players[1], ZoneNames::STACK)->getCards().first();
    EXPECT_EQ(offer->getOfferedEvent().activator, players[0]->getPlayerId());
    EXPECT_EQ(offer->getOfferedEvent().cardController, players[0]->getPlayerId());

    const int tapperLife = players[0]->getLifeTotal();
    const int watcherLife = players[1]->getLifeTotal();
    GameCommand resolveCmd;
    resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
    ResponseContainer rc2(0);
    GameEventStorage resolveGes;
    ASSERT_EQ(players[1]->processGameCommand(resolveCmd, rc2, resolveGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), tapperLife - 2) << "Defined$ TriggeredActivator is who tapped the land";
    EXPECT_EQ(players[1]->getLifeTotal(), watcherLife);
}

TEST_F(ManaTest, ProducedChosenAddsThePermanentsChosenColour)
{
    startGame();
    Server_Card *heart = put(players[0], "Test Heart");
    GameEventStorage none;
    EXPECT_NE(tap(players[0], heart, none).code, Response::RespOk); // no colour chosen yet: left to the player
    EXPECT_FALSE(heart->getTapped());
    heart->setChosenColor(QStringLiteral("Red"));
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], heart, ges).code, Response::RespOk); // one option: no question
    EXPECT_TRUE(heart->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(heart->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaTest, ComboWithChosenOffersTheFixedColourAndTheChosenOne)
{
    startGame();
    Server_Card *banner = put(players[0], "Test Banner");
    GameEventStorage before;
    EXPECT_EQ(tap(players[0], banner, before).code, Response::RespOk); // no colour chosen yet: W is the only option
    EXPECT_EQ(pool(players[0], "w"), 1);
    banner->setTapped(false);
    banner->setChosenColor(QStringLiteral("Green"));
    GameEventStorage ask;
    const Tapped asked = tap(players[0], banner, ask);
    ASSERT_TRUE(asked.hasResponse);
    ASSERT_EQ(asked.response.options_size(), 2);
    EXPECT_EQ(asked.response.options(0), "W");
    EXPECT_EQ(asked.response.options(1), "G");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], banner, ges, 0, {"G"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
}

} // namespace

namespace
{
bool inZone(Server_Player *player, const char *zoneName, const QString &name)
{
    for (const Server_Card *c : player->getZones().value(zoneName)->getCards()) {
        if (c->getName() == name) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_F(ManaTest, SacrificingAnotherPermanentAsksWhichAndUndoBringsItBack)
{
    startGame();
    Server_Card *ashnod = put(players[0], "Test Ashnod");
    Server_Card *leader = put(players[0], "Test Leader");
    put(players[0], "Forest");
    GameEventStorage ask;
    const Tapped asked = tap(players[0], ashnod, ask);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    ASSERT_EQ(asked.response.sacrifice_candidates_size(), 1) << "only the creature; not the altar or the land";
    EXPECT_EQ(asked.response.sacrifice_candidates(0), leader->getId());
    ASSERT_EQ(asked.response.detailed_options_size(), 1);
    EXPECT_EQ(asked.response.detailed_options(0).sacrifice_cost(), "Creature");
    EXPECT_EQ(totalPool(players[0]), 0) << "nothing changes until the pick";

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], ashnod, ges, 0, {}, leader->getId()).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Leader"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Ashnod"));
    EXPECT_FALSE(ashnod->getTapped());

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Leader"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::GRAVE, "Test Leader"));
}

TEST_F(ManaTest, TappingSacrificeLandOffersBothAbilitiesAndUntapsOnUndo)
{
    startGame();
    Server_Card *tower = put(players[0], "Test PTower");
    Server_Card *elf = put(players[0], "Test Elf");
    GameEventStorage any;
    const Tapped offered = tap(players[0], tower, any, -1);
    ASSERT_EQ(offered.code, Response::RespOk);
    ASSERT_TRUE(offered.response.needs_choice());
    bool sacOption = false;
    for (const auto &opt : offered.response.detailed_options()) {
        sacOption = sacOption || (opt.ability_index() == 1 && opt.mana() == "B" && opt.amount() == 2 &&
                                  opt.sacrifice_cost() == "Creature");
    }
    EXPECT_TRUE(sacOption) << "the sacrifice ability stays pickable next to the plain one";

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], tower, ges, 1, {}, elf->getId()).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 2);
    EXPECT_TRUE(tower->getTapped());
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Elf"));

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(tower->getTapped());
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Elf"));
}

TEST_F(ManaTest, SacrificeChoiceIsCheckedAndColourStillAsked)
{
    startGame();
    Server_Card *paltar = put(players[0], "Test PAltar");
    GameEventStorage none;
    const Tapped empty = tap(players[0], paltar, none);
    EXPECT_EQ(empty.code, Response::RespContextError) << "no creature to sacrifice";

    Server_Card *forest = put(players[0], "Forest");
    Server_Card *leader = put(players[0], "Test Leader");
    GameEventStorage wrong;
    EXPECT_EQ(tap(players[0], paltar, wrong, 0, {}, forest->getId()).code, Response::RespContextError);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Forest"));

    GameEventStorage colour;
    const Tapped asked = tap(players[0], paltar, colour, 0, {}, leader->getId());
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice()) << "the colour is still to pick";
    EXPECT_EQ(asked.response.detailed_options(0).sacrifice_cost(), "Creature");
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Leader"));

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], paltar, ges, 0, {QStringLiteral("R")}, leader->getId()).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Leader"));
}

TEST_F(ManaTest, AMatchingSourceMaySacrificeItself)
{
    startGame();
    Server_Card *prospector = put(players[0], "Test Prospector");
    GameEventStorage ask;
    const Tapped asked = tap(players[0], prospector, ask);
    ASSERT_TRUE(asked.response.needs_choice());
    ASSERT_EQ(asked.response.sacrifice_candidates_size(), 1);
    EXPECT_EQ(asked.response.sacrifice_candidates(0), prospector->getId());
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], prospector, ges, 0, {}, prospector->getId()).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Prospector"));
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Prospector"));
}

// cockatrice-commander#1164: Dimir Signet ({1}, {T}: Add {U}{B}) with mana already floating.
TEST_F(ManaTest, SignetPaysItsOneFromASingleFloatingMana)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *signet = put(players[0], "Test Dimir Signet");
    GameEventStorage g1;
    ASSERT_EQ(tap(players[0], forest, g1).code, Response::RespOk);
    GameEventStorage g2;
    const Tapped tapped = tap(players[0], signet, g2);
    ASSERT_EQ(tapped.code, Response::RespOk);
    EXPECT_FALSE(tapped.response.needs_choice());
    EXPECT_TRUE(signet->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "b"), 1);
}

TEST_F(ManaTest, ASecondSignetAsksWhetherBlueOrBlackPaysItsOne)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *first = put(players[0], "Test Dimir Signet");
    Server_Card *second = put(players[0], "Test Dimir Signet");
    GameEventStorage g;
    ASSERT_EQ(tap(players[0], forest, g).code, Response::RespOk);
    ASSERT_EQ(tap(players[0], first, g).code, Response::RespOk); // {G} pays it: {U}{B} floating

    // Blue or black can pay the second one's {1}, and the pool ends differently, so the player is asked.
    GameEventStorage asked;
    const Tapped question = tap(players[0], second, asked);
    ASSERT_EQ(question.code, Response::RespOk) << question.response.reason();
    ASSERT_TRUE(question.response.needs_choice());
    ASSERT_EQ(question.response.spend_options_size(), 2);
    EXPECT_EQ(question.response.spend_options(0).u() + question.response.spend_options(0).b(), 1);
    EXPECT_EQ(question.response.spend_options(1).u() + question.response.spend_options(1).b(), 1);
    EXPECT_FALSE(second->getTapped());
    EXPECT_EQ(totalPool(players[0]), 2);

    // A spend that doesn't pay it, or isn't in the pool, is refused and changes nothing.
    ServerInfo_ManaPool green;
    green.set_g(1);
    GameEventStorage wrong;
    EXPECT_NE(tap(players[0], second, wrong, 0, {}, -1, &green).code, Response::RespOk);
    EXPECT_FALSE(second->getTapped());

    // Paying with blue leaves {B} plus the new {U}{B}.
    ServerInfo_ManaPool blue;
    blue.set_u(1);
    GameEventStorage paid;
    ASSERT_EQ(tap(players[0], second, paid, 0, {}, -1, &blue).code, Response::RespOk);
    EXPECT_TRUE(second->getTapped());
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "b"), 2);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(second->getTapped());
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "b"), 1);
}

// MANA-TAPX: `tapXType<2/Creature>` asks for both permanents, taps them, and undo untaps them.
TEST_F(ManaTest, TapXTypeTwoAsksForTwoPicksTapsBothAndUndoUntapsThem)
{
    startGame();
    Server_Card *mill = put(players[0], "Test Mill");
    Server_Card *first = put(players[0], "Test Elf");
    Server_Card *second = put(players[0], "Test Leader");

    GameEventStorage ask;
    const Tapped asked = tap(players[0], mill, ask);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    EXPECT_EQ(asked.response.sacrifice_candidates_size(), 2);
    EXPECT_FALSE(mill->getTapped());

    // One pick is not enough: the second is still asked for.
    GameEventStorage one;
    const Tapped partial = tap(players[0], mill, one, 0, {QString::number(first->getId())});
    ASSERT_EQ(partial.code, Response::RespOk);
    EXPECT_TRUE(partial.response.needs_choice());
    EXPECT_FALSE(mill->getTapped());

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], mill, ges, 0, {QString::number(first->getId()), QString::number(second->getId())}).code,
              Response::RespOk);
    EXPECT_TRUE(mill->getTapped());
    EXPECT_TRUE(first->getTapped());
    EXPECT_TRUE(second->getTapped());
    EXPECT_EQ(totalPool(players[0]), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(mill->getTapped());
    EXPECT_FALSE(first->getTapped());
    EXPECT_FALSE(second->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(ManaTest, TapXTypeTwoIsRefusedWithTooFewOrWrongPicks)
{
    startGame();
    Server_Card *mill = put(players[0], "Test Mill");
    Server_Card *elf = put(players[0], "Test Elf");
    GameEventStorage tooFew;
    EXPECT_EQ(tap(players[0], mill, tooFew).code, Response::RespContextError) << "one creature, it taps two";
    EXPECT_FALSE(mill->getTapped());
    EXPECT_FALSE(elf->getTapped());

    put(players[0], "Test Leader");
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage wrong;
    EXPECT_EQ(tap(players[0], mill, wrong, 0, {QString::number(elf->getId()), QString::number(forest->getId())}).code,
              Response::RespContextError)
        << "a land is not a creature";
    EXPECT_FALSE(elf->getTapped());
    EXPECT_FALSE(forest->getTapped());
}

// MANA-COST-PICK: `Discard<1/Card>` asks which card, moves it to the graveyard, and undo puts it back in hand.
TEST_F(ManaTest, DiscardCostAsksWhichCardDiscardsItAndUndoReturnsIt)
{
    startGame();
    Server_Card *land = put(players[0], "Test Discardland");
    put(players[0], "Test Elf", ZoneNames::HAND);
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    ASSERT_FALSE(hand->getCards().isEmpty());
    Server_Card *card = hand->getCards().first();
    const int handBefore = int(hand->getCards().size());

    GameEventStorage ask;
    const Tapped asked = tap(players[0], land, ask);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    EXPECT_GT(asked.response.sacrifice_candidates_size(), 0);
    EXPECT_EQ(hand->getCards().size(), handBefore) << "nothing changes until the pick";

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges, 0, {QString::number(card->getId())}).code, Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore - 1);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_FALSE(land->getTapped()) << "the cost has no {T}";

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore);
    EXPECT_EQ(pool(players[0], "x"), 0);
}

TEST_F(ManaTest, ExileFromGraveCostExilesThePickedCardAndUndoReturnsIt)
{
    startGame();
    Server_Card *land = put(players[0], "Test GraveExile");
    Server_Card *elf = put(players[0], "Test Elf");
    moveZone(players[0], elf, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Elf"));

    GameEventStorage ask;
    const Tapped asked = tap(players[0], land, ask);
    ASSERT_EQ(asked.code, Response::RespOk);
    ASSERT_TRUE(asked.response.needs_choice());
    ASSERT_EQ(asked.response.sacrifice_candidates_size(), 1);
    EXPECT_EQ(asked.response.sacrifice_candidates(0), elf->getId());

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges, 0, {QString::number(elf->getId())}).code, Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Elf"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::GRAVE, "Test Elf"));

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Elf"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::EXILE, "Test Elf"));
}

TEST_F(ManaTest, ExileFromHandCostExilesThePickedCardAndUndoReturnsIt)
{
    startGame();
    Server_Card *land = put(players[0], "Test HandExile");
    put(players[0], "Test Elf", ZoneNames::HAND);
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    ASSERT_FALSE(hand->getCards().isEmpty());
    Server_Card *card = hand->getCards().first();
    const int handBefore = int(hand->getCards().size());

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], land, ges, 0, {QString::number(card->getId())}).code, Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore - 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, card->getName()));

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore);
    EXPECT_FALSE(inZone(players[0], ZoneNames::EXILE, card->getName()));
}

// MANA-BATTERY: `AddCounter<N/TYPE>` as a mana ability's cost puts the counter on the permanent; undo removes it.
TEST_F(ManaTest, AddCounterCostPutsACounterOnTheSourceAndUndoRemovesIt)
{
    startGame();
    Server_Card *charger = put(players[0], "Test Charger");
    const int id = charger->counterIdForType(QStringLiteral("charge"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], charger, ges).code, Response::RespOk);
    EXPECT_TRUE(charger->getTapped());
    EXPECT_EQ(charger->getCounters().value(id, 0), 1);
    EXPECT_EQ(pool(players[0], "x"), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(charger->getTapped());
    EXPECT_EQ(charger->getCounters().value(id, 0), 0);
    EXPECT_EQ(pool(players[0], "x"), 0);
}

// #4647 CR 302.6: summoning sickness blocks plain {T} mana creatures consistently across check, sources, and autoTap.
TEST_F(ManaTest, SummoningSickPlainTapCreatureRefusedAcrossCheckSourcesAndAutoTap)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Elf");
    ASSERT_TRUE(elf->getSummoningSick());

    ManaTapper tapper(game, players[0], server.library);
    EXPECT_TRUE(tapper.sources().isEmpty());
    EXPECT_TRUE(tapper.autoTapSources(nullptr).isEmpty());

    GameEventStorage g0;
    EXPECT_EQ(tap(players[0], elf, g0, 0).code, Response::RespContextError);
    EXPECT_FALSE(elf->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 0);
    const auto notices = noticesOf(g0, Event_GameLogNotice::MANA_REFUSED);
    ASSERT_FALSE(notices.isEmpty());
    EXPECT_NE(notices.last().reason().find("summoning sickness"), std::string::npos);

    GameEventStorage gAny;
    EXPECT_EQ(tap(players[0], elf, gAny, -1).code, Response::RespContextError);
    EXPECT_FALSE(elf->getTapped());

    // A summoning-sick creature with Haste succeeds across all three paths.
    Server_Card *hasteElf = put(players[0], "Test Haste Elf");
    ASSERT_TRUE(hasteElf->getSummoningSick());
    const QList<ManaSource> hasteSources = tapper.sources();
    ASSERT_EQ(hasteSources.size(), 1);
    EXPECT_EQ(hasteSources[0].cardId, hasteElf->getId());
    const QList<rules::AutoTapPermanent> hasteAuto = tapper.autoTapSources(nullptr);
    ASSERT_EQ(hasteAuto.size(), 1);
    EXPECT_EQ(hasteAuto[0].cardId, hasteElf->getId());

    GameEventStorage gHaste;
    ASSERT_EQ(tap(players[0], hasteElf, gHaste, 0).code, Response::RespOk);
    EXPECT_TRUE(hasteElf->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);

    // Once sickness clears, the plain mana creature succeeds across all three paths too.
    elf->setSummoningSick(false);
    const QList<ManaSource> readySources = tapper.sources();
    ASSERT_EQ(readySources.size(), 1);
    EXPECT_EQ(readySources[0].cardId, elf->getId());
    const QList<rules::AutoTapPermanent> readyAuto = tapper.autoTapSources(nullptr);
    ASSERT_EQ(readyAuto.size(), 1);
    EXPECT_EQ(readyAuto[0].cardId, elf->getId());

    GameEventStorage gReady;
    ASSERT_EQ(tap(players[0], elf, gReady, 0).code, Response::RespOk);
    EXPECT_TRUE(elf->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 2);
}

// #4647: clones copying mana creatures / artifacts (and copyMods) resolve their copied face across all ManaTapper
// paths.
TEST_F(ManaTest, CloneCopyingManaCreatureAndSolRingWorksAcrossTapSourcesAndAutoTap)
{
    startGame();
    ManaTapper tapper(game, players[0], server.library);

    // Clone copying Llanowar Elves: blocked while summoning sick, works once sickness clears.
    Server_Card *cloneElf = put(players[0], "Test Clone");
    cloneElf->setCopyOf(QStringLiteral("Test Elf"));
    ASSERT_TRUE(cloneElf->getSummoningSick());
    EXPECT_TRUE(tapper.sources().isEmpty());
    EXPECT_TRUE(tapper.autoTapSources(nullptr).isEmpty());
    GameEventStorage gSick;
    EXPECT_EQ(tap(players[0], cloneElf, gSick, 0).code, Response::RespContextError);
    EXPECT_FALSE(cloneElf->getTapped());

    cloneElf->setSummoningSick(false);
    const QList<ManaSource> elfSources = tapper.sources();
    ASSERT_EQ(elfSources.size(), 1);
    EXPECT_EQ(elfSources[0].cardId, cloneElf->getId());
    EXPECT_EQ(elfSources[0].produces, QStringLiteral("G"));
    const QList<rules::AutoTapPermanent> elfAuto = tapper.autoTapSources(nullptr);
    ASSERT_EQ(elfAuto.size(), 1);
    EXPECT_EQ(elfAuto[0].cardId, cloneElf->getId());
    EXPECT_TRUE(elfAuto[0].isCreature);

    GameEventStorage gElf;
    ASSERT_EQ(tap(players[0], cloneElf, gElf, -1).code, Response::RespOk);
    EXPECT_TRUE(cloneElf->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);

    // Clone copying Sol Ring: artifact, so not blocked by summoning sickness even on entry turn.
    Server_Card *cloneRing = put(players[0], "Test Clone");
    cloneRing->setCopyOf(QStringLiteral("Test Sol Ring"));
    ASSERT_TRUE(cloneRing->getSummoningSick());
    const QList<ManaSource> ringSources = tapper.sources();
    ASSERT_EQ(ringSources.size(), 1);
    EXPECT_EQ(ringSources[0].cardId, cloneRing->getId());
    EXPECT_EQ(ringSources[0].produces, QStringLiteral("CC"));
    const QList<rules::AutoTapPermanent> ringAuto = tapper.autoTapSources(nullptr);
    ASSERT_EQ(ringAuto.size(), 1);
    EXPECT_EQ(ringAuto[0].cardId, cloneRing->getId());
    EXPECT_FALSE(ringAuto[0].isCreature);

    GameEventStorage gRing;
    ASSERT_EQ(tap(players[0], cloneRing, gRing, 0).code, Response::RespOk);
    EXPECT_TRUE(cloneRing->getTapped());
    EXPECT_EQ(pool(players[0], "x"), 2);

    // Clone with CopyMods adding Forest subtype gains intrinsic {G} mana ability.
    Server_Card *cloneLand = put(players[0], "Test Clone");
    cloneLand->setCopyOf(QStringLiteral("Test Bear"));
    CardRulesState::CopyMods mods;
    mods.addTypes = {QStringLiteral("Land"), QStringLiteral("Forest")};
    cloneLand->setCopyMods(mods);
    cloneLand->setSummoningSick(false);
    GameEventStorage gLand;
    ASSERT_EQ(tap(players[0], cloneLand, gLand, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);
}

// #4647: a permanent with a swapped text box taps for the received mana ability across check, sources, and autoTap.
TEST_F(ManaTest, SwappedTextBoxTapsForManaAndAppearsInSourcesAndAutoTap)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *elf = put(players[0], "Test Elf");
    bear->setSummoningSick(false);
    elf->setSummoningSick(false);

    const rules::CardFace *bearFace = serverrules::printedFaceOf(server.library, bear);
    const rules::CardFace *elfFace = serverrules::printedFaceOf(server.library, elf);
    ASSERT_TRUE(bearFace && elfFace);

    TextBoxSwap swap;
    swap.serialA = bear->getSerial();
    swap.zoneChangesA = bear->getZoneChanges();
    swap.serialB = elf->getSerial();
    swap.zoneChangesB = elf->getZoneChanges();
    swap.endsWithEither = true;
    swap.facesForA = elfFace;
    swap.facesForB = bearFace;
    game->textBoxSwaps().append(swap);

    ManaTapper tapper(game, players[0], server.library);
    const QList<ManaSource> srcs = tapper.sources();
    ASSERT_EQ(srcs.size(), 1);
    EXPECT_EQ(srcs[0].cardId, bear->getId());
    EXPECT_EQ(srcs[0].produces, QStringLiteral("G"));

    const QList<rules::AutoTapPermanent> autoSrcs = tapper.autoTapSources(nullptr);
    ASSERT_EQ(autoSrcs.size(), 1);
    EXPECT_EQ(autoSrcs[0].cardId, bear->getId());

    // Donor (now vanilla text box) is refused; recipient (now Elf text box) taps for {G}.
    GameEventStorage gElf;
    EXPECT_NE(tap(players[0], elf, gElf, 0).code, Response::RespOk);
    EXPECT_FALSE(elf->getTapped());

    GameEventStorage gBear;
    ASSERT_EQ(tap(players[0], bear, gBear, 0).code, Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);
}
