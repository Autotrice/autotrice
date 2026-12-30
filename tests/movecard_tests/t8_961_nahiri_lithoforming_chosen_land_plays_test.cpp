/** @file t8_961_nahiri_lithoforming_chosen_land_plays_test.cpp
 *  @brief An Effect's `SetChosenNumber$` read by an `AdjustLandPlays$` static through an SVar (`Count$ChosenNumber`):
 *         the extra land plays last the turn, and the Effect's enter-tapped replacement runs. Made-up scripts plus the
 *         printed Nahiri's Lithoforming text.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QByteArray>
#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// A standalone test links its own copy of the global the server_remote library reads.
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

// Captain Marvel: copies the exact counters put on another non-Kree creature (the event is one per kind of counter).
const char *kLithoText =
    "Name:Test Lithoforming\nManaCost:X R R\nTypes:Sorcery\n"
    "A:SP$ Sacrifice | SacValid$ Land | Amount$ X | RememberSacrificed$ True | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | NumCards$ Y | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | SetChosenNumber$ X | StaticAbilities$ PlayMoreLand | ReplacementEffects$ LandETB | "
    "SubAbility$ DBCleanup\n"
    "SVar:PlayMoreLand:Mode$ Continuous | Affected$ You | AdjustLandPlays$ Z\n"
    "SVar:LandETB:Event$ Moved | ValidCard$ Land.YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
    "ReplacementResult$ Updated\n"
    "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$xPaid\nSVar:Y:Count$RememberedSize\nSVar:Z:Count$ChosenNumber\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Test Forest\nManaCost:\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Lithoforming", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_961LithoformingLandPlaysTest : public ::testing::Test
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
        server.library.addScript("lith", QString::fromLatin1(kLithoText));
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

    /// A client's move of @p card from the hand to the battlefield (a land play, so replacements run).
    Response::ResponseCode playLand(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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

    static Response::ResponseCode aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell from player 0, pointed at player 1, and resolves it.
    Response::ResponseCode resolveAtOpponent(const QString &name, GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(players[1]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
        return resolve(players[0], spell, ges);
    }

    static int plusCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("+1/+1")));
    }

    static int energy(Server_Player *player)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
                return counter->getCount();
            }
        }
        return 0;
    }

    static int count(Server_Player *player, const char *zoneName, const char *name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }

    static Server_Card *firstOn(Server_Player *player, const char *name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(T8_961LithoformingLandPlaysTest, TheChosenNumberAddsThatManyLandPlaysAndTheLandsEnterTapped)
{
    startGame();
    const int me = players[0]->getPlayerId();
    const int them = players[1]->getPlayerId();
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);
    put(players[0], "Test Forest");
    put(players[0], "Test Forest");
    Server_Card *spell = put(players[0], "Test Lithoforming", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    spell->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2); // two cards drawn
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Forest"), 0);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 3);
    EXPECT_EQ(serverrules::maxLandPlays(game, them), 1);
    for (int i = 0; i < 3; ++i) {
        Server_Card *land = put(players[0], "Test Forest", ZoneNames::HAND);
        ASSERT_NE(land, nullptr);
        ASSERT_EQ(playLand(players[0], land), Response::RespOk);
        EXPECT_TRUE(land->getTapped()) << i;
    }
}

TEST_F(T8_961LithoformingLandPlaysTest, UndoTakesTheExtraPlaysAndTheSacrificesBack)
{
    startGame();
    const int me = players[0]->getPlayerId();
    put(players[0], "Test Forest");
    put(players[0], "Test Forest");
    Server_Card *spell = put(players[0], "Test Lithoforming", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    spell->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(serverrules::maxLandPlays(game, me), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Forest"), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(T8_961LithoformingLandPlaysTest, ZeroAddsNone)
{
    startGame();
    const int me = players[0]->getPlayerId();
    put(players[0], "Test Forest");
    put(players[0], "Test Forest");
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(players[0], "Test Lithoforming", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);
}

TEST_F(T8_961LithoformingLandPlaysTest, TheLimitIsBackToOneNextTurn)
{
    startGame();
    const int me = players[0]->getPlayerId();
    put(players[0], "Test Forest");
    put(players[0], "Test Forest");
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(players[0], "Test Lithoforming", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(serverrules::maxLandPlays(game, me), 3);
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    EXPECT_EQ(serverrules::maxLandPlays(game, me), 1);
}

TEST(T8_961LithoformingLandPlaysParser, ThePrintedFormIsReadAndOtherAmountSVarsStayRefused)
{
    const auto supported = [](const QString &text) {
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        if (s.abilities.isEmpty()) {
            return false;
        }
        for (const auto &ability : s.abilities) {
            if (!ability.supported) {
                return false;
            }
        }
        return true;
    };
    EXPECT_TRUE(supported(QString::fromLatin1(kLithoText)));
    // The printed card, when the Forge scripts are around.
    const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
    QFile printed(QString::fromLocal8Bit(folder) + QStringLiteral("/n/nahiris_lithoforming.txt"));
    if (!folder.isEmpty() && printed.open(QIODevice::ReadOnly | QIODevice::Text)) {
        EXPECT_TRUE(supported(QString::fromUtf8(printed.readAll())));
    }
    // An amount SVar that is not the chosen number is still refused.
    QString other = QString::fromLatin1(kLithoText);
    other.replace(QStringLiteral("SVar:Z:Count$ChosenNumber"), QStringLiteral("SVar:Z:Count$Valid Land.YouCtrl"));
    EXPECT_FALSE(supported(other));
    // Without a SetChosenNumber$ on the Effect there is nothing to read.
    QString none = QString::fromLatin1(kLithoText);
    none.replace(QStringLiteral("SetChosenNumber$ X | "), QString());
    EXPECT_FALSE(supported(none));
}

} // namespace
