/** @file gap_log_test.cpp
 *  @brief GAP-LOG: the per-game record of places automation fell back to manual, with real Forge scripts
 *         (FORGE_CARDSFOLDER), the automation-off rule, dedupe and the game-end / shutdown flush.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QTemporaryDir>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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

class GapServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    gaplog::GapSink *sink = nullptr;
    QByteArray salt = QByteArrayLiteral("0123456789abcdef0123456789abcdef");
    QByteArray getGapSalt() const override
    {
        return salt;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
    gaplog::GapSink *getGapSink() const override
    {
        return sink;
    }
};

// Chaos Warp, Teferi's Protection, Chandra's Ignition and Warp World are automated now; Shahrazad (a subgame) and
// Word of Command (playing another player's card) keep unsupported shapes.
const char *kRealCards[] = {"s/shahrazad.txt", "w/word_of_command.txt"};
const char *kRealNames[] = {"Shahrazad", "Word of Command"}; // each still has an unsupported shape

// The second name holds the first, and both hold a card's name.
const char *kPlayerNames[] = {"Forest Fan", "Forest Fan Two"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : kRealNames) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GapLogTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    GapServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    bool haveCards = false;

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(kPlayerNames[i]);
            users[i].set_id(i + 1);
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
        if (folder.isEmpty()) {
            return;
        }
        haveCards = true;
        for (const char *path : kRealCards) {
            QFile file(QString::fromLocal8Bit(folder) + QLatin1Char('/') + QLatin1String(path));
            ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
            server.library.addScript(QString::fromLatin1(path), QString::fromUtf8(file.readAll()));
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

    void startGame(bool automate)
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
                          .commanderRules = false,
                          .automateCardEffects = automate};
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

    /// Casts the card called @p name (hand or library -> stack) and resolves it.
    void castAndResolve(const QString &name)
    {
        Server_Player *p = players[0];
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *z = p->getZones().value(from);
            const QList<Server_Card *> cards = z->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                ASSERT_EQ(p->moveCard(ges, z, {&move}, p->getZones().value(ZoneNames::STACK), 0, 0), Response::RespOk);
                if (game->getPendingResolve()) {
                    GameEventStorage closing;
                    game->closePrompt(Event_PromptClosed::SUPERSEDED, QStringLiteral("next spell"), closing);
                }
                Server_Card *spell = nullptr;
                for (Server_Card *c : p->getZones().value(ZoneNames::STACK)->getCards()) {
                    if (c->getName() == name) {
                        spell = c;
                    }
                }
                ASSERT_NE(spell, nullptr);
                Command_ResolveCard cmd;
                cmd.set_card_id(spell->getId());
                ResponseContainer rc(0);
                GameEventStorage ges2;
                p->cmdResolveCard(cmd, rc, ges2);
                return;
            }
        }
        FAIL() << "no " << name.toStdString();
    }

    QStringList reasonsOf(const QString &name)
    {
        QStringList reasons;
        const auto script = server.library.find(name).script;
        if (!script) {
            return reasons;
        }
        const rules::FaceSupport support = rules::checkSupport(script->faces.first());
        reasons = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            reasons += a.reasons;
        }
        return reasons;
    }
};

TEST_F(GapLogTest, RealCardsRecordTheirUnsupportedShapes)
{
    if (!haveCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    startGame(true);
    for (const char *name : kRealNames) {
        const QStringList expected = reasonsOf(QString::fromLatin1(name));
        ASSERT_FALSE(expected.isEmpty()) << name << " is expected to have an unsupported shape";
        castAndResolve(QString::fromLatin1(name));
    }
    const gaplog::GapReport report = game->gapRecorder().snapshot();
    int withRecords = 0;
    for (const char *name : kRealNames) {
        const QStringList expected = reasonsOf(QString::fromLatin1(name));
        int found = 0;
        for (const gaplog::GapRecord &g : report.gaps) {
            if (g.card != QLatin1String(name)) {
                continue;
            }
            ++found;
            EXPECT_GE(g.count, 1);
            EXPECT_FALSE(g.code.isEmpty());
            EXPECT_TRUE(expected.contains(g.code) || g.code.startsWith(QLatin1String("refused:")) ||
                        g.code.startsWith(QLatin1String("valid:")))
                << name << " " << g.code.toStdString();
        }
        withRecords += found > 0 ? 1 : 0;
        if (QLatin1String(name) == QLatin1String("Shahrazad")) {
            EXPECT_GE(found, 1) << name;
        }
    }
    EXPECT_GE(withRecords, 2);
    // Players are never named in a record.
    const QByteArray json = gaplog::FileGapSink::toJson(report);
    EXPECT_FALSE(json.contains(kPlayerNames[0]));
}

TEST_F(GapLogTest, PlayerNamesInTheDetailAreReplaced)
{
    startGame(true);
    int calls = 0;
    const auto detailOf = [&](const QString &card, const QString &detail) {
        // A new ability each time, so that no two calls are merged into one record.
        gaplog::recordGap(game, QStringLiteral("refused:resolve"), card, QString::number(++calls), {}, detail);
        return game->gapRecorder().snapshot().gaps.last().detail.toStdString();
    };
    const QString first = QString::fromLatin1(kPlayerNames[0]);
    const QString second = QString::fromLatin1(kPlayerNames[1]);
    EXPECT_EQ(detailOf(QStringLiteral("X"), QStringLiteral("%1 has no poison counter").arg(first)),
              "PLAYER has no poison counter");
    EXPECT_EQ(detailOf(QStringLiteral("X"), QStringLiteral("a card in %1's hand, not %2's").arg(second, first)),
              "a card in PLAYER's hand, not PLAYER's");
    // A card's name inside a player's name doesn't leave the rest of that name behind, nor the other way round.
    EXPECT_EQ(detailOf(QStringLiteral("Forest"), QStringLiteral("%1 can't tap Forest").arg(second)),
              "PLAYER can't tap CARDNAME");
    EXPECT_EQ(detailOf(QStringLiteral("Forest Fan Club"), QStringLiteral("%1 can't tap Forest Fan Club").arg(first)),
              "PLAYER can't tap CARDNAME");
    // Only whole words are names.
    EXPECT_EQ(detailOf(QStringLiteral("X"), QStringLiteral("Forest Fans.YouCtrl")), "Forest Fans.YouCtrl");
}

TEST_F(GapLogTest, AutomationOffRecordsNothing)
{
    if (!haveCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    startGame(false);
    castAndResolve(QStringLiteral("Shahrazad"));
    EXPECT_TRUE(game->gapRecorder().empty());
    gaplog::recordGap(game, QStringLiteral("expr:Draw.NumCards"), QStringLiteral("X"));
    EXPECT_TRUE(game->gapRecorder().empty());
}

TEST_F(GapLogTest, RecordWithoutACardIsNotWrittenAndTheScopeNamesIt)
{
    startGame(true);
    gaplog::recordGap(game, QStringLiteral("valid:unknown"), QString());
    EXPECT_TRUE(game->gapRecorder().empty()) << "a record without a card cannot be acted on";
    {
        gaplog::GapScope scope(game, QStringLiteral("Some Card"), QStringLiteral("A:0"));
        gaplog::recordGap(game, QStringLiteral("valid:unknown"), QString(), {}, {}, QStringLiteral("Card.NoSuchWord"));
    }
    const gaplog::GapReport report = game->gapRecorder().snapshot();
    ASSERT_EQ(report.gaps.size(), 1);
    EXPECT_EQ(report.gaps[0].card, QStringLiteral("Some Card"));
    EXPECT_EQ(report.gaps[0].ability, QStringLiteral("A:0"));
    EXPECT_EQ(report.gaps[0].detail, QStringLiteral("Card.NoSuchWord"));
}

TEST(GapRecorderTest, DedupesByCodeCardAndAbilityWithACount)
{
    gaplog::GapRecorder recorder;
    gaplog::GapRecord a;
    a.code = QStringLiteral("expr:Draw.NumCards");
    a.card = QStringLiteral("Some Card");
    a.ability = QStringLiteral("A:0");
    recorder.record(a);
    recorder.record(a);
    gaplog::GapRecord b = a;
    b.ability = QStringLiteral("A:1");
    recorder.record(b);
    const gaplog::GapReport report = recorder.snapshot();
    ASSERT_EQ(report.gaps.size(), 2);
    EXPECT_EQ(report.gaps[0].count, 2);
    EXPECT_EQ(report.gaps[1].count, 1);
}

TEST(GapRecorderTest, FileSinkWritesOneWellFormedFileAndFlushClears)
{
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    gaplog::FileGapSink sink(tmp.filePath(QStringLiteral("gaps")));
    gaplog::GapRecorder recorder;
    EXPECT_FALSE(recorder.flush(&sink, QStringLiteral("ended"))); // nothing recorded: no file
    gaplog::GapRecord a;
    a.code = QStringLiteral("param:ChangeZone.Shuffle");
    a.card = QStringLiteral("Some Card");
    a.ability = QStringLiteral("SP");
    a.phase = 3;
    recorder.record(a);
    EXPECT_TRUE(recorder.flush(&sink, QStringLiteral("ended")));
    EXPECT_TRUE(recorder.empty());
    const QStringList files = QDir(tmp.filePath(QStringLiteral("gaps"))).entryList(QDir::Files);
    ASSERT_EQ(files.size(), 1);
    EXPECT_TRUE(files[0].endsWith(QLatin1String(".json")));
    QFile file(QDir(tmp.filePath(QStringLiteral("gaps"))).filePath(files[0]));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    EXPECT_EQ(root.value(QStringLiteral("end_reason")).toString(), QStringLiteral("ended"));
    EXPECT_TRUE(root.value(QStringLiteral("automation")).toBool());
    const QJsonArray gaps = root.value(QStringLiteral("gaps")).toArray();
    ASSERT_EQ(gaps.size(), 1);
    const QJsonObject g = gaps[0].toObject();
    EXPECT_EQ(g.value(QStringLiteral("code")).toString(), a.code);
    EXPECT_EQ(g.value(QStringLiteral("card")).toString(), a.card);
    EXPECT_EQ(g.value(QStringLiteral("count")).toInt(), 1);
}

TEST_F(GapLogTest, GapsCarryDeckKeyPlayerKeyAndPlayerCount)
{
    if (!haveCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    startGame(true);
    gaplog::recordGap(game, QStringLiteral("expr:Draw.NumCards"), QStringLiteral("Shahrazad"), QStringLiteral("SP"));
    gaplog::recordGap(game, QStringLiteral("expr:Draw.NumCards"), QStringLiteral("No Such Card"), QStringLiteral("SP"));
    const gaplog::GapReport report = game->gapRecorder().snapshot();
    EXPECT_EQ(report.players, 2);
    ASSERT_EQ(report.gaps.size(), 2);
    const gaplog::GapRecord &known = report.gaps[0];
    EXPECT_EQ(known.deckKey, players[0]->getDeckList()->getDeckHash()); // active player's deck; no name in it
    EXPECT_EQ(known.playerKey.size(), 16);
    EXPECT_EQ(known.playerKey, gaplog::playerKeyFor(server.salt, users[game->getActivePlayer()].id(), QString()));
    EXPECT_NE(gaplog::playerKeyFor(server.salt, 1, QString()), gaplog::playerKeyFor(server.salt, 2, QString()));
    EXPECT_NE(gaplog::playerKeyFor(server.salt, 1, QString()),
              gaplog::playerKeyFor(QByteArray("other-salt-other-salt"), 1, QString()));
    EXPECT_TRUE(report.gaps[1].deckKey.isEmpty() && report.gaps[1].playerKey.isEmpty()); // card in nobody's deck
    const QByteArray json = gaplog::FileGapSink::toJson(report);
    EXPECT_TRUE(json.contains("\"deck_key\"") && json.contains("\"player_key\"") && json.contains("\"players\": 2"));
    server.salt.clear(); // no salt: no player key, deck key still there
    EXPECT_TRUE(game->gapRecorder().snapshot().gaps[0].playerKey.size() == 16); // already recorded entries keep theirs
    gaplog::recordGap(game, QStringLiteral("x:y"), QStringLiteral("Forest"));
    EXPECT_TRUE(game->gapRecorder().snapshot().gaps.last().playerKey.isEmpty());
}

TEST(GapSaltTest, SaltIsCreatedOnceAndReused)
{
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    const QString path = tmp.filePath(QStringLiteral("gap_salt"));
    const QByteArray first = gaplog::loadOrCreateSalt(path);
    EXPECT_GE(first.size(), 16);
    EXPECT_EQ(gaplog::loadOrCreateSalt(path), first);
}

TEST_F(GapLogTest, LiveGameFlushesOnShutdown)
{
    if (!haveCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    QTemporaryDir tmp;
    ASSERT_TRUE(tmp.isValid());
    gaplog::FileGapSink sink(tmp.path());
    server.sink = &sink;
    startGame(true);
    gaplog::recordGap(game, QStringLiteral("expr:Draw.NumCards"), QStringLiteral("Some Card"), QStringLiteral("A:0"));
    delete game; // server shutdown with a live game
    game = nullptr;
    const QStringList files = QDir(tmp.path()).entryList(QStringList() << QStringLiteral("*.json"), QDir::Files);
    ASSERT_EQ(files.size(), 1);
    QFile file(QDir(tmp.path()).filePath(files[0]));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_EQ(QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("end_reason")).toString(),
              QStringLiteral("shutdown"));
}

TEST(GapRecorderTest, LiveFlushDeduplicatesAcrossBatchesAndResetsOnEnded)
{
    struct RecordingSink : gaplog::GapSink
    {
        QList<gaplog::GapReport> reports;
        void submit(const gaplog::GapReport &report) override
        {
            reports.append(report);
        }
    };
    RecordingSink sink;
    gaplog::GapRecorder recorder;

    gaplog::GapRecord a;
    a.code = QStringLiteral("expr:Draw.NumCards");
    a.card = QStringLiteral("Card A");
    a.ability = QStringLiteral("A:0");
    recorder.record(a);
    recorder.record(a);
    EXPECT_TRUE(recorder.flush(&sink, QStringLiteral("live")));
    EXPECT_TRUE(recorder.empty());

    // Repeat of already-flushed gap still increments total() without queuing another item.
    recorder.record(a);
    EXPECT_EQ(recorder.total(), 3);
    EXPECT_TRUE(recorder.empty());
    EXPECT_FALSE(recorder.flush(&sink, QStringLiteral("live")));

    // New distinct gap during the same game emits on the next live flush.
    gaplog::GapRecord b;
    b.code = QStringLiteral("targets:many");
    b.card = QStringLiteral("Card B");
    b.ability = QStringLiteral("SP");
    recorder.record(b);
    EXPECT_TRUE(recorder.flush(&sink, QStringLiteral("live")));

    // Ending the game with no pending records emits nothing, and resets flushedIds for a rematch.
    EXPECT_FALSE(recorder.flush(&sink, QStringLiteral("ended")));
    recorder.record(a);
    EXPECT_FALSE(recorder.empty());
    EXPECT_TRUE(recorder.flush(&sink, QStringLiteral("ended")));

    ASSERT_EQ(sink.reports.size(), 3);
    EXPECT_EQ(sink.reports[0].endReason, QStringLiteral("live"));
    ASSERT_EQ(sink.reports[0].gaps.size(), 1);
    EXPECT_EQ(sink.reports[0].gaps[0].count, 2);
    EXPECT_EQ(sink.reports[1].endReason, QStringLiteral("live"));
    ASSERT_EQ(sink.reports[1].gaps.size(), 1);
    EXPECT_EQ(sink.reports[1].gaps[0].card, QStringLiteral("Card B"));
    EXPECT_EQ(sink.reports[2].endReason, QStringLiteral("ended"));
    ASSERT_EQ(sink.reports[2].gaps.size(), 1);
    EXPECT_EQ(sink.reports[2].gaps[0].card, QStringLiteral("Card A"));
}

} // namespace
