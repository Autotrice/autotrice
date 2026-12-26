/** @file t8_738_trigger_static_chain_runs_test.cpp
 *  @brief T8-738: `Static$ True` triggers whose chain keeps what the spell or activation needs later (Geth's Summons'
 * corrupted players, Vodalian War Machine's tapped Merfolk) and an as-enters cost (Ulamog's Despoiler). Real Forge
 * scripts (FORGE_CARDSFOLDER; skipped when unset).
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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

/// The real script of @p file ("g/geths_summons.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

/// The reasons the dump would list for @p file, or "(no script)".
QStringList dumpReasons(const QString &file)
{
    const QString text = realScript(file);
    if (text.isEmpty()) {
        return {QStringLiteral("(no script)")};
    }
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &a : support.abilities) {
        if (!a.supported) {
            for (const QString &why : a.reasons) {
                reasons.append(a.source + QStringLiteral(" ") + why);
            }
        }
    }
    return reasons;
}

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // A spell whose cast trigger keeps the corrupted opponents and whose resolve reads only that memory.
    {"drain",
     "Name:Test Drain\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ LoseLife | Defined$ Remembered | LifeAmount$ 2 | SubAbility$ DBCleanup | SpellDescription$ Drain.\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "T:Mode$ SpellCast | ValidCard$ Card.Self | Static$ True | Execute$ CountCorrupted\n"
     "SVar:CountCorrupted:DB$ Bookkeeping | RememberObjects$ Opponent.IsCorrupted\n"
     "T:Mode$ ChangesZone | Origin$ Stack | Destination$ Any | ValidCard$ Card.Self | Static$ True | "
     "Execute$ DBCleanup\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Geth's Summons", "Test Bear", "Test Drain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8738Test : public ::testing::Test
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
        if (realScript("g/geths_summons.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *file : {"g/geths_summons.txt"}) {
            server.library.addScript(file, realScript(file));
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

    ResponseContainer commandRc{0};

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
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

    /// A card of that name enters the battlefield by a move command from the hand.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        EXPECT_EQ(moveCmd(player, card, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static int counters(const Server_Card *card)
    {
        int total = 0;
        if (card) {
            for (int n : card->getCounters()) {
                total += n;
            }
        }
        return total;
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    static int size(Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards().size();
    }

    /// The offered trigger token on @p player's stack, if any.
    static Server_Card *offerOf(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Enters @p name and resolves its ETB offer, so any Effect it makes is running.
    Server_Card *enterAndSettle(Server_Player *player, const QString &name)
    {
        Server_Card *card = enter(player, name);
        Server_Card *offer = offerOf(player);
        EXPECT_NE(offer, nullptr);
        if (offer) {
            EXPECT_EQ(resolveCmd(player, offer), Response::RespOk);
        }
        return card;
    }
};

// The as-enters ExiledMoveToGrave cost is offered like an enters trigger (t8_738_despoiler_test).
TEST(T8738Parse, UlamogsDespoilerIsSupported)
{
    if (realScript("u/ulamogs_despoiler.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_TRUE(dumpReasons("u/ulamogs_despoiler.txt").isEmpty());
}

// The cards tapped to pay an activation are remembered by the static AbilityCast line (t8_738_war_machine_test).
TEST(T8738Parse, VodalianWarMachineIsSupported)
{
    if (realScript("v/vodalian_war_machine.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_TRUE(dumpReasons("v/vodalian_war_machine.txt").isEmpty());
}

/// Geth's Summons keeps the corrupted opponents as it is cast, but its target count (`OneEach`) and its second
/// `ValidTgts$` branch read `IsCorrupted` on the live board at resolution: a player who lost poison in between
/// would change them. That is not faked, so the card stays manual.
TEST(T8738Parse, GethsSummonsStaysManualForLiveCorruptedReads)
{
    if (realScript("g/geths_summons.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_FALSE(dumpReasons("g/geths_summons.txt").isEmpty());
}

/// The same cast-time memory with a resolve that reads only `Remembered` has no live read to drift, so it is run.
TEST(T8738Parse, CastTimeCorruptedMemoryReadOnlyAsRememberedIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[1][1]));
    ASSERT_FALSE(script.faces.isEmpty());
    EXPECT_TRUE(rules::checkSupport(script.faces[0]).vetoReasons.isEmpty());
}

TEST_F(T8738Test, CastTimeCorruptedPlayersAreUsedAfterPoisonIsRemoved)
{
    startGame();
    const int poisonId = players[1]->getPoisonCounterId();
    ASSERT_NE(poisonId, -1);
    players[1]->getCounters().value(poisonId)->setCount(3);
    const int life = players[1]->getLifeTotal();
    const int otherLife = players[2]->getLifeTotal();
    Server_Card *spell = put(players[0], "Test Drain", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    spell = zone(players[0], ZoneNames::STACK)->getCards().first();
    ASSERT_EQ(offers(players[0]), 0); // the static line runs, it is never offered
    EXPECT_EQ(spell->getRememberedPlayers(), QList<int>{players[1]->getPlayerId()});
    // The poison goes away before the spell resolves: the cast-time result still stands.
    players[1]->getCounters().value(poisonId)->setCount(0);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life - 2);
    EXPECT_EQ(players[2]->getLifeTotal(), otherLife);
}

TEST_F(T8738Test, PoisonGainedAfterCastDoesNotJoinTheCastTimePlayers)
{
    startGame();
    const int poisonId = players[2]->getPoisonCounterId();
    ASSERT_NE(poisonId, -1);
    const int life = players[2]->getLifeTotal();
    Server_Card *spell = put(players[0], "Test Drain", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    spell = zone(players[0], ZoneNames::STACK)->getCards().first();
    EXPECT_TRUE(spell->getRememberedPlayers().isEmpty());
    players[2]->getCounters().value(poisonId)->setCount(3);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[2]->getLifeTotal(), life);
}

TEST_F(T8738Test, CastTimeCorruptedMemoryUndoes)
{
    startGame();
    const int poisonId = players[1]->getPoisonCounterId();
    ASSERT_NE(poisonId, -1);
    players[1]->getCounters().value(poisonId)->setCount(3);
    Server_Card *spell = put(players[0], "Test Drain", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    spell = zone(players[0], ZoneNames::STACK)->getCards().first();
    ASSERT_EQ(spell->getRememberedPlayers(), QList<int>{players[1]->getPlayerId()});
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(spell->getRememberedPlayers().isEmpty());
    EXPECT_FALSE(spell->isRememberedKnown());
}

} // namespace
