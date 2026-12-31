/** @file t8_597_damage_replacements_with_triggers_and_new_vict_test.cpp
 *  @brief t8-597: a DamageDone body that destroys the victim (Effect-held), starts a reflexive trigger on a
 *         creature-or-player target, or removes counters and sacrifices when it cannot. Made-up cards.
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

const char *kVindicator =
    "Name:Test Vindicator\nManaCost:W W W W\nTypes:Creature Phyrexian Horror\nPT:5/5\n"
    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ DBImmediateTrigger | "
    "PreventionEffect$ True | Description$ x\n"
    "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | Execute$ TrigDamage | RememberSVarAmount$ X | "
    "TriggerDescription$ x\n"
    "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Creature.Other,Player,Planeswalker.Other,Battle.Other | "
    "TgtPrompt$ Select any other target | NumDmg$ Y\n"
    "SVar:X:ReplaceCount$DamageAmount\nSVar:Y:Count$TriggerRememberAmount\n";

const char *kBeholder =
    "Name:Test Beholder\nManaCost:4 B B\nTypes:Creature Beholder\nPT:6/6\nK:etbCounter:EYESTALK:10\n"
    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | Description$ x\n"
    "SVar:Counters:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ EYESTALK | CounterNum$ X | "
    "RememberRemoved$ True | SubAbility$ DBSac\n"
    "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionCheckSVar$ Y | ConditionSVarCompare$ LTX | "
    "SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:ReplaceCount$DamageAmount\nSVar:Y:Count$RememberedSize\n";

const char *kCultist =
    "Name:Test Cultist\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
    "A:AB$ Effect | Cost$ B Sac<1/CARDNAME> | ValidTgts$ Creature | ReplacementEffects$ SelfDamage | "
    "RememberObjects$ Targeted | ExileOnMoved$ Battlefield | SpellDescription$ x\n"
    "SVar:SelfDamage:Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ CultistDestroy | "
    "Description$ x\n"
    "SVar:CultistDestroy:DB$ Destroy | Defined$ ReplacedTarget | SubAbility$ ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n";
rules::ReplacementSpec parseLine(const QString &text, int index = 0)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    const rules::CardFace &face = script.faces[0];
    return rules::ReplacementSpec::parse(face, face.replacements[index]);
}

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"umbra", "Name:Test Umbra\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\nK:Umbra armor\n"},
    {"fog",
     "Name:Test Fog\nManaCost:2 R\nTypes:Enchantment\nS:Mode$ CantRegenerate | ValidCard$ Creature | Description$ x\n"},
    {"vind", kVindicator},
    {"beholder", kBeholder},
    // The Kill-Suit shape: an upkeep trigger makes the Effect (remembering the holder) instead of an activated
    // ability with a target; the line, the Destroy body and the retire tail are the card's.
    {"cultist",
     "Name:Test Cultist\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigEffect | "
     "TriggerDescription$ x\n"
     "SVar:TrigEffect:DB$ Effect | ReplacementEffects$ SelfDamage | RememberObjects$ Self | "
     "ExileOnMoved$ Battlefield | Duration$ EndOfTurn\n"
     "SVar:SelfDamage:Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ CultistDestroy | "
     "Description$ x\n"
     "SVar:CultistDestroy:DB$ Destroy | Defined$ ReplacedTarget | SubAbility$ ExileEffect\n"
     "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Shield", "main");
        deck.addCard("Test Umbra", "main");
        deck.addCard("Test Fog", "main");
        deck.addCard("Test Vindicator", "main");
        deck.addCard("Test Beholder", "main");
        deck.addCard("Test Cultist", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8597Test : public ::testing::Test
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

    /// Attacks @p defender with @p attacker and deals the combat damage.
    void attack(int attackerIndex, Server_Card *attacker, int defenderIndex)
    {
        game->setActivePlayer(players[attackerIndex]->getPlayerId());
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

// Kill-Suit Cultist: damage to the remembered creature destroys it instead; the tail retires the Effect.
TEST_F(T8597Test, CultistEffectDestroysTheCreatureInsteadOfTheDamageAndUndoBringsItBack)
{
    startGame();
    Server_Card *cultist = put(players[0], "Test Cultist");
    ASSERT_NE(cultist, nullptr);
    upkeep(players[0]);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], cultist, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().contains(cultist), false);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(game->getEffectStatics().size(), 0) << "the tail retires the Effect";
    ASSERT_EQ(undoResolve(players[1], ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

// A regeneration shield would replace the destruction, so the body refuses and the creature is left for hand play.
TEST_F(T8597Test, CultistDestroyIsRefusedWhileTheCreatureHasARegenerationShield)
{
    startGame();
    Server_Card *cultist = put(players[0], "Test Cultist");
    ASSERT_NE(cultist, nullptr);
    upkeep(players[0]);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, cultist), Response::RespOk);
    GameEventStorage shieldEvents;
    ASSERT_EQ(resolve(players[0], shield, shieldEvents), Response::RespOk);
    ASSERT_EQ(game->regenShieldsOf(players[0]->getPlayerId(), cultist->getId()), 1);
    GameEventStorage ges;
    bolt(players[1], cultist, ges);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(cultist)) << "not destroyed by the move";
    EXPECT_FALSE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(cultist));
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("regenerate"))) << noticeText(ges).toStdString();
}

// Underdark Beholder: damage removes that many counters; enough counters means it survives undamaged.
// Umbra armor would replace the destruction (CR 702.89a), and the move the body makes would not run it: refused.
TEST_F(T8597Test, CultistDestroyIsRefusedWhileTheCreatureHasUmbraArmor)
{
    startGame();
    Server_Card *cultist = put(players[0], "Test Cultist");
    ASSERT_NE(cultist, nullptr);
    Server_Card *umbra = put(players[0], "Test Umbra");
    ASSERT_NE(umbra, nullptr);
    umbra->setParentCard(cultist);
    upkeep(players[0]);
    GameEventStorage ges;
    bolt(players[1], cultist, ges);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(cultist)) << "not destroyed by the move";
    EXPECT_FALSE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(cultist));
    EXPECT_TRUE(noticeText(ges).contains(QStringLiteral("saved from destruction"))) << noticeText(ges).toStdString();
}

// CR 701.19c: a CantRegenerate static stops the shield, so the destruction is not replaced and the body proceeds.
TEST_F(T8597Test, CultistDestroyProceedsThroughAShieldWhenCreaturesCantBeRegenerated)
{
    startGame();
    Server_Card *cultist = put(players[0], "Test Cultist");
    ASSERT_NE(cultist, nullptr);
    put(players[0], "Test Fog");
    upkeep(players[0]);
    Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], shield, cultist), Response::RespOk);
    GameEventStorage shieldEvents;
    ASSERT_EQ(resolve(players[0], shield, shieldEvents), Response::RespOk);
    ASSERT_EQ(game->regenShieldsOf(players[0]->getPlayerId(), cultist->getId()), 1);
    GameEventStorage ges;
    bolt(players[1], cultist, ges);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(cultist)) << noticeText(ges).toStdString();
}

TEST_F(T8597Test, BeholderRemovesCountersInsteadOfTheDamage)
{
    startGame();
    Server_Card *beholder = put(players[0], "Test Beholder");
    ASSERT_NE(beholder, nullptr);
    ASSERT_TRUE(beholder->setCounterByType(QStringLiteral("eyestalk"), 10));
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], beholder, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(counters(beholder, "eyestalk"), 7);
    EXPECT_EQ(beholder->getDamage(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[1], ges), Response::RespOk);
    EXPECT_EQ(counters(beholder, "eyestalk"), 10);
}

// Too few counters: what is there comes off and the card is sacrificed.
TEST_F(T8597Test, BeholderWithTooFewCountersIsSacrificedAndUndoBringsItBack)
{
    startGame();
    Server_Card *beholder = put(players[0], "Test Beholder");
    ASSERT_NE(beholder, nullptr);
    ASSERT_TRUE(beholder->setCounterByType(QStringLiteral("eyestalk"), 2));
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], beholder, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(undoResolve(players[1], ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(counters(beholder, "eyestalk"), 2);
}

// Exactly as many counters as damage: nothing is sacrificed.
TEST_F(T8597Test, BeholderWithExactlyEnoughCountersSurvives)
{
    startGame();
    Server_Card *beholder = put(players[0], "Test Beholder");
    ASSERT_NE(beholder, nullptr);
    ASSERT_TRUE(beholder->setCounterByType(QStringLiteral("eyestalk"), 3));
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], beholder, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(counters(beholder, "eyestalk"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

// Phyrexian Vindicator: the damage is prevented and a reflexive trigger carrying its amount is offered.
TEST_F(T8597Test, VindicatorPreventsTheDamageAndOffersTheReflex)
{
    startGame();
    Server_Card *vind = put(players[0], "Test Vindicator");
    ASSERT_NE(vind, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], vind, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(vind->getDamage(), 0);
    Server_Card *offer = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(offer->getOfferedTriggerSvar(), QStringLiteral("TrigDamage"));
    EXPECT_EQ(offer->getOfferedEventRememberedAmount(), 3);
}

} // namespace

// Parse-level checks on the real card shapes.
TEST(T8597, VindicatorReflexOnAnyOtherTargetIsRead)
{
    const auto spec = parseLine(QString::fromLatin1(kVindicator));
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine) << spec.label.toStdString();
}

TEST(T8597, BeholderRemovesCountersThenSacrifices)
{
    const auto spec = parseLine(QString::fromLatin1(kBeholder));
    EXPECT_NE(spec.kind, rules::ReplacementSpec::Unsupported) << spec.label.toStdString();
}

TEST(T8597, CultistDestroysTheRememberedCreature)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kCultist));
    const rules::CardFace &face = script.faces[0];
    // The server reads an Effect's line through effectReplacementLine, which strips `.IsRemembered` into a flag.
    const auto line = rules::effectReplacementLine(face.svars.value("SelfDamage"), face.svars).line;
    const auto spec = rules::ReplacementSpec::parse(face, line);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine) << spec.label.toStdString();
}
