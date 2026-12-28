/** @file issue_4370_one_damage_event_test.cpp
 *  @brief #4370: simultaneous combat and redirected damage is one event through the shared DamagePlanner:
 *         lifelink is one gain per source, a trampler's blockers and the player are one event, a redirected hit
 *         uses the real source's keywords and destination, contested prevention refuses, and NoPrevention is dealt.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"lifelinktrampler",
     "Name:Test Lifelink Trampler\nManaCost:3 G\nTypes:Creature Beast\nPT:4/4\nK:Trample\nK:Lifelink\n"},
    {"lifelinkbrute", "Name:Test Lifelink Brute\nManaCost:3 G\nTypes:Creature Beast\nPT:4/4\nK:Lifelink\n"},
    {"vector", "Name:Test Vector\nManaCost:B\nTypes:Creature Insect\nPT:1/1\nK:Infect\n"},
    {"assassin", "Name:Test Assassin\nManaCost:1 B\nTypes:Creature Assassin\nPT:1/1\nK:Deathtouch\n"},
    {"witherer", "Name:Test Witherer\nManaCost:1 B\nTypes:Creature Skeleton\nPT:2/2\nK:Wither\n"},
    {"banner", "Name:Test Banner\nManaCost:1 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Lifelink\n"},
    {"watcher", "Name:Test Life Watcher\nManaCost:1 W\nTypes:Creature Human Cleric\nPT:2/2\n"
                "T:Mode$ LifeGained | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigCounter | "
                "TriggerDescription$ Whenever you gain life, put a +1/+1 counter on CARDNAME.\n"
                "SVar:TrigCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"guard", "Name:Test Guard\nManaCost:2 W\nTypes:Creature Human\nPT:2/6\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
              "DamageTarget$ Self\n"
              "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
    // S2b body redirect (not the C3a DamageRedirectLine): the damage goes to this permanent through the planner.
    {"redirectguard", "Name:Test Redirect Guard\nManaCost:2 W\nTypes:Creature Human\nPT:2/6\n"
                      "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
                      "DamageTarget$ EffectSource\n"
                      "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card\n"},
    {"guardwalker", "Name:Test Guard Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Tester\nLoyalty:4\n"
                    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
                    "DamageTarget$ EffectSource\n"
                    "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card\n"},
    {"aegis", "Name:Test Aegis\nManaCost:1 W\nTypes:Enchantment\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature.YouCtrl | "
              "Description$ Prevent all damage to creatures you control.\n"},
    {"torment", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
    {"lifeshield", "Name:Test Lifeshield\nManaCost:W\nTypes:Instant\n"
                   "A:SP$ Effect | Name$ Test Lifeshield Shield | ReplacementEffects$ RPrevent\n"
                   "SVar:RPrevent:Event$ DamageDone | ValidTarget$ Creature.YouCtrl | ReplaceWith$ Gain | "
                   "PreventionEffect$ True | Description$ Prevent it.\n"
                   "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile\n"
                   "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                   "SVar:X:ReplaceCount$DamageAmount\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"boltnp", "Name:Test Bolt No Prevent\nManaCost:R\nTypes:Instant\n"
               "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | NoPrevention$ True\n"},
    {"ox", "Name:Test Ox\nManaCost:3 G\nTypes:Creature Ox\nPT:3/5\n"},
    // Pariah: damage to the Aura's controller is dealt to the creature it enchants instead.
    {"pariah", "Name:Test Pariah\nManaCost:2 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgEnchanted | "
               "DamageTarget$ Enchanted | Description$ All damage that would be dealt to you is dealt to enchanted "
               "creature instead.\n"
               "SVar:DmgEnchanted:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Enchanted | VarType$ Card\n"},
    {"hydra", "Name:Test Hydra\nManaCost:3 G G\nTypes:Creature Hydra\nPT:7/7\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
              "PreventionEffect$ True | Description$ Prevent that damage and put -1/-1 counters instead.\n"
              "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ M1M1 | CounterNum$ X\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
    {"vigor", "Name:Test Vigor\nManaCost:3 G G G\nTypes:Creature Elemental\nPT:6/6\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Creature.YouCtrl+Other | "
              "ReplaceWith$ Counters | PreventionEffect$ True | ExecuteMode$ PerTarget | "
              "Description$ Prevent that damage and put +1/+1 counters instead.\n"
              "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",
                             "Test Bear",
                             "Test Lifelink Trampler",
                             "Test Lifelink Brute",
                             "Test Vector",
                             "Test Assassin",
                             "Test Witherer",
                             "Test Banner",
                             "Test Life Watcher",
                             "Test Guard",
                             "Test Redirect Guard",
                             "Test Guard Walker",
                             "Test Aegis",
                             "Test Torment",
                             "Test Lifeshield",
                             "Test Lifeshield",
                             "Test Bolt",
                             "Test Bolt No Prevent",
                             "Test Ox",
                             "Test Pariah",
                             "Test Hydra",
                             "Test Vigor"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 15; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class Issue4370Test : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        for (int i = 0; i < 2; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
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
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int counters(Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(type));
    }

    static Response::ResponseCode resolve(Server_Player *caster, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer r(0);
        return caster->cmdResolveCard(cmd, r, ges);
    }

    void castEffect(Server_Player *caster, const QString &name)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                out.append(card);
            }
        }
        return out;
    }

    void resolveOffers()
    {
        for (int i = 0; i < 2; ++i) {
            QList<Server_Card *> pending = offers(players[i]);
            for (Server_Card *offer : pending) {
                ASSERT_TRUE(offer->getZone() && offer->getZone()->getPlayer());
                auto *owner = qobject_cast<Server_Player *>(offer->getZone()->getPlayer());
                GameEventStorage ges;
                ASSERT_EQ(resolve(owner, offer, ges), Response::RespOk);
            }
        }
    }

    void attackWith(Server_Card *attacker, const QList<Server_Card *> &blockers = {})
    {
        game->setActivePhase(5);
        {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(attacker->getId());
            cmd.set_defender_player_id(players[1]->getPlayerId());
            cmd.set_defender_card_id(-1);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::ATTACKERS);
            ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        game->setActivePhase(6);
        GameEventStorage ges;
        for (Server_Card *blocker : blockers) {
            Command_DeclareBlocker cmd;
            cmd.set_card_id(blocker->getId());
            cmd.set_attacker_player_id(players[0]->getPlayerId());
            cmd.set_attacker_card_id(attacker->getId());
            ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
        }
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }

    static void setCounters(Server_Player *owner, Server_Card *card, const char *kind, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type(kind);
        cmd->set_counter_value(value);
        ResponseContainer r(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->processGameCommand(command, r, ges), Response::RespOk);
    }

    Response::ResponseCode dealCombat(GameEventStorage &ges, bool preview = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DealCombatDamage::ext);
        cmd->set_preview(preview);
        ResponseContainer r(0);
        Response::ResponseCode code = players[0]->processGameCommand(command, r, ges);
        if (code == Response::RespContextError && game->getPendingResolve()) {
            GameCommand answer;
            auto *reply = answer.MutableExtension(Command_PromptResponse::ext);
            reply->set_prompt_id(game->getPendingResolve()->promptId);
            reply->add_option(0);
            ResponseContainer ar(0);
            code = players[0]->processGameCommand(answer, ar, ges);
        }
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode
    castBolt(Server_Player *caster, Server_Player *victim, const QString &name, GameEventStorage *out = nullptr)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(caster->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(victim->getPlayerId());
            GameEventStorage ges;
            ResponseContainer r(0);
            EXPECT_EQ(caster->cmdCreateArrow(arrow, r, ges), Response::RespOk);
        }
        GameEventStorage local;
        return resolve(caster, spell, out ? *out : local);
    }

    Server_Card *createToken(Server_Player *player, const char *name, const char *pt)
    {
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateToken::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_name(name);
        cmd->set_pt(pt);
        cmd->set_color("w");
        cmd->set_destroy_on_zone_change(true);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer r(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, r, ges), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        return nullptr;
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
};

TEST_F(Issue4370Test, LifelinkTramplerGainsLifeOnceAndPridemateTriggersOnce)
{
    startGame();
    put(players[0], "Test Life Watcher");
    Server_Card *attacker = put(players[0], "Test Lifelink Trampler");
    Server_Card *blocker = put(players[1], "Test Bear");
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(blocker, nullptr);
    attackWith(attacker, {blocker});
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 44) << "4 damage dealt in one event gains 4 life once";
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(blocker->getId()), nullptr);
    const int triggerCount = int(offers(players[0]).size());
    EXPECT_EQ(triggerCount, 1) << "one lifelink gain offers one LifeGained trigger";
    resolveOffers();
    Server_Card *watcher = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Life Watcher") {
            watcher = card;
        }
    }
    ASSERT_NE(watcher, nullptr);
    EXPECT_EQ(counters(watcher, "P1P1"), 1) << "Ajani's Pridemate gets one counter, not one per damaged blocker";
}

TEST_F(Issue4370Test, LifelinkCreatureBlockedByTwoCreaturesGainsLifeOnce)
{
    startGame();
    put(players[0], "Test Life Watcher");
    Server_Card *attacker = put(players[0], "Test Lifelink Brute");
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    attackWith(attacker, {first, second});
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 44) << "the 4 damage split across two blockers is one 4-life gain";
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(offers(players[0]).size(), 1) << "one life gain event, not one per blocked creature";
    resolveOffers();
    Server_Card *watcher = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Life Watcher") {
            watcher = card;
        }
    }
    ASSERT_NE(watcher, nullptr);
    EXPECT_EQ(counters(watcher, "P1P1"), 1);
}

TEST_F(Issue4370Test, RedirectedCombatDamageUsesTheRealSourcesKeywordsAndInfect)
{
    startGame();
    put(players[0], "Test Banner"); // grants Lifelink to the source
    Server_Card *guard = put(players[1], "Test Guard");
    Server_Card *attacker = put(players[0], "Test Vector"); // Infect
    ASSERT_NE(guard, nullptr);
    ASSERT_NE(attacker, nullptr);
    attackWith(attacker);
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40) << "the damage went to the guard, not the player";
    EXPECT_EQ(life(players[0]), 41) << "the real source's granted Lifelink applies to the redirected damage";
    EXPECT_EQ(guard->getDamage(), 0) << "Infect damage is not marked damage";
    EXPECT_EQ(counters(guard, "M1M1"), 1) << "Infect damage is dealt as a -1/-1 counter";
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(guard->getId()), guard);
}

TEST_F(Issue4370Test, RedirectedCombatDamageFromADeathtouchSourceIsLethal)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    Server_Card *attacker = put(players[0], "Test Assassin");
    ASSERT_NE(guard, nullptr);
    ASSERT_NE(attacker, nullptr);
    attackWith(attacker);
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(guard->getId()), nullptr)
        << "the real source's Deathtouch makes the redirected damage lethal";
}

TEST_F(Issue4370Test, RedirectedCombatDamageFromAWitherSourceMakesMinusOneCountersAndGainsLife)
{
    startGame();
    put(players[0], "Test Banner");
    Server_Card *guard = put(players[1], "Test Guard");
    Server_Card *attacker = put(players[0], "Test Witherer");
    ASSERT_NE(guard, nullptr);
    ASSERT_NE(attacker, nullptr);
    attackWith(attacker);
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(guard->getId()), guard);
    EXPECT_EQ(counters(guard, "M1M1"), 2) << "Wither damage is dealt as -1/-1 counters";
    EXPECT_EQ(guard->getDamage(), 0) << "no marked damage for Wither";
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 42) << "the granted Lifelink gains the 2 damage dealt";
}

TEST_F(Issue4370Test, ContestedPreventionOnARedirectRefusesAndChangesNothing)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard");
    castEffect(players[1], "Test Lifeshield");
    castEffect(players[1], "Test Lifeshield");
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    Server_Card *attacker = put(players[0], "Test Bear");
    ASSERT_NE(guard, nullptr);
    ASSERT_NE(attacker, nullptr);
    attackWith(attacker);
    GameEventStorage ges;
    EXPECT_NE(dealCombat(ges), Response::RespOk) << "the contested prevention choice must refuse";
    EXPECT_EQ(guard->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->getEffectStatics().size(), 2) << "a refusal changes nothing";
}

TEST_F(Issue4370Test, NoPreventionCombatDamageRedirectedIsNotPrevented)
{
    startGame();
    put(players[1], "Test Torment"); // damage can't be prevented
    put(players[1], "Test Aegis");   // would prevent damage to creatures its controller controls
    Server_Card *guard = put(players[1], "Test Guard");
    Server_Card *attacker = put(players[0], "Test Bear");
    ASSERT_NE(guard, nullptr);
    ASSERT_NE(attacker, nullptr);
    attackWith(attacker);
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk);
    EXPECT_EQ(guard->getDamage(), 2) << "NoPrevention damage ignores the Aegis";
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(Issue4370Test, RedirectedCombatDamageToAPlaneswalkerRemovesLoyalty)
{
    startGame();
    Server_Card *walker = put(players[1], "Test Guard Walker");
    Server_Card *attacker = put(players[0], "Test Bear");
    ASSERT_NE(walker, nullptr);
    ASSERT_NE(attacker, nullptr);
    setCounters(players[1], walker, "loyalty", 4);
    ASSERT_EQ(counters(walker, "loyalty"), 4);
    attackWith(attacker);
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40) << "the damage was redirected to the planeswalker";
    EXPECT_EQ(walker->getDamage(), 0) << "planeswalker damage is lost loyalty, not marked damage";
    EXPECT_EQ(counters(walker, "loyalty"), 2) << "the planeswalker lost 2 loyalty counters";
}

TEST_F(Issue4370Test, NoPreventionRedirectedSpellDamageIsNotPreventedByTheRedirectDestination)
{
    startGame();
    put(players[1], "Test Aegis");
    Server_Card *guard = put(players[1], "Test Redirect Guard");
    ASSERT_NE(guard, nullptr);
    ASSERT_EQ(castBolt(players[0], players[1], "Test Bolt No Prevent"), Response::RespOk);
    EXPECT_EQ(guard->getDamage(), 3) << "NoPrevention redirect body damage is not prevented";
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(Issue4370Test, ContestedPreventionOnANonCombatRedirectRefuses)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Redirect Guard");
    castEffect(players[1], "Test Lifeshield");
    castEffect(players[1], "Test Lifeshield");
    ASSERT_NE(guard, nullptr);
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    EXPECT_NE(castBolt(players[0], players[1], "Test Bolt"), Response::RespOk)
        << "a contested prevention on the redirect destination refuses";
    EXPECT_EQ(guard->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->getEffectStatics().size(), 2);
}

TEST_F(Issue4370Test, LifelinkTramplerCombatDamageUndoesAsOneUnit)
{
    startGame();
    put(players[0], "Test Life Watcher");
    Server_Card *attacker = put(players[0], "Test Lifelink Trampler");
    Server_Card *blocker = put(players[1], "Test Bear");
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(blocker, nullptr);
    attackWith(attacker, {blocker});
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk);
    ASSERT_EQ(life(players[0]), 44);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(blocker->getId()), nullptr);
    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(blocker->getId()), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(blocker->getId())->getDamage(), 0);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "undo withdraws the one lifelink trigger";
}

TEST_F(Issue4370Test, RedirectedSpellDamageToACreatureStillRespectsItsPrevention)
{
    startGame();
    put(players[1], "Test Aegis");
    Server_Card *guard = put(players[1], "Test Redirect Guard");
    ASSERT_NE(guard, nullptr);
    ASSERT_EQ(castBolt(players[0], players[1], "Test Bolt"), Response::RespOk);
    EXPECT_EQ(guard->getDamage(), 0) << "the redirected damage meets the guard's prevention";
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(Issue4370Test, HandMadeTokenCombatDamageIsRedirectedByPariah)
{
    startGame();
    Server_Card *ox = put(players[1], "Test Ox");
    Server_Card *pariah = put(players[1], "Test Pariah");
    ASSERT_NE(ox, nullptr);
    ASSERT_NE(pariah, nullptr);
    pariah->setParentCard(ox);
    Server_Card *token = createToken(players[0], "Custom Token", "3/3");
    ASSERT_NE(token, nullptr);
    attackWith(token);
    GameEventStorage ges;
    ASSERT_EQ(dealCombat(ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40) << "the combat damage went to the enchanted creature";
    EXPECT_EQ(ox->getDamage(), 3) << "a token without a script has no keywords and its damage is redirected";
}

TEST_F(Issue4370Test, RedirectedSpellDamageWithTwoCountersInsteadLinesRefusesOutLoud)
{
    startGame();
    Server_Card *hydra = put(players[1], "Test Hydra");
    Server_Card *vigor = put(players[1], "Test Vigor");
    Server_Card *pariah = put(players[1], "Test Pariah");
    ASSERT_NE(hydra, nullptr);
    ASSERT_NE(vigor, nullptr);
    ASSERT_NE(pariah, nullptr);
    pariah->setParentCard(hydra);
    GameEventStorage ges;
    EXPECT_NE(castBolt(players[0], players[1], "Test Bolt", &ges), Response::RespOk)
        << "the destination's two counter lines need the player's order, so the resolve refuses";
    const QString why = refusalOf(ges);
    EXPECT_TRUE(why.contains("Test Hydra") && why.contains("Test Vigor") && why.contains("by hand"))
        << why.toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "M1M1"), 0);
    EXPECT_EQ(counters(hydra, "P1P1"), 0);
}

} // namespace
