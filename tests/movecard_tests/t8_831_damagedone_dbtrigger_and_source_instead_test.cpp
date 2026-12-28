/** @file t8_831_damagedone_dbtrigger_and_source_instead_test.cpp
 *  @brief t8-831: Effect-held DamageDone prevention bodies that hit the damaging creature or its controller.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kChannel =
    "Name:Channel Harm\nManaCost:5 W\nTypes:Instant\n"
    "A:SP$ Effect | ValidTgts$ Creature | ReplacementEffects$ ChannelHarmRep | RememberObjects$ Targeted | "
    "ExileOnMoved$ Battlefield | AILogic$ Fog\n"
    "SVar:ChannelHarmRep:Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You,Permanent.YouCtrl | "
    "ValidSource$ Card.YouDontCtrl,Emblem.YouDontCtrl | ReplaceWith$ DamageSourceInstead | PreventionEffect$ True\n"
    "SVar:DamageSourceInstead:DB$ DealDamage | NumDmg$ X | Defined$ Remembered | DamageSource$ EffectSource | "
    "OptionalDecider$ You\n"
    "SVar:X:ReplaceCount$DamageAmount\n";
const char *kComeuppance =
    "Name:Comeuppance\nManaCost:3 W\nTypes:Instant\n"
    "A:SP$ Effect | ReplacementEffects$ RPrevent\n"
    "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.YouDontCtrl,Emblem.YouDontCtrl | ValidTarget$ "
    "You,Planeswalker.YouCtrl | ReplaceWith$ DamageCreature | PreventionEffect$ True | ExecuteMode$ PerSource\n"
    "SVar:DamageCreature:DB$ DealDamage | Defined$ ReplacedSource | DamageSource$ EffectSource | NumDmg$ X | "
    "ConditionDefined$ ReplacedSource | ConditionPresent$ Card.Creature | ConditionCompare$ GE1 | SubAbility$ "
    "DamageNonCreature\n"
    "SVar:DamageNonCreature:DB$ DealDamage | Defined$ ReplacedSourceController | DamageSource$ EffectSource | NumDmg$ "
    "X | ConditionDefined$ ReplacedSource | ConditionPresent$ Card.nonCreature | ConditionCompare$ GE1\n"
    "SVar:X:ReplaceCount$DamageAmount\n";
const char *kJudgment =
    "Name:Judgment of Alexander\nManaCost:2 W\nTypes:Instant\n"
    "A:SP$ Effect | ReplacementEffects$ PreventDamage | AILogic$ Fog\n"
    "SVar:PreventDamage:Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You | ValidSource$ "
    "Card.OppCtrl,Emblem.OppCtrl | ReplaceWith$ DBTrigger | PreventionEffect$ True | ExecuteMode$ PerSource\n"
    "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ TrigDamageCreature | RememberObjects$ ReplacedSource | "
    "ConditionCheckSVar$ Y\n"
    "SVar:TrigDamageCreature:DB$ DealDamage | Defined$ DelayTriggerRemembered | DamageSource$ Valid "
    "Card.IsCommander+YouCtrl | NumDmg$ X\n"
    "SVar:X:Count$Valid Card.IsCommander+YouCtrl$CardPower\n"
    "SVar:Y:ReplacedSource$Valid Card.Creature\n";

/// Empty when the first ability is supported; otherwise the reasons the support check gives.
std::string unsupportedReasons(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    const rules::FaceSupport s = rules::checkSupport(script.faces[0]);
    if (!s.abilities.isEmpty() && s.abilities[0].supported && !s.vetoed) {
        return {};
    }
    QStringList reasons = s.vetoReasons;
    if (!s.abilities.isEmpty()) {
        reasons += s.abilities[0].reasons;
    }
    return "unsupported: " + reasons.join(QLatin1Char(',')).toStdString();
}
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/5\n"},
    {"brute", "Name:Test Brute\nManaCost:1 R\nTypes:Creature Ogre\nPT:3/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"pinger", "Name:Test Pinger\nManaCost:1 R\nTypes:Creature Ogre\nPT:3/2\n"
               "A:AB$ DealDamage | Cost$ 0 | ValidTgts$ Planeswalker | NumDmg$ 3\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:5\n"},
    {"comeuppance", kComeuppance},
    {"channel", kChannel},
    {"judgment", kJudgment},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Brute", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Pinger", "main");
        deck.addCard("Test Walker", "main");
        deck.addCard("Comeuppance", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8831Test : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool automate = true)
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
                          .commanderRules = false,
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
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

    /// Casts a Test Bolt from @p caster at @p target and resolves it.
    Response::ResponseCode bolt(Server_Player *caster, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, "Test Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    QString lastCombatNotice;

    /// Attacks @p defender with @p attacker and deals the combat damage.
    void attack(int attackerIndex, Server_Card *attacker, int defenderIndex)
    {
        if (game->getActivePlayer() != players[attackerIndex]->getPlayerId()) {
            game->setActivePlayer(players[attackerIndex]->getPlayerId());
        }
        game->setActivePhase(5); // declare attackers
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(defenderIndex);
        declare.set_defender_card_id(-1);
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[attackerIndex]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::ATTACKERS);
            ASSERT_EQ(players[attackerIndex]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        game->setActivePhase(6); // declare blockers
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            Command_ConfirmCombat confirm;
            confirm.set_step(Command_ConfirmCombat::BLOCKERS);
            ASSERT_EQ(players[defenderIndex]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        }
        ResponseContainer rc(0);
        GameEventStorage dealt;
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[attackerIndex]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk);
        lastCombatNotice = noticeText(dealt);
    }

    static int counters(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id < 0 ? 0 : card->getCounter(id);
    }

    /// Resolves the upkeep trigger of the holder (the Effect is made).
    void upkeep(Server_Player *player)
    {
        game->setActivePlayer(player->getPlayerId());
        game->setActivePhase(1);
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        ASSERT_FALSE(stack->getCards().isEmpty()) << "no upkeep trigger offered";
        GameEventStorage ges;
        ASSERT_EQ(resolve(player, stack->getCards().last(), ges), Response::RespOk);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

} // namespace

TEST(T8831, ComeuppanceIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kComeuppance), std::string());
}

TEST(T8831, ComeuppanceGateOnTheSourceStillRefusesWhatItCannotRead)
{
    std::string text = kComeuppance;
    const size_t at = text.find("Card.Creature");
    text.replace(at, std::string("Card.Creature").size(), "Card.Red");
    EXPECT_NE(unsupportedReasons(text.c_str()), std::string());
}

TEST(T8831, ComeuppanceCreatureLinkNeedsTheEffectAsDamageSource)
{
    std::string text = kComeuppance;
    const std::string link = "Defined$ ReplacedSource | DamageSource$ EffectSource";
    const size_t at = text.find(link);
    ASSERT_NE(at, std::string::npos);
    text.replace(at, link.size(), "Defined$ ReplacedSource");
    EXPECT_NE(unsupportedReasons(text.c_str()), std::string());
}

TEST(T8831, ChannelHarmAndJudgmentStayManualWithTheirReasons)
{
    EXPECT_NE(unsupportedReasons(kChannel), std::string());
    EXPECT_NE(unsupportedReasons(kJudgment), std::string());
}

TEST_F(T8831Test, ComeuppanceSendsANoncreatureSourcesDamageToItsController)
{
    startGame();
    Server_Card *spell = put(players[0], "Comeuppance", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    const int mine = life(players[0]);
    const int theirs = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], players[0], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[0]), mine) << "the damage is prevented";
    EXPECT_EQ(life(players[1]), theirs - 3) << "Comeuppance deals that much to the source's controller";
}

TEST_F(T8831Test, ComeuppanceDealsACreatureSourcesDamageToThatCreature)
{
    startGame();
    game->setActivePlayer(players[1]->getPlayerId()); // the shield lasts this turn: cast it on the attacker's turn
    Server_Card *spell = put(players[0], "Comeuppance", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int mine = life(players[0]);
    const int theirs = life(players[1]);
    attack(1, bear, 0);
    EXPECT_EQ(life(players[0]), mine) << "the combat damage is prevented";
    EXPECT_EQ(life(players[1]), theirs) << "a creature source's controller is not hit";
    EXPECT_EQ(bear->getDamage(), 2) << "the creature takes the damage it dealt";
}

TEST_F(T8831Test, ComeuppanceDestroysACreatureSourceThatTakesLethalDamage)
{
    startGame();
    game->setActivePlayer(players[1]->getPlayerId());
    Server_Card *spell = put(players[0], "Comeuppance", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    Server_Card *brute = put(players[1], "Test Brute");
    ASSERT_NE(brute, nullptr);
    const int brutId = brute->getId();
    attack(1, brute, 0);
    bool onTable = false;
    for (const Server_Card *each : zone(players[1], ZoneNames::TABLE)->getCards()) {
        onTable = onTable || each->getId() == brutId;
    }
    EXPECT_FALSE(onTable) << "the attacker took lethal damage from its own prevented damage";
}

TEST_F(T8831Test, ComeuppanceDestroysACreatureWhoseAbilityDamagedAPlaneswalker)
{
    startGame();
    game->setActivePlayer(players[1]->getPlayerId());
    Server_Card *spell = put(players[0], "Comeuppance", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    Server_Card *walker = put(players[0], "Test Walker");
    GameEventStorage entered;
    game->applyEnterReplacements(entered);
    Server_Card *pinger = put(players[1], "Test Pinger");
    ASSERT_NE(walker, nullptr);
    ASSERT_NE(pinger, nullptr);
    const int pingerId = pinger->getId();
    const int loyaltyId = walker->counterIdForType(QStringLiteral("loyalty"));
    ASSERT_GE(loyaltyId, 0);
    Command_ActivateAbility activate;
    activate.set_card_id(pinger->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(false);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    }
    Server_CardZone *stack = zone(players[1], ZoneNames::STACK);
    ASSERT_FALSE(stack->getCards().isEmpty());
    Server_Card *token = stack->getCards().last();
    ASSERT_EQ(arrow(players[1], token, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], token, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(walker->getCounter(loyaltyId), 5) << "the damage to the planeswalker is prevented";
    bool onTable = false;
    for (const Server_Card *each : zone(players[1], ZoneNames::TABLE)->getCards()) {
        onTable = onTable || each->getId() == pingerId;
    }
    EXPECT_FALSE(onTable) << "the creature took lethal damage from its own prevented damage";
}

TEST_F(T8831Test, AShieldCounterSavesTheCreatureComeuppanceDamages)
{
    startGame();
    game->setActivePlayer(players[1]->getPlayerId());
    Server_Card *spell = put(players[0], "Comeuppance", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], spell, cast), Response::RespOk);
    Server_Card *walker = put(players[0], "Test Walker");
    GameEventStorage entered;
    game->applyEnterReplacements(entered);
    Server_Card *pinger = put(players[1], "Test Pinger");
    ASSERT_NE(walker, nullptr);
    ASSERT_NE(pinger, nullptr);
    const int pingerId = pinger->getId();
    ASSERT_TRUE(pinger->setCounterByType(QStringLiteral("shield"), 1));
    const int loyaltyId = walker->counterIdForType(QStringLiteral("loyalty"));
    ASSERT_GE(loyaltyId, 0);
    Command_ActivateAbility activate;
    activate.set_card_id(pinger->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(false);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    }
    Server_CardZone *stack = zone(players[1], ZoneNames::STACK);
    ASSERT_FALSE(stack->getCards().isEmpty());
    Server_Card *token = stack->getCards().last();
    ASSERT_EQ(arrow(players[1], token, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], token, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(walker->getCounter(loyaltyId), 5) << "the damage to the planeswalker is prevented";
    bool onTable = false;
    for (const Server_Card *each : zone(players[1], ZoneNames::TABLE)->getCards()) {
        onTable = onTable || each->getId() == pingerId;
    }
    ASSERT_TRUE(onTable) << "the shield counter prevents the damage sent back (CR 122.1c)";
    EXPECT_EQ(pinger->getDamage(), 0);
    EXPECT_EQ(pinger->getCounter(pinger->counterIdForType(QStringLiteral("shield"))), 0);
}
