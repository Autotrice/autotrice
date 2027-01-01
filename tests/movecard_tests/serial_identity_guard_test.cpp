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
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_trigger_offers.h"
#include "movecard_test_fixture.h"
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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

// #4804 (CR 607.2a): who exiled a card is judged in one place, serverrules::readsExiledWithRecord. A reader that tests
// `exiledWith` itself would mix up what a permanent exiled as a copy and what its own abilities exiled.
TEST(SerialIdentityGuard, ExiledWithRecordsAreReadThroughTheSharedMatcher)
{
    const QMap<QString, int> allowed = {
        {QStringLiteral("server_exiled_with.cpp"), 1},   // the matcher
        {QStringLiteral("server_rules_support.cpp"), 1}, // lastExilingObject: which object it last was, not which cards
        {QStringLiteral("server_game.cpp"), 3},          // prunes and restamps every record, whoever reads it
        {QStringLiteral("server_exile_by.cpp"), 1},      // tells clients which permanent holds a card
        {QStringLiteral("effects/play_handler.cpp"), 2}, // keeps a cast card's record and puts it back on undo
    };
    // `board.exiledWith` is a count's list of cards, filled from the matcher; `= true` is a writer.
    const auto sites = sitesOf(QRegularExpression(QStringLiteral("(?:(?<!board)\\.|->)exiledWith\\b(?!\\s*=[^=])")));
    for (auto it = sites.constBegin(); it != sites.constEnd(); ++it) {
        EXPECT_LE(it.value().size(), allowed.value(it.key(), 0))
            << "use serverrules::exiledWithCards / exiledWithHost:\n"
            << it.value().join(QLatin1Char('\n')).toStdString();
    }
    EXPECT_TRUE(sites.contains(QStringLiteral("server_exiled_with.cpp"))) << "the scan finds the matcher itself";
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
    const QRegularExpression assign(QStringLiteral("\\bentry\\.sourceCard\\s*=(?!=)"));
    QStringList bad;
    for (const QString &path : gameSources()) {
        const QString relative = QDir(gameDir()).relativeFilePath(path);
        const QStringList lines = codeLines(readFile(path));
        for (qsizetype i = 0; i < lines.size(); ++i) {
            if (!assign.match(lines.at(i)).hasMatch()) {
                continue;
            }
            bool recorded = false;
            for (qsizetype j = i; j < qMin(lines.size(), i + 8); ++j) {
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
/// The code lines of `struct @p name { ... }` in @p header (nested structs included); empty when it is not found.
QStringList structBody(const QString &header, const QString &name)
{
    const QStringList lines = codeLines(readFile(QDir(gameDir()).filePath(header)));
    const QRegularExpression opening(QStringLiteral("^\\s*struct\\s+%1\\s*$").arg(name));
    QStringList body;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (!opening.match(lines.at(i)).hasMatch()) {
            continue;
        }
        int depth = 0;
        bool opened = false;
        for (qsizetype j = i + 1; j < lines.size(); ++j) {
            depth += lines.at(j).count(QLatin1Char('{')) - lines.at(j).count(QLatin1Char('}'));
            opened = opened || lines.at(j).contains(QLatin1Char('{'));
            body.append(lines.at(j));
            if (opened && depth <= 0) {
                return body;
            }
        }
    }
    return body;
}
} // namespace

// #4660: a record that lives across commands holds its cards by serial (or by a QPointer that goes null when the card
// is deleted), never by a raw Server_Card pointer: a token is deleted once it leaves (CR 111.7, CR 400.7) and another
// card can be made at its address.
TEST(SerialIdentityGuard, NoRecordHeldAcrossCommandsKeepsARawCardPointer)
{
    struct Record
    {
        QString header;
        QString name;
        QStringList allowedFields; ///< raw pointers kept as a hint only, every read resolving by serial
    };
    const QList<Record> records = {
        {QStringLiteral("server_card_effects.h"), QStringLiteral("EndOfTurnBuff"), {}},
        {QStringLiteral("server_card_effects.h"), QStringLiteral("ResolveSnapshotCard"), {}},
        {QStringLiteral("server_play_permissions.h"), QStringLiteral("PlayPermission"), {}},
        {QStringLiteral("server_trigger_offers.h"), QStringLiteral("TriggerEvent"), {}},
        {QStringLiteral("server_trigger_offers.h"), QStringLiteral("ZoneBatchCard"), {}},
        {QStringLiteral("resolve_pause.h"), QStringLiteral("PausedResolve"), {}},
        {QStringLiteral("resolve_pause.h"), QStringLiteral("PauseResumeState"), {}},
        {QStringLiteral("server_game.h"), QStringLiteral("EndStepDuty"), {}},
        {QStringLiteral("server_game_rules_state.h"), QStringLiteral("IgnoredEffect"), {}},
        {QStringLiteral("server_player.h"), QStringLiteral("MiracleCast"), {}},
        // A hint while no serial is recorded: rememberedCard / isRememberedCard resolve by serial (see the tests
        // below).
        {QStringLiteral("remembered_object.h"), QStringLiteral("RememberedObject"), {QStringLiteral("card")}},
        // A hint while no serial is recorded: findEffectSource / isEffectSource resolve by serial (see above).
        {QStringLiteral("server_effect_statics.h"), QStringLiteral("EffectStatic"), {QStringLiteral("sourceCard")}},
    };
    const QRegularExpression rawField(
        QStringLiteral("^\\s*(const\\s+)?Server_Card\\s*(const\\s*)?\\*\\s*(const\\s+)?([A-Za-z_]\\w*)\\s*(=[^;]*)?;"));
    QStringList bad;
    for (const Record &record : records) {
        const QStringList body = structBody(record.header, record.name);
        EXPECT_FALSE(body.isEmpty()) << "struct " << record.name.toStdString() << " not found in "
                                     << record.header.toStdString();
        for (const QString &line : body) {
            const auto match = rawField.match(line);
            if (match.hasMatch() && !record.allowedFields.contains(match.captured(4))) {
                bad.append(QStringLiteral("%1 %2: %3").arg(record.header, record.name, line.trimmed()));
            }
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "raw Server_Card pointers in records kept across commands (hold the serial, or a "
                                  "QPointer<QObject>, instead):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

// #4660: SbaState is kept by Server_Game between commands. Its card memory is keyed by Server_Card::getSerial(), never
// by address. ptUncertain is the one address set left: recomputeStatics refills it on every pass (see the PR notes).
TEST(SerialIdentityGuard, SbaStateKeysItsCardMemoryBySerial)
{
    const QStringList body = structBody(QStringLiteral("server_sba.h"), QStringLiteral("SbaState"));
    ASSERT_FALSE(body.isEmpty());
    QStringList bad;
    for (const QString &line : body) {
        if (line.contains(QStringLiteral("Server_Card")) && !line.contains(QStringLiteral("ptUncertain"))) {
            bad.append(line.trimmed());
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "SbaState keys cards by address (use Server_Card::getSerial()):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

// #4660: Server_Player's commander records name the card by Server_Card::getSerial() (CR 903.3: a commander keeps its
// identity across zone changes), never by address.
TEST(SerialIdentityGuard, ServerPlayerKeysItsCommandersBySerial)
{
    const QStringList lines = codeLines(readFile(QDir(gameDir()).filePath(QStringLiteral("server_player.h"))));
    const QRegularExpression member(
        QStringLiteral("^\\s*(QList|QMap|QSet|QHash)<[^;]*>\\s+(commanders|commanderTaxCounters|"
                       "commanderDamageCounters)\\s*;"));
    int found = 0;
    QStringList bad;
    for (const QString &line : lines) {
        if (member.match(line).hasMatch()) {
            ++found;
            if (line.contains(QStringLiteral("Server_Card"))) {
                bad.append(line.trimmed());
            }
        }
    }
    EXPECT_EQ(found, 3)
        << "commanders, commanderTaxCounters and commanderDamageCounters are declared in server_player.h";
    EXPECT_TRUE(bad.isEmpty()) << "commander records keyed by address (use Server_Card::getSerial()):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

namespace
{
/// One function of a source: its first line number and its code lines, split at lines that open at column 0.
struct SourceFunction
{
    qsizetype firstLine = 0;
    QStringList lines;
};

QList<SourceFunction> functionsOf(const QStringList &lines)
{
    QList<SourceFunction> functions;
    SourceFunction current;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (lines.at(i).startsWith(QLatin1Char('{')) && !current.lines.isEmpty()) {
            functions.append(current);
            current = {i - 1, {lines.at(i - 1)}};
        }
        current.lines.append(lines.at(i));
    }
    functions.append(current);
    return functions;
}
} // namespace

// #4673 (CR 702.165a backup): card ids start at 0 for every player, so a QSet<int> / QHash<int,...> of card ids filled
// while walking every player's cards treats two players' cards with the same id as one card. A container of card ids
// declared above a loop over every player (in the same function) must hold cards (or serials) instead, or be listed
// here with the reason it only ever holds one player's cards.
TEST(SerialIdentityGuard, NoCardIdSetSpansEveryPlayer)
{
    // file|name: why the container holds one player's cards only.
    const QMap<QString, QString> allowed = {
        {QStringLiteral("server_game.cpp|shown"), QStringLiteral("declared inside the per-owner loop")},
        {QStringLiteral("server_mana.cpp|tappedForCost"), QStringLiteral("the paying player's own permanents")},
        {QStringLiteral("server_mana.cpp|tappedForMana"), QStringLiteral("convoke picks of the paying player")},
        {QStringLiteral("server_mana.cpp|tapIds"), QStringLiteral("the player's own permanents")},
        {QStringLiteral("server_mana.cpp|beholdInHand"), QStringLiteral("the player's own hand and battlefield")},
        {QStringLiteral("effects/zone_handler.cpp|taken"), QStringLiteral("the caster's own zones (craft)")},
        {QStringLiteral("effects/tap_untap_handler.cpp|powerOf"),
         QStringLiteral("the caster's own battlefield (station); the file's other loops are separate functions")},
    };
    const QRegularExpression declaration(QStringLiteral(
        "\\b(QSet\\s*<\\s*int\\s*>|QHash\\s*<\\s*int\\s*,[^;]*>|QMap\\s*<\\s*int\\s*,[^;]*>)\\s+([A-Za-z_]"
        "\\w*)\\s*[;={(]"));
    const QRegularExpression everyPlayer(
        QStringLiteral("\\bfor\\s*\\(.*:\\s*(serverrules::)?(livePlayers|permanentsInPlay)\\s*\\(|\\bfor\\s*\\(.*:\\s*("
                       "game|this|g)?(->)?getPlayers\\s*\\(\\s*\\)|\\bfor\\s*\\(.*:\\s*players\\b"));
    QStringList bad;
    for (const QString &path : gameSources()) {
        if (!path.endsWith(QStringLiteral(".cpp"))) {
            continue;
        }
        const QString relative = QDir(gameDir()).relativeFilePath(path);
        for (const SourceFunction &function : functionsOf(codeLines(readFile(path)))) {
            for (qsizetype i = 0; i < function.lines.size(); ++i) {
                const auto match = declaration.match(function.lines.at(i));
                if (!match.hasMatch()) {
                    continue;
                }
                const QString name = match.captured(2);
                const QRegularExpression usedWithId(
                    QStringLiteral("\\b%1\\s*(\\.|->)\\s*(insert|contains|remove|value|operator\\[\\])\\s*\\([^)]*->"
                                   "getId\\(\\)|\\b%1\\s*\\[[^\\]]*->getId\\(\\)")
                        .arg(QRegularExpression::escape(name)));
                bool loops = false;
                bool ids = false;
                for (qsizetype j = i + 1; j < function.lines.size(); ++j) {
                    loops = loops || everyPlayer.match(function.lines.at(j)).hasMatch();
                    ids = ids || usedWithId.match(function.lines.at(j)).hasMatch();
                }
                if (loops && ids && !allowed.contains(relative + QLatin1Char('|') + name)) {
                    bad.append(QStringLiteral("%1:%2: %3")
                                   .arg(relative)
                                   .arg(function.firstLine + i + 1)
                                   .arg(function.lines.at(i).trimmed()));
                }
            }
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "a container of per-player card ids filled across every player (hold the cards, as "
                                  "#4673 did, or list it with its reason):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

namespace
{

using movecard_test::LowestRng;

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

using movecard_test::ScriptedServer;

std::string tinyDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// A started two-player game with a token on player 0's battlefield; the token's record is made, then it is deleted.
class DeletedTokenSourceTest
    : public movecard_test::MoveCardTestBase<2, LowestRng, RecordingUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        static int argc = 1; // deleteLater is only carried out while there is an application
        static char name[] = "serial_identity_guard_test";
        static char *argv[] = {name, nullptr};
        static QCoreApplication app(argc, argv);
        MoveCardTestBase::SetUp();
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

// Server_Player commander records: a commander that is deleted leaves nothing for a card made at its address to pick
// up.
TEST_F(DeletedTokenSourceTest, ACardAtADeletedCommandersAddressIsNotACommander)
{
    Server_Card *token = makeToken();
    ASSERT_NE(token, nullptr);
    players[0]->registerCommander(token, nullptr, true);
    ASSERT_TRUE(players[0]->ownsCommander(token));
    ASSERT_NE(players[0]->getCommanderTaxCounterId(token), -1);
    ASSERT_NE(players[1]->getCommanderDamageCounterId(token), -1);
    ASSERT_EQ(players[0]->getCommanders().size(), 1);

    Server_Card *const oldAddress = token;
    QPointer<Server_Card> gone;
    deleteToken(token, gone);
    EXPECT_TRUE(players[0]->getCommanders().isEmpty()) << "a deleted commander is not listed";

    // Make cards until one lands at the freed address (the allocator usually hands it back at once).
    QList<Server_Card *> made;
    Server_Card *reused = nullptr;
    for (int i = 0; i < 64 && !reused; ++i) {
        made.append(makeToken());
        reused = made.last() == oldAddress ? made.last() : nullptr;
    }
    for (const Server_Card *card : std::as_const(made)) {
        EXPECT_FALSE(players[0]->ownsCommander(card));
        EXPECT_EQ(players[0]->getCommanderTaxCounterId(card), -1);
        EXPECT_EQ(players[1]->getCommanderDamageCounterId(card), -1);
        EXPECT_FALSE(players[0]->getCommanders().contains(card));
    }
    if (!reused) {
        GTEST_LOG_(INFO) << "the freed address was not handed out again; only the serial checks ran";
    }
}

// CR 903.3: a commander merged under another creature (mutate) is out of every zone but still the
// commander, so it stays listed and keeps its damage counter.
TEST_F(DeletedTokenSourceTest, AMutatedUnderCommanderIsStillACommander)
{
    Server_Card *host = makeToken();
    Server_Card *under = makeToken();
    players[0]->registerCommander(under, nullptr, true);
    ASSERT_EQ(players[0]->getCommanders().size(), 1);

    under->getZone()->removeCard(under);
    host->appendMergedCard(under);

    const QList<const Server_Card *> commanders = players[0]->getCommanders();
    EXPECT_EQ(commanders.size(), 1) << "a commander out of every zone drops out of getCommanders()";
    EXPECT_TRUE(commanders.contains(under));
    EXPECT_NE(players[1]->getCommanderDamageCounterId(under), -1);
    EXPECT_TRUE(players[0]->ownsCommander(under));
    EXPECT_EQ(serverrules::findCardBySerial(game, under->getSerial()), nullptr)
        << "a merged component is in no zone, so the zone lookup must not return it";
    EXPECT_EQ(serverrules::findCommanderBySerial(game, under->getSerial()), under);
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

// EndStepDuty: a duty names its permanent by serial and a QPointer (CR 400.7). Forgetting another card leaves it alone;
// the token leaving drops it, and nothing is left that names the deleted token.
TEST_F(DeletedTokenSourceTest, AnEndStepDutyForADeletedTokenNamesNoCard)
{
    Server_Card *token = makeToken();
    Server_Card *other = makeToken();
    const quintptr serial = token->getSerial();
    EndStepDuty duty;
    duty.playerId = 0;
    duty.cardId = token->getId();
    duty.setCard(token);
    game->addEndStepDuty(duty);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().cardSerial, serial);
    EXPECT_EQ(game->getEndStepDuties().first().object.data(), token);

    game->forgetEndStepDutiesOf(other);
    EXPECT_EQ(game->getEndStepDuties().size(), 1) << "another card is not the duty's permanent";

    QPointer<Server_Card> gone;
    deleteToken(token, gone);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty()) << "the permanent left: its duty is gone (CR 400.7)";
    EXPECT_EQ(serverrules::findCardBySerial(game, serial), nullptr);
}

// IgnoredEffect (IgnoreEffectCost$): the paid ignore names its source by serial, so another card is never taken for it.
TEST_F(DeletedTokenSourceTest, AnIgnoredEffectNamesItsSourceBySerial)
{
    Server_Card *token = makeToken();
    Server_Card *other = makeToken();
    game->ignoreEffect(1, token);
    EXPECT_TRUE(game->ignoresEffect(1, token));
    EXPECT_FALSE(game->ignoresEffect(1, other));

    QPointer<Server_Card> gone;
    deleteToken(token, gone);
    EXPECT_FALSE(game->ignoresEffect(1, other));
}
