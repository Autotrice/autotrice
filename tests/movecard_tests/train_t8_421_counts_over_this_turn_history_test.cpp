/** @file train_t8_421_counts_over_this_turn_history_test.cpp
 *  @brief t8-421: counts over this turn's history. Regeneration is tallied per source for
 *         `Count$RegeneratedThisTurn` (Spiny Starfish's `SVar:X:Count$RegeneratedThisTurn`). Made-up cards only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kStarfishScript = "Name:Test Starfish\nManaCost:U\nTypes:Creature Fish\nPT:0/1\n"
                              "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                              "CheckSVar$ X | Execute$ TrigToken\n"
                              "SVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ t8_421_fish\n"
                              "SVar:X:Count$RegeneratedThisTurn\n";

const char *kScripts[][2] = {
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"starfish", kStarfishScript},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Shield", "main");
        deck.addCard("Test Doom", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Starfish", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CountsOverThisTurnHistoryTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript(QStringLiteral("t8_421_fish"),
                                      QStringLiteral("Name:Test Fish Token\nTypes:Creature Fish\nPT:1/1\n"));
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
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// The history's regeneration tally for @p card as it stands on the battlefield.
    int regenerated(Server_Card *card) const
    {
        const auto history = game->getTurnHistory();
        return history ? history->regeneratedThisTurn.value(qMakePair(card->getSerial(), card->getZoneChanges()), 0)
                       : -1;
    }

    /// Casts @p spell at @p target and resolves it.
    void castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *card = put(caster, spell, ZoneNames::STACK);
        ASSERT_NE(card, nullptr);
        ASSERT_EQ(arrow(caster, card, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(caster, card, ges), Response::RespOk);
    }

    /// Evaluates the amount @p text with @p source as the source permanent (like a resolving effect would).
    std::optional<int> amount(const char *text, const Server_Card *source) const
    {
        const rules::CountExpr expr = rules::CountExpr::parse(QString::fromLatin1(text), {});
        EXPECT_TRUE(expr.isSupported()) << text;
        rules::BoardView board;
        board.turnHistory = game->getTurnHistory();
        if (source) {
            board.sourceKey = qMakePair(source->getSerial(), source->getZoneChanges());
        }
        return expr.evaluate(board);
    }

    /// The first trigger offered to @p player on the stack, or null.
    static Server_Card *offeredTrigger(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

/// The End/Cleanup phase, where `Phase$ End of Turn` triggers are offered (see Phases::phases).
constexpr int END_TURN_PHASE = 10;

} // namespace

TEST_F(CountsOverThisTurnHistoryTest, UsingARegenerationShieldIsTalliedForThatPermanent)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    castAt(players[0], "Test Shield", bear);
    EXPECT_EQ(regenerated(bear), 0); // granting the shield is not regenerating

    castAt(players[0], "Test Doom", bear);
    EXPECT_EQ(game->regenShieldsOf(1, bear->getId()), 0);
    EXPECT_EQ(regenerated(bear), 1);
}

TEST_F(CountsOverThisTurnHistoryTest, UndoingTheRegenerationTakesTheTallyBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    castAt(players[0], "Test Shield", bear);
    castAt(players[0], "Test Doom", bear);
    ASSERT_EQ(regenerated(bear), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(regenerated(bear), 0);
}

TEST_F(CountsOverThisTurnHistoryTest, TheRegenerationCountReadsTheHistoryTally)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(amount("Count$RegeneratedThisTurn", bear), 0);
    // Without a source permanent the amount is unknown (manual), never a wrong 0.
    EXPECT_EQ(amount("Count$RegeneratedThisTurn", nullptr), std::nullopt);

    castAt(players[0], "Test Shield", bear);
    castAt(players[0], "Test Doom", bear);
    EXPECT_EQ(amount("Count$RegeneratedThisTurn", bear), 1);
    // Another permanent's count is its own.
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(amount("Count$RegeneratedThisTurn", other), 0);
}

TEST_F(CountsOverThisTurnHistoryTest, TheCardShapeIsSupported)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(kStarfishScript).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(QLatin1Char(' ')).toStdString();
    }
}

TEST_F(CountsOverThisTurnHistoryTest, PhaseTriggerMakesATokenForEachRegeneration)
{
    startGame();
    Server_Card *starfish = put(players[0], "Test Starfish", ZoneNames::TABLE);
    ASSERT_NE(starfish, nullptr);
    // The turn history starts over with each turn, so regenerate on the turn the trigger fires in.
    game->nextTurn();
    while (game->getActivePlayer() != players[0]->getPlayerId()) {
        game->nextTurn();
    }
    game->noteRegenerated(qMakePair(starfish->getSerial(), starfish->getZoneChanges()));
    game->setActivePhase(END_TURN_PHASE);

    Server_Card *offer = offeredTrigger(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);

    int tokens = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        tokens += card->getName() == QStringLiteral("Test Fish Token") ? 1 : 0;
    }
    EXPECT_EQ(tokens, 1);
}
