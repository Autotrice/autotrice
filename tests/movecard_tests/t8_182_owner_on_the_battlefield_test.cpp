/** @file t8_182_owner_on_the_battlefield_test.cpp
 *  @brief t8-182: the owner of a permanent is recorded on the battlefield, so owner counts
 *         (`Permanent.YouDontOwn+YouCtrl`) measure instead of staying manual, and an unknown owner
 *         still keeps the trigger offered. Uses made-up scripts only.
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
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/repeat_each.h>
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
    // The Agent of Treachery shape: count the permanents you control but do not own.
    {"ownerwatch", "Name:Test Owner Watch\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                   "IsPresent$ Permanent.YouDontOwn+YouCtrl | PresentCompare$ GE3 | Execute$ TrigDraw\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Owner Watch", "main");
    return deck.writeToString_Native().toStdString();
}

class OwnerOnBattlefieldTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Puts @p name on @p player's battlefield (from hand or library).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from @p from's battlefield to @p to's: the owner stays @p from, the controller changes.
    static void steal(Server_Player *from, Server_Card *card, Server_Player *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Reaches player 0's end step and returns the offers it made.
    QList<Server_Card *> endStepOffers()
    {
        const QList<Server_Card *> before = offers(players[0]);
        game->setActivePhase(10); // End/Cleanup
        QList<Server_Card *> after;
        for (Server_Card *card : offers(players[0])) {
            if (!before.contains(card)) {
                after.append(card);
            }
        }
        return after;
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
};

TEST_F(OwnerOnBattlefieldTest, OwnPermanentsDoNotCount)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Owner Watch"), nullptr);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    }
    EXPECT_TRUE(endStepOffers().isEmpty()) << "three permanents you own and control are not YouDontOwn";
}

TEST_F(OwnerOnBattlefieldTest, TwoStolenPermanentsDoNotReachThree)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Owner Watch"), nullptr);
    for (int i = 0; i < 2; ++i) {
        Server_Card *bear = put(players[1], "Test Bear");
        ASSERT_NE(bear, nullptr);
        steal(players[1], bear, players[0]);
    }
    EXPECT_TRUE(endStepOffers().isEmpty()) << "two is below PresentCompare$ GE3";
}

TEST_F(OwnerOnBattlefieldTest, StolenPermanentsCountAsNotOwned)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Owner Watch"), nullptr);
    for (int i = 0; i < 3; ++i) {
        Server_Card *bear = put(players[1], "Test Bear");
        ASSERT_NE(bear, nullptr);
        steal(players[1], bear, players[0]);
        EXPECT_EQ(bear->getOwnerPlayerId(), players[1]->getPlayerId());
    }
    const QList<Server_Card *> made = endStepOffers();
    ASSERT_EQ(made.size(), 1) << "three permanents owned by another player but controlled by you";

    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], made.first(), ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 3);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the offer comes back with the undone resolve";
}

TEST_F(OwnerOnBattlefieldTest, UnknownOwnerStaysOpen)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Owner Watch"), nullptr);
    for (int i = 0; i < 3; ++i) {
        Server_Card *bear = put(players[1], "Test Bear");
        ASSERT_NE(bear, nullptr);
        steal(players[1], bear, players[0]);
        if (i == 0) {
            bear->setOwnerPlayerId(-1); // a card the server didn't create, as before this slice
        }
    }
    EXPECT_EQ(endStepOffers().size(), 1) << "an unknown owner keeps the gate open, as before the change";
}

// The parser accepts owner properties on a battlefield count now (T'Chaka, Venerable King's activation gate).
TEST(OwnerOnBattlefieldParse, BecomeMonarchGateReadsTheOwner)
{
    const rules::ScriptAbility link =
        rules::ScriptAbility::parse("AB$ BecomeMonarch | Cost$ T | IsPresent$ Card.IsCommander+YouOwn+YouCtrl");
    const QStringList reasons = rules::checkAbilityLink(link, false);
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:BecomeMonarch.IsPresent"))) << reasons.join(',').toStdString();
}

// Expropriate: the RepeatEach pass writes ChoiceOwner (not ChoiceController), so the pool is every battlefield and
// the owner decides; instantiate() names the iteration player.
TEST(OwnerOnBattlefieldParse, RepeatEachOwnedChoiceWritesChoiceOwner)
{
    const QMap<QString, QString> svars{
        {"DBA", "DB$ ChooseCard | Choices$ Permanent.RememberedPlayerOwn | Mandatory$ True"}};
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"), svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(',').toStdString();
    const QList<rules::ScriptAbility> chain = plan.instantiate(2, [](const QString &) { return 0; });
    ASSERT_FALSE(chain.isEmpty());
    EXPECT_EQ(chain.first().param(QStringLiteral("ChoiceOwner")), QStringLiteral("RepeatEachPlayer:2"));
}

TEST(OwnerOnBattlefieldParse, ChooseCardReadsChoiceOwner)
{
    const rules::ChooseCardSpec spec = rules::ChooseCardSpec::parse(rules::ScriptAbility::parse(
        "DB$ ChooseCard | Choices$ Permanent.RememberedPlayerOwn | ChoiceOwner$ RepeatEachPlayer:2"));
    EXPECT_EQ(spec.ownerId, 2);
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
}

} // namespace
