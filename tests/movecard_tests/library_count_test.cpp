/** @file library_count_test.cpp
 *  @brief Count$ValidLibrary <selector>: the expression over the caster's own library, and a library search whose
 *         ChangeNum$ uses it. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;

CardFacts libraryCard(const QStringList &types, const QString &name = {})
{
    CardFacts card;
    card.types = types;
    card.typesKnown = true;
    card.ownerKnown = true;
    card.youOwn = true;
    card.nameKnown = !name.isEmpty();
    card.name = name;
    return card;
}

std::optional<int> libraryAmount(const QString &text, const BoardView &board, bool expectSupported = true)
{
    const CountExpr expr = CountExpr::parseAmount(text, {});
    EXPECT_EQ(expr.isSupported(), expectSupported)
        << text.toStdString() << ": " << expr.unsupported.join(';').toStdString();
    return expr.isSupported() ? expr.evaluate(board) : std::nullopt;
}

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
    {"count", "Name:Test Library Count\nManaCost:1 G\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ X\n"
              "SVar:X:Count$ValidLibrary Artifact.YouOwn\n"},
    {"plain", "Name:Test Plain Search\nManaCost:1 G\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ 2\n"},
    {"gem", "Name:Test Gem\nManaCost:2\nTypes:Artifact\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Library Count", "main");
    deck.addCard("Test Plain Search", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Gem", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class LibraryCountTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to the stack.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

} // namespace

TEST(LibraryCountExpr, CountsMatchingCardsOfTheCastersLibrary)
{
    BoardView board;
    board.yourLibrary = QList<CardFacts>{libraryCard({"Artifact"}), libraryCard({"Creature", "Goblin"}),
                                         libraryCard({"Creature", "Goblin"}), libraryCard({"Creature", "Elf"})};
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Creature.Goblin+YouOwn", board), 2);
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Artifact.YouOwn", board), 1);
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Creature.Dragon+YouOwn", board), 0); // known library, no match
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Creature.YouOwn/Plus.1", board), 4);
}

TEST(LibraryCountExpr, MissingLibraryFactsAreUnknownNotZero)
{
    const BoardView board; // yourLibrary unset
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Creature.Goblin+YouOwn", board), std::nullopt);
    BoardView empty;
    empty.yourLibrary = QList<CardFacts>{};
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Creature.Goblin+YouOwn", empty), 0); // an empty library is a real 0
}

TEST(LibraryCountExpr, CardThatCannotBeJudgedIsUnknown)
{
    CardFacts unknownTypes;
    unknownTypes.ownerKnown = true;
    unknownTypes.youOwn = true; // typesKnown stays false
    BoardView board;
    board.yourLibrary = QList<CardFacts>{libraryCard({"Creature"}), unknownTypes};
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Creature.YouOwn", board), std::nullopt);
}

TEST(LibraryCountExpr, OtherPlayersLibrariesAndUnknownWordsAreRefused)
{
    BoardView board;
    board.yourLibrary = QList<CardFacts>{libraryCard({"Creature"})};
    libraryAmount("Count$ValidLibrary Card.OppOwn", board, false);
    libraryAmount("Count$ValidLibrary Creature.OppCtrl", board, false);
    libraryAmount("Count$ValidLibrary Creature.NoSuchWordXyz", board, false);
    const CountExpr refused = CountExpr::parseAmount("Count$ValidLibrary Card.OppOwn", {});
    EXPECT_FALSE(refused.unsupported.isEmpty()); // carries its reason
    EXPECT_FALSE(refused.usesLibraryCards());
    EXPECT_TRUE(CountExpr::parseAmount("Count$ValidLibrary Artifact.YouOwn", {}).usesLibraryCards());
}

TEST(LibraryCountExpr, NamedCardsAreCountedOnlyWhenEveryNameIsKnown)
{
    CardFacts alpha = libraryCard({"Creature"});
    alpha.nameKnown = true;
    alpha.name = "Alpha";
    CardFacts beta = alpha;
    beta.name = "Beta";
    BoardView board;
    board.yourLibrary = QList<CardFacts>{alpha, beta, alpha};
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Card.YouOwn+namedAlpha", board), 2);
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Card.YouOwn+namedGamma", board), 0);
    beta.nameKnown = false;
    board.yourLibrary = QList<CardFacts>{alpha, beta};
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Card.YouOwn+namedAlpha", board), std::nullopt);
}

TEST(LibraryCountExpr, LibrarySizeStaysAPlayerStat)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidLibrary Card.YouOwn", {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_FALSE(expr.usesLibraryCards()); // the size path never asks for the card list
    BoardView board;
    EXPECT_EQ(libraryAmount("Count$ValidLibrary Card.YouOwn", board), expr.evaluate(board));
}

TEST_F(LibraryCountTest, SearchAmountIsTheCountOfMatchingLibraryCards)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Library Count");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().max(), 3u); // three artifacts in the library, 30 creatures to pick from
    EXPECT_EQ(full.prompt().options_size(), 30);
    // No card option or card name of the library reaches the other player.
    const Event_PromptRequest others = requestOf(ges, true);
    EXPECT_EQ(others.prompt().options_size(), 0);
    EXPECT_EQ(others.prompt().DebugString().find("Test Bear"), std::string::npos);
    EXPECT_EQ(others.prompt().DebugString().find("Test Gem"), std::string::npos);
    // The count of library cards is the caster's alone: not in the numbers, and not in the text ("up to 3 cards").
    EXPECT_NE(full.prompt().text().find('3'), std::string::npos);
    EXPECT_FALSE(others.prompt().has_min());
    EXPECT_FALSE(others.prompt().has_max());
    EXPECT_FALSE(others.prompt().has_total());
    EXPECT_FALSE(others.prompt().text().empty());
    EXPECT_EQ(others.prompt().text().find('3'), std::string::npos);
    EXPECT_EQ(others.prompt().responder_player_id(), players[0]->getPlayerId());
    const int handBefore = int(players[0]->getZones().value(ZoneNames::HAND)->getCards().size());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0, 1, 2}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 3);
}

TEST_F(LibraryCountTest, SearchForAPrintedNumberIsHiddenFromTheTableLikeAnyLibraryChoice)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Plain Search");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest others = requestOf(ges, true);
    // #3131: a library choice shows the table neither the amounts nor the text that may name them.
    EXPECT_FALSE(others.prompt().has_max());
    EXPECT_FALSE(others.prompt().has_total());
    EXPECT_FALSE(others.prompt().text().empty());
    EXPECT_NE(others.prompt().text(), requestOf(ges).prompt().text());
}
