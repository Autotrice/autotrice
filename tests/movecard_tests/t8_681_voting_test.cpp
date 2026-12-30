/** @file t8_681_voting_test.cpp
 *  @brief t8-681/785: the vote result record. A vote over players keeps each player's vote count; a RepeatEach over
 *         players with AmountFromVotes$ reads it as `Votes`. Scripts are copies of the real cards.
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

// Mob Verdict and a made-up "circle" (Cirdan's shape without its second loop), as written in Forge.
const char *kMobVerdict =
    "Name:Test Mob Verdict\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ Vote | Defined$ Player | Secretly$ True | VotePlayer$ Other | StoreVoteNum$ True | SubAbility$ "
    "DBRepeatOpp | SpellDescription$ Secret council\n"
    "SVar:DBRepeatOpp:DB$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBDamage | AmountFromVotes$ True | "
    "SubAbility$ DBRepeatYou\n"
    "SVar:DBDamage:DB$ DamageAll | NumDmg$ SVar$Votes/Times.2 | ValidCards$ Creature.RememberedPlayerCtrl | "
    "ValidPlayers$ Remembered\n"
    "SVar:DBRepeatYou:DB$ RepeatEach | RepeatPlayers$ You | RepeatSubAbility$ DBDraw | AmountFromVotes$ True\n"
    "SVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ Votes\n";
const char *kCircle =
    "Name:Test Circle\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ Vote | Defined$ Player | Secretly$ True | VotePlayer$ Player | StoreVoteNum$ True | SubAbility$ "
    "DBRepeatDraw | SpellDescription$ Secret council\n"
    "SVar:DBRepeatDraw:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDraw | AmountFromVotes$ True | "
    "SubAbility$ DBRepeatGain\n"
    "SVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ Votes\n"
    "SVar:DBRepeatGain:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBGain | AmountFromVotes$ True\n"
    "SVar:DBGain:DB$ GainLife | Defined$ Remembered | LifeAmount$ 5 | ConditionCheckSVar$ Votes | "
    "ConditionSVarCompare$ EQ0\n";

// A two-choice vote, then the three real Vote-trigger cards (Erestor of the Council, Grudge Keeper, Model of Unity),
// as written in Forge (T8-681 Vote trigger).
const char *kCouncil =
    "Name:Test Council\nManaCost:B\nTypes:Sorcery\n"
    "A:SP$ Vote | Defined$ Player | Choices$ DBLeft,DBRight | SpellDescription$ Will of the council\n"
    "SVar:DBLeft:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Left\n"
    "SVar:DBRight:DB$ GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Right\n";
const char *kErestor =
    "Name:Erestor of the Council\nManaCost:1 G U\nTypes:Legendary Creature Elf Noble\nPT:2/4\n"
    "T:Mode$ Vote | TriggerZones$ Battlefield | Execute$ TrigTreasure | List$ OppVotedSame,OppVotedDiff\n"
    "SVar:TrigTreasure:DB$ Token | TokenScript$ c_a_treasure_sac | TokenOwner$ TriggeredOpponentVotedSame | "
    "SubAbility$ DBScry\n"
    "SVar:DBScry:DB$ Scry | ScryNum$ X | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw\n"
    "SVar:X:TriggeredPlayersOpponentVotedDiff$Amount\n";
const char *kGrudgeKeeper = "Name:Grudge Keeper\nManaCost:1 B\nTypes:Creature Zombie Wizard\nPT:2/1\n"
                            "T:Mode$ Vote | TriggerZones$ Battlefield | Execute$ TrigLoseLife | List$ OppVotedDiff\n"
                            "SVar:TrigLoseLife:DB$ LoseLife | Defined$ TriggeredOpponentVotedDiff | LifeAmount$ 2\n";
const char *kModelOfUnity =
    "Name:Model of Unity\nManaCost:3\nTypes:Artifact\n"
    "T:Mode$ Vote | TriggerZones$ Battlefield | Execute$ TrigScry | List$ OppVotedSame\n"
    "SVar:TrigScry:DB$ Scry | Defined$ TriggeredOpponentVotedSame & You | ScryNum$ 2 | Optional$ True\n"
    "A:AB$ Mana | Cost$ T | Produced$ Any\n";

const char *kScripts[][2] = {
    {"council", kCouncil},
    {"erestor", kErestor},
    {"grudge_keeper", kGrudgeKeeper},
    {"model_of_unity", kModelOfUnity},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"mob_verdict", kMobVerdict},
    {"circle", kCircle},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Mob Verdict", "main");
    deck.addCard("Test Circle", "main");
    deck.addCard("Test Council", "main");
    deck.addCard("Erestor of the Council", "main");
    deck.addCard("Grudge Keeper", "main");
    deck.addCard("Model of Unity", "main");
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_681VotingTest : public ::testing::Test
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

TEST(T8_681VotingSupport, VotePlayerWithAmountFromVotesIsSupported)
{
    EXPECT_TRUE(faceReasons(QString::fromLatin1(kMobVerdict)).isEmpty())
        << faceReasons(QString::fromLatin1(kMobVerdict)).join(", ").toStdString();
    EXPECT_TRUE(faceReasons(QString::fromLatin1(kCircle)).isEmpty())
        << faceReasons(QString::fromLatin1(kCircle)).join(", ").toStdString();
}

TEST(T8_681VotingSupport, AmountFromVotesWithoutAPlayerVoteStaysManual)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:N\nManaCost:B\nTypes:Sorcery\n"
        "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBRep\n"
        "SVar:DBRep:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDraw | AmountFromVotes$ True\n"
        "SVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ Votes\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:RepeatEach.AmountFromVotes")))
        << reasons.join(", ").toStdString();
}

TEST(T8_681VotingSupport, VotePlayerBesideChoicesStaysManual)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:N\nManaCost:B\nTypes:Sorcery\n"
                                   "A:SP$ Vote | Defined$ Player | VotePlayer$ Player | Choices$ DBA\n"
                                   "SVar:DBA:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Vote.VotePlayer"))) << reasons.join(", ").toStdString();
}

TEST_F(T8_681VotingTest, MobVerdictCountsVotesPerPlayer)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Mob Verdict", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = handSize(players[0]);
    const int handB = handSize(players[1]);
    Server_Card *bear = put(players[1], "Test Bear"); // B's creature takes the damage meant for B's side
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    vote(players[0], 0); // A: another player, in seat order B, C -> B
    vote(players[1], 0); // B: A, C -> A
    vote(players[2], 0); // C: A, B -> A
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "B got one vote: 2 damage";
    EXPECT_TRUE(bear->getDamage() >= 2 || bear->getZone()->getName() != QLatin1String(ZoneNames::TABLE))
        << "and so did B's creature";
    EXPECT_EQ(players[2]->getLifeTotal(), 40) << "C got none";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), handBefore + 2) << "A got two votes: draw two";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(handSize(players[0]), handBefore);
    EXPECT_EQ(handSize(players[1]), handB) << "nothing happened to B's hand either way";
}

TEST_F(T8_681VotingTest, AVoteForAnyPlayerGivesEachPlayerTheirOwnCount)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Circle", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handA = handSize(players[0]);
    const int handB = handSize(players[1]);
    const int handC = handSize(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    vote(players[0], 0); // A: A
    vote(players[1], 0); // B: A
    vote(players[2], 1); // C: B
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), handA + 2);
    EXPECT_EQ(handSize(players[1]), handB + 1);
    EXPECT_EQ(handSize(players[2]), handC);
    EXPECT_EQ(players[2]->getLifeTotal(), 45) << "the player with no votes gains 5";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), handA);
}

TEST(T8_681VotingSupport, TheVoteTriggerCardsAreSupported)
{
    for (const char *script : {kErestor, kGrudgeKeeper, kModelOfUnity}) {
        EXPECT_TRUE(faceReasons(QString::fromLatin1(script)).isEmpty())
            << faceReasons(QString::fromLatin1(script)).join(", ").toStdString();
    }
}

TEST(T8_681VotingSupport, AVoteTriggerListOtherThanTheOppListsStaysManual)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:N\nManaCost:B\nTypes:Creature Bear\nPT:1/1\n"
                                   "T:Mode$ Vote | TriggerZones$ Battlefield | Execute$ TrigLife | List$ Everyone\n"
                                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8_681VotingSupport, VotedListsOutsideAVoteTriggerStayManual)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:N\nManaCost:B\nTypes:Creature Bear\nPT:1/1\n"
                                   "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ "
                                   "Battlefield | Execute$ TrigLife\n"
                                   "SVar:TrigLife:DB$ LoseLife | Defined$ TriggeredOpponentVotedDiff | "
                                   "LifeAmount$ 2\n"));
    EXPECT_FALSE(reasons.isEmpty());
}

// The triggers on A's side watch a vote of A, B and C. A voted left; B voted left (the same), C voted right (a
// different choice).
class T8_681VoteTriggerTest : public T8_681VotingTest
{
protected:
    void castVote(unsigned a, unsigned b, unsigned c)
    {
        Server_Card *spell = put(players[0], "Test Council", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        vote(players[0], a);
        vote(players[1], b);
        vote(players[2], c);
        ASSERT_EQ(game->getPendingResolve(), nullptr);
    }

    QList<Server_Card *> offersOf(Server_Player *player) const
    {
        QList<Server_Card *> found;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                found.append(card);
            }
        }
        return found;
    }

    void resolveOffers(Server_Player *player)
    {
        for (Server_Card *offer : offersOf(player)) {
            GameEventStorage ges;
            const auto code = resolve(player, offer, ges);
            ASSERT_EQ(code, Response::RespOk);
        }
    }
};

TEST_F(T8_681VoteTriggerTest, GrudgeKeeperDrainsOnlyTheOpponentWhoVotedDifferently)
{
    startGame();
    ASSERT_NE(put(players[0], "Grudge Keeper"), nullptr);
    castVote(0, 0, 1);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    resolveOffers(players[0]);
    EXPECT_EQ(players[2]->getLifeTotal(), 38) << "C voted for a choice A did not";
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "B voted as A did";
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "A gained 1 from the vote";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(T8_681VoteTriggerTest, TheWatcherOnlyHearsAboutOpponentsWhoVoted)
{
    startGame();
    ASSERT_NE(put(players[1], "Grudge Keeper"), nullptr);
    castVote(0, 0, 1);
    resolveOffers(players[1]);
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "A voted as B did";
    EXPECT_EQ(players[2]->getLifeTotal(), 38) << "C voted differently from B";
}

TEST_F(T8_681VoteTriggerTest, ErestorGivesTheSameVotersTreasureScriesAndDraws)
{
    startGame();
    ASSERT_NE(put(players[0], "Erestor of the Council"), nullptr);
    const int handBefore = handSize(players[0]);
    const int tableB = int(zone(players[1], ZoneNames::TABLE)->getCards().size());
    castVote(0, 0, 1);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    resolveOffers(players[0]);
    // The scry for one (C voted differently) may ask A to order the top card.
    while (game->getPendingResolve() && game->getPendingResolve()->responderId == players[0]->getPlayerId()) {
        GameEventStorage ges;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {}, ges), Response::RespOk);
    }
    EXPECT_EQ(int(zone(players[1], ZoneNames::TABLE)->getCards().size()), tableB + 1) << "B got a Treasure";
    EXPECT_EQ(int(zone(players[2], ZoneNames::TABLE)->getCards().size()), 0) << "C voted differently";
    EXPECT_EQ(handSize(players[0]), handBefore + 1) << "A draws a card";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(int(zone(players[1], ZoneNames::TABLE)->getCards().size()), tableB);
    EXPECT_EQ(handSize(players[0]), handBefore);
}

TEST_F(T8_681VoteTriggerTest, ModelOfUnityOffersTheScryToYouAndTheSameVoters)
{
    startGame();
    ASSERT_NE(put(players[0], "Model of Unity"), nullptr);
    castVote(0, 0, 1);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offersOf(players[0]).first(), ges), Response::RespOk);
    // Each scry is optional: the engine asks, never scrying on its own.
    EXPECT_NE(game->getPendingResolve(), nullptr);
}

TEST_F(T8_681VotingTest, AutomationOffAsksNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Circle", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}
} // namespace
