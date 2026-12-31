/** @file t8_459_target_shapes_and_prevention_filters_test.cpp
 *  @brief Effect-held prevention lines filtered by a remembered set: a source that is not the remembered creature, a
 *         source the remembered player controls, and a chosen-source "next time" shield on the remembered target.
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QSet>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kPresenceLine = "Event$ DamageDone | Prevent$ True | IsCombat$ True | ActiveZones$ Command | "
                            "ValidSource$ Creature.!IsRemembered";
const char *kFissureLine = "Event$ DamageDone | Prevent$ True | IsCombat$ True | ActiveZones$ Command | "
                           "ValidSource$ Creature.ControlledBy Player.IsRemembered";

const char *kScripts[][2] = {
    {"presence", "Name:Test Presence\nManaCost:1 G\nTypes:Instant\n"
                 "A:SP$ Effect | ValidTgts$ Creature | ReplacementEffects$ RP | RememberObjects$ Targeted\n"
                 "SVar:RP:Event$ DamageDone | Prevent$ True | IsCombat$ True | ActiveZones$ Command | "
                 "ValidSource$ Creature.!IsRemembered\n"},
    {"fissure", "Name:Test Fissure\nManaCost:2 W\nTypes:Instant\n"
                "A:SP$ Effect | ValidTgts$ Opponent | RememberObjects$ Targeted | ReplacementEffects$ RP\n"
                "SVar:RP:Event$ DamageDone | Prevent$ True | IsCombat$ True | ActiveZones$ Command | "
                "ValidSource$ Creature.ControlledBy Player.IsRemembered\n"},
    {"cause", "Name:Test Cause\nManaCost:2 W\nTypes:Instant\n"
              "A:SP$ ChooseSource | Choices$ Card,Emblem | SubAbility$ DBEffect\n"
              "SVar:DBEffect:DB$ Effect | ValidTgts$ Any | ExileOnMoved$ Battlefield | ReplacementEffects$ RP | "
              "RememberObjects$ Targeted | SubAbility$ DBCleanup | ConditionDefined$ ChosenCard | "
              "ConditionPresent$ Card,Emblem | ConditionCompare$ GE1\n"
              "SVar:RP:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
              "ValidTarget$ Card.IsRemembered,Player.IsRemembered | ReplaceWith$ ExileEffect | "
              "PreventionEffect$ True\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n"
              "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:5/5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString(script[1]).section('\n', 0, 0).mid(5);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8459Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                QSet<int> before;
                for (const Server_Card *there : to->getCards()) {
                    before.insert(there->getId());
                }
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved->getId())) {
                        return moved;
                    }
                }
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Server_Card *creature(int player, const QString &name, const QString &pt)
    {
        Server_Card *card = put(players[player], name, ZoneNames::TABLE);
        card->setPT(pt);
        return card;
    }

    /// Player 0 casts and resolves @p name, at @p target when given.
    Response::ResponseCode
    cast(const QString &name, Server_ArrowTarget *target = nullptr, GameEventStorage *out = nullptr)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (target) {
            EXPECT_EQ(arrow(players[0], spell, target), Response::RespOk);
        }
        GameEventStorage local;
        return resolve(players[0], spell, out ? *out : local);
    }

    /// Player 0 attacks player 1 with @p attackers, the first one blocked by @p blocker when given; damage is dealt.
    Response::ResponseCode
    fight(const QList<Server_Card *> &attackers, Server_Card *blocker = nullptr, GameEventStorage *out = nullptr)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ConfirmCombat confirm;
        game->setActivePhase(5);
        for (Server_Card *attacker : attackers) {
            Command_DeclareAttacker attack;
            attack.set_card_id(attacker->getId());
            attack.set_defender_player_id(1);
            attack.set_defender_card_id(-1);
            EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attackers.first()->getId());
            EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        Command_DealCombatDamage deal;
        return players[0]->cmdDealCombatDamage(deal, rc, out ? *out : ges);
    }

    /// Player 0 casts @p name at @p target, then chooses @p chosen as the source.
    void castChoosing(const QString &name, Server_ArrowTarget *target, const Server_Card *chosen)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_NE(game->getPendingResolve(), nullptr);
        Command_PromptResponse answer;
        answer.set_prompt_id(game->getPendingResolve()->promptId);
        const auto &options = game->getPendingResolve()->spec.options;
        for (int i = 0; i < options.size(); ++i) {
            if (options[i].cardId == chosen->getId() &&
                options[i].playerId == chosen->getZone()->getPlayer()->getPlayerId()) {
                answer.add_option(unsigned(i));
            }
        }
        ResponseContainer rc(0);
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
        ASSERT_EQ(game->getPendingResolve(), nullptr) << refusalOf(done).toStdString();
    }

    /// Player 1 casts and resolves a Test Bolt at @p target.
    Server_Card *boltOnStack()
    {
        return put(players[1], "Test Bolt", ZoneNames::STACK);
    }

    void zap(Server_Card *bolt, Server_ArrowTarget *target)
    {
        ASSERT_EQ(arrow(players[1], bolt, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[1], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }
};

rules::EffectStaticSpec effectWith(const QString &line, const QString &params = QString())
{
    rules::CardFace face;
    face.svars.insert(QStringLiteral("RP"), line);
    return rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | ReplacementEffects$ RP") + params), face.svars);
}

} // namespace

TEST(T8459TargetShapes, ASourceThatIsNotTheRememberedCreatureIsASupportedFilter)
{
    const auto spec = effectWith(QString::fromLatin1(kPresenceLine), QStringLiteral(" | RememberObjects$ Self"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

TEST(T8459TargetShapes, ASourceTheRememberedPlayerControlsIsASupportedFilter)
{
    const auto spec = effectWith(QString::fromLatin1(kFissureLine),
                                 QStringLiteral(" | ValidTgts$ Opponent | RememberObjects$ Targeted"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

// A next-time shield whose victim is "Card,Player" with no remembered set has no single subject.
TEST(T8459TargetShapes, ACardOrPlayerVictimWithNoRememberedSetStaysManual)
{
    const auto spec =
        effectWith(QStringLiteral("Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                                  "ValidTarget$ Card,Player | Prevent$ True"));
    EXPECT_FALSE(spec.supported());
}

TEST_F(T8459Test, OnlyTheTargetedCreaturesCombatDamageLands)
{
    startGame();
    Server_Card *golem = creature(0, "Test Golem", "5/5");
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    ASSERT_EQ(cast("Test Presence", golem), Response::RespOk);
    ASSERT_EQ(fight({golem, bear}), Response::RespOk);
    EXPECT_EQ(life(players[1]), 35);
}

TEST_F(T8459Test, TheTargetedOpponentsCreaturesDealNoCombatDamage)
{
    startGame();
    Server_Card *golem = creature(0, "Test Golem", "5/5");
    Server_Card *blocker = creature(1, "Test Bear", "2/2");
    ASSERT_EQ(cast("Test Fissure", players[1]), Response::RespOk);
    ASSERT_EQ(fight({golem}, blocker), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);                                    // the targeted opponent's creature is stopped
    EXPECT_NE(blocker->getZone()->getName(), QString(ZoneNames::TABLE)); // the caster's own damage lands
}

TEST_F(T8459Test, AnotherOpponentsCreaturesStillDealCombatDamage)
{
    startGame();
    Server_Card *golem = creature(0, "Test Golem", "5/5");
    Server_Card *blocker = creature(1, "Test Bear", "2/2");
    ASSERT_EQ(cast("Test Fissure", players[2]), Response::RespOk);
    ASSERT_EQ(fight({golem}, blocker), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 2);
}

TEST_F(T8459Test, TheNextTimeShieldSitsOnTheTargetedCreatureAndIsUsedOnce)
{
    startGame();
    Server_Card *golem = creature(0, "Test Golem", "5/5");
    Server_Card *bear = creature(0, "Test Bear", "5/5");
    Server_Card *boltA = boltOnStack();
    castChoosing("Test Cause", golem, boltA);
    EXPECT_GT(game->preventShieldOf(0, golem->getId(), boltA), 0);
    EXPECT_EQ(game->preventShieldOf(0, bear->getId(), boltA), 0);
    EXPECT_EQ(game->preventShieldOf(0, -1, boltA), 0);

    zap(boltA, golem);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(game->preventShieldOf(0, golem->getId(), boltA), 0);

    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_GT(game->preventShieldOf(0, golem->getId(), boltA), 0);
}

TEST_F(T8459Test, TheNextTimeShieldSitsOnTheTargetedPlayer)
{
    startGame();
    Server_Card *boltA = boltOnStack();
    castChoosing("Test Cause", players[2], boltA);
    EXPECT_EQ(game->preventShieldOf(0, -1, boltA), 0);
    zap(boltA, players[2]);
    EXPECT_EQ(life(players[2]), 40);
}
