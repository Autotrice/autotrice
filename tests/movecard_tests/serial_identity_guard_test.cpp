/** @file serial_identity_guard_test.cpp
 *  @brief #4643: state that outlives a command names cards by Server_Card::getSerial(), never by address. A token is
 *         deleted when it leaves the battlefield, and a later card can reuse its address. The guard scans the server
 *         game sources for the three shapes that caused the bug: a card pointer kept in TextBoxSwap, an EffectStatic's
 *         sourceCard dereferenced in trigger offers, and an object address cast to an integer key.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_exile_links.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QPointer>
#include <QRegularExpression>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QString repoRoot()
{
#ifdef COCKATRICE_SOURCE_DIR
    return QString::fromUtf8(COCKATRICE_SOURCE_DIR); // set by CMake: independent of the working directory
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir(); // tests/movecard_tests
    dir.cdUp();
    dir.cdUp();
    return dir.absolutePath();
#endif
}

const QString kGameDir = QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game");

QString gameDir()
{
    return QDir(repoRoot()).filePath(kGameDir);
}

QString readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

/// Each line of @p text with its comment part dropped, so prose about the old shape does not count.
QStringList codeLines(const QString &text)
{
    QStringList lines;
    for (QString line : text.split(QLatin1Char('\n'))) {
        const qsizetype comment = line.indexOf(QStringLiteral("//"));
        if (comment >= 0) {
            line.truncate(comment);
        }
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('*')) || trimmed.startsWith(QStringLiteral("/*"))) {
            continue;
        }
        lines.append(line);
    }
    return lines;
}

QStringList gameSources()
{
    QStringList files;
    QDirIterator it(gameDir(), QStringList() << QStringLiteral("*.cpp") << QStringLiteral("*.h"), QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        files.append(it.next());
    }
    files.sort();
    return files;
}

/// path|line for every code line of every game source matching @p pattern.
QMap<QString, QStringList> sitesOf(const QRegularExpression &pattern)
{
    QMap<QString, QStringList> sites;
    for (const QString &path : gameSources()) {
        const QString relative = QDir(gameDir()).relativeFilePath(path);
        const QStringList lines = codeLines(readFile(path));
        for (qsizetype i = 0; i < lines.size(); ++i) {
            if (pattern.match(lines.at(i)).hasMatch()) {
                sites[relative].append(QStringLiteral("%1:%2: %3").arg(relative).arg(i + 1).arg(lines.at(i).trimmed()));
            }
        }
    }
    return sites;
}

} // namespace

TEST(SerialIdentityGuard, ScansTheGameSources)
{
    EXPECT_GT(gameSources().size(), 50) << "scanned too few files under " << gameDir().toStdString();
}

// A swap outlives a token partner: it must not hold a pointer that can dangle.
TEST(SerialIdentityGuard, TextBoxSwapHoldsNoCardPointer)
{
    const QString text = readFile(QDir(gameDir()).filePath(QStringLiteral("server_text_box_swap.h")));
    ASSERT_FALSE(text.isEmpty());
    const QRegularExpression cardPointer(QStringLiteral("\\bServer_Card\\b"));
    for (const QString &line : codeLines(text)) {
        EXPECT_FALSE(cardPointer.match(line).hasMatch())
            << "TextBoxSwap names its permanents by serial, not by Server_Card pointer: " << line.toStdString();
    }
}

// An EffectStatic's sourceCard may be a deleted token by the time a trigger is offered: compare sourceSerial.
// #4660: no file dereferences it: readers resolve the source by serial (findEffectSource).
TEST(SerialIdentityGuard, EffectStaticSourceCardIsNotDereferencedOutsideTheAllowlist)
{
    const QMap<QString, int> allowed = {}; // #4660: every reader resolves it through findEffectSource
    const auto sites = sitesOf(QRegularExpression(QStringLiteral("\\b(entry|link)\\.sourceCard->")));
    QStringList bad;
    for (auto it = sites.constBegin(); it != sites.constEnd(); ++it) {
        const int limit = allowed.value(it.key(), 0);
        if (it.value().size() > limit) {
            bad.append(it.value());
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "an EffectStatic's sourceCard dereferenced where it may be a deleted token (use "
                                  "findEffectSource / sourceSerial instead):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

// An object address as an integer key: a later card can reuse a deleted token's address. Use getSerial().
TEST(SerialIdentityGuard, NoObjectAddressIsCastToAnIntegerKey)
{
    const auto sites = sitesOf(QRegularExpression(QStringLiteral(
        "reinterpret_cast\\s*<\\s*(const\\s+)?(quintptr|qulonglong|quint64|qintptr|qint64|uintptr_t|std::"
        "uintptr_t|size_t|std::size_t|qsizetype|unsigned\\s+long\\s+long)\\s*>")));
    QStringList bad;
    for (const QStringList &list : sites) {
        bad.append(list);
    }
    EXPECT_TRUE(bad.isEmpty()) << "object addresses cast to integer keys (use Server_Card::getSerial()):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

// An object address compared as identity: a later card can reuse a deleted source's address. Compare by serial through
// isEffectSource (server_effect_statics.cpp holds the one address fallback, for an entry with no serial yet).
TEST(SerialIdentityGuard, EffectStaticSourceCardIsNeverComparedByAddress)
{
    const auto sites = sitesOf(QRegularExpression(QStringLiteral("\\bsourceCard\\s*[!=]=")));
    QStringList bad;
    for (auto it = sites.constBegin(); it != sites.constEnd(); ++it) {
        if (it.key() != QLatin1String("server_effect_statics.cpp")) {
            bad.append(it.value());
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "sourceCard compared by address (use isEffectSource):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

// addEffectStatic reads the serial only from a source still in a live zone. A maker that holds the live host (a token
// that has since left, its trigger still waiting) must record the serial where it sets sourceCard.
TEST(SerialIdentityGuard, EveryMakerThatSetsSourceCardRecordsItsSerial)
{
    const QRegularExpression assign(QStringLiteral("\\bentry\\.sourceCard\\s*=\\s*([A-Za-z_]+)\\s*;"));
    QStringList bad;
    for (const QString &path : gameSources()) {
        const QString relative = QDir(gameDir()).relativeFilePath(path);
        const QStringList lines = codeLines(readFile(path));
        for (qsizetype i = 0; i < lines.size(); ++i) {
            if (!assign.match(lines.at(i)).hasMatch()) {
                continue;
            }
            bool recorded = false;
            for (qsizetype j = i; j < qMin(lines.size(), i + 6); ++j) {
                recorded = recorded || lines.at(j).contains(QStringLiteral("sourceSerial"));
            }
            if (!recorded) {
                bad.append(QStringLiteral("%1:%2: %3").arg(relative).arg(i + 1).arg(lines.at(i).trimmed()));
            }
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "entry.sourceCard set without entry.sourceSerial:\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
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

class RecordingUserInterface : public Server_AbstractUserInterface
{
public:
    RecordingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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

std::string tinyDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// A started two-player game with a token on player 0's battlefield; the token's record is made, then it is deleted.
class DeletedTokenSourceTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    RecordingUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        static int argc = 1; // deleteLater is only carried out while there is an application
        static char name[] = "serial_identity_guard_test";
        static char *argv[] = {name, nullptr};
        static QCoreApplication app(argc, argv);
        rng = &testRng;
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new RecordingUserInterface(&server, users[i]);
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
            cmd.set_deck(tinyDeck());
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

    Server_Card *makeToken()
    {
        Command_CreateToken cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_name("Test Token");
        cmd.set_pt("1/1");
        cmd.set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdCreateToken(cmd, rc, ges), Response::RespOk);
        return players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    }

    /// The token leaves the battlefield and is deleted for good.
    void deleteToken(Server_Card *token, QPointer<Server_Card> &gone)
    {
        gone = token;
        game->clearResolveHistory(); // no undo snapshot left to park the token
        Server_CardZone *from = token->getZone();
        CardToMove move;
        move.set_card_id(token->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, from, {&move}, players[0]->getZones().value(ZoneNames::EXILE), 0, 0),
                  Response::RespOk);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        ASSERT_TRUE(gone.isNull()) << "the token is really gone";
    }

    /// An effect whose source is @p token, with @p other's address standing in for a reused one once it is gone.
    EffectStatic entryFor(const Server_Card *token, const Server_Card *other)
    {
        EffectStatic entry;
        entry.controllerId = 0;
        entry.sourcePlayerId = 0;
        entry.sourceCardId = token->getId();
        entry.sourceCard = other; // a stale address that now belongs to another card
        entry.sourceSerial = token->getSerial();
        entry.sourceRecorded = true;
        entry.sourceObject = const_cast<Server_Card *>(token);
        return entry;
    }
};
} // namespace

// EffectStatic::sourceCard: a deleted token source is not found, and a card at its old address is not taken for it.
TEST_F(DeletedTokenSourceTest, EffectStaticSourceIsNotFoundOnceItsTokenIsDeleted)
{
    Server_Card *token = makeToken();
    Server_Card *other = makeToken();
    ASSERT_NE(token, nullptr);
    ASSERT_NE(other, nullptr);
    EffectStatic entry = entryFor(token, other);
    ASSERT_EQ(serverrules::findEffectSource(game, entry), token);
    ASSERT_TRUE(serverrules::isEffectSource(entry, token));
    EXPECT_FALSE(serverrules::isEffectSource(entry, other)) << "the stale address names a different card";

    QPointer<Server_Card> gone;
    deleteToken(token, gone);
    EXPECT_EQ(serverrules::findEffectSource(game, entry), nullptr) << "the card at the stale address is not the source";
    EXPECT_FALSE(serverrules::isEffectSource(entry, other));
    EXPECT_EQ(serverrules::effectSourceCard(game, entry), nullptr);
}

// exilelinks::hostStays: a link whose host token is deleted does not hold, even with another card at its address.
TEST_F(DeletedTokenSourceTest, AnExileLinkWhoseHostTokenIsDeletedDoesNotHold)
{
    Server_Card *token = makeToken();
    Server_Card *other = makeToken();
    EffectStatic link = entryFor(token, other);
    link.exileLink = true;
    link.sourceZoneChanges = token->getZoneChanges();
    EXPECT_TRUE(exilelinks::hostStays(game, link));

    QPointer<Server_Card> gone;
    deleteToken(token, gone);
    EXPECT_FALSE(exilelinks::hostStays(game, link));
}

// RememberedObject::card: a recorded card that is deleted is not found through the address another card now holds.
TEST_F(DeletedTokenSourceTest, ARememberedTokenThatIsDeletedIsNotFoundAtItsOldAddress)
{
    Server_Card *token = makeToken();
    Server_Card *other = makeToken();
    RememberedObject object = ::recordObject(token);
    object.card = other; // a stale address that now belongs to another card
    ASSERT_EQ(serverrules::rememberedCard(game, object), token);
    EXPECT_FALSE(serverrules::isRememberedCard(object, other));

    QPointer<Server_Card> gone;
    deleteToken(token, gone);
    EXPECT_EQ(serverrules::rememberedCard(game, object), nullptr);
    EXPECT_FALSE(serverrules::isRememberedCard(object, other));
}
