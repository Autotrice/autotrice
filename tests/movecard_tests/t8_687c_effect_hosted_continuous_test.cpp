/** @file t8_687c_effect_hosted_continuous_test.cpp
 *  @brief t8-687c: an Effect-hosted `ControlVote$ True` static (Illusion of Choice): its controller answers every
 *         voter's prompt for the rest of the turn.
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
#include <libcockatrice/protocol/pb/command_concede.pb.h>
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

const char *kIllusion =
    "Name:Illusion of Choice\nManaCost:U\nTypes:Instant\n"
    "A:SP$ Effect | StaticAbilities$ STVoter | SubAbility$ DBDraw | SpellDescription$ You choose how each player votes "
    "this turn. Draw a card.\n"
    "SVar:DBDraw:DB$ Draw\n"
    "SVar:STVoter:Mode$ Continuous | Affected$ You | ControlVote$ True | Description$ You choose how each player votes "
    "this turn.\n";
const char *kCouncil =
    "Name:Test Council\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ Vote | Defined$ Player | Choices$ DBLeft,DBRight | SpellDescription$ Will of the council\n"
    "SVar:DBLeft:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Left\n"
    "SVar:DBRight:DB$ GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Right\n";

const char *kCardVote =
    "Name:Test Card Vote\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ Vote | Defined$ Player | VoteCard$ Creature | VoteSubAbility$ DBExile\n"
    "SVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Exile\n";
const char *kPlayerVote =
    "Name:Test Player Vote\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ Vote | Defined$ Player | Secretly$ True | VotePlayer$ Player | StoreVoteNum$ True | SubAbility$ DBGain\n"
    "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n";

const char *kScripts[][2] = {
    {"cardvote", kCardVote},
    {"playervote", kPlayerVote},
    {"illusion", kIllusion},
    {"council", kCouncil},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Illusion of Choice", "main");
    deck.addCard("Test Council", "main");
    deck.addCard("Test Card Vote", "main");
    deck.addCard("Test Player Vote", "main");
    deck.addCard("Illusion of Choice", "main");
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_687cControlVoteTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n"
                                      "A:AB$ Mana | Cost$ T Sac<1/CARDNAME/this token> | Produced$ Any | Amount$ 1\n");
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

    /// The next voter answers choice @p option; checks it is @p voter's turn to vote.
    int handSize(Server_Player *player) const
    {
        return int(zone(player, ZoneNames::HAND)->getCards().size());
    }

    void vote(Server_Player *voter, unsigned option)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(game->getPendingResolve()->responderId, voter->getPlayerId());
        GameEventStorage ges;
        ASSERT_EQ(answer(voter, game->getPendingResolve()->promptId, {option}, ges), Response::RespOk);
        game->offerZoneBatches(ges); // what processGameCommand does after every PROMPT_RESPONSE
    }
};

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

TEST(T8_687cControlVoteSupport, IllusionOfChoiceIsSupported)
{
    const QStringList reasons = faceReasons(QString::fromLatin1(kIllusion));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(T8_687cControlVoteSupport, ControlVoteBesideAnotherKeyStaysManual)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:N\nManaCost:U\nTypes:Instant\n"
                       "A:SP$ Effect | StaticAbilities$ ST\n"
                       "SVar:ST:Mode$ Continuous | Affected$ You | ControlVote$ True | AddKeyword$ Flying\n"));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8_687cControlVoteSupport, ControlVoteOnAnotherPlayerStaysManual)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:N\nManaCost:U\nTypes:Instant\n"
                                   "A:SP$ Effect | StaticAbilities$ ST\n"
                                   "SVar:ST:Mode$ Continuous | Affected$ Player.Opponent | ControlVote$ True\n"));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST_F(T8_687cControlVoteTest, WithoutIllusionEachPlayerAnswersTheirOwnVote)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    vote(players[0], 0);
    vote(players[1], 0); // B answers B's own vote
    vote(players[2], 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(T8_687cControlVoteTest, IllusionControllerAnswersEveryVoteThisTurn)
{
    startGame();
    Server_Card *illusion = put(players[1], "Illusion of Choice", ZoneNames::STACK);
    ASSERT_NE(illusion, nullptr);
    const int handB = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], illusion, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[1]), handB + 1) << "Draw still resolves";

    Server_Card *spell = put(players[0], "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell, ges2), Response::RespOk);
    // Voters are A, B, C in seat order; B (the Illusion's controller) answers all three prompts.
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << "prompt " << i;
        EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "prompt " << i;
        GameEventStorage answerEvents;
        ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, answerEvents), Response::RespOk);
        game->offerZoneBatches(answerEvents);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 42) << "all votes went to the right-hand choice, run for the caster";
}

TEST_F(T8_687cControlVoteTest, UndoOfIllusionRestoresOwnVoting)
{
    startGame();
    Server_Card *illusion = put(players[1], "Illusion of Choice", ZoneNames::STACK);
    ASSERT_NE(illusion, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], illusion, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[1], undoEvents), Response::RespOk);
    Server_Card *spell = put(players[0], "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell, ges2), Response::RespOk);
    vote(players[0], 0);
    vote(players[1], 0);
}

TEST_F(T8_687cControlVoteTest, NewestIllusionTakesTheVotes)
{
    startGame();
    Server_Card *first = put(players[0], "Illusion of Choice", ZoneNames::STACK);
    ASSERT_NE(first, nullptr);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[0], first, g1), Response::RespOk);
    Server_Card *second = put(players[1], "Illusion of Choice", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], second, g2), Response::RespOk);

    Server_Card *spell = put(players[2], "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage g3;
    ASSERT_EQ(resolve(players[2], spell, g3), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId())
        << "the most recently resolved Illusion decides";
}

TEST_F(T8_687cControlVoteTest, PromptNamesTheVoterWhenSomeoneElseAnswers)
{
    startGame();
    Server_Card *illusion = put(players[1], "Illusion of Choice", ZoneNames::STACK);
    ASSERT_NE(illusion, nullptr);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], illusion, g1), Response::RespOk);
    Server_Card *spell = put(players[0], "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], spell, g2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.startsWith(QStringLiteral("A's vote: ")))
        << game->getPendingResolve()->spec.text.toStdString();
    GameEventStorage a1;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    game->offerZoneBatches(a1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->getPendingResolve()->spec.text.contains(QStringLiteral("vote: ")))
        << "B answers B's own vote, so no name is added";
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    game->offerZoneBatches(a2);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.startsWith(QStringLiteral("C's vote: ")))
        << game->getPendingResolve()->spec.text.toStdString();
}

TEST_F(T8_687cControlVoteTest, OwnVotePromptIsNotPrefixed)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage g;
    ASSERT_EQ(resolve(players[0], spell, g), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->getPendingResolve()->spec.text.contains(QStringLiteral("vote: ")));
}

TEST_F(T8_687cControlVoteTest, CardVoteIsAnsweredByIllusionControllerAndNamesVoter)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *illusion = put(players[1], "Illusion of Choice", ZoneNames::STACK);
    ASSERT_NE(illusion, nullptr);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], illusion, g1), Response::RespOk);
    Server_Card *spell = put(players[0], "Test Card Vote", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], spell, g2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_TRUE(game->getPendingResolve()->spec.text.startsWith(QStringLiteral("A's vote: ")))
        << game->getPendingResolve()->spec.text.toStdString();
}

TEST_F(T8_687cControlVoteTest, PlayerVoteIsAnsweredByIllusionControllerAndNamesVoter)
{
    startGame();
    Server_Card *illusion = put(players[1], "Illusion of Choice", ZoneNames::STACK);
    ASSERT_NE(illusion, nullptr);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], illusion, g1), Response::RespOk);
    Server_Card *spell = put(players[0], "Test Player Vote", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], spell, g2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_TRUE(game->getPendingResolve()->spec.text.startsWith(QStringLiteral("A's vote: ")))
        << game->getPendingResolve()->spec.text.toStdString();
}

TEST_F(T8_687cControlVoteTest, IllusionControllerConcedingClosesTheOpenPrompt)
{
    startGame();
    Server_Card *illusion = put(players[1], "Illusion of Choice", ZoneNames::STACK);
    ASSERT_NE(illusion, nullptr);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[1], illusion, g1), Response::RespOk);
    Server_Card *spell = put(players[0], "Test Council", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], spell, g2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage g3;
    ASSERT_EQ(players[1]->cmdConcede(Command_Concede(), rc, g3), Response::RespOk);
    if (game->getPendingResolve()) {
        EXPECT_NE(game->getPendingResolve()->responderId, players[1]->getPlayerId())
            << "a conceded controller must not be left holding the prompt";
    }
}

} // namespace
