/** @file train_t8_528_dies_triggers_persist_undying_soulshift_afterl_test.cpp
 *  @brief Dies-trigger keywords expanded from the printed `K:` lines: Persist, Undying, Soulshift, Afterlife and
 *         Recover. Each one is a dies trigger plus the SVar it runs (return with a counter, return a targeted
 *         Spirit, make Spirit tokens, pay-or-exile), so the tests check both that the expanded lines are supported
 *         and that the server plays them out.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point. Grouped movecard tests share movecard_rng.cpp; a standard test defines it here.
RNG_Abstract *rng = nullptr;

namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test builds standalone).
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

// Made-up cards, one per keyword; the mechanics come only from the `K:` line.
const char *kUndying = "Name:Test Undying\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\nK:Undying\n";
const char *kPersist = "Name:Test Persist\nManaCost:1 G\nTypes:Creature Spirit\nPT:2/2\nK:Persist\n";
const char *kAfterlife = "Name:Test Afterlife\nManaCost:1 W\nTypes:Creature Spirit\nPT:2/2\nK:Afterlife:2\n";
const char *kSoulshift = "Name:Test Soulshift\nManaCost:1 G\nTypes:Creature Shaman\nPT:2/2\nK:Soulshift:2\n";
const char *kRecover = "Name:Test Recover\nManaCost:R\nTypes:Enchantment\nK:Recover:R R\n";
const char *kSpiritTwo = "Name:Test Spirit Two\nManaCost:1 G\nTypes:Creature Spirit\nPT:2/2\n";
const char *kSpiritThree = "Name:Test Spirit Three\nManaCost:2 G\nTypes:Creature Spirit\nPT:3/3\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Undying", "Test Undying", "Test Persist", "Test Persist", "Test Afterlife", "Test Soulshift",
          "Test Recover", "Test Recover", "Test Spirit Two", "Test Spirit Three", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiesTriggerKeywordsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[1];
    QuietUserInterface *uis[1] = {};
    Server_Game *game = nullptr;
    Server_Player *players[1] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("undying", kUndying);
        server.library.addScript("persist", kPersist);
        server.library.addScript("afterlife", kAfterlife);
        server.library.addScript("soulshift", kSoulshift);
        server.library.addScript("recover", kRecover);
        server.library.addScript("spirittwo", kSpiritTwo);
        server.library.addScript("spiritthree", kSpiritThree);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addTokenScript("wb_1_1_spirit_flying",
                                      "Name:Spirit\nManaCost:no cost\nTypes:Creature Spirit\nPT:1/1\n"
                                      "Color:White\nColor:Black\nK:Flying\n");
        users[0].set_name("A");
        users[0].set_user_level(ServerInfo_User::IsRegistered);
        uis[0] = new QuietUserInterface(&server, users[0]);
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
                          .maxPlayers = 1,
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
        players[0] = qobject_cast<Server_Player *>(all.value(0));
        ASSERT_NE(players[0], nullptr);
        Command_DeckSelect cmd;
        cmd.set_deck(makeDeck());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
        players[0]->setReadyStart(true);
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card from the battlefield to its owner's graveyard through a game command, so dies triggers are
    /// offered.
    Response::ResponseCode moveToGrave(Server_Card *card)
    {
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->processGameCommand(container.game_command(0), rc, ges);
        ges.sendToGame(game);
        return code;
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Answers the pending prompt with option @p option.
    bool answer(int option)
    {
        if (!game->getPendingResolve()) {
            return false;
        }
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(response, rc, ges) == Response::RespOk;
    }

    Response::ResponseCode arrowTo(Server_Card *source, Server_Card *target)
    {
        GameCommand command;
        auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(players[0]->getPlayerId());
        arrow->set_start_zone(ZoneNames::STACK);
        arrow->set_start_card_id(source->getId());
        arrow->set_target_player_id(players[0]->getPlayerId());
        arrow->set_target_zone(ZoneNames::GRAVE);
        arrow->set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    static Server_Card *inZone(Server_Player *player, const char *where, const QString &name)
    {
        for (Server_Card *card : zone(player, where)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static Server_Card *onTable(Server_Player *player, const QString &name)
    {
        return inZone(player, ZoneNames::TABLE, name);
    }

    /// The token cards on the battlefield (tokens are destroyed when they change zone).
    static QList<Server_Card *> tokensOnTable(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getDestroyOnZoneChange()) {
                result.append(card);
            }
        }
        return result;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    void floatMana(QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(players[0], letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(players[0]->getCounters().value(id)->setCount(amount));
    }
};

TEST_F(DiesTriggerKeywordsTest, EveryDiesKeywordExpandsToSupportedLines)
{
    const QList<QPair<QString, QString>> cases = {
        {QString::fromLatin1(kUndying), QStringLiteral("Undying")},
        {QString::fromLatin1(kPersist), QStringLiteral("Persist")},
        {QString::fromLatin1(kAfterlife), QStringLiteral("Afterlife")},
        {QString::fromLatin1(kSoulshift), QStringLiteral("Soulshift")},
        {QString::fromLatin1(kRecover), QStringLiteral("Recover")},
    };
    for (const auto &[text, family] : cases) {
        const rules::CardScript script = rules::CardScript::parse(text);
        ASSERT_EQ(script.faces.size(), 1) << family.toStdString();
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        EXPECT_FALSE(support.abilities.isEmpty()) << family.toStdString();
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.supported) << family.toStdString() << ' ' << ability.source.toStdString() << ' '
                                           << ability.reasons.join(QStringLiteral(", ")).toStdString();
        }
        bool found = false;
        for (const rules::KeywordSupport &keyword : support.keywordLines) {
            if (keyword.family == family) {
                found = true;
                EXPECT_TRUE(keyword.parsed)
                    << family.toStdString() << ' ' << keyword.reasons.join(QStringLiteral(", ")).toStdString();
            }
        }
        EXPECT_TRUE(found) << family.toStdString();
    }
}

TEST_F(DiesTriggerKeywordsTest, UndyingReturnsWithAPlusCounterAndTheSecondDeathStays)
{
    startGame();
    Server_Card *wolf = put(players[0], "Test Undying", ZoneNames::TABLE);
    ASSERT_NE(wolf, nullptr);
    ASSERT_EQ(moveToGrave(wolf), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr) << "no undying trigger offered";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *returned = onTable(players[0], "Test Undying");
    ASSERT_NE(returned, nullptr);
    EXPECT_EQ(returned->getCounter(returned->counterIdForType(QStringLiteral("P1P1"))), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    // The +1/+1 counter is there now, so the second death does not bring it back.
    ASSERT_EQ(moveToGrave(returned), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_NE(inZone(players[0], ZoneNames::GRAVE, "Test Undying"), nullptr);
}

TEST_F(DiesTriggerKeywordsTest, UndyingReturnUndoesAsOneUnit)
{
    startGame();
    Server_Card *wolf = put(players[0], "Test Undying", ZoneNames::TABLE);
    ASSERT_NE(wolf, nullptr);
    ASSERT_EQ(moveToGrave(wolf), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_NE(onTable(players[0], "Test Undying"), nullptr);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    Server_Card *back = inZone(players[0], ZoneNames::GRAVE, "Test Undying");
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getCounters().isEmpty());
}

TEST_F(DiesTriggerKeywordsTest, PersistReturnsWithAMinusCounterOnlyWhenItHadNone)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Persist", ZoneNames::TABLE);
    ASSERT_NE(creature, nullptr);
    // With a -1/-1 counter already there, dying does not trigger.
    {
        const int id = creature->counterIdForType(QStringLiteral("M1M1"));
        ASSERT_GE(id, 0);
        creature->setCounter(id, 1);
    }
    ASSERT_EQ(moveToGrave(creature), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    // A second copy with no counter does return, with one -1/-1 counter.
    Server_Card *clean = put(players[0], "Test Persist", ZoneNames::TABLE);
    ASSERT_NE(clean, nullptr);
    ASSERT_EQ(moveToGrave(clean), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr) << "no persist trigger offered";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *returned = onTable(players[0], "Test Persist");
    ASSERT_NE(returned, nullptr);
    EXPECT_EQ(returned->getCounter(returned->counterIdForType(QStringLiteral("M1M1"))), 1);
    // Dying again with the counter stays in the graveyard.
    ASSERT_EQ(moveToGrave(returned), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(DiesTriggerKeywordsTest, AfterlifeMakesTheTokensTheKeywordNames)
{
    startGame();
    Server_Card *creature = put(players[0], "Test Afterlife", ZoneNames::TABLE);
    ASSERT_NE(creature, nullptr);
    ASSERT_EQ(moveToGrave(creature), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr) << "no afterlife trigger offered";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    const QList<Server_Card *> tokens = tokensOnTable(players[0]);
    ASSERT_EQ(tokens.size(), 2);
    for (Server_Card *token : tokens) {
        EXPECT_EQ(token->getName(), QStringLiteral("Spirit"));
        EXPECT_EQ(token->getPT(), QStringLiteral("1/1"));
    }
}

TEST_F(DiesTriggerKeywordsTest, SoulshiftReturnsATargetedSpiritWithinManaValue)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Soulshift", ZoneNames::TABLE);
    Server_Card *two = put(players[0], "Test Spirit Two", ZoneNames::GRAVE);
    ASSERT_NE(shifter, nullptr);
    ASSERT_NE(two, nullptr);
    ASSERT_EQ(moveToGrave(shifter), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr) << "no soulshift trigger offered";
    ASSERT_EQ(arrowTo(offer, two), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_NE(inZone(players[0], ZoneNames::HAND, "Test Spirit Two"), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Spirit Two"), nullptr);
}

TEST_F(DiesTriggerKeywordsTest, SoulshiftDoesNotReturnASpiritAboveItsManaValue)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Soulshift", ZoneNames::TABLE);
    Server_Card *three = put(players[0], "Test Spirit Three", ZoneNames::GRAVE);
    ASSERT_NE(shifter, nullptr);
    ASSERT_NE(three, nullptr);
    ASSERT_EQ(moveToGrave(shifter), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr);
    // The arrow is drawn, but the target is illegal for the effect (mana value 3 > Soulshift 2).
    ASSERT_EQ(arrowTo(offer, three), Response::RespOk);
    resolve(players[0], offer);
    EXPECT_NE(inZone(players[0], ZoneNames::GRAVE, "Test Spirit Three"), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Spirit Three"), nullptr);
}

TEST_F(DiesTriggerKeywordsTest, RecoverPaysToReturnTheCardToHand)
{
    startGame();
    Server_Card *recover = put(players[0], "Test Recover", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(recover, nullptr);
    ASSERT_NE(bear, nullptr);
    floatMana(QLatin1Char('R'), 2);
    ASSERT_EQ(moveToGrave(bear), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr) << "no recover trigger offered";
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "no unless pay prompt";
    ASSERT_TRUE(answer(0)); // pay R R
    EXPECT_NE(inZone(players[0], ZoneNames::HAND, "Test Recover"), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Recover"), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Recover"), nullptr);
}

TEST_F(DiesTriggerKeywordsTest, RecoverDeclinedExilesTheCard)
{
    startGame();
    Server_Card *recover = put(players[0], "Test Recover", ZoneNames::GRAVE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(recover, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveToGrave(bear), Response::RespOk);
    Server_Card *offer = offers(players[0]).value(0);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(answer(1)); // decline
    EXPECT_NE(inZone(players[0], ZoneNames::EXILE, "Test Recover"), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Recover"), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Recover"), nullptr);
}

} // namespace
