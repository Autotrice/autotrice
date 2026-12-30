/** @file t8_931_effect_damage_trigger_remembered_player_test.cpp
 *  @brief t8-931: an Effect's combat DamageDone trigger on `Player.IsRemembered` with a targeted remembered player
 *         (Great Train Heist's Treasure mode). Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/rewind_vote.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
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
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"heist", "Name:Test Heist\nManaCost:R\nTypes:Instant\n"
              "A:SP$ Effect | ValidTgts$ Opponent | Triggers$ TrigDamage | RememberObjects$ TargetedPlayer\n"
              "SVar:TrigDamage:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player.IsRemembered | "
              "Execute$ TrigToken | CombatDamage$ True | TriggerDescription$ x\n"
              "SVar:TrigToken:DB$ Token | TokenScript$ c_a_treasure_sac | TokenTapped$ True\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
};

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Heist", "main");
        deck.addCard("Test Bolt", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8931Test : public ::testing::Test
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
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n");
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        moved->setPT("2/2");
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    Response::ResponseCode resolveCard(Server_Player *owner, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return owner->cmdResolveCard(cmd, rc, ges);
    }

    /// Casts Test Heist for player 0 at @p target and resolves it.
    void castHeist(Server_Player *target)
    {
        Server_Card *spell = put(players[0], "Test Heist", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolveCard(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(game->getEffectStatics().size(), 1);
    }

    /// Resolves every offered trigger waiting on any stack.
    void resolveStack()
    {
        for (int round = 0; round < 10; ++round) {
            bool any = false;
            for (Server_Player *player : players) {
                const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
                for (Server_Card *card : cards) {
                    GameEventStorage ges;
                    EXPECT_EQ(resolveCard(player, card, ges), Response::RespOk) << refusalOf(ges).toStdString();
                    any = true;
                    break;
                }
                if (any) {
                    break;
                }
            }
            if (!any) {
                return;
            }
        }
    }

    int treasures(Server_Player *player, bool tappedOnly = false) const
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("c_a_treasure_sac") && (!tappedOnly || card->getTapped()) ? 1
                                                                                                                   : 0;
        }
        return n;
    }

    /// Both bears attack @p defender, nobody blocks, combat damage is dealt and the offers resolved.
    void attackWith(const QList<Server_Card *> &attackers, int defender)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(card->getId());
            cmd.set_defender_player_id(defender);
            cmd.set_defender_card_id(-1);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        }
        Command_ConfirmCombat confirmAttackers;
        confirmAttackers.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirmAttackers, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        Command_ConfirmCombat confirmBlockers;
        confirmBlockers.set_step(Command_ConfirmCombat::BLOCKERS);
        ResponseContainer rc2(0);
        GameEventStorage ges2;
        ASSERT_EQ(players[defender]->cmdConfirmCombat(confirmBlockers, rc2, ges2), Response::RespOk);
        Command_DealCombatDamage deal;
        deal.set_preview(false);
        ResponseContainer rc3(0);
        GameEventStorage ges3;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc3, ges3), Response::RespOk);
        resolveStack();
    }
};

QStringList reasonsOf(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    QStringList out;
    for (const rules::AbilitySupport &a : support.abilities) {
        out << a.reasons;
    }
    return out;
}

QString heistWith(const QString &validTarget)
{
    return QStringLiteral(
               "Name:Test\nManaCost:R\nTypes:Instant\n"
               "A:SP$ Effect | ValidTgts$ Opponent | Triggers$ TrigDamage | RememberObjects$ TargetedPlayer\n"
               "SVar:TrigDamage:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ ") +
           validTarget +
           QStringLiteral(" | Execute$ TrigToken | CombatDamage$ True\n"
                          "SVar:TrigToken:DB$ Token | TokenScript$ c_a_treasure_sac | TokenTapped$ True\n");
}

} // namespace

TEST_F(T8931Test, TheEffectWithATargetedOpponentIsSupported)
{
    EXPECT_EQ(reasonsOf(heistWith(QStringLiteral("Player.IsRemembered"))), QStringList{});
}

TEST_F(T8931Test, AnyOtherVictimFormStaysRefused)
{
    EXPECT_FALSE(reasonsOf(heistWith(QStringLiteral("Creature.IsRemembered"))).isEmpty());
    EXPECT_FALSE(reasonsOf(heistWith(QStringLiteral("Player.IsRemembered,Planeswalker.IsRemembered"))).isEmpty());
}

TEST_F(T8931Test, WithoutCombatDamageOnlyStaysRefused)
{
    QString text = heistWith(QStringLiteral("Player.IsRemembered"));
    text.replace(QStringLiteral(" | CombatDamage$ True"), QString());
    EXPECT_FALSE(reasonsOf(text).isEmpty());
}

TEST_F(T8931Test, EachCreatureThatHitsTheRememberedPlayerMakesATappedTreasure)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    castHeist(players[1]);
    attackWith({a, b}, 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(treasures(players[0]), 2);
    EXPECT_EQ(treasures(players[0], true), 2) << "the Treasures enter tapped";
    EXPECT_EQ(treasures(players[1]), 0);
}

TEST_F(T8931Test, DamageToAnotherOpponentMakesNothing)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    castHeist(players[1]);
    attackWith({a}, 2);
    EXPECT_EQ(players[2]->getLifeTotal(), 38);
    EXPECT_EQ(treasures(players[0]), 0);
}

TEST_F(T8931Test, NonCombatDamageToTheRememberedPlayerMakesNothing)
{
    startGame();
    put(players[0], "Test Bear");
    castHeist(players[1]);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    resolveStack();
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(treasures(players[0]), 0);
}

TEST_F(T8931Test, TheEffectIsGoneNextTurn)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    castHeist(players[1]);
    game->markCommandStart();
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    game->setActivePlayer(players[0]->getPlayerId());
    attackWith({a}, 1);
    EXPECT_EQ(treasures(players[0]), 0);
}

TEST_F(T8931Test, UndoingTheCastRemovesTheEffect)
{
    startGame();
    castHeist(players[1]);
    ASSERT_TRUE(game->hasResolveHistory());
    Command_UndoResolve cmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}
