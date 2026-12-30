/** @file one_draw_path_test.cpp
 *  @brief #4144: every game draw goes through Server_Player::drawCardsWithUndo, which records the Draw undo step
 *         and notes the Drawn trigger events: Nefarious Lich's replaced life gain (undo and triggers), the monarch's
 *         end-step draw (triggers), and a source guard that no server file calls drawCards() elsewhere.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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
    using Server::addRoom;
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    // Nefarious Lich: a life gain is replaced by drawing that many cards.
    {"lich", "Name:Test Lich\nManaCost:B B B B\nTypes:Enchantment\n"
             "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ You | AILogic$ LichDraw | ReplaceWith$ Draw\n"
             "SVar:Draw:DB$ Draw | Defined$ You | NumCards$ Y\nSVar:Y:ReplaceCount$LifeGained\n"},
    {"gain3", "Name:Test Gain Three\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"watcher", "Name:Test Draw Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lich", "Test Gain Three", "Test Draw Watcher"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 23; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OneDrawPathTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
        for (int i = 0; i < 2; ++i) {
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
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < 2; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }

    /// Moves the first card called @p name from the library or hand to @p to; returns it.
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
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                          Response::RespOk);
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        return send(player, command);
    }

    /// The trigger offers on @p player's stack that stand for @p name (an offer token stands for its offer count).
    static int offerCount(Server_Player *player, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && card->getName() == name) {
                n += card->getOfferCount();
            }
        }
        return n;
    }
};

TEST_F(OneDrawPathTest, NefariousLichGainDrawsWithUndoAndTriggersEveryCard)
{
    startGame();
    place(players[0], "Test Lich", ZoneNames::TABLE);
    place(players[0], "Test Draw Watcher", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Gain Three", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    const int pid = players[0]->getPlayerId();
    const int hand = size(players[0], ZoneNames::HAND);
    const int library = size(players[0], ZoneNames::DECK);
    const int life = players[0]->getLifeTotal();

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life) << "no life is gained; the gain is replaced by drawing";
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 3);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), library - 3);
    EXPECT_EQ(game->getTurnHistory()->drawn.value(pid, 0), 3);
    EXPECT_EQ(offerCount(players[0], "Test Draw Watcher"), 3) << "one drawn trigger per card drawn";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand) << "undo returns the cards drawn instead of the life gain";
    EXPECT_EQ(size(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_EQ(game->getTurnHistory()->drawn.value(pid, 0), 0);
    EXPECT_EQ(offerCount(players[0], "Test Draw Watcher"), 0) << "the offers go with the undone draw";
}

TEST_F(OneDrawPathTest, MonarchEndStepDrawOffersDrawnTriggers)
{
    startGame();
    place(players[0], "Test Draw Watcher", ZoneNames::TABLE);
    {
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), ges);
        ges.sendToGame(game);
    }
    ASSERT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[0]->getPlayerId());

    const int hand = size(players[0], ZoneNames::HAND);
    const int library = size(players[0], ZoneNames::DECK);
    ASSERT_EQ(phaseCmd(players[0], 10), Response::RespOk); // End step
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), library - 1);
    EXPECT_EQ(offerCount(players[0], "Test Draw Watcher"), 1)
        << "the monarch's end-step draw raises its Drawn trigger";
}

TEST_F(OneDrawPathTest, NoServerFileCallsDrawCardsOutsideTheHelperAndMulligan)
{
#ifdef COCKATRICE_SOURCE_DIR
    const QString root = QString::fromUtf8(COCKATRICE_SOURCE_DIR);
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
    dir.cdUp();
    dir.cdUp();
    const QString root = dir.absolutePath();
#endif
    const QString serverDir = QDir(root).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server"));
    const QRegularExpression call(QStringLiteral("\\bdrawCards\\s*\\("));
    const QString allowedFile = QStringLiteral("server_player.cpp");
    const QSet<QString> allowedLines = {
        QStringLiteral("Response::ResponseCode Server_Player::drawCards(GameEventStorage &ges, int number, bool "
                       "announceEmptyLibrary)"),
        QStringLiteral("drawCards(ges, number);"),
        QStringLiteral("drawCards(ges, number, false);"),
    };
    QSet<QString> seen;
    QStringList bad;
    int files = 0;
    QDirIterator it(serverDir, QStringList() << QStringLiteral("*.cpp"), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        ++files;
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path.toStdString();
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString line = lines.at(i).trimmed();
            if (!call.match(line).hasMatch()) {
                continue;
            }
            const QString where = QDir(root).relativeFilePath(path) + QLatin1Char(':') + QString::number(i + 1);
            if (QFileInfo(path).fileName() == allowedFile && allowedLines.contains(line)) {
                seen.insert(line);
            } else {
                bad.append(where + QStringLiteral(": ") + line);
            }
        }
    }
    ASSERT_GT(files, 0) << "scanned 0 server files under " << serverDir.toStdString();
    EXPECT_TRUE(bad.isEmpty()) << "drawCards() called outside drawCardsWithUndo (the helper), the mulligan and the "
                                  "command handler:\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(seen.size(), allowedLines.size()) << "the helper and the mulligan draw should both be present";
}

} // namespace
