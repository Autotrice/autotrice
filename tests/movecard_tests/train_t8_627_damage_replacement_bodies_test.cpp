/** @file train_t8_613_damage_replacement_effects_test.cpp
 *  @brief t8-627: damage replacement bodies held by an Effect that redirect to the Effect's controller or card: the
 *         real card scripts are supported, and the redirect is dealt, used up and undone on the server.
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
const char *kDuty =
    "Name:Test Duty\nManaCost:1\nTypes:Instant\n"
    "A:SP$ Effect | ValidTgts$ Creature | TgtPrompt$ x | ReplacementEffects$ DamageEvent | RememberObjects$ Targeted | "
    "ExileOnMoved$ Battlefield | SpellDescription$ x\n"
    "SVar:DamageEvent:Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ Dmg | DamageTarget$ You | "
    "Description$ x\n"
    "SVar:Dmg:DB$ ReplaceSplitDamage | DamageTarget$ You\n";

const char *kValor =
    "Name:Test Valor\nManaCost:1\nTypes:Instant\n"
    "A:SP$ Effect | ValidTgts$ Creature | TgtPrompt$ x | ReplacementEffects$ DamageEvent | RememberObjects$ Targeted | "
    "ForgetOnMoved$ Battlefield | SpellDescription$ x\n"
    "SVar:DamageEvent:Event$ DamageDone | ValidTarget$ Card.IsRemembered | ReplaceWith$ Dmg | DamageTarget$ You | "
    "Description$ x\n"
    "SVar:Dmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player\n";

// Its Effect sends the damage to the Effect's own card, which is a spell in the graveyard by then: not a permanent.
const char *kWarden =
    "Name:Test Warden\nManaCost:1\nTypes:Instant\n"
    "A:SP$ Effect | ValidTgts$ Creature | TgtPrompt$ x | ReplacementEffects$ DamageEvent | RememberObjects$ Targeted | "
    "ForgetOnMoved$ Battlefield | SpellDescription$ x\n"
    "SVar:DamageEvent:Event$ DamageDone | ValidTarget$ Card.IsRemembered | ReplaceWith$ Dmg | DamageTarget$ "
    "EffectSource | Description$ x\n"
    "SVar:Dmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card\n";

const char *kScripts[][2] = {
    {"warden", kWarden},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"duty", kDuty},
    {"valor", kValor},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Duty", "main");
        deck.addCard("Test Valor", "main");
        deck.addCard("Test Warden", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8627Test : public ::testing::Test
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
const char *const kDaughterOfAutumn =
    "Name:Daughter of Autumn\n"
    "ManaCost:2 G G\n"
    "Types:Legendary Creature Avatar\n"
    "PT:2/4\n"
    "A:AB$ Effect | Cost$ W | ValidTgts$ Creature.White | TgtPrompt$ Select target white creature to redirect damage "
    "from | ReplacementEffects$ DamageEvent | Duration$ UntilHostLeavesPlayOrEOT | RememberObjects$ Targeted | "
    "ExileOnMoved$ Battlefield | SpellDescription$ The next 1 damage that would be dealt to target white creature this "
    "turn is dealt to CARDNAME instead.\n"
    "SVar:DamageEvent:Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ DamageEventDmg | "
    "DamageTarget$ EffectSource | Description$ The next 1 damage that would be dealt to target white creature this "
    "turn is dealt to EFFECTSOURCE instead.\n"
    "SVar:DamageEventDmg:DB$ ReplaceSplitDamage | DamageTarget$ EffectSource\n";

const char *const kEladamri =
    "Name:Eladamri\n"
    "ManaCost:no cost\n"
    "Types:Vanguard\n"
    "HandLifeModifier:-1/+15\n"
    "A:AB$ Effect | ActivationZone$ Command | Cost$ 0 | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select target "
    "creature to redirect damage from | ReplacementEffects$ RedirectDamage | RememberObjects$ Targeted | ExileOnMoved$ "
    "Battlefield | Duration$ Permanent | SpellDescription$ The next 1 damage that would be dealt to target creature "
    "you control is dealt to you instead.\n"
    "SVar:RedirectDamage:Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ RedirectDmg | "
    "DamageTarget$ You | Description$ The next 1 damage that would be dealt to target creature you control is dealt to "
    "you instead.\n"
    "SVar:RedirectDmg:DB$ ReplaceSplitDamage | DamageTarget$ You\n";

const char *const kKjeldoranRoyalGuard =
    "Name:Kjeldoran Royal Guard\n"
    "ManaCost:3 W W\n"
    "Types:Creature Human Soldier\n"
    "PT:2/5\n"
    "A:AB$ Effect | Cost$ T | ReplacementEffects$ DamageEvent | AILogic$ Fog | SpellDescription$ All combat damage "
    "that would be dealt to you by unblocked creatures this turn is dealt to CARDNAME instead.\n"
    "SVar:DamageEvent:Event$ DamageDone | ValidSource$ Creature.unblocked | ValidTarget$ You | ReplaceWith$ DmgSelf | "
    "IsCombat$ True | DamageTarget$ EffectSource | Description$ All combat damage that would be dealt to you by "
    "unblocked creatures this turn is dealt to EFFECTSOURCE instead.\n"
    "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card\n";

const char *const kShimianNightStalker =
    "Name:Shimian Night Stalker\n"
    "ManaCost:3 B B\n"
    "Types:Creature Nightstalker\n"
    "PT:4/4\n"
    "A:AB$ Effect | Cost$ B T | ReplacementEffects$ DamageEvent | ImprintCards$ Targeted | ValidTgts$ "
    "Creature.attacking | TgtPrompt$ Select target attacking creature | AILogic$ Fog | SpellDescription$ All damage "
    "that would be dealt to you this turn by target attacking creature is dealt to CARDNAME instead.\n"
    "SVar:DamageEvent:Event$ DamageDone | ValidSource$ Creature.IsImprinted | ValidTarget$ You | ReplaceWith$ "
    "MirrorStrikeDmg | DamageTarget$ EffectSource | Description$ All damage that would be dealt to you this turn by "
    "the attacking creature is dealt to EFFECTSOURCE instead.\n"
    "SVar:MirrorStrikeDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card\n";

const char *const kSivvisValor =
    "Name:Sivvi's Valor\n"
    "ManaCost:2 W\n"
    "Types:Instant\n"
    "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ tapXType<1/Creature/creature> | "
    "IsPresent$ Plains.YouCtrl | Description$ If you control a Plains, you may tap an untapped creature you control "
    "rather than pay this spell's mana cost.\n"
    "A:SP$ Effect | ValidTgts$ Creature | TgtPrompt$ Select target creature to redirect damage from | "
    "ReplacementEffects$ SelflessDamage | ForgetOnMoved$ Battlefield | RememberObjects$ Targeted | StackDescription$ "
    "All damage that would be dealt to {c:Targeted} this turn is dealt to {p:You} instead. | SpellDescription$ All "
    "damage that would be dealt to target creature this turn is dealt to you instead.\n"
    "SVar:SelflessDamage:Event$ DamageDone | ValidTarget$ Card.IsRemembered | ReplaceWith$ SelflessDmg | DamageTarget$ "
    "You | Description$ All damage that would be dealt to target creature this turn is dealt to you instead.\n"
    "SVar:SelflessDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player\n";

const char *const kVassalsDuty =
    "Name:Vassal's Duty\n"
    "ManaCost:3 W\n"
    "Types:Enchantment\n"
    "A:AB$ Effect | Cost$ 1 | ValidTgts$ Creature.Legendary+YouCtrl | TgtPrompt$ Select target legendary creature to "
    "redirect damage from | ReplacementEffects$ DamageEvent | RememberObjects$ Targeted | ExileOnMoved$ Battlefield | "
    "SpellDescription$ The next 1 damage that would be dealt to target legendary creature you control this turn is "
    "dealt to you instead.\n"
    "SVar:DamageEvent:Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ DamageEventDmg | "
    "DamageTarget$ You | Description$ The next 1 damage that would be dealt to target legendary creature you control "
    "this turn is dealt to you instead.\n"
    "SVar:DamageEventDmg:DB$ ReplaceSplitDamage | DamageTarget$ You\n";

/// Empty when the first ability is supported; otherwise the reasons the support check gives.
std::string unsupportedReasons(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    const rules::FaceSupport s = rules::checkSupport(script.faces[0]);
    if (!s.abilities.isEmpty() && s.abilities[0].supported && !s.vetoed) {
        return {};
    }
    QStringList reasons = s.vetoReasons;
    for (const auto &a : s.abilities) {
        reasons += a.reasons;
    }
    return "unsupported: " + reasons.join(QLatin1Char(',')).toStdString();
}
} // namespace

TEST(T8627, DaughterOfAutumnIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kDaughterOfAutumn), std::string());
}

TEST(T8627, EladamriIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kEladamri), std::string());
}

TEST(T8627, KjeldoranRoyalGuardIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kKjeldoranRoyalGuard), std::string());
}

TEST(T8627, ShimianNightStalkerIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kShimianNightStalker), std::string());
}

TEST(T8627, SivvisValorIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kSivvisValor), std::string());
}

TEST(T8627, VassalsDutyIsSupported)
{
    EXPECT_EQ(unsupportedReasons(kVassalsDuty), std::string());
}

TEST_F(T8627Test, TheNextOneDamageIsDealtToYouThenTheEffectIsUsedUp)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *duty = put(players[0], "Test Duty", ZoneNames::STACK);
    ASSERT_NE(duty, nullptr);
    ASSERT_EQ(arrow(players[0], duty, bear), Response::RespOk);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], duty, cast), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const int mine = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[2], bear, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), mine - 1);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    ASSERT_EQ(undoResolve(players[2], ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), mine);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

TEST_F(T8627Test, AllTheDamageIsDealtToYouAndTheEffectLasts)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *valor = put(players[0], "Test Valor", ZoneNames::STACK);
    ASSERT_NE(valor, nullptr);
    ASSERT_EQ(arrow(players[0], valor, bear), Response::RespOk);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], valor, cast), Response::RespOk);
    const int mine = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[2], bear, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), mine - 3);
    GameEventStorage again;
    ASSERT_EQ(bolt(players[2], bear, again), Response::RespOk);
    EXPECT_EQ(life(players[0]), mine - 6);
    ASSERT_EQ(undoResolve(players[2], again), Response::RespOk);
    EXPECT_EQ(life(players[0]), mine - 3);
}

TEST_F(T8627Test, DamageIsDealtNormallyWhenTheEffectsCardIsNoLongerOnTheBattlefield)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *warden = put(players[0], "Test Warden", ZoneNames::STACK);
    ASSERT_NE(warden, nullptr);
    ASSERT_EQ(arrow(players[0], warden, bear), Response::RespOk);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], warden, cast), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_NE(warden->getZone()->getName(), QString(ZoneNames::TABLE));
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[2], bear, ges), Response::RespOk);
    // The damage isn't lost: the bear takes it as if it was never redirected (3 is lethal, so it may be gone already).
    const bool onTable = bear->getZone() && bear->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
    EXPECT_TRUE(!onTable || bear->getDamage() == 3) << "damage " << bear->getDamage();
}
