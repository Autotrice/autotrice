#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"muster", "Name:Test Muster\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ "
               "g_1_1_snake_test,g_1_1_frog_test,w_1_1_lord_test | TokenOwner$ You\n"},
    {"tally", "Name:Test Tally\nManaCost:2 W\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ X\n"
              "SVar:X:Count$ThisTurnEntered_Battlefield_Creature.withFlying+YouCtrl\n"},
    {"herald", "Name:Test Herald\nManaCost:1 W\nTypes:Enchantment\nT:Mode$ ChangesZone | Origin$ Any | "
               "Destination$ Battlefield | ValidCard$ Creature.withFlying+YouCtrl | TriggerZones$ Battlefield | "
               "Execute$ TrigGain\nSVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
               "SVar:X:Count$ThisTurnEntered_Battlefield_Creature.withFlying+YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            // The deck names the card, not the script key: "Name:..." is its first line.
            const QString text = QString::fromUtf8(script[1]);
            const QString name = text.mid(5, text.indexOf(QLatin1Char('\n')) - 5);
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TokenFixture : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("g_1_1_snake_test",
                                      "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\n");
        server.library.addTokenScript("g_1_1_frog_test",
                                      "Name:Frog Token\nManaCost:no cost\nTypes:Creature Frog\nPT:1/1\n");
        server.library.addTokenScript("w_1_1_lord_test",
                                      "Name:Lord Token\nManaCost:no cost\nTypes:Creature Lord\nPT:1/1\n"
                                      "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddKeyword$ Flying\n");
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return card; // not the last of the zone: an undone spell can be back on the stack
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

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// The facts the turn history keeps of tokens made together are worked out once for all of them. Player 0 makes a
/// Snake, a Frog and, last, a Lord that gives the other creatures flying: the Snake and the Frog enter with it, the
/// Lord without.
class TokenBatchHistoryTest : public TokenFixture
{
protected:
    static int life(Server_Player *player)
    {
        return player->getLifeTotal();
    }

    void cast(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }

    /// Every created token in this turn's history, with "flying" when it entered with it.
    QStringList createdTokens() const
    {
        QStringList list;
        for (const rules::TurnMove &move : game->getTurnHistory()->moves) {
            if (move.token.first == 0) {
                continue;
            }
            EXPECT_TRUE(move.facts.typesKnown && move.facts.keywordsKnown);
            EXPECT_TRUE(move.facts.tokenKnown && move.facts.isToken);
            const bool flying = move.facts.keywords.contains(QStringLiteral("Flying"));
            list.append(move.facts.name + (flying ? QStringLiteral(" flying") : QString()));
        }
        return list;
    }

    QList<Server_Card *> offers() const
    {
        QList<Server_Card *> list;
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                list.append(card);
            }
        }
        return list;
    }
};

const QStringList kThree = {"Snake Token flying", "Frog Token flying", "Lord Token"};

TEST_F(TokenBatchHistoryTest, EveryTokenIsKeptAsItEnteredWithTheOthers)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(cast("Test Muster"));
    EXPECT_EQ(createdTokens(), kThree);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(createdTokens().isEmpty());
}

/// "For each creature with flying that entered this turn", counted after the batch.
TEST_F(TokenBatchHistoryTest, ALaterSpellCountsTheWholeBatch)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(cast("Test Muster"));
    const int before = life(players[0]);
    ASSERT_NO_FATAL_FAILURE(cast("Test Tally"));
    EXPECT_EQ(life(players[0]), before + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(cast("Test Tally"));
    EXPECT_EQ(life(players[0]), before) << "the tokens never entered";
}

/// Enters triggers see each token with the others' effect, and count the whole batch.
TEST_F(TokenBatchHistoryTest, EntersTriggersReadTheWholeBatch)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Herald", ZoneNames::TABLE), nullptr);
    const int before = life(players[0]);
    ASSERT_NO_FATAL_FAILURE(cast("Test Muster"));
    ASSERT_FALSE(offers().isEmpty());
    int uses = 0;
    while (!offers().isEmpty() && uses < 10) {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offers().last()->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ++uses;
    }
    EXPECT_EQ(uses, 2) << "the Snake and the Frog";
    EXPECT_EQ(life(players[0]), before + 2 * 2);
    for (int i = 0; i < 3; ++i) { // the two triggers and the spell
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    }
    EXPECT_EQ(life(players[0]), before);
    EXPECT_TRUE(createdTokens().isEmpty());
    EXPECT_TRUE(offers().isEmpty());
}

} // namespace
