/** @file double_token_test.cpp
 *  @brief DOUBLE-TOKEN: "twice that many tokens" replacement lines on the battlefield scale the tokens an effect
 *         creates under their controller. Parse tests use fixtures; the scenarios read the real Forge scripts of the
 *         replacers from FORGE_CARDSFOLDER (skipped when unset). Stacking, the owner filter, the cap and undo.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <QFile>
#include <QProcessEnvironment>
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
    {"clues2",
     "Name:Test Two Clues\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | TokenAmount$ 2\n"},
    {"clues60", "Name:Test Sixty Clues\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | "
                "TokenAmount$ 60\n"},
    {"saps2", "Name:Test Two Saprolings\nManaCost:2 G\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_1_1_saproling | "
              "TokenAmount$ 2\n"},
    {"invest", "Name:Test Investigate\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Investigate\n"},
    {"fang", "Name:Test Fang\nManaCost:2 G\nTypes:Creature Elf\nPT:3/3\nR:Event$ CreateToken | ActiveZones$ "
             "Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ Add\nSVar:Add:DB$ ReplaceToken | Type$ AddToken | "
             "TokenScript$ g_1_1_saproling\n"},
    {"helm", "Name:Test Helm\nManaCost:2 G\nTypes:Creature Elf\nPT:3/3\nR:Event$ CreateToken | ActiveZones$ "
             "Battlefield | ValidPlayer$ You | ValidToken$ Artifact | ReplaceWith$ Add\nSVar:Add:DB$ ReplaceToken | "
             "Type$ AddToken | TokenScript$ g_1_1_saproling | Amount$ 2\n"},
    {"missing", "Name:Test Missing\nManaCost:2 G\nTypes:Creature Elf\nPT:3/3\nR:Event$ CreateToken | ActiveZones$ "
                "Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ Add\nSVar:Add:DB$ ReplaceToken | Type$ AddToken "
                "| TokenScript$ no_such_token\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Two Clues", "Test Sixty Clues", "Test Two Saprolings", "Test Investigate",
                             "Test Fang", "Test Fang", "Test Helm", "Test Missing"}) {
        deck.addCard(name, "main");
    }
    // Two of each real replacer, so one can sit on each side of the table.
    for (const char *name : {"Parallel Lives", "Anointed Procession", "Doubling Season", "Ojer Taq, Deepest Foundation"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DoubleTokenTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw",
                                      "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                      "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
        server.library.addTokenScript("g_1_1_saproling",
                                      "Name:Saproling Token\nManaCost:no cost\nTypes:Creature Saproling\nPT:1/1\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    /// The real Forge script of a replacer, registered under its own name (false: no FORGE_CARDSFOLDER).
    bool loadReal(const char *file)
    {
        const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
        QFile f(folder + "/" + file);
        if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return false;
        }
        server.library.addScript(file, QString::fromUtf8(f.readAll()));
        return true;
    }
};


const char *kRealFiles[] = {"p/parallel_lives.txt", "a/anointed_procession.txt", "d/doubling_season.txt",
                            "o/ojer_taq_deepest_foundation_temple_of_civilization.txt"};

#define NEED_REAL_SCRIPTS()                                                                                          \
    do {                                                                                                             \
        for (const char *file : kRealFiles) {                                                                        \
            if (!loadReal(file)) {                                                                                   \
                GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                         \
            }                                                                                                        \
        }                                                                                                            \
    } while (false)

TEST(DoubleTokenParse, TheForgeShapesAreApplied)
{
    using rules::CardFace;
    using rules::ReplacementSpec;
    using rules::ScriptAbility;
    auto parse = [](const QString &line, const QString &svar) {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(line));
        f.svars.insert("R", svar);
        return ReplacementSpec::parse(f, f.replacements[0]);
    };
    const QString twice = "DB$ ReplaceToken | Type$ Amount";
    const ReplacementSpec dbl = parse("Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ R | EffectOnly$ True", twice);
    EXPECT_EQ(dbl.kind, ReplacementSpec::TokenAmountLine);
    EXPECT_TRUE(dbl.isApplied());
    EXPECT_EQ(dbl.tokenAmount.factor, 2);
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Creature.YouCtrl | ReplaceWith$ R", twice + " | Amount$ Thrice").tokenAmount.factor, 3);
    // No ValidToken$: every token.
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Battlefield | ReplaceWith$ R", twice).kind, ReplacementSpec::TokenAmountLine);
    // Other bodies, player lines, conditions and the Command zone stay manual.
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ R",
                    "DB$ ReplaceToken | Type$ AddToken | Amount$ 1 | TokenScript$ c_a_treasure_sac")
                  .kind,
              ReplacementSpec::TokenAmountLine);
    const ReplacementSpec add =
        parse("Event$ CreateToken | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ R",
              "DB$ ReplaceToken | Type$ AddToken | TokenScript$ c_a_food_sac");
    EXPECT_EQ(add.kind, ReplacementSpec::TokenAmountLine);
    EXPECT_EQ(add.tokenAmount.factor, 1);
    EXPECT_EQ(add.tokenAmount.addScript, QString("c_a_food_sac"));
    EXPECT_EQ(add.tokenAmount.addAmount, 0); // no Amount$: "that many"
    EXPECT_TRUE(add.tokenAmount.playerYou);
    EXPECT_EQ(
        parse("Event$ CreateToken | ActiveZones$ Battlefield | ReplaceWith$ R", "DB$ ReplaceToken | Type$ AddToken")
            .kind,
        ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Battlefield | ReplaceWith$ R",
                    "DB$ ReplaceToken | Type$ AddToken | Amount$ 0 | TokenScript$ x")
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ValidToken$ Treasure | "
                    "ReplaceWith$ R",
                    twice)
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Command | ReplaceWith$ R | EffectOnly$ True", twice).kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ R | Optional$ True", twice).kind, ReplacementSpec::Unsupported);
}

TEST_F(DoubleTokenTest, TheRealScriptsOfTheNamedCardsAreApplied)
{
    NEED_REAL_SCRIPTS();
    for (const char *name : {"Parallel Lives", "Anointed Procession", "Doubling Season", "Ojer Taq, Deepest Foundation"}) {
        const rules::CardScriptLibrary::Lookup found = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(found) << name;
        const rules::CardFace &face = found.script->faces[0];
        bool seen = false;
        for (const rules::ScriptAbility &r : face.replacements) {
            const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, r);
            if (r.api == QLatin1String("CreateToken")) {
                seen = true;
                EXPECT_EQ(spec.kind, rules::ReplacementSpec::TokenAmountLine) << name;
            } else if (r.api == QLatin1String("AddCounter")) {
                // COUNTER-REPLACE already reads Doubling Season's counter half.
                EXPECT_EQ(spec.kind, rules::ReplacementSpec::CounterAmountLine) << name;
            }
        }
        EXPECT_TRUE(seen) << name;
    }
}

TEST_F(DoubleTokenTest, NoReplacerMakesWhatTheSpellSays)
{
    NEED_REAL_SCRIPTS();
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
}

TEST_F(DoubleTokenTest, ADoublerMakesTwiceAsManyAndUndoRemovesEveryOne)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Parallel Lives", ZoneNames::TABLE);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    const int before = table->getCards().size();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(table->getCards().size(), before);
}

TEST_F(DoubleTokenTest, TwoDoublersStackToFourTimes)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Parallel Lives", ZoneNames::TABLE);
    put(players[0], "Anointed Procession", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 8);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
}

TEST_F(DoubleTokenTest, ADoublerAndATriplerMultiplyWhateverTheOrder)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Doubling Season", ZoneNames::TABLE);
    put(players[0], "Ojer Taq, Deepest Foundation", ZoneNames::TABLE);
    // Creature tokens: x2 x3 = x6. A Clue is no creature, so only the doubler applies to it.
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Saprolings", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 12);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 0);
}

TEST_F(DoubleTokenTest, AnOpponentsReplacerDoesNotApplyToTheCaster)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[1], "Parallel Lives", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
    // ... and it applies to its own controller.
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[1]), 4);
}

TEST_F(DoubleTokenTest, InvestigateIsDoubledToo)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Anointed Procession", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Investigate", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
}

TEST_F(DoubleTokenTest, TheTokenCapCountsTheDoubledAmount)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Parallel Lives", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Sixty Clues", ZoneNames::STACK);
    EXPECT_EQ(resolve(players[0], spell), Response::RespContextError);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

} // namespace

TEST_F(DoubleTokenTest, AnAddTokenLineWithoutAmountAddsThatManyAndUndoRemovesBoth)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Fang", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 2); // Forge: no Amount$ is "that many" (Chatterfang)
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 0);
}

TEST_F(DoubleTokenTest, TwoAddTokenLinesGiveTheSameResultInEveryOrder)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Fang", ZoneNames::TABLE);
    put(players[0], "Test Fang", ZoneNames::TABLE);
    // MTG 616.1: each line applies to the event the other already changed; both orders give 2 + 6 tokens.
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 6);
}

TEST_F(DoubleTokenTest, AnAddTokenLineWithADoublerUsesTheBetterOrder)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Helm", ZoneNames::TABLE); // +2 Saprolings on artifact tokens
    put(players[0], "Anointed Procession", ZoneNames::TABLE);
    // 616.1: Helm then the doubler makes 4 Clues + 4 Saprolings, the doubler then Helm 4 Clues + 2: the first is used.
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 4);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 4);
}

TEST_F(DoubleTokenTest, AnAddTokenLineWithADoublerOfOnlyTheAddedTokenGivesTheSameResultInEveryOrder)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Helm", ZoneNames::TABLE);
    put(players[0], "Ojer Taq, Deepest Foundation", ZoneNames::TABLE); // creature tokens only: the Clues aren't tripled
    // Either order gives 2 Clues and 6 Saprolings (Helm adds 2, the tripler then triples the Saprolings).
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 6);
}

TEST_F(DoubleTokenTest, AnOpponentsAddTokenLineDoesNotApplyToTheCaster)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[1], "Test Fang", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 0);
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[1], "g_1_1_saproling"), 2);
}

TEST_F(DoubleTokenTest, ASelectorThatMissesTheTokenAddsNothing)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Helm", ZoneNames::TABLE); // artifact tokens only
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Saprolings", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 2);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_1_1_saproling"), 4); // a Clue is an artifact: two more Saprolings
}

TEST_F(DoubleTokenTest, AnAddTokenLineWithNoScriptForItsTokenRefusesTheEffect)
{
    NEED_REAL_SCRIPTS();
    startGame();
    put(players[0], "Test Missing", ZoneNames::TABLE);
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK)), Response::RespContextError);
    EXPECT_EQ(tokenCount(players[0]), 0);
}
