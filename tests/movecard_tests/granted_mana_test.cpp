/** @file granted_mana_test.cpp
 *  @brief GRANTED-ABILITIES S2: a static's `AddAbility$` whose line is `AB$ Mana` gives matching permanents a mana
 * ability addressed by key (`G:<grantorId>:<SVar>`); it is derived from the board each time, so it ends with the grant.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    // Chromatic Lantern, Bootleggers' Stash and an unreadable AddAbility static.
    {"lantern", "Name:Test Lantern\nManaCost:3\nTypes:Artifact\n"
                "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ AnyMana | Description$ Lands you control "
                "have \"{T}: Add one mana of any color.\"\n"
                "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1 | SpellDescription$ Add one mana of any "
                "color.\n"},
    // Shimmering Grotto, Cabal Coffers, Urborg, Caves of Koilos, Ancient Ziggurat, Blood Moon.
    {"grotto", "Name:Test Grotto\nTypes:Land\n"
               "A:AB$ Mana | Cost$ T | Produced$ C | SpellDescription$ Add {C}.\n"
               "A:AB$ Mana | Cost$ 1 T | Produced$ Any | SpellDescription$ Add one mana of any color.\n"},
    {"coffers", "Name:Test Coffers\nTypes:Land\n"
                "A:AB$ Mana | Cost$ 2 T | Produced$ B | Amount$ X | SpellDescription$ Add {B} for each Swamp.\n"
                "SVar:X:Count$Valid Swamp.YouCtrl\n"},
    {"tomb", "Name:Test Tomb\nTypes:Legendary Land\n"
             "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp | Description$ Each land is a Swamp too.\n"},
    {"caves", "Name:Test Caves\nTypes:Land\n"
              "A:AB$ Mana | Cost$ T | Produced$ C | SpellDescription$ Add {C}.\n"
              "A:AB$ Mana | Cost$ T | Produced$ Combo W B | SubAbility$ DBPain | SpellDescription$ Add {W} or {B}.\n"
              "SVar:DBPain:DB$ DealDamage | NumDmg$ 1 | Defined$ You\n"},
    {"ziggurat", "Name:Test Ziggurat\nTypes:Land\n"
                 "A:AB$ Mana | Cost$ T | Produced$ Any | RestrictValid$ Spell.Creature | SpellDescription$ Add one "
                 "mana of any color. Spend this mana only to cast a creature spell.\n"},
    {"moon", "Name:Test Moon\nManaCost:2 R\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Land.nonBasic | AddType$ Mountain | RemoveLandTypes$ True\n"},
    {"stash", "Name:Test Stash\nManaCost:5 G\nTypes:Artifact\n"
              "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ CreateToken | Description$ Lands you control "
              "have \"{T}: Create a Treasure token.\"\n"
              "SVar:CreateToken:AB$ Token | Cost$ T | TokenScript$ c_a_treasure_sac | SpellDescription$ Create a "
              "Treasure token.\n"},
    {"badgrant", "Name:Test Bad Grant\nManaCost:3\nTypes:Artifact\n"
                 "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ Bad\n"
                 "SVar:Bad:AB$ Wibble | Cost$ T\n"},
    {"badcreaturegrant", "Name:Test Bad Creature Grant\nManaCost:3\nTypes:Artifact\n"
                         "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Bad\n"
                         "SVar:Bad:AB$ Wibble | Cost$ T\n"},
    {"spark", "Name:Test Spark Lord\nManaCost:2 G\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Spark | Description$ Creatures you "
              "control have T: Add G. Target player gains 1 life.\n"
              "SVar:Spark:AB$ Mana | Cost$ T | Produced$ G | SubAbility$ DBLife\n"
              "SVar:DBLife:DB$ GainLife | ValidTgts$ Player | LifeAmount$ 1\n"},
    {"gift", "Name:Test Gift Lord\nManaCost:2 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Gift | Description$ Creatures you "
             "control have T: Target player adds G.\n"
             "SVar:Gift:AB$ Mana | Cost$ T | ValidTgts$ Player | Produced$ G\n"},
    {"surge", "Name:Test Surge Lord\nManaCost:2 R\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Planeswalker.YouCtrl | AddAbility$ Surge | Description$ Planeswalkers "
              "you control have +1: Add R.\n"
              "SVar:Surge:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"},
    {"cast_watcher", "Name:Test Cast Watcher\nManaCost:1\nTypes:Artifact\n"
                     "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidCard$ Card | TriggerZones$ Battlefield | "
                     "Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"lord", "Name:Test Lord\nManaCost:2 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Mana | Description$ Creatures you control "
             "have T: Add G.\n"
             "SVar:Mana:AB$ Mana | Cost$ T | Produced$ G | Amount$ 1\n"},
    {"patron", "Name:Test Patron\nManaCost:2 U\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Any | Description$ Creatures you control "
               "have T: Add one mana of any colour.\n"
               "SVar:Any:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    {"rider", "Name:Test Rider\nManaCost:2 R\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Pain | Description$ Creatures you control "
              "have T: Add R and draw.\n"
              "SVar:Pain:AB$ Mana | Cost$ T | Produced$ R | SubAbility$ Dr\n"
              "SVar:Dr:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"reflector", "Name:Test Reflect Lord\nManaCost:2 U\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ ReflectMana | Description$ "
                  "Creatures you control have T: Add one mana of any of this creature's colours.\n"
                  "SVar:ReflectMana:AB$ ManaReflected | Cost$ T | Valid$ Defined.Self | ColorOrType$ Color | "
                  "ReflectProperty$ Is\n"},
    // Tazri, Stalwart Survivor
    {"survivor", "Name:Test Survivor\nManaCost:2 W\nTypes:Creature Human Warrior\nPT:3/3\n"
                 "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Mana | Description$ Each creature you "
                 "control has T: Add one mana of any of this creature's colors.\n"
                 "SVar:Mana:AB$ ManaReflected | Cost$ T | Valid$ Defined.Self | ColorOrType$ Color | ReflectProperty$ "
                 "Is | IsPresent$ Card.Self+hasAbility Activated.otherAbility\n"
                 "A:AB$ Draw | Cost$ 5 | NumCards$ 1\n"},
    {"prodder", "Name:Test Prodder\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\nA:AB$ Draw | Cost$ 5 | NumCards$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"mule", "Name:Test Mule\nManaCost:2\nTypes:Creature Beast\nPT:1/1\nK:Flash\n"
             "A:AB$ Mana | Cost$ T | Produced$ C\n"},
    {"glory", "Name:Test Glory\nTypes:Land\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | AddsKeywords$ Haste | AddsKeywordsValid$ Spell.Creature | "
              "AddsKeywordsUntil$ UntilEOT\n"},
    {"bandit", "Name:Test Bandit\nTypes:Land\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | AddsKeywords$ Haste | AddsKeywordsValid$ Spell.Creature\n"},
    {"sprawl", "Name:Test Sprawl\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Forest\n"
               "T:Mode$ TapsForMana | ValidCard$ Card.AttachedBy | Execute$ TrigMana | TriggerZones$ Battlefield | "
               "Static$ True | TriggerDescription$ Whenever enchanted Forest is tapped for mana, its controller adds "
               "an additional one mana of the chosen color.\n"
               "SVar:TrigMana:DB$ Mana | Produced$ Chosen\n"},
    {"scorch", "Name:Test Scorch\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ TapsForMana | ValidCard$ Land | TriggerZones$ Battlefield | Execute$ TrigDmg\n"
               "SVar:TrigDmg:DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 2\n"},
    {"gauntlet", "Name:Test Gauntlet\nManaCost:5\nTypes:Artifact\n"
                 "T:Mode$ TapsForMana | ValidCard$ Land.Basic | Produced$ ChosenColor | Execute$ TrigGain | "
                 "TriggerZones$ Battlefield | TriggerDescription$ Whenever a basic land is tapped for mana of the "
                 "chosen color, its controller gains 1 life.\n"
                 "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"warroom", "Name:Test War Room\nTypes:Land\n"
                "A:AB$ Draw | Cost$ 3 T PayLife<2> | ActivationGameTypes$ Commander,Brawl,TinyLeaders,Oathbreaker | "
                "NumCards$ 1 | SpellDescription$ Draw a card.\n"},
    {"imp", "Name:Test Imp\nManaCost:G\nTypes:Creature Imp\nPT:1/1\nK:Flash\n"},
    {"rune", "Name:Test Rune\nManaCost:G\nTypes:Instant\n"},
    {"dawn", "Name:Test Dawn\nManaCost:2\nTypes:Artifact\n"
             "S:Mode$ ManaConvert | ValidPlayer$ You | ManaConversion$ White->AnyColor nonWhite<-C\n"},
    {"costly", "Name:Test Costly\nManaCost:U\nTypes:Instant\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lord",       "Test Patron",   "Test Rider",        "Test Reflect Lord",
                             "Test Bear",       "Test Mule",     "Test Glory",        "Test Bandit",
                             "Test Sprawl",     "Test Gauntlet", "Test War Room",     "Test Imp",
                             "Test Rune",       "Test Dawn",     "Test Costly",       "Test Bandit",
                             "Test Scorch",     "Test Survivor", "Test Prodder",      "Test Spark Lord",
                             "Test Surge Lord", "Test Walker",   "Test Cast Watcher", "Test Gift Lord",
                             "Test Lantern",    "Test Stash",    "Test Bad Grant",    "Test Bad Creature Grant",
                             "Test Lantern",    "Test Grotto",   "Test Coffers",      "Test Tomb",
                             "Test Caves",      "Test Ziggurat", "Test Moon"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Plains", "main");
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

class GrantedManaTest : public ::testing::Test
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static void leave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    static QString keyOf(const Server_Card *grantor, const char *svar)
    {
        return QStringLiteral("G:%1:%2:%3")
            .arg(grantor->getZone()->getPlayer()->getPlayerId())
            .arg(grantor->getId())
            .arg(QLatin1String(svar));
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
                      const QStringList &choice = {},
                      const QString &key = QString())
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        if (!key.isEmpty()) {
            cmd.set_ability_key(key.toStdString());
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

    /// Moves the first card called @p name from the library onto @p player's stack and returns it.
    static Server_Card *toStack(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = stack->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                for (Server_Card *moved : stack->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Pays @p spell's cost, tapping @p source for the mana; @p why gets the answer's issues.
    static Response::ResponseCode payWith(Server_Player *player,
                                          Server_Card *spell,
                                          Server_Card *source,
                                          GameEventStorage &ges,
                                          QString *why = nullptr)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        auto *entry = cmd.add_sources();
        entry->set_card_id(source->getId());
        entry->set_ability_index(0);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdPayCost(cmd, rc, ges);
        if (why) {
            if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
                why->append(QStringLiteral("status=%1 shortfall=%2 ").arg(re->status()).arg(re->shortfall()));
                for (const std::string &reason : re->reasons()) {
                    why->append(QStringLiteral("reason=%1 ").arg(QString::fromStdString(reason)));
                }
                for (const std::string &issue : re->issues()) {
                    why->append(QStringLiteral("issue=%1 ").arg(QString::fromStdString(issue)));
                }
            } else {
                why->append(QStringLiteral("no Response_PayCost; "));
                for (const auto *item : ges.getGameEventList()) {
                    const GameEvent &event = item->getGameEvent();
                    if (event.HasExtension(Event_GameLogNotice::ext)) {
                        const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                        why->append(QStringLiteral("notice(%1)=%2 ")
                                        .arg(int(notice.notice_type()))
                                        .arg(QString::fromStdString(notice.reason())));
                    }
                }
            }
        }
        return code;
    }

    /// Sets one of the six stock mana counters (w, u, b, r, g, x) directly, as floating mana.
    static void setPool(Server_Player *player, const QString &name, int count)
    {
        for (Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                counter->setCount(count);
            }
        }
    }

    /// Runs a game command the way a client does (the command's trigger offers are assembled).
    static Response::ResponseCode runCommand(Server_Player *player, const GameCommand &cmd, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

/// Activates the granted ability @p key of @p card the way a client does.
Response::ResponseCode activateByKey(Server_Player *player, const Server_Card *card, const QString &key)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_ability_key(key.toStdString());
    GameCommand command;
    *command.MutableExtension(Command_ActivateAbility::ext) = cmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

/// The activated ability @p player has on the stack.
Server_Card *abilityOnStack(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility()) {
            return card;
        }
    }
    return nullptr;
}

/// Points an arrow from the ability on @p player's stack at @p target (null: none) and resolves it.
Response::ResponseCode resolveAbility(Server_Player *player, Server_Player *target, GameEventStorage &ges)
{
    Server_Card *ability = abilityOnStack(player);
    if (!ability) {
        return Response::RespNameNotFound;
    }
    ResponseContainer rc(0);
    if (target) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(player->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(ability->getId());
        arrow.set_target_player_id(target->getPlayerId());
        arrow.set_target_card_id(-1);
        EXPECT_EQ(player->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    Command_ResolveCard resolve;
    resolve.set_card_id(ability->getId());
    return player->cmdResolveCard(resolve, rc, ges);
}

int onStack(Server_Player *player, const QString &name, bool trigger)
{
    int count = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        count += card->getName() == name && (trigger ? card->isOfferedTrigger() : card->isOfferedAbility());
    }
    return count;
}

// CR 605.1a: a granted Mana line that targets is no mana ability: it is activated, on the stack.
TEST_F(GrantedManaTest, AGrantedManaLineThatTargetsIsAnActivatedAbility)
{
    startGame();
    put(players[0], "Test Cast Watcher");
    put(players[0], "Test Spark Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(grantedManaOf(game, server.library, bear).lines.isEmpty());
    const auto granted = grantedAbilitiesOf(game, server.library, bear);
    ASSERT_EQ(granted.size(), 1);
    Response_CardSupport support;
    serverrules::appendGrantedAbilities(game, players[0]->getPlayerId(), bear, support);
    ASSERT_EQ(support.abilities_size(), 1);
    EXPECT_FALSE(support.abilities(0).is_mana_ability());
    EXPECT_TRUE(support.abilities(0).automated()) << support.abilities(0).reason();
    ASSERT_EQ(activateByKey(players[0], bear, granted[0].key), Response::RespOk);
    EXPECT_EQ(onStack(players[0], "Test Bear", false), 1);
    EXPECT_EQ(onStack(players[0], "Test Cast Watcher", true), 1) << "Mode$ AbilityCast hears it";
    EXPECT_EQ(pool(players[0], "g"), 0) << "no mana before it resolves";
    GameEventStorage ges;
    ASSERT_EQ(resolveAbility(players[0], players[1], ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
}

// CR 605.1a / 606.1: a granted loyalty ability that adds mana is paid and limited like any loyalty ability.
TEST_F(GrantedManaTest, AGrantedLoyaltyManaLineIsALoyaltyAbility)
{
    startGame();
    put(players[0], "Test Cast Watcher");
    put(players[0], "Test Surge Lord");
    Server_Card *walker = put(players[0], "Test Walker");
    ASSERT_NE(walker, nullptr);
    const int loyalty = walker->counterIdForType(QStringLiteral("loyalty"));
    const int before = walker->getCounters().value(loyalty, 0);
    EXPECT_TRUE(grantedManaOf(game, server.library, walker).lines.isEmpty());
    const auto granted = grantedAbilitiesOf(game, server.library, walker);
    ASSERT_EQ(granted.size(), 1);
    ASSERT_EQ(activateByKey(players[0], walker, granted[0].key), Response::RespOk);
    EXPECT_EQ(walker->getCounters().value(loyalty, 0), before + 1);
    EXPECT_EQ(onStack(players[0], "Test Cast Watcher", true), 1);
    EXPECT_NE(activateByKey(players[0], walker, granted[0].key), Response::RespOk) << "one loyalty ability a turn";
    GameEventStorage ges;
    ASSERT_EQ(resolveAbility(players[0], nullptr, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
}

TEST_F(GrantedManaTest, AGrantedManaLineFeedsThePlayerItTargetsWhenItResolves)
{
    startGame();
    put(players[0], "Test Gift Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    const auto granted = grantedAbilitiesOf(game, server.library, bear);
    ASSERT_EQ(granted.size(), 1);
    ASSERT_EQ(activateByKey(players[0], bear, granted[0].key), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveAbility(players[0], players[1], ges), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 1) << "the target player gets the mana";
    EXPECT_EQ(pool(players[0], "g"), 0);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 0);
}

// An ordinary granted mana ability stays on the mana path.
TEST_F(GrantedManaTest, AGrantedManaAbilityIsNotOfferedAsAnActivatedAbility)
{
    startGame();
    put(players[0], "Test Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(grantedManaOf(game, server.library, bear).lines.size(), 1);
    EXPECT_TRUE(grantedAbilitiesOf(game, server.library, bear).isEmpty());
}

} // namespace

TEST_F(GrantedManaTest, ACreatureTapsForTheGrantedManaByKeyAndUndoRestores)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(lord && bear);
    bear->setSummoningSick(false);
    GameEventStorage ges;
    // The position of a granted ability is never guessed: a bare index past the printed range is refused.
    EXPECT_NE(tap(players[0], bear, ges, 0).code, Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    const Tapped done = tap(players[0], bear, ges, 0, {}, keyOf(lord, "Mana"));
    EXPECT_EQ(done.code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_TRUE(bear->getTapped());
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(GrantedManaTest, AGrantedReflectedManaAbilityAddsTheReceiversOwnColours)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Reflect Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(lord && bear);
    bear->setSummoningSick(false);
    GameEventStorage ges;
    // The reflected selector is `Defined.Self`: the board scan has to count the receiving permanent itself.
    const Tapped done = tap(players[0], bear, ges, 0, {}, keyOf(lord, "ReflectMana"));
    EXPECT_EQ(done.code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_TRUE(bear->getTapped());
}

// Tazri, Stalwart Survivor: "Activate only if this creature has another activated ability." The gate of a granted mana
// ability isn't run yet (grant:Mana.condition), so it is tapped by hand, whatever the creature has. What the gate would
// answer is tested in fix_2579_mana_ability_facts_test.
TEST_F(GrantedManaTest, AGrantedManaAbilityWithAGateStaysManual)
{
    startGame();
    Server_Card *survivor = put(players[0], "Test Survivor");
    ASSERT_NE(survivor, nullptr);
    const QString key = keyOf(survivor, "Mana");
    for (const char *name : {"Test Bear", "Test Prodder"}) {
        Server_Card *creature = put(players[0], name);
        ASSERT_NE(creature, nullptr);
        GameEventStorage ges;
        EXPECT_EQ(tap(players[0], creature, ges, 0, {}, key).code, Response::RespFunctionNotAllowed) << name;
        EXPECT_FALSE(creature->getTapped()) << name;
    }
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(GrantedManaTest, TheAbilityEndsWhenTheGrantorLeaves)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    const QString key = keyOf(lord, "Mana");
    leave(players[0], lord);
    GameEventStorage ges;
    EXPECT_NE(tap(players[0], bear, ges, 0, {}, key).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_NE(tap(players[0], bear, ges, -1).code, Response::RespOk); // nothing left to tap for
}

TEST_F(GrantedManaTest, OnlyAffectedPermanentsHaveItAndTwoLordsGiveTwo)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *theirs = put(players[1], "Test Bear");
    GameEventStorage ges;
    EXPECT_NE(tap(players[1], theirs, ges, 0, {}, keyOf(lord, "Mana")).code, Response::RespOk); // not their lord
    EXPECT_FALSE(theirs->getTapped());
    // Another grant on the same permanent is a second ability, found by its own key (after the printed one).
    Server_Card *mule = put(players[0], "Test Mule");
    mule->setSummoningSick(false);
    Server_Card *patron = put(players[0], "Test Patron");
    GameEventStorage two;
    const Tapped any = tap(players[0], mule, two, -1);
    EXPECT_EQ(any.code, Response::RespOk);
    EXPECT_TRUE(any.hasResponse);
    EXPECT_TRUE(any.response.needs_choice());
    // Every granted option carries its key, and printed ones carry none.
    bool sawLord = false;
    for (const auto &opt : any.response.detailed_options()) {
        if (opt.ability_key().empty()) {
            continue;
        }
        sawLord = sawLord || QString::fromStdString(opt.ability_key()) == keyOf(lord, "Mana");
    }
    EXPECT_TRUE(sawLord);
    (void)patron;
}

/// The options of @p answer that add @p mana, each as `<ability key or index> <mana cost> <damage>`.
QStringList optionsFor(const Response_TapForMana &answer, const char *mana)
{
    QStringList result;
    for (const auto &opt : answer.detailed_options()) {
        if (opt.mana() == mana) {
            result << QStringLiteral("%1 %2 %3")
                          .arg(opt.has_ability_key() ? QString::fromStdString(opt.ability_key())
                                                     : QString::number(opt.ability_index()),
                               opt.has_mana_cost() ? QString::fromStdString(opt.mana_cost()) : QStringLiteral("free"))
                          .arg(opt.self_damage());
        }
    }
    return result;
}

// #4749: a land's paid ability and the granted free one make the same mana. Both are listed, and the picked one runs.
TEST_F(GrantedManaTest, APaidAndAGrantedAbilityForTheSameManaAreBothOffered)
{
    startGame();
    Server_Card *lantern = put(players[0], "Test Lantern");
    Server_Card *grotto = put(players[0], "Test Grotto");
    const QString key = keyOf(lantern, "AnyMana");
    setPool(players[0], "x", 1);
    GameEventStorage askGes;
    const Tapped ask = tap(players[0], grotto, askGes, -1);
    ASSERT_TRUE(ask.response.needs_choice());
    EXPECT_EQ(optionsFor(ask.response, "C"), QStringList{QStringLiteral("0 free 0")});
    for (const char *mana : {"W", "U", "B", "R", "G"}) {
        EXPECT_EQ(optionsFor(ask.response, mana), (QStringList{key + " free 0", QStringLiteral("1 1 0")})) << mana;
    }
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_FALSE(grotto->getTapped());

    GameEventStorage freeGes;
    ASSERT_EQ(tap(players[0], grotto, freeGes, 0, {"R"}, key).code, Response::RespOk);
    EXPECT_TRUE(grotto->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(pool(players[0], "x"), 1) << "the granted ability costs nothing";
    GameEventStorage undoFree;
    ASSERT_EQ(undoMana(players[0], undoFree), Response::RespOk);
    EXPECT_FALSE(grotto->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(pool(players[0], "x"), 1);

    GameEventStorage paidGes;
    ASSERT_EQ(tap(players[0], grotto, paidGes, 1, {"R"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(pool(players[0], "x"), 0);
    GameEventStorage undoPaid;
    ASSERT_EQ(undoMana(players[0], undoPaid), Response::RespOk);
    EXPECT_FALSE(grotto->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(pool(players[0], "x"), 1);
}

TEST_F(GrantedManaTest, WithNothingFloatingOnlyTheFreeAbilitiesAreOffered)
{
    startGame();
    Server_Card *lantern = put(players[0], "Test Lantern");
    Server_Card *grotto = put(players[0], "Test Grotto");
    GameEventStorage ges;
    const Tapped ask = tap(players[0], grotto, ges, -1);
    ASSERT_TRUE(ask.response.needs_choice());
    EXPECT_EQ(ask.response.detailed_options_size(), 6);
    EXPECT_EQ(optionsFor(ask.response, "R"), QStringList{keyOf(lantern, "AnyMana") + " free 0"});
}

// The mana cost is never paid without asking while a free ability makes the same mana.
TEST_F(GrantedManaTest, APaidAbilityIsNotRunUnaskedBesideAFreeOneForTheSameMana)
{
    startGame();
    put(players[1], "Test Tomb");
    Server_Card *coffers = put(players[0], "Test Coffers");
    for (const bool twoColours : {false, true}) {
        // With two colours floating more than the cost, the paid one also has to ask which mana pays.
        setPool(players[0], "r", 2);
        setPool(players[0], "u", twoColours ? 1 : 0);
        const int before = totalPool(players[0]);
        GameEventStorage ges;
        const Tapped ask = tap(players[0], coffers, ges, -1);
        ASSERT_EQ(ask.code, Response::RespOk);
        EXPECT_TRUE(ask.response.needs_choice());
        EXPECT_EQ(ask.response.detailed_options_size(), 2);
        // The free one first, also as the answer's own ability: an older client takes that one.
        EXPECT_EQ(optionsFor(ask.response, "B"), (QStringList{QStringLiteral("1 free 0"), QStringLiteral("0 2 0")}));
        EXPECT_EQ(ask.response.ability_index(), 1);
        EXPECT_EQ(totalPool(players[0]), before);
        EXPECT_FALSE(coffers->getTapped());
    }
}

TEST_F(GrantedManaTest, DamageAndARestrictionKeepTwoAbilitiesApart)
{
    startGame();
    Server_Card *lantern = put(players[0], "Test Lantern");
    Server_Card *caves = put(players[0], "Test Caves");
    Server_Card *ziggurat = put(players[0], "Test Ziggurat");
    const QString key = keyOf(lantern, "AnyMana");
    GameEventStorage ges;
    const Tapped pain = tap(players[0], caves, ges, -1);
    ASSERT_TRUE(pain.response.needs_choice());
    EXPECT_EQ(optionsFor(pain.response, "W"), (QStringList{key + " free 0", QStringLiteral("1 free 1")}));
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(tap(players[0], caves, ges, 0, {"W"}, key).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life);

    const Tapped restricted = tap(players[0], ziggurat, ges, -1);
    ASSERT_TRUE(restricted.response.needs_choice());
    EXPECT_EQ(optionsFor(restricted.response, "G"), (QStringList{QStringLiteral("0 free 0"), key + " free 0"}));
}

TEST_F(GrantedManaTest, AbilitiesThatAreTheSameInEveryPartAreOfferedOnce)
{
    startGame();
    put(players[0], "Test Lantern");
    put(players[0], "Test Lantern");
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    const Tapped ask = tap(players[0], forest, ges, -1);
    ASSERT_TRUE(ask.response.needs_choice());
    EXPECT_EQ(ask.response.detailed_options_size(), 5);
    EXPECT_EQ(optionsFor(ask.response, "G").size(), 1);
}

// CR 305.7: a land that became a Mountain has lost its own abilities, and keeps the one another permanent gives it.
TEST_F(GrantedManaTest, AbilitiesALandLostAreNotOffered)
{
    startGame();
    Server_Card *lantern = put(players[0], "Test Lantern");
    Server_Card *grotto = put(players[0], "Test Grotto");
    put(players[0], "Test Moon");
    setPool(players[0], "x", 1);
    GameEventStorage ges;
    const Tapped ask = tap(players[0], grotto, ges, -1);
    ASSERT_TRUE(ask.response.needs_choice());
    EXPECT_EQ(ask.response.detailed_options_size(), 5);
    EXPECT_EQ(optionsFor(ask.response, "C"), QStringList());
    EXPECT_EQ(optionsFor(ask.response, "R"), QStringList{QStringLiteral("0 free 0")});
    EXPECT_EQ(optionsFor(ask.response, "U"), QStringList{keyOf(lantern, "AnyMana") + " free 0"});
    EXPECT_EQ(pool(players[0], "x"), 1);
}

// #4749: whatever part two options differ in, one never stands for the other.
TEST(ManaChoiceOptionTest, AnyDifferenceKeepsBoth)
{
    ManaChoiceOption base;
    base.mana = QStringLiteral("R");
    ManaChoiceOption other = base;
    other.abilityIndex = 3;
    other.abilityKey = QStringLiteral("G:0:1:Any");
    EXPECT_TRUE(base.sameForPlayer(other)) << "which ability it is makes no difference by itself";
    const QList<void (*)(ManaChoiceOption &)> changes = {
        [](ManaChoiceOption &o) { o.mana = QStringLiteral("G"); },
        [](ManaChoiceOption &o) { o.amount = 2; },
        [](ManaChoiceOption &o) { o.selfDamage = 1; },
        [](ManaChoiceOption &o) { o.lifeCost = 1; },
        [](ManaChoiceOption &o) { o.sacrificesSelf = true; },
        [](ManaChoiceOption &o) { o.triggerDamage = 1; },
        [](ManaChoiceOption &o) { o.sacrificeCost = QStringLiteral("Creature"); },
        [](ManaChoiceOption &o) { o.manaCost = QStringLiteral("1"); },
        [](ManaChoiceOption &o) { o.restriction = QStringLiteral("Spell.Creature"); },
        [](ManaChoiceOption &o) { o.others = QStringLiteral("rider"); },
    };
    for (int i = 0; i < changes.size(); ++i) {
        ManaChoiceOption changed = base;
        changes.at(i)(changed);
        EXPECT_FALSE(base.sameForPlayer(changed)) << i;
    }
}

TEST_F(GrantedManaTest, AnyColourGrantAsksForTheChoiceAndKeepsTheKey)
{
    startGame();
    Server_Card *patron = put(players[0], "Test Patron");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    GameEventStorage ges;
    const QString key = keyOf(patron, "Any");
    const Tapped ask = tap(players[0], bear, ges, 0, {}, key);
    ASSERT_TRUE(ask.hasResponse);
    EXPECT_TRUE(ask.response.needs_choice());
    ASSERT_GT(ask.response.detailed_options_size(), 0);
    EXPECT_EQ(QString::fromStdString(ask.response.detailed_options(0).ability_key()), key);
    EXPECT_FALSE(bear->getTapped());
    const Tapped pick = tap(players[0], bear, ges, 0, {"U"}, key);
    EXPECT_EQ(pick.code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(GrantedManaTest, AGrantedRiderRunsForTheGrantee)
{
    startGame();
    Server_Card *rider = put(players[0], "Test Rider");
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setSummoningSick(false);
    const int before = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], bear, ges, 0, {}, keyOf(rider, "Pain")).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), before + 1);
}

TEST_F(GrantedManaTest, PayCostListsAGrantedSourceByKeyAndTapsItForTheSpell)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(lord && bear);
    bear->setSummoningSick(false);
    Server_Card *spell = nullptr;
    for (const Server_Card *candidate : zone(players[0], ZoneNames::DECK)->getCards()) {
        if (candidate->getName() == "Test Mule") {
            CardToMove move;
            move.set_card_id(int(zone(players[0], ZoneNames::DECK)->getCards().indexOf(candidate)));
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::STACK), 0, 0),
                      Response::RespOk);
            spell = zone(players[0], ZoneNames::STACK)->getCards().last();
            break;
        }
    }
    ASSERT_NE(spell, nullptr);
    for (Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QLatin1String("g")) {
            (void)c->setCount(1);
        }
    }
    const QString key = keyOf(lord, "Mana");

    Command_PayCost preview;
    preview.set_card_id(spell->getId());
    preview.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage previewGes;
    ASSERT_EQ(players[0]->cmdPayCost(preview, rc, previewGes), Response::RespOk);
    auto *listed = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(listed, nullptr);
    bool sawGranted = false;
    for (const auto &source : listed->sources()) {
        if (source.card_id() == bear->getId()) {
            sawGranted = sawGranted || QString::fromStdString(source.ability_key()) == key;
        }
    }
    EXPECT_TRUE(sawGranted) << "the creature's granted ability is offered by key";

    // Tapping it for the spell without the key is refused and changes nothing.
    Command_PayCost bare;
    bare.set_card_id(spell->getId());
    auto *bareSource = bare.add_sources();
    bareSource->set_card_id(bear->getId());
    bareSource->set_ability_index(0);
    ResponseContainer rcBare(0);
    GameEventStorage bareGes;
    EXPECT_NE(players[0]->cmdPayCost(bare, rcBare, bareGes), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);

    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    auto *source = pay.add_sources();
    source->set_card_id(bear->getId());
    source->set_ability_key(key.toStdString());
    ResponseContainer rcPay(0);
    GameEventStorage payGes;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rcPay, payGes), Response::RespOk);
    auto *paid = dynamic_cast<Response_PayCost *>(rcPay.getResponseExtension());
    ASSERT_NE(paid, nullptr);
    EXPECT_TRUE(paid->paid());
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 1);
}

TEST_F(GrantedManaTest, KeywordManaGivesTheCreatureSpellHasteUntilEOTAndUndoTakesItBack)
{
    startGame();
    Server_Card *glory = put(players[0], "Test Glory");
    Server_Card *imp = toStack(players[0], "Test Imp");
    ASSERT_TRUE(glory && imp);
    GameEventStorage ges;
    QString why;
    ASSERT_EQ(payWith(players[0], imp, glory, ges, &why), Response::RespOk) << why.toStdString();
    EXPECT_TRUE(glory->getTapped());
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), imp->getId()), QStringList{"Haste"});
    bool endOfTurn = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetCardId == imp->getId() && buff.addKeywords.contains(QStringLiteral("Haste"))) {
            endOfTurn = buff.duration.kind == serverrules::Duration::Kind::EndOfTurn;
        }
    }
    EXPECT_TRUE(endOfTurn) << "AddsKeywordsUntil$ UntilEOT";
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), imp->getId()).isEmpty());
    EXPECT_FALSE(glory->getTapped());
}

TEST_F(GrantedManaTest, KeywordManaStaysOnThePermanentWhenTheSpellEnters)
{
    startGame();
    Server_Card *glory = put(players[0], "Test Glory");
    Server_Card *imp = toStack(players[0], "Test Imp");
    ASSERT_TRUE(glory && imp);
    GameEventStorage ges;
    ASSERT_EQ(payWith(players[0], imp, glory, ges), Response::RespOk);
    CardToMove move;
    move.set_card_id(imp->getId());
    GameEventStorage enters;
    ASSERT_EQ(players[0]->moveCard(enters, zone(players[0], ZoneNames::STACK), {&move},
                                   zone(players[0], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), imp->getId()), QStringList{"Haste"})
        << "the buff follows the card onto the battlefield";
}

TEST_F(GrantedManaTest, KeywordManaWithoutUntilStaysAndOnlyOnMatchingSpells)
{
    startGame();
    Server_Card *bandit = put(players[0], "Test Bandit");
    Server_Card *bandit2 = put(players[0], "Test Bandit");
    Server_Card *imp = toStack(players[0], "Test Imp");
    ASSERT_TRUE(bandit && bandit2 && imp);
    GameEventStorage ges;
    ASSERT_EQ(payWith(players[0], imp, bandit, ges), Response::RespOk);
    bool permanent = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetCardId == imp->getId() && buff.addKeywords.contains(QStringLiteral("Haste"))) {
            permanent = buff.duration.kind == serverrules::Duration::Kind::Permanent;
        }
    }
    EXPECT_TRUE(permanent) << "no AddsKeywordsUntil$: the keyword stays";

    // AddsKeywordsValid$ Spell.Creature: an instant gets nothing.
    Server_Card *rune = toStack(players[0], "Test Rune");
    ASSERT_TRUE(rune);
    GameEventStorage ges2;
    QString why;
    ASSERT_EQ(payWith(players[0], rune, bandit2, ges2, &why), Response::RespOk) << why.toStdString();
    const rules::CardFacts runeFacts = serverrules::factsOf(server.library, rune, true);
    EXPECT_TRUE(runeFacts.onStackZone);
    EXPECT_FALSE(runeFacts.types.contains(QStringLiteral("Creature")));
    EXPECT_EQ(rules::ValidSelector::parse(QStringLiteral("Spell.Creature"), false, false, false, false, true)
                  .matches(runeFacts),
              rules::Match::No);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), rune->getId()).isEmpty());
}

TEST_F(GrantedManaTest, TapsForManaChosenBonusFollowsTheChosenColourAndUndoRestores)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *sprawl = put(players[0], "Test Sprawl");
    ASSERT_TRUE(forest && sprawl);
    sprawl->setParentCard(forest);
    sprawl->setChosenColor(QStringLiteral("Green"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], forest, ges).code, Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(pool(players[0], "g"), 2) << "the Forest's own G and the chosen G";
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_FALSE(forest->getTapped());

    // The Aura adds the chosen colour whenever the Forest is tapped for any mana (Utopia Sprawl's own wording).
    sprawl->setChosenColor(QStringLiteral("Red"));
    GameEventStorage ges2;
    ASSERT_EQ(tap(players[0], forest, ges2).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "r"), 1);
}

TEST_F(GrantedManaTest, ATapsForManaChosenColorTriggerIsOfferedOnlyForThatColour)
{
    startGame();
    Server_Card *gauntlet = put(players[0], "Test Gauntlet");
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_TRUE(gauntlet && forest);
    const rules::CardFace &gauntletFace = server.library.find(gauntlet->getName()).script->faces[0];
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(gauntletFace.triggers[0]);
    ASSERT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(' ').toStdString();
    EXPECT_TRUE(spec.producedChosen);
    const rules::TriggerEventRule *rule =
        rules::TriggerModeRegistry::instance().ruleFor(rules::TriggerSpec::Event::TapsForMana);
    ASSERT_NE(rule, nullptr);
    rules::TriggerContext context;
    context.produced = QStringLiteral("G");
    context.sourceChosenKnown = true;
    context.sourceChosenColor = QStringLiteral("Green");
    context.facts = serverrules::factsOf(server.library, forest, true);
    EXPECT_EQ(spec.validCard.matches(context.facts), rules::Match::Yes);
    EXPECT_TRUE(rule->matches(spec, context));
    const rules::FaceSupport support = rules::checkSupport(gauntletFace);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(' ').toStdString();
    for (const rules::AbilitySupport &trigger : support.abilities) {
        EXPECT_TRUE(trigger.supported) << trigger.source.toStdString() << ' '
                                       << trigger.reasons.join(' ').toStdString();
    }
    put(players[1], "Test Scorch");
    gauntlet->setChosenColor(QStringLiteral("Green"));
    auto tapForest = [](Server_Player *player, Server_Card *land, GameEventStorage &ges) {
        GameCommand cmd;
        auto *ext = cmd.MutableExtension(Command_TapForMana::ext);
        ext->set_card_id(land->getId());
        ext->set_ability_index(0);
        return runCommand(player, cmd, ges);
    };
    GameEventStorage ges;
    ASSERT_EQ(tapForest(players[0], forest, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1) << "control: a plain TapsForMana watcher";
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "G is the chosen colour";
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().first();
    const int life = players[0]->getLifeTotal();
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
    GameEventStorage resolved;
    ASSERT_EQ(runCommand(players[0], resolve, resolved), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 1);

    gauntlet->setChosenColor(QStringLiteral("Red"));
    Server_Card *other = put(players[0], "Forest");
    GameEventStorage ges2;
    ASSERT_EQ(tapForest(players[0], other, ges2), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << "the Forest made G, not R";
}

TEST_F(GrantedManaTest, CommanderOnlyActivationIsRefusedOutsideACommanderGame)
{
    startGame();
    Server_Card *room = put(players[0], "Test War Room");
    ASSERT_TRUE(room);
    const rules::CardFace &face = server.library.find(room->getName()).script->faces[0];
    for (const rules::AbilitySupport &ability : rules::checkSupport(face).abilities) {
        EXPECT_FALSE(ability.reasons.contains(QStringLiteral("param:Draw.ActivationGameTypes")));
    }
    GameEventStorage ges;
    EXPECT_NE(activate(players[0], room, 0, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_FALSE(room->getTapped());
}

TEST_F(GrantedManaTest, CommanderOnlyActivationRunsInACommanderGame)
{
    startGame(true, true);
    Server_Card *room = put(players[0], "Test War Room");
    ASSERT_TRUE(room);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], room, 0, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(GrantedManaTest, ManaConvertOnlyAsColorlessBoundsThePayment)
{
    startGame();
    put(players[0], "Test Dawn");
    Server_Card *spell = toStack(players[0], "Test Costly"); // costs {U}
    ASSERT_TRUE(spell);
    setPool(players[0], "b", 1);
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = players[0]->cmdPayCost(pay, rc, ges);
    QStringList issues;
    if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
        for (const std::string &issue : re->issues()) {
            issues << QString::fromStdString(issue);
        }
    }
    ASSERT_EQ(code, Response::RespOk) << issues.join(QStringLiteral(" ")).toStdString();
    auto *answer = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(answer, nullptr);
    EXPECT_FALSE(answer->paid()) << "Celestial Dawn spends nonwhite mana only as colourless";
    EXPECT_EQ(pool(players[0], "b"), 1);

    setPool(players[0], "b", 0);
    setPool(players[0], "w", 1);
    Command_PayCost pay2;
    pay2.set_card_id(spell->getId());
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdPayCost(pay2, rc2, ges2), Response::RespOk);
    auto *paid = dynamic_cast<Response_PayCost *>(rc2.getResponseExtension());
    ASSERT_NE(paid, nullptr);
    EXPECT_TRUE(paid->paid()) << "white mana may be spent as any colour";
    EXPECT_EQ(pool(players[0], "w"), 0);
}

// #4497 Chromatic Lantern: the static grants every land you control an any-colour ability; the land's own mana
// ability still works, and the granted one is offered too. A land the static does not affect is untouched.
TEST_F(GrantedManaTest, AChromaticLanternDoesNotStopALandsOwnManaAbility)
{
    startGame();
    Server_Card *lantern = put(players[0], "Test Lantern");
    Server_Card *plains = put(players[0], "Plains");
    Server_Card *theirForest = put(players[1], "Forest");
    ASSERT_TRUE(lantern && plains && theirForest);

    GameEventStorage ges;
    const Tapped printed = tap(players[0], plains, ges, 0);
    EXPECT_EQ(printed.code, Response::RespOk) << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_TRUE(plains->getTapped());
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(plains->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);

    const QString key = keyOf(lantern, "AnyMana");
    GameEventStorage grantedGes;
    const Tapped granted = tap(players[0], plains, grantedGes, 0, {"W"}, key);
    EXPECT_EQ(granted.code, Response::RespOk) << reasonOf(grantedGes, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_TRUE(plains->getTapped());

    GameEventStorage theirGes;
    const Tapped theirs = tap(players[1], theirForest, theirGes, 0);
    EXPECT_EQ(theirs.code, Response::RespOk) << reasonOf(theirGes, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(pool(players[1], "g"), 1);
}

// #4497 Bootleggers' Stash grants lands a non-mana {T} ability: the land's printed mana ability still works.
TEST_F(GrantedManaTest, ANonManaGrantDoesNotStopALandsManaAbility)
{
    startGame();
    Server_Card *stash = put(players[0], "Test Stash");
    Server_Card *plains = put(players[0], "Plains");
    ASSERT_TRUE(stash && plains);
    GameEventStorage ges;
    const Tapped printed = tap(players[0], plains, ges, 0);
    EXPECT_EQ(printed.code, Response::RespOk) << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_TRUE(plains->getTapped());
}

// #4497 an AddAbility static the server can't read still refuses the affected land with its reason.
TEST_F(GrantedManaTest, AnUnreadableAddAbilityStaticStillRefusesTheAffectedLand)
{
    startGame();
    Server_Card *bad = put(players[0], "Test Bad Grant");
    Server_Card *plains = put(players[0], "Plains");
    Server_Card *theirForest = put(players[1], "Forest");
    ASSERT_TRUE(bad && plains && theirForest);
    GameEventStorage ges;
    const Tapped refused = tap(players[0], plains, ges, 0);
    EXPECT_NE(refused.code, Response::RespOk);
    EXPECT_TRUE(
        reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).contains(QStringLiteral("may change what this taps for")))
        << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_FALSE(plains->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);

    GameEventStorage theirGes;
    EXPECT_EQ(tap(players[1], theirForest, theirGes, 0).code, Response::RespOk) << "only lands it affects";
    EXPECT_EQ(pool(players[1], "g"), 1);
}

// #4497 an unreadable AddAbility$ affecting creatures never takes away a creature's own printed mana ability.
TEST_F(GrantedManaTest, AnUnreadableCreatureAbilityGrantDoesNotStopAManaCreaturesOwnAbility)
{
    startGame();
    put(players[0], "Test Bad Creature Grant");
    Server_Card *mule = put(players[0], "Test Mule");
    ASSERT_NE(mule, nullptr);
    mule->setSummoningSick(false);
    GameEventStorage ges;
    const Tapped tapped = tap(players[0], mule, ges, 0);
    EXPECT_EQ(tapped.code, Response::RespOk) << reasonOf(ges, Event_GameLogNotice::MANA_REFUSED).toStdString();
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_TRUE(mule->getTapped());
}

// #4497 payment planning lists a land whose only changing static is a readable grant.
TEST_F(GrantedManaTest, PaymentPlanningListsLandsWithAReadableGrantOut)
{
    startGame();
    put(players[0], "Test Lantern");
    Server_Card *plains = put(players[0], "Plains");
    Server_Card *spell = toStack(players[0], "Test Costly"); // costs {U}
    ASSERT_TRUE(plains && spell);
    Command_PayCost preview;
    preview.set_card_id(spell->getId());
    preview.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(preview, rc, ges), Response::RespOk);
    auto *listed = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(listed, nullptr);
    bool sawPlains = false;
    for (const auto &source : listed->sources()) {
        sawPlains = sawPlains || source.card_id() == plains->getId();
    }
    EXPECT_TRUE(sawPlains) << "ManaTapper::sources lists the land under Chromatic Lantern";
}
