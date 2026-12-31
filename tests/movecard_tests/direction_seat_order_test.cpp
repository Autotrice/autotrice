/** @file direction_seat_order_test.cpp
 *  @brief "The next player in the chosen direction" follows the seats, not the player ids, and skips a player who has
 *         left: the nearest opponent to attack (Pramikon), the mass change of control (Aminatou) and the player forms
 *         that name a neighbour. Left is the next player in turn order. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/defined_resolver.h"
#include "game/effect_handler.h"
#include "game/effect_support_board_eval.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
    {"wall", "Name:Test Wall\nManaCost:2 W\nTypes:Legendary Creature Wall\nPT:1/5\n"
             "K:ETBReplacement:Other:ChooseDirection\n"
             "SVar:ChooseDirection:DB$ ChooseDirection | SpellDescription$ As CARDNAME enters, choose left or right.\n"
             "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True | Description$ x\n"},
    {"rotation", "Name:Test Rotation\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ ChooseDirection | SubAbility$ DBControl\n"
                 "SVar:DBControl:DB$ GainControlVariant | AllValid$ Permanent.nonLand+Other | "
                 "ChangeController$ NextPlayerInChosenDirection\n"},
    {"chooseleft", "Name:Test Choose Left\nManaCost:1 U\nTypes:Sorcery\n"
                   "A:SP$ ChooseCard | Defined$ You | Choices$ Creature | ControlledByPlayer$ Left | Mandatory$ True | "
                   "SubAbility$ DBDestroy\n"
                   "SVar:DBDestroy:DB$ Destroy | Defined$ ChosenCard\n"},
    {"chooseright", "Name:Test Choose Right\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ ChooseCard | Defined$ You | Choices$ Creature | ControlledByPlayer$ Right | "
                    "Mandatory$ True | SubAbility$ DBDestroy\n"
                    "SVar:DBDestroy:DB$ Destroy | Defined$ ChosenCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Wall", "main");
    deck.addCard("Test Rotation", "main");
    deck.addCard("Test Choose Left", "main");
    deck.addCard("Test Choose Right", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DirectionSeatOrderTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    Server_Card *bears[4] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 4; ++i) {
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

    /// Starts a game whose players sit in the order 0, 2, 1, 3.
    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 4,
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
        for (int i = 0; i < 4; ++i) {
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
        game->reorderPlayerSeats({QStringLiteral("A"), QStringLiteral("C"), QStringLiteral("B"), QStringLiteral("D")});
        ASSERT_EQ(game->getSeatOrder(), (QList<int>{players[0]->getPlayerId(), players[2]->getPlayerId(),
                                                    players[1]->getPlayerId(), players[3]->getPlayerId()}));
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *table = zone(player, to);
        for (Server_CardZone *from : {hand, deck}) {
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = table->getCards();
                CardToMove move;
                move.set_card_id(from == deck ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, from, {&move}, table, 0, 0), Response::RespOk);
                for (Server_Card *moved : table->getCards()) {
                    if (!before.contains(moved)) {
                        moved->setPT(name == QLatin1String("Test Wall") ? "1/5" : "2/2");
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode answer(int player, const QString &key)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespInternalError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options.at(i).key.compare(key, Qt::CaseInsensitive) == 0) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[player]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Resolves @p card from player 0's stack and answers its direction question.
    void resolveChoosing(const QString &card, const QString &direction)
    {
        Server_Card *spell = put(players[0], card, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_ResolveCard resolve;
        resolve.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the direction was not asked";
        ASSERT_EQ(answer(0, direction), Response::RespOk);
    }

    void giveEachABear()
    {
        for (int i = 0; i < 4; ++i) {
            bears[i] = put(players[i], "Test Bear");
            ASSERT_NE(bears[i], nullptr);
        }
    }

    /// The players (by index) @p attacker's bear may attack.
    QList<int> mayAttack(int attacker)
    {
        QList<int> allowed;
        for (int defender = 0; defender < 4; ++defender) {
            if (defender == attacker || players[defender]->getConceded()) {
                continue;
            }
            CombatAttack attack;
            attack.attackerPlayerId = players[attacker]->getPlayerId();
            attack.attackerCardId = bears[attacker]->getId();
            attack.defenderPlayerId = players[defender]->getPlayerId();
            if (combatRestrictionIssues(game, server.library, {attack}, false).isEmpty()) {
                allowed.append(defender);
            }
        }
        return allowed;
    }

    int indexOf(int playerId) const
    {
        for (int i = 0; i < 4; ++i) {
            if (players[i]->getPlayerId() == playerId) {
                return i;
            }
        }
        return -1;
    }

    /// The player (by index) @p form names for player @p caster; -1: nobody.
    int resolved(const char *form, int caster)
    {
        EffectPlanContext ctx;
        ctx.game = game;
        ctx.caster = players[caster];
        ctx.players = {players[0], players[1], players[2], players[3]};
        QList<Server_Player *> out;
        EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, out).isEmpty()) << form;
        return out.size() == 1 ? indexOf(out.first()->getPlayerId()) : -1;
    }

    /// The player (by index) who controls the bear that player @p i put onto the battlefield; -1: nobody.
    int controllerOfBear(int i) const
    {
        for (int holder = 0; holder < 4; ++holder) {
            if (zone(players[holder], ZoneNames::TABLE)->getCards().contains(bears[i])) {
                return holder;
            }
        }
        return -1;
    }
};

TEST_F(DirectionSeatOrderTest, LeftAttacksTheNextSeat)
{
    startGame();
    giveEachABear();
    resolveChoosing("Test Wall", "Left");
    EXPECT_EQ(mayAttack(0), QList<int>{2});
    EXPECT_EQ(mayAttack(2), QList<int>{1});
    EXPECT_EQ(mayAttack(1), QList<int>{3});
    EXPECT_EQ(mayAttack(3), QList<int>{0});
}

TEST_F(DirectionSeatOrderTest, RightAttacksThePreviousSeat)
{
    startGame();
    giveEachABear();
    resolveChoosing("Test Wall", "Right");
    EXPECT_EQ(mayAttack(0), QList<int>{3});
    EXPECT_EQ(mayAttack(2), QList<int>{0});
    EXPECT_EQ(mayAttack(1), QList<int>{2});
    EXPECT_EQ(mayAttack(3), QList<int>{1});
}

TEST_F(DirectionSeatOrderTest, AttacksSkipAPlayerWhoHasLeft)
{
    startGame();
    giveEachABear();
    resolveChoosing("Test Wall", "Left");
    players[3]->setConceded(true); // seats 0, 2, 1
    EXPECT_EQ(mayAttack(0), QList<int>{2});
    EXPECT_EQ(mayAttack(2), QList<int>{1});
    EXPECT_EQ(mayAttack(1), QList<int>{0});
}

// The turn order passes to the left: the nearest opponent on the left is the player whose turn comes next.
TEST_F(DirectionSeatOrderTest, LeftIsTheNextPlayerInTurnOrder)
{
    startGame();
    giveEachABear();
    resolveChoosing("Test Wall", "Left");
    for (int turn = 0; turn < 4; ++turn) {
        const int from = indexOf(game->getActivePlayer());
        ASSERT_GE(from, 0);
        const QList<int> allowed = mayAttack(from);
        game->nextTurn(true);
        EXPECT_EQ(allowed, QList<int>{indexOf(game->getActivePlayer())}) << "from player " << from;
    }
}

TEST_F(DirectionSeatOrderTest, LeftTakesFromTheNextSeat)
{
    startGame();
    giveEachABear();
    resolveChoosing("Test Rotation", "Left");
    EXPECT_EQ(controllerOfBear(2), 0);
    EXPECT_EQ(controllerOfBear(1), 2);
    EXPECT_EQ(controllerOfBear(3), 1);
    EXPECT_EQ(controllerOfBear(0), 3);
}

TEST_F(DirectionSeatOrderTest, RightTakesFromThePreviousSeat)
{
    startGame();
    giveEachABear();
    resolveChoosing("Test Rotation", "Right");
    EXPECT_EQ(controllerOfBear(0), 2);
    EXPECT_EQ(controllerOfBear(2), 1);
    EXPECT_EQ(controllerOfBear(1), 3);
    EXPECT_EQ(controllerOfBear(3), 0);
}

TEST_F(DirectionSeatOrderTest, TheChangeOfControlSkipsAPlayerWhoHasLeft)
{
    startGame();
    giveEachABear();
    players[3]->setConceded(true); // seats 0, 2, 1
    resolveChoosing("Test Rotation", "Left");
    EXPECT_EQ(controllerOfBear(2), 0);
    EXPECT_EQ(controllerOfBear(1), 2);
    EXPECT_EQ(controllerOfBear(0), 1);
}

TEST_F(DirectionSeatOrderTest, NextOpponentToYourLeftIsTheNextSeat)
{
    startGame();
    EXPECT_EQ(resolved("NextOpponentToYourLeft", 0), 2);
    EXPECT_EQ(resolved("NextOpponentToYourLeft", 2), 1);
    EXPECT_EQ(resolved("NextOpponentToYourLeft", 1), 3);
    EXPECT_EQ(resolved("NextOpponentToYourLeft", 3), 0);
    players[3]->setConceded(true); // seats 0, 2, 1
    EXPECT_EQ(resolved("NextOpponentToYourLeft", 1), 0);
}

TEST_F(DirectionSeatOrderTest, NextPlayerToYourRightIsThePreviousSeat)
{
    startGame();
    EXPECT_EQ(resolved("NextPlayerToYourRight", 0), 3);
    EXPECT_EQ(resolved("NextPlayerToYourRight", 2), 0);
    EXPECT_EQ(resolved("NextPlayerToYourRight", 1), 2);
    EXPECT_EQ(resolved("NextPlayerToYourRight", 3), 1);
    players[3]->setConceded(true); // seats 0, 2, 1
    EXPECT_EQ(resolved("NextPlayerToYourRight", 0), 1);
}

TEST_F(DirectionSeatOrderTest, NextOpponentToYourLeftAgreesWithTheSeatHelper)
{
    startGame();
    const QList<Server_Player *> all{players[0], players[1], players[2], players[3]};
    for (int i = 0; i < 4; ++i) {
        const int expected = resolved("NextOpponentToYourLeft", i);
        ASSERT_GE(expected, 0);
        EXPECT_EQ(effectsupport::nextOpponentLeftOf(game, all, players[i]), players[expected]->getPlayerId());
    }
    players[2]->setConceded(true); // seats 0, 2 (left), 1, 3
    EXPECT_EQ(resolved("NextOpponentToYourLeft", 0), 1);
    EXPECT_EQ(effectsupport::nextOpponentLeftOf(game, all, players[0]), players[1]->getPlayerId());
}

TEST_F(DirectionSeatOrderTest, SeatHelperSkipsPlayersWhoHaveLeftAndKeepsLeftRightThroughReversal)
{
    startGame();
    const int id0 = players[0]->getPlayerId();
    const int id1 = players[1]->getPlayerId();
    const int id2 = players[2]->getPlayerId();
    const int id3 = players[3]->getPlayerId();
    EXPECT_EQ(game->seatsFrom(id0, Server_Game::SEAT_STEP_LEFT), (QList<int>{id0, id2, id1, id3}));
    EXPECT_EQ(game->seatsFrom(id0, Server_Game::SEAT_STEP_RIGHT), (QList<int>{id0, id3, id1, id2}));
    EXPECT_EQ(game->nextSeatFrom(id0, Server_Game::SEAT_STEP_LEFT), id2);
    EXPECT_EQ(game->nextSeatFrom(id0, Server_Game::SEAT_STEP_RIGHT), id3);
    players[2]->setConceded(true);
    EXPECT_EQ(game->seatsFrom(id0, Server_Game::SEAT_STEP_LEFT), (QList<int>{id0, id1, id3}));
    EXPECT_EQ(game->nextSeatFrom(id0, Server_Game::SEAT_STEP_LEFT), id1);
    EXPECT_EQ(game->nextSeatFrom(id1, Server_Game::SEAT_STEP_LEFT), id3);
    EXPECT_EQ(game->nextSeatFrom(id3, Server_Game::SEAT_STEP_LEFT), id0);
    game->reverseTurnOrder();
    EXPECT_EQ(game->seatsFrom(id0, Server_Game::SEAT_STEP_LEFT), (QList<int>{id0, id1, id3}));
    EXPECT_EQ(game->nextSeatFrom(id0, Server_Game::SEAT_STEP_LEFT), id1);
    EXPECT_EQ(game->seatsFrom(id0, game->turnOrderStep()), (QList<int>{id0, id3, id1}));
}

TEST_F(DirectionSeatOrderTest, ReversingTurnOrderDoesNotMoveLeftOrRightSeats)
{
    startGame();
    giveEachABear();
    game->reverseTurnOrder();
    ASSERT_TRUE(game->isTurnOrderReversed());
    resolveChoosing("Test Wall", "Left");
    EXPECT_EQ(mayAttack(0), QList<int>{2}); // seats 0, 2, 1, 3: left is still the next seat
    EXPECT_EQ(resolved("NextOpponentToYourLeft", 0), 2);
    EXPECT_EQ(resolved("NextPlayerToYourRight", 0), 3);
    const QList<Server_Player *> all{players[0], players[1], players[2], players[3]};
    EXPECT_EQ(effectsupport::nextOpponentLeftOf(game, all, players[0]), players[2]->getPlayerId());
}

TEST_F(DirectionSeatOrderTest, RightTakesFromThePreviousSeatWhenTurnOrderIsReversed)
{
    startGame();
    giveEachABear();
    game->reverseTurnOrder();
    resolveChoosing("Test Rotation", "Right");
    EXPECT_EQ(controllerOfBear(0), 2);
    EXPECT_EQ(controllerOfBear(2), 1);
    EXPECT_EQ(controllerOfBear(1), 3);
    EXPECT_EQ(controllerOfBear(3), 0);
}

TEST_F(DirectionSeatOrderTest, ControlledByPlayerLeftReadsTheNextSeatThroughAReversedTurnOrder)
{
    startGame();
    giveEachABear();
    game->reverseTurnOrder();
    Server_Card *spell = put(players[0], "Test Choose Left", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_ResolveCard resolve;
    resolve.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr); // the neighbour's only creature is forced
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCard(bears[2]->getId()), nullptr); // seat after player 0
    EXPECT_NE(zone(players[3], ZoneNames::TABLE)->getCard(bears[3]->getId()), nullptr);
}

TEST_F(DirectionSeatOrderTest, ControlledByPlayerRightReadsThePreviousSeatThroughAReversedTurnOrder)
{
    startGame();
    giveEachABear();
    game->reverseTurnOrder();
    Server_Card *spell = put(players[0], "Test Choose Right", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_ResolveCard resolve;
    resolve.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr); // the neighbour's only creature is forced
    EXPECT_EQ(zone(players[3], ZoneNames::TABLE)->getCard(bears[3]->getId()), nullptr); // seat before player 0
    EXPECT_NE(zone(players[2], ZoneNames::TABLE)->getCard(bears[2]->getId()), nullptr);
}

TEST_F(DirectionSeatOrderTest, NeighbourFormsRefuseWithoutASeatOrder)
{
    startGame();
    EffectPlanContext ctx;
    ctx.game = nullptr;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1], players[2], players[3]};
    for (const char *form : {"NextOpponentToYourLeft", "NextPlayerToYourRight"}) {
        QList<Server_Player *> out;
        const QString why = definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, out);
        EXPECT_FALSE(why.isEmpty()) << form;
        EXPECT_TRUE(out.isEmpty()) << form;
    }
}

QString repoRoot()
{
#ifdef COCKATRICE_SOURCE_DIR
    return QString::fromUtf8(COCKATRICE_SOURCE_DIR);
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
    dir.cdUp();
    dir.cdUp();
    return dir.absolutePath();
#endif
}

// The seat helper is the only place that decides who is next: no code sorts players by id for a neighbour.
TEST(DirectionSeatOrderGuardTest, NoSourceComparesPlayerIdsToFindANeighbour)
{
    const QDir root(repoRoot());
    QDirIterator it(root.filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game")),
                    {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    const QRegularExpression compare(QStringLiteral("getPlayerId\\(\\)\\s*(?:<=|>=|<|>)\\s*[A-Za-z_]"));
    QStringList hits;
    int scanned = 0;
    while (it.hasNext()) {
        const QString path = it.next();
        ++scanned;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString line = lines.at(i).trimmed();
            if (line.startsWith(QLatin1String("//")) || line.startsWith(QLatin1Char('*'))) {
                continue;
            }
            if (compare.match(line).hasMatch()) {
                hits << QStringLiteral("%1:%2: %3").arg(path).arg(i + 1).arg(line);
            }
        }
    }
    EXPECT_GT(scanned, 20);
    EXPECT_TRUE(hits.isEmpty()) << hits.join(QLatin1Char('\n')).toStdString();
}

} // namespace
