/** @file t8_503_six_one_card_casting_and_cost_pieces_test.cpp
 *  @brief t8-503: Six one-card casting and cost pieces.
 *         Slice 503's first card, Wall of Shadows: a `SourceCanOnlyTarget$ Wall` CantTarget static refuses a spell
 *         or ability whose own target line can target only Walls, and nothing else.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_cant_target.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"wall_of_shadows",
     "Name:Test Wall of Shadows\nManaCost:1 B\nTypes:Creature Wall\nPT:0/1\n"
     "S:Mode$ CantTarget | ValidTarget$ Card.Self | SourceCanOnlyTarget$ Wall | "
     "Description$ CARDNAME can't be the target of spells or abilities that can target only Walls.\n"},
    {"plain_wall", "Name:Test Plain Wall\nManaCost:1\nTypes:Creature Wall\nPT:0/3\n"},
    {"wall_bolt", "Name:Test Wall Bolt\nManaCost:B\nTypes:Instant\n"
                  "A:SP$ DealDamage | ValidTgts$ Wall | NumDmg$ 1\n"},
    {"creature_bolt", "Name:Test Creature Bolt\nManaCost:R\nTypes:Instant\n"
                      "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    {"wall_pinger", "Name:Test Wall Pinger\nManaCost:2\nTypes:Artifact\n"
                    "A:AB$ DealDamage | Cost$ 0 | ValidTgts$ Wall | NumDmg$ 1\n"},
    {"wall_bogus_bolt", "Name:Test Bogus Wall Bolt\nManaCost:B\nTypes:Instant\n"
                        "A:SP$ DealDamage | ValidTgts$ Wall.Bogus | NumDmg$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// The RESOLVE_REFUSED / COST_PAID reasons of a command's events, for a failure message.
QString noticeText(const GameEventStorage &ges)
{
    QStringList out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            out << QStringLiteral("%1: %2").arg(notice.notice_type()).arg(QString::fromStdString(notice.reason()));
        }
    }
    return out.join(QStringLiteral(" | "));
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Wall of Shadows", "Test Plain Wall", "Test Wall Bolt", "Test Wall Bolt",
                             "Test Creature Bolt", "Test Wall Pinger", "Test Bogus Wall Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8503Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Draws @p name into @p player's hand, casts it onto the stack and aims it at @p target.
    Server_Card *castAt(Server_Player *player, const QString &name, Server_Card *target)
    {
        Server_Card *spell = place(player, name, ZoneNames::STACK);
        if (!spell) {
            return nullptr;
        }
        Command_CreateArrow arrow;
        arrow.set_start_player_id(player->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        return spell;
    }

    /// Activates ability 0 of @p source and aims it at @p target; returns the ability token on the stack.
    Server_Card *activateAt(Server_Player *player, Server_Card *source, Server_Card *target)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(source->getId());
        activate.set_ability_index(0);
        GameEventStorage ges;
        const Response::ResponseCode activated = player->cmdActivateAbility(activate, rc, ges);
        EXPECT_EQ(activated, Response::RespOk) << noticeText(ges).toStdString();
        if (activated != Response::RespOk) {
            return nullptr;
        }
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        Command_CreateArrow arrow;
        arrow.set_start_player_id(player->getPlayerId());
        arrow.set_start_zone(ability->getZone()->getName().toStdString());
        arrow.set_start_card_id(ability->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        GameEventStorage aimed;
        EXPECT_EQ(player->cmdCreateArrow(arrow, rc, aimed), Response::RespOk);
        return ability;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, QString *notice = nullptr)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdResolveCard(cmd, rc, ges);
        if (notice) {
            *notice = noticeText(ges);
        }
        return code;
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(T8503Test, WallOnlySpellCannotTargetWallOfShadows)
{
    startGame();
    Server_Card *wall = place(players[0], "Test Wall of Shadows", ZoneNames::TABLE);
    Server_Card *plain = place(players[0], "Test Plain Wall", ZoneNames::TABLE);
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(plain, nullptr);
    Server_Card *bolt = castAt(players[0], "Test Wall Bolt", wall);
    ASSERT_NE(bolt, nullptr);
    EXPECT_FALSE(serverrules::cantTargetCardRefusal(game, server.library, players[0], bolt, wall).isEmpty());
    EXPECT_TRUE(serverrules::cantTargetCardRefusal(game, server.library, players[0], bolt, plain).isEmpty())
        << "the static names only itself";
}

TEST_F(T8503Test, SpellThatCanTargetAnyCreatureStillTargetsWallOfShadows)
{
    startGame();
    Server_Card *wall = place(players[0], "Test Wall of Shadows", ZoneNames::TABLE);
    ASSERT_NE(wall, nullptr);
    Server_Card *bolt = castAt(players[0], "Test Creature Bolt", wall);
    ASSERT_NE(bolt, nullptr);
    EXPECT_TRUE(serverrules::cantTargetCardRefusal(game, server.library, players[0], bolt, wall).isEmpty());
}

TEST_F(T8503Test, AnUnreadableTargetLineDoesNotCountAsWallOnly)
{
    startGame();
    Server_Card *wall = place(players[0], "Test Wall of Shadows", ZoneNames::TABLE);
    ASSERT_NE(wall, nullptr);
    Server_Card *bolt = castAt(players[0], "Test Bogus Wall Bolt", wall);
    ASSERT_NE(bolt, nullptr);
    EXPECT_TRUE(serverrules::cantTargetCardRefusal(game, server.library, players[0], bolt, wall).isEmpty())
        << "target text the parser can't read must not count as only Walls";
}

TEST_F(T8503Test, WallOnlyAbilityCannotTargetWallOfShadows)
{
    startGame();
    Server_Card *wall = place(players[0], "Test Wall of Shadows", ZoneNames::TABLE);
    Server_Card *pinger = place(players[0], "Test Wall Pinger", ZoneNames::TABLE);
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(pinger, nullptr);
    Server_Card *ability = activateAt(players[0], pinger, wall);
    ASSERT_NE(ability, nullptr);
    EXPECT_FALSE(serverrules::cantTargetCardRefusal(game, server.library, players[0], ability, wall).isEmpty());
}

TEST_F(T8503Test, AWallOnlySpellResolvingAtWallOfShadowsDropsItsTarget)
{
    startGame();
    Server_Card *wall = place(players[0], "Test Wall of Shadows", ZoneNames::TABLE);
    Server_Card *plain = place(players[0], "Test Plain Wall", ZoneNames::TABLE);
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(plain, nullptr);
    Server_Card *atWall = castAt(players[0], "Test Wall Bolt", wall);
    ASSERT_NE(atWall, nullptr);
    // The arrow was illegal when it was drawn, so the resolve refuses instead of pretending it was legal.
    EXPECT_EQ(resolve(players[0], atWall), Response::RespContextError);
    EXPECT_EQ(wall->getDamage(), 0) << "an illegal only target never deals its damage";
    EXPECT_EQ(wall->getZone()->getName(), QString(ZoneNames::TABLE));

    Server_Card *atPlain = castAt(players[0], "Test Wall Bolt", plain);
    ASSERT_NE(atPlain, nullptr);
    QString why;
    ASSERT_EQ(resolve(players[0], atPlain, &why), Response::RespOk) << why.toStdString();
    EXPECT_EQ(plain->getDamage(), 1) << "a plain Wall is a legal target";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plain->getDamage(), 0) << "the resolve undoes as one unit";
}

} // namespace
