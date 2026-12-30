/** @file t8_1033_soulfire_eruption_mixed_targets_test.cpp
 *  @brief t8-1033: RepeatEach over mixed player/creature/planeswalker targets with an SVar TargetMax. The real
 * Soulfire Eruption stays refused (Dig ImprintRevealed$); runtime tests use a MODIFIED copy of it.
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
    {"wall", "Name:Test Wall\nManaCost:2\nTypes:Creature Wall\nPT:0/30\n"},
    {"burn", "Name:Test Burn\nManaCost:R\nTypes:Sorcery\nA:SP$ RepeatEach | ValidTgts$ Any | TargetMin$ 0 | "
             "TargetMax$ 3 | RepeatTargeted$ True | RepeatSubAbility$ DBHit\n"
             "SVar:DBHit:DB$ DealDamage | Defined$ Remembered | NumDmg$ 3\n"},
};

struct Aim
{
    int seat;
    Server_Card *card; ///< null = the player
};

/// The real script of @p file ("s/soulfire_eruption.txt"), or an empty string (FORGE_CARDSFOLDER unset).
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QStringList reasonsOf(const QString &text)
{
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(rules::CardScript::parse(text).faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 15; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Soulfire Eruption", "main");
        deck.addCard("Test Burn", "main");
        deck.addCard("Test Wall", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81033SoulfireEruptionMixedTargetsTest : public ::testing::Test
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
        // MODIFIED copy of the real script (NOT the real card): the Dig keeps its exiled card with Imprint$ (the form
        // the Dig handler reads) instead of ImprintRevealed$, and the closing MayPlay Effect is dropped so the runtime
        // never runs it. Its ExiledWithSource read depends on exile records the Dig may not write, so the MayPlay grant
        // is NOT covered by any test here.
        QString soulfire = realScript("s/soulfire_eruption.txt");
        soulfire.replace("ImprintRevealed$ True", "Imprint$ True");
        soulfire.replace(" | SubAbility$ DBEffect", "");
        server.library.addScript("soulfire", soulfire);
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

    /// Puts Soulfire Eruption on the stack, aims an arrow per target, resolves it.
    bool cast(Server_Card *spell, const QList<Aim> &aims)
    {
        if (!spell) {
            return false;
        }
        for (const Aim &aim : aims) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(players[0]->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(players[aim.seat]->getPlayerId());
            if (aim.card) {
                arrow.set_target_zone(ZoneNames::TABLE);
                arrow.set_target_card_id(aim.card->getId());
            }
            ResponseContainer arc(0);
            GameEventStorage aes;
            if (const auto code = players[0]->cmdCreateArrow(arrow, arc, aes); code != Response::RespOk) {
                ADD_FAILURE() << "arrow refused: " << code;
                return false;
            }
        }
        GameEventStorage ges;
        const auto code = resolve(players[0], spell, ges);
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext) &&
                item->getGameEvent().GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::RESOLVE_REFUSED) {
                ADD_FAILURE() << "notice: "
                              << item->getGameEvent().GetExtension(Event_GameLogNotice::ext).DebugString();
            }
        }
        return code == Response::RespOk;
    }
};

// The mixed-target RepeatEach loop (ValidTgts$ Any, RepeatTargeted$ True, SVar TargetMax) is read. The one reason
// left on the real script is the closing MayPlay Effect's ExiledWithSource read, which the server refuses on a host
// whose Dig exiles (the exile record of a Dig is not trusted).
TEST(T81033SoulfireEruptionSupport, RealScriptOnlyRefusesTheDigExileRecordRead)
{
    const QString text = realScript("s/soulfire_eruption.txt");
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    // t8-1044: Dig ImprintRevealed$ is read; the Effect's ExiledWithSource read on a Dig host is the one reason left.
    EXPECT_EQ(reasonsOf(text).join(","), QString("param:Effect.RememberObjects.ExiledWithSource"));
}

// Verdict on a MODIFIED script (ImprintRevealed$ -> Imprint$, Effect kept): it only shows the mixed-target loop adds
// no reason of its own; it does not claim the MayPlay Effect works at runtime (untested).
TEST(T81033SoulfireEruptionSupport, ModifiedScriptWithDigImprintAddsNoLoopReasons)
{
    QString text = realScript("s/soulfire_eruption.txt");
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    text.replace("ImprintRevealed$ True", "Imprint$ True");
    const QStringList reasons = reasonsOf(text);
    EXPECT_EQ(reasons.join(","), QString("param:Effect.RememberObjects.ExiledWithSource"));
}

// Kaboom! (RepeatTargeted$ Targeted over players/planeswalkers, DigUntil ImprintFound$) is reached by the widened gate;
// stays refused: its X reads Imprinted$ set by DigUntil ImprintFound$, which the pass does not track.
TEST(T81033SoulfireEruptionSupport, RealKaboomVerdictIsPinned)
{
    const QString text = realScript("k/kaboom.txt");
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const QStringList reasons = reasonsOf(text);
    EXPECT_EQ(reasons.join(",").toStdString(), "repeat:DealDamage.NumDmg.expr");
}

TEST(T81033SoulfireEruptionSupport, UnreadableTargetMaxStaysRefused)
{
    QString text = realScript("s/soulfire_eruption.txt");
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    text.replace("ImprintRevealed$ True", "Imprint$ True");
    text.replace("SVar:MaxTgt:SVar$MaxPlayers/Plus.MaxCreaturesAndPW", "SVar:MaxTgt:Mystery$Whatever");
    const QStringList reasons = reasonsOf(text);
    ASSERT_FALSE(reasons.isEmpty());
    EXPECT_TRUE(reasons.join(",").contains("TargetMax")) << reasons.join(",").toStdString();
}

int manaValue(const Server_Card *card)
{
    const QString name = card->getName();
    return name == "Soulfire Eruption" ? 9 : name == "Test Burn" ? 1 : 2;
}

int lifeOf(Server_Player *p)
{
    return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

TEST_F(T81033SoulfireEruptionMixedTargetsTest, TwoCreaturesAndAnOpponentEachTakeTheirOwnExiledCardsManaValue)
{
    if (realScript("s/soulfire_eruption.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *b1 = put(players[1], "Test Wall");
    Server_Card *b2 = put(players[2], "Test Wall");
    ASSERT_TRUE(b1 && b2);
    Server_Card *spell = put(players[0], "Soulfire Eruption", ZoneNames::STACK);
    const int libBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int exileBefore = zone(players[0], ZoneNames::EXILE)->getCards().size();
    ASSERT_TRUE(cast(spell, {{1, b1}, {2, b2}, {1, nullptr}}));
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libBefore - 3);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exileBefore + 3);
    // The passes run in the order the targets were chosen: each takes the mana value of the card it exiled.
    const QList<Server_Card *> exiled = zone(players[0], ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), exileBefore + 3);
    EXPECT_EQ(b1->getDamage(), manaValue(exiled[exileBefore]));
    EXPECT_EQ(b2->getDamage(), manaValue(exiled[exileBefore + 1]));
    EXPECT_EQ(lifeOf(players[1]), 40 - manaValue(exiled[exileBefore + 2]));
    EXPECT_EQ(lifeOf(players[2]), 40);
    EXPECT_EQ(lifeOf(players[0]), 40);
    Server_Player *caster = players[0];
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(caster, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exileBefore);
    EXPECT_EQ(lifeOf(players[1]), 40);
    EXPECT_EQ(b1->getDamage(), 0);
    EXPECT_EQ(b2->getDamage(), 0);
}

TEST_F(T81033SoulfireEruptionMixedTargetsTest, PlainBodyHitsEachMixedTarget)
{
    startGame();
    Server_Card *b1 = put(players[1], "Test Wall");
    ASSERT_NE(b1, nullptr);
    Server_Card *spell = put(players[0], "Test Burn", ZoneNames::STACK);
    ASSERT_TRUE(cast(spell, {{1, b1}, {2, nullptr}}));
    EXPECT_EQ(b1->getDamage(), 3);
    EXPECT_EQ(lifeOf(players[2]), 37);
    EXPECT_EQ(lifeOf(players[1]), 40);
}

TEST_F(T81033SoulfireEruptionMixedTargetsTest, NoTargetsExilesNothing)
{
    if (realScript("s/soulfire_eruption.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *spell = put(players[0], "Soulfire Eruption", ZoneNames::STACK);
    const int libBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    ASSERT_TRUE(cast(spell, {}));
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

} // namespace
