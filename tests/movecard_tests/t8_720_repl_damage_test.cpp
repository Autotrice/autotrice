/** @file t8_720_repl_damage_test.cpp
 *  @brief t8-720: `Event$ DamageDone | Prevent$ True | RelativeToSource$ Creature.SharesColorWith` (Well-Laid Plans):
 *         the line is read, and only for a creature victim; in play, damage to ANOTHER creature that shares a color
 *         with its source is prevented, while self-damage and other-colored damage still happen. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

using namespace rules;

namespace
{
ReplacementSpec parseLine(const char *line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Enchantment\nR:") + QString::fromLatin1(line) +
                         QLatin1Char('\n');
    CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    return ReplacementSpec::parse(face, face.replacements[0]);
}
} // namespace

TEST(T8720ReplDamage, SharedColorPreventionIsReadAsAPermanentLine)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature | "
                  "ValidSource$ Creature.inZoneBattlefield | RelativeToSource$ Creature.SharesColorWith");
    EXPECT_TRUE(spec.prevention.present);
    EXPECT_TRUE(spec.prevention.sharesColorWithSource);
    EXPECT_TRUE(spec.prevention.permanentSupported());
}

TEST(T8720ReplDamage, OtherRelativeFormsStayUnsupported)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature | "
                  "ValidSource$ Creature | RelativeToSource$ Creature.Other");
    EXPECT_FALSE(spec.prevention.sharesColorWithSource);
    EXPECT_FALSE(spec.prevention.permanentSupported());
}

TEST(T8720ReplDamage, WholeCardIsNoLongerVetoed)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Enchantment\n"
                       "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature | "
                       "ValidSource$ Creature.inZoneBattlefield | RelativeToSource$ Creature.SharesColorWith\n"));
    const FaceSupport s = checkSupport(script.faces[0]);
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(QLatin1Char(',')).toStdString();
}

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

const char *kScripts[][2] = {
    {"plans", "Name:Test Plans\nManaCost:1 W\nTypes:Enchantment\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ Creature | "
              "ValidSource$ Creature.inZoneBattlefield | RelativeToSource$ Creature.SharesColorWith\n"},
    {"pinger", "Name:Test Red Pinger\nManaCost:R\nTypes:Creature Goblin\nPT:3/3\n"
               "A:AB$ DealDamage | Cost$ 0 | ValidTgts$ Any | NumDmg$ 1\n"},
    {"redbear", "Name:Test Red Bear\nManaCost:1 R\nTypes:Creature Bear\nPT:3/3\n"},
    {"greenbear", "Name:Test Green Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Plans", "Test Red Pinger", "Test Red Bear", "Test Green Bear"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}
} // namespace

class T8720Gameplay : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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
                          .automateCardEffects = true};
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

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    /// Moves the first card called @p name from the library to the battlefield.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Activates the pinger's ping at @p target and resolves it.
    void ping(Server_Card *pinger, Server_Card *target)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ActivateAbility act;
        act.set_card_id(pinger->getId());
        act.set_ability_index(0);
        ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
        Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
        ASSERT_FALSE(stack->getCards().isEmpty());
        Server_Card *token = stack->getCards().last();
        Command_CreateArrow arrow;
        arrow.set_start_player_id(0);
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(token->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(target->getId());
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        Command_ResolveCard res;
        res.set_card_id(token->getId());
        ASSERT_EQ(players[0]->cmdResolveCard(res, rc, ges), Response::RespOk);
    }
};

TEST_F(T8720Gameplay, DamageFromASameColoredCreatureToAnotherCreatureIsPrevented)
{
    put(players[1], QStringLiteral("Test Plans"));
    Server_Card *pinger = put(players[0], QStringLiteral("Test Red Pinger"));
    Server_Card *victim = put(players[1], QStringLiteral("Test Red Bear"));
    ping(pinger, victim);
    EXPECT_EQ(victim->getDamage(), 0);
}

TEST_F(T8720Gameplay, DamageToItselfIsNotPrevented)
{
    put(players[1], QStringLiteral("Test Plans"));
    Server_Card *pinger = put(players[0], QStringLiteral("Test Red Pinger"));
    ping(pinger, pinger);
    EXPECT_EQ(pinger->getDamage(), 1);
}

TEST_F(T8720Gameplay, DamageToADifferentlyColoredCreatureIsNotPrevented)
{
    put(players[1], QStringLiteral("Test Plans"));
    Server_Card *pinger = put(players[0], QStringLiteral("Test Red Pinger"));
    Server_Card *victim = put(players[1], QStringLiteral("Test Green Bear"));
    ping(pinger, victim);
    EXPECT_EQ(victim->getDamage(), 1);
}

TEST_F(T8720Gameplay, WithoutThePermanentSameColoredDamageHappens)
{
    Server_Card *pinger = put(players[0], QStringLiteral("Test Red Pinger"));
    Server_Card *victim = put(players[1], QStringLiteral("Test Red Bear"));
    ping(pinger, victim);
    EXPECT_EQ(victim->getDamage(), 1);
}
