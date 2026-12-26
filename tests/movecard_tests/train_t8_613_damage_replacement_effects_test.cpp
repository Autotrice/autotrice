/** @file train_t8_613_damage_replacement_effects_test.cpp
 *  @brief t8-613: damage replacement bodies held by an Effect: exile cards from the library instead, redirect to a
 *         player, and the real card shapes that stay manual (a chosen source needs a shield that carries a body).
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

const char *kMask =
    "Name:Test Mask\nManaCost:1\nTypes:Instant\n"
    "A:SP$ Effect | ReplacementEffects$ RPrevent | SpellDescription$ x\n"
    "SVar:RPrevent:Event$ DamageDone | ValidTarget$ You | ReplaceWith$ ExileFromLibInstead | PreventionEffect$ True | "
    "Description$ x\n"
    "SVar:ExileFromLibInstead:DB$ Dig | Defined$ You | DestinationZone$ Exile | DigNum$ X | ChangeNum$ All | "
    "SubAbility$ ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:X:ReplaceCount$DamageAmount\n";

const char *kPalmish =
    "Name:Test Palm\nManaCost:1\nTypes:Instant\n"
    "A:SP$ Effect | ReplacementEffects$ RPrevent | SpellDescription$ x\n"
    "SVar:RPrevent:Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Back | PreventionEffect$ True | "
    "Description$ x\n"
    "SVar:Back:DB$ DealDamage | Defined$ ReplacedSourceController | DamageSource$ EffectSource | NumDmg$ X | "
    "SubAbility$ ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:X:ReplaceCount$DamageAmount\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"mask", kMask},
    {"palm", kPalmish},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Mask", "main");
        deck.addCard("Test Palm", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8613Test : public ::testing::Test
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

const char *kBoneMask =
    "Name:Bone Mask\n"
    "ManaCost:4\n"
    "Types:Artifact\n"
    "A:AB$ ChooseSource | Cost$ 2 T | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ DBEffect | "
    "SpellDescription$ The next time a source of your choice would deal damage to you this turn, prevent that damage. "
    "Exile cards from the top of your library equal to the damage prevented this way.\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPreventNextFromSource | SubAbility$ DBCleanup | ConditionDefined$ "
    "ChosenCard | ConditionPresent$ Card,Emblem\n"
    "SVar:RPreventNextFromSource:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
    "ValidTarget$ You | ReplaceWith$ ExileFromLibInstead | PreventionEffect$ True | Description$ The next time the "
    "chosen source deals damage to you, prevent that damage.\n"
    "SVar:ExileFromLibInstead:DB$ Dig | Defined$ You | DestinationZone$ Exile | DigNum$ X | ChangeNum$ All | "
    "SubAbility$ ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:X:ReplaceCount$DamageAmount\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n";

const char *kComeuppance =
    "Name:Comeuppance\n"
    "ManaCost:3 W\n"
    "Types:Instant\n"
    "A:SP$ Effect | ReplacementEffects$ RPrevent | SpellDescription$ Prevent all damage that would be dealt to you and "
    "planeswalkers you control this turn by sources you don't control. If damage from a creature source is prevented "
    "this way, CARDNAME deals that much damage to that creature. If damage from a noncreature source is prevented this "
    "way, CARDNAME deals that much damage to the source's controller.\n"
    "SVar:RPrevent:Event$ DamageDone | ValidSource$ Card.YouDontCtrl,Emblem.YouDontCtrl | ValidTarget$ "
    "You,Planeswalker.YouCtrl | ReplaceWith$ DamageCreature | PreventionEffect$ True | ExecuteMode$ PerSource | "
    "Description$ Prevent all damage that would be dealt to you and planeswalkers you control this turn by sources you "
    "don't control. If damage from a creature source is prevented this way, CARDNAME deals that much damage to that "
    "creature. If damage from a noncreature source is prevented this way, CARDNAME deals that much damage to the "
    "source's controller.\n"
    "SVar:DamageCreature:DB$ DealDamage | Defined$ ReplacedSource | DamageSource$ EffectSource | NumDmg$ X | "
    "ConditionDefined$ ReplacedSource | ConditionPresent$ Card.Creature | ConditionCompare$ GE1 | SubAbility$ "
    "DamageNonCreature\n"
    "SVar:DamageNonCreature:DB$ DealDamage | Defined$ ReplacedSourceController | DamageSource$ EffectSource | NumDmg$ "
    "X | ConditionDefined$ ReplacedSource | ConditionPresent$ Card.nonCreature | ConditionCompare$ GE1\n"
    "SVar:X:ReplaceCount$DamageAmount\n";

const char *kPalm =
    "Name:Deflecting Palm\n"
    "ManaCost:R W\n"
    "Types:Instant\n"
    "A:SP$ ChooseSource | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ DBEffect | SpellDescription$ "
    "The next time a source of your choice would deal damage to you this turn, prevent that damage. If damage is "
    "prevented this way, CARDNAME deals that much damage to that source's controller.\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPreventNextFromSource | ConditionDefined$ ChosenCard | "
    "ConditionPresent$ Card,Emblem\n"
    "SVar:RPreventNextFromSource:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
    "ValidTarget$ You | ReplaceWith$ DamageControllerInstead | PreventionEffect$ True | Description$ The next time the "
    "chosen source deals damage to you, prevent that damage.\n"
    "SVar:DamageControllerInstead:DB$ DealDamage | Defined$ ChosenCardController | DamageSource$ EffectSource | "
    "NumDmg$ X | SubAbility$ ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:X:ReplaceCount$DamageAmount\n";

const char *kJudgment =
    "Name:Judgment of Alexander\n"
    "ManaCost:2 W\n"
    "Types:Instant\n"
    "A:SP$ Effect | ReplacementEffects$ PreventDamage | AILogic$ Fog | SpellDescription$ Prevent all damage that would "
    "be dealt to you this turn by sources your opponents control. Whenever damage from a creature is prevented this "
    "way, each commander creature you control deals damage equal to its power to that creature.\n"
    "SVar:PreventDamage:Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You | ValidSource$ "
    "Card.OppCtrl,Emblem.OppCtrl | ReplaceWith$ DBTrigger | PreventionEffect$ True | ExecuteMode$ PerSource | "
    "Description$ Prevent all damage that would be dealt to you this turn by sources your opponents control. Whenever "
    "damage from a creature is prevented this way, each commander creature you control deals damage equal to its power "
    "to that creature.\n"
    "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ TrigDamageCreature | RememberObjects$ ReplacedSource | "
    "ConditionCheckSVar$ Y | TriggerDescription$ Whenever damage from a creature is prevented this way, each commander "
    "creature you control deals damage equal to its power to that creature.\n"
    "SVar:TrigDamageCreature:DB$ DealDamage | Defined$ DelayTriggerRemembered | DamageSource$ Valid "
    "Card.IsCommander+YouCtrl | NumDmg$ X\n"
    "SVar:X:Count$Valid Card.IsCommander+YouCtrl$CardPower\n"
    "SVar:Y:ReplacedSource$Valid Card.Creature\n";

const char *kSamite =
    "Name:Samite Ministration\n"
    "ManaCost:1 W\n"
    "Types:Instant\n"
    "A:SP$ ChooseSource | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ DBEffect | StackDescription$ "
    "SpellDescription | SpellDescription$ Prevent all damage that would be dealt to you this turn by a source of your "
    "choice. Whenever damage from a black or red source is prevented this way this turn, you gain that much life.\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RepDmg | ConditionDefined$ ChosenCard | ConditionPresent$ "
    "Card,Emblem | ConditionCompare$ GE1\n"
    "SVar:RepDmg:Event$ DamageDone | ValidTarget$ You | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
    "ReplaceWith$ DBTrigger | PreventionEffect$ True | Description$ Prevent all damage that would be dealt to you this "
    "turn by a source of your choice. Whenever damage from a black or red source is prevented this way this turn, you "
    "gain that much life.\n"
    "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ GainLifeYou | ConditionCheckSVar$ Y | TriggerDescription$ Whenever "
    "damage from a black or red source is prevented this way this turn, you gain that much life.\n"
    "SVar:GainLifeYou:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
    "SVar:X:Spawner>ReplaceCount$DamageAmount\n"
    "SVar:Y:ReplacedSource$Valid Card.BlackSource,Card.RedSource\n";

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
} // namespace

// Card-first order: each real card is still named in the coverage dump until its shield carries a body.
#define STILL_MANUAL(Name)                                                                                             \
    TEST(T8613, Name##StaysManualWithItsReason)                                                                        \
    {                                                                                                                  \
        EXPECT_NE(unsupportedReasons(k##Name), std::string());                                                         \
    }

STILL_MANUAL(BoneMask)
STILL_MANUAL(Samite)
STILL_MANUAL(Comeuppance)
STILL_MANUAL(Judgment)

// Deflecting Palm's shield is read since #3661 (choosesource_prevention_test deals the reflected damage).
TEST(T8613, PalmIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kPalm), std::string());
}

// The generic shapes the cards are made of, without the chosen source, are supported.
TEST(T8613, DigThenSelfExileTailIsASupportedBody)
{
    EXPECT_EQ(unsupportedReasons(kMask), std::string());
}

TEST(T8613, RedirectToTheSourcesControllerFromTheEffectCardIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kPalmish), std::string());
}

TEST(T8613, DigBodyMayNotBeFollowedByAnythingButTheSelfExileTail)
{
    std::string text = kMask;
    const size_t at = text.find("Origin$ Command");
    text.replace(at, std::string("Origin$ Command").size(), "Origin$ Graveyard");
    EXPECT_NE(unsupportedReasons(text.c_str()), std::string());
}

TEST_F(T8613Test, DigBodyExilesTheDamageFromTheLibraryAndUndoPutsItBack)
{
    startGame();
    Server_Card *mask = put(players[0], "Test Mask", ZoneNames::STACK);
    ASSERT_NE(mask, nullptr);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], mask, cast), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const int lifeBefore = life(players[0]);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int exileBefore = zone(players[0], ZoneNames::EXILE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], players[0], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[0]), lifeBefore) << "the damage is prevented";
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore - 3);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exileBefore + 3);
    EXPECT_EQ(game->getEffectStatics().size(), 0) << "the tail retires the Effect";
    ASSERT_EQ(undoResolve(players[1], ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), lifeBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exileBefore);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(T8613Test, RedirectBodyDealsTheDamageToTheSourcesControllerAndUndoRestoresIt)
{
    startGame();
    Server_Card *palm = put(players[0], "Test Palm", ZoneNames::STACK);
    ASSERT_NE(palm, nullptr);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], palm, cast), Response::RespOk);
    const int mine = life(players[0]);
    const int theirs = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[1], players[0], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(life(players[0]), mine);
    EXPECT_EQ(life(players[1]), theirs - 3);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    ASSERT_EQ(undoResolve(players[1], ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), theirs);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}
