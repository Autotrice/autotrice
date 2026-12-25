/** @file t8_676_readers_of_remembered_and_sacrificed_objects_test.cpp
 *  @brief Readers of sacrificed, remembered and collected objects (t8-676): the real Forge scripts parse fully.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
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
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"ward", "Name:Test Ward\nManaCost:W\nTypes:Enchantment\n"},
    // Break the Spell's chain: the draw reads what the destroyed permanent was.
    {"shatter", "Name:Test Shatter\nManaCost:W\nTypes:Instant\n"
                "A:SP$ Destroy | ValidTgts$ Enchantment | RememberLKI$ True | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | ConditionDefined$ RememberedLKI | ConditionPresent$ "
                "Permanent.YouCtrl,Card.token | ConditionCompare$ EQ1 | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Demonic Junker's gate on a creature.
    {"junk", "Name:Test Junk\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ Destroy | ValidTgts$ Creature | RememberLKI$ True | SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 2 | ConditionDefined$ RememberedLKI | "
             "ConditionPresent$ Creature.YouCtrl | ConditionCompare$ GE1 | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[path, text] : kScripts) {
        const QString name = QString(text).section('\n', 0, 0).section(':', 1);
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ReadersTest : public ::testing::Test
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
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

QStringList reasonsOf(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    if (!f.open(QIODevice::ReadOnly)) {
        return {"unreadable " + file};
    }
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(f.readAll()));
    QStringList out;
    for (const auto &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        out << support.vetoReasons;
        for (const auto &ability : support.abilities) {
            out << ability.reasons;
        }
        for (const auto &line : support.keywordLines) {
            out << line.reasons;
        }
    }
    return out;
}

/// A target card of the slice and the reasons that still keep it manual ("" once it parses fully).
struct SliceCard
{
    const char *file;
    const char *stillBlockedBy;
};

class RealScriptParse : public ::testing::TestWithParam<SliceCard>
{
};

TEST_P(RealScriptParse, ReportsWhatStillBlocksIt)
{
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(reasonsOf(GetParam().file).join(", ").toStdString(), GetParam().stillBlockedBy);
}

INSTANTIATE_TEST_SUITE_P(T8676,
                         RealScriptParse,
                         ::testing::Values(SliceCard{"b/break_the_spell.txt", ""},
                                           SliceCard{"c/crimestopper_sprite.txt", "defined:CastSA>Collected"},
                                           SliceCard{"d/demonic_junker.txt", ""},
                                           SliceCard{"f/foundry_helix.txt", ""},
                                           SliceCard{"h/hellish_sideswipe.txt", ""},
                                           SliceCard{"l/lethal_throwdown.txt", ""},
                                           SliceCard{"s/splitting_the_powerstone.txt", ""},
                                           SliceCard{"s/spotlight_falcon.txt", "count:CastSA"},
                                           SliceCard{"s/sword_of_the_ages.txt",
                                                     "defined:ChangeZone.SacrificedCards-without-producer"},
                                           SliceCard{"t/the_gitrog_ravenous_ride.txt", ""},
                                           SliceCard{"v/vitu_ghazi_inspector.txt", "count:CastSA"},
                                           SliceCard{"v/vraska_golgari_queen.txt", "defined:Sacrificed"}));

/// Casts @p spellName aimed at a permanent called @p victim of seat @p owner and resolves it for seat 0.
class RememberedLkiTest : public ReadersTest
{
protected:
    void destroy(const char *spellName, const char *victim, int owner)
    {
        startGame();
        Server_Card *target = put(players[owner], victim);
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(target, nullptr);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[owner]->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
        handBefore = int(zone(players[0], ZoneNames::HAND)->getCards().size());
        lifeBefore = life();
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
        ASSERT_EQ(zone(players[owner], ZoneNames::GRAVE)->getCards().size(), owner == 0 ? 2 : 1)
            << noticeText(ges).toStdString();
    }

    int life() const
    {
        for (const Server_Counter *counter : players[0]->getCounters()) {
            if (counter->getName() == QLatin1String("life")) {
                return counter->getCount();
            }
        }
        return -1;
    }

    int drawn() const
    {
        return int(zone(players[0], ZoneNames::HAND)->getCards().size()) - handBefore;
    }

    void undo(int owner)
    {
        GameEventStorage ges;
        ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
        EXPECT_TRUE(zone(players[owner], ZoneNames::GRAVE)->getCards().isEmpty());
        EXPECT_EQ(drawn(), 0);
        EXPECT_EQ(life(), lifeBefore);
    }

    int handBefore = 0;
    int lifeBefore = 0;
};

TEST_F(RememberedLkiTest, DrawsWhenYourOwnPermanentWasDestroyed)
{
    destroy("Test Shatter", "Test Ward", 0);
    EXPECT_EQ(drawn(), 1);
    undo(0);
}

TEST_F(RememberedLkiTest, DoesNotDrawForAnOpponentsPermanent)
{
    destroy("Test Shatter", "Test Ward", 1);
    EXPECT_EQ(drawn(), 0);
    undo(1);
}

TEST_F(RememberedLkiTest, ReadsWhoControlledTheDestroyedCreature)
{
    destroy("Test Junk", "Test Bear", 0);
    EXPECT_EQ(life(), lifeBefore + 2);
    undo(0);
}

TEST_F(RememberedLkiTest, SkipsForTheOpponentsCreature)
{
    destroy("Test Junk", "Test Bear", 1);
    EXPECT_EQ(life(), lifeBefore);
    undo(1);
}

TEST(RememberedLkiParse, NeedsADestroyThatRecordedTheCards)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:X\nManaCost:W\nTypes:Sorcery\n"
        "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | RememberLKI$ True | "
        "SubAbility$ DB\n"
        "SVar:DB:DB$ Draw | ConditionDefined$ RememberedLKI | ConditionPresent$ Creature.YouCtrl\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const auto &ability : support.abilities) {
        reasons << ability.reasons;
    }
    EXPECT_TRUE(reasons.contains("defined:RememberedLKI")) << reasons.join(", ").toStdString();
}

} // namespace
