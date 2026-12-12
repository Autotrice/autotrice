/** @file changezone_leave_exile_test.cpp
 *  @brief A ChangeZone StaticEffect$ that grants "if this would leave the battlefield, exile it instead"
 * (`AddReplacementEffect$`): the support check (real Magar of the Magic Strings script) and the automated bounce and
 * destroy that follow.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"bind", "Name:Test Bind\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | "
             "Destination$ Battlefield | StaticEffect$ Animate\n"
             "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddReplacementEffect$ Stay\n"
             "SVar:Stay:Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | ExcludeDestination$ Exile | "
             "ValidCard$ Card.Self | ReplaceWith$ Exile | Description$ Exile it instead.\n"
             "SVar:Exile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"otherbind", "Name:Test Other Bind\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | "
                  "Destination$ Battlefield | StaticEffect$ Animate\n"
                  "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddReplacementEffect$ Stay\n"
                  "SVar:Stay:Event$ Moved | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                  "ReplaceWith$ Exile\n"
                  "SVar:Exile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"bounce", "Name:Test Bounce\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand\n"},
    {"kill", "Name:Test Kill\nManaCost:B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
};

/// The real script, read from the Forge cardsfolder (skipped when FORGE_CARDSFOLDER is not set).
QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bind", "Test Bear", "Test Bounce", "Test Kill"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneLeaveExileTest : public ::testing::Test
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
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

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Returns a bear with Test Bind, then casts @p spell at it.
    Server_Card *bindThen(const QString &spell)
    {
        Server_Player *p = players[0];
        Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
        EXPECT_EQ(castAt(p, QStringLiteral("Test Bind"), bear), Response::RespOk);
        EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
        EXPECT_EQ(castAt(p, spell, bear), Response::RespOk);
        return bear;
    }

    int cardsIn(const char *zone, const QString &name) const
    {
        int count = 0;
        for (const Server_Card *card : players[0]->getZones().value(zone)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }
};

} // namespace

TEST_F(ChangeZoneLeaveExileTest, SupportCheck)
{
    const auto supported = [&](const QString &name) {
        const auto found = server.library.find(name);
        return found && rules::checkSupport(found.script->faces[found.face]).abilities.first().supported;
    };
    EXPECT_TRUE(supported(QStringLiteral("Test Bind")));
    EXPECT_FALSE(supported(QStringLiteral("Test Other Bind"))) << "only the exact leave-to-exile shape";
    const QString magar = realScript(QStringLiteral("m/magar_of_the_magic_strings.txt"));
    if (magar.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    server.library.addScript(QStringLiteral("magar_of_the_magic_strings"), magar);
    const auto real = server.library.find(QStringLiteral("Magar of the Magic Strings"));
    ASSERT_TRUE(real);
    for (const rules::AbilitySupport &ability : rules::checkSupport(real.script->faces[real.face]).abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
    }
}

TEST_F(ChangeZoneLeaveExileTest, BounceExilesInstead)
{
    startGame();
    bindThen(QStringLiteral("Test Bounce"));
    EXPECT_EQ(cardsIn(ZoneNames::EXILE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(cardsIn(ZoneNames::HAND, QStringLiteral("Test Bear")), 0);
}

TEST_F(ChangeZoneLeaveExileTest, DestroyExilesInsteadAndUndoBringsItBack)
{
    startGame();
    bindThen(QStringLiteral("Test Kill"));
    EXPECT_EQ(cardsIn(ZoneNames::EXILE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(cardsIn(ZoneNames::GRAVE, QStringLiteral("Test Bear")), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(cardsIn(ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
}
