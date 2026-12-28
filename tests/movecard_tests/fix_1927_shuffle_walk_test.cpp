/** @file fix_1927_shuffle_walk_test.cpp
 *  @brief Library search: gate Shuffle on real origins and keep walking past a gated link (#1927).
 *         Uses made-up scripts only.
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

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace rules
{
// The search shape's support check (defined in effects/library_search.cpp, declared in effects/zone.cpp). It is
// called directly so the later-link walk behind Shuffle$ False is observed: checkChangeZone settles the final
// Shuffle/NoShuffle verdict afterwards.
QStringList
checkChangeZoneFromLibrary(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars);
} // namespace rules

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
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// A full support check of one ability: the reasons the support side reports for it.
QStringList linkReasons(const QString &text, const QMap<QString, QString> &svars = {})
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(text), false, &svars);
}

/// The search shape's own reasons (see the declaration above): a `Shuffle$ False` search reports there whether a
/// later link settles its shuffle.
QStringList searchReasons(const QString &text, const QMap<QString, QString> &svars)
{
    return rules::checkChangeZoneFromLibrary(rules::ScriptAbility::parse(text), false, &svars);
}

const QString kSearch = QStringLiteral("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | ");

class Fix1927ShuffleWalkTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

// #1927 (2): a gated link may be skipped, so its own shuffle does not count, but its SubAbility still runs: keep
// walking instead of stopping at the gate.
TEST_F(Fix1927ShuffleWalkTest, GatedLinkFollowedByARealShuffleIsSupported)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("GatedDraw"), QStringLiteral("DB$ Draw | Optional$ True | SubAbility$ RealShuffle")},
        {QStringLiteral("RealShuffle"), QStringLiteral("DB$ Shuffle")},
    };
    const QStringList reasons =
        searchReasons(kSearch + QStringLiteral("Shuffle$ False | SubAbility$ GatedDraw"), svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("zone:ChangeZone.Shuffle"))) << reasons.join(',').toStdString();
}

TEST_F(Fix1927ShuffleWalkTest, ConditionGatedLinkFollowedByARealShuffleIsSupported)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("GatedDraw"), QStringLiteral("DB$ Draw | ConditionCheckSVar$ X | SubAbility$ RealShuffle")},
        {QStringLiteral("X"), QStringLiteral("1")},
        {QStringLiteral("RealShuffle"), QStringLiteral("DB$ Shuffle")},
    };
    const QStringList reasons =
        searchReasons(kSearch + QStringLiteral("Shuffle$ False | SubAbility$ GatedDraw"), svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("zone:ChangeZone.Shuffle"))) << reasons.join(',').toStdString();
}

// The gated link's own shuffle is not a later shuffle: it may be skipped.
TEST_F(Fix1927ShuffleWalkTest, AGatedLinksOwnShuffleIsNotCounted)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("GatedShuffle"), QStringLiteral("DB$ Shuffle | Optional$ True | SubAbility$ Nothing")},
        {QStringLiteral("Nothing"), QStringLiteral("DB$ Nothing")},
    };
    const QStringList reasons =
        searchReasons(kSearch + QStringLiteral("Shuffle$ False | SubAbility$ GatedShuffle"), svars);
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZone.Shuffle"))) << reasons.join(',').toStdString();
}

// #1927 (3): only a shuffle of the searched library settles the search's shuffle.
TEST_F(Fix1927ShuffleWalkTest, LaterShuffleOfAnotherPlayersLibraryIsRefused)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("OtherShuffle"), QStringLiteral("DB$ Shuffle | Defined$ Opponent")},
    };
    const QStringList reasons =
        searchReasons(kSearch + QStringLiteral("Shuffle$ False | SubAbility$ OtherShuffle"), svars);
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:ChangeZone.Shuffle"))) << reasons.join(',').toStdString();
}

TEST_F(Fix1927ShuffleWalkTest, LaterShuffleOfTheSearchedPlayersLibraryIsSupported)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("TheirShuffle"), QStringLiteral("DB$ Shuffle | Defined$ Opponent")},
    };
    const QStringList reasons = searchReasons(
        QStringLiteral("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | DefinedPlayer$ "
                       "Opponent | Shuffle$ False | SubAbility$ TheirShuffle"),
        svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("zone:ChangeZone.Shuffle"))) << reasons.join(',').toStdString();
}

// #1927 (1): planCards shuffles a remembered permanent from the battlefield into a library since #2810 (Weeping
// Angel). A move to any other zone has nothing to shuffle, so the support check refuses it.
TEST_F(Fix1927ShuffleWalkTest, RememberedPermanentLeavingTheBattlefieldShufflesOnlyIntoALibrary)
{
    const QStringList library = linkReasons(
        QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Library | "
                       "Shuffle$ True"));
    EXPECT_FALSE(library.contains(QStringLiteral("param:ChangeZone.Shuffle"))) << library.join(',').toStdString();
    const QStringList hand =
        linkReasons(QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Hand | "
                                   "Shuffle$ True"));
    EXPECT_TRUE(hand.contains(QStringLiteral("param:ChangeZone.Shuffle"))) << hand.join(',').toStdString();
}

// Hand and exile are shuffled from as well.
TEST_F(Fix1927ShuffleWalkTest, RememberedCardsFromHandOrExileShuffleIntoALibrary)
{
    for (const char *origin : {"Hand", "Exile"}) {
        const QStringList reasons =
            linkReasons(QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ %1 | Destination$ Library | "
                                       "Shuffle$ True")
                            .arg(QLatin1String(origin)));
        EXPECT_FALSE(reasons.contains(QStringLiteral("param:ChangeZone.Shuffle")))
            << origin << ' ' << reasons.join(',').toStdString();
    }
}

// A targeted card leaving the battlefield is really shuffled in by planMove, so it stays automated.
TEST_F(Fix1927ShuffleWalkTest, TargetedBattlefieldMoveIntoALibraryShuffles)
{
    const QStringList reasons = linkReasons(
        QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Library | Shuffle$ True"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ChangeZone.Shuffle"))) << reasons.join(',').toStdString();
}

} // namespace
