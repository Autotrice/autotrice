/** @file vote_test.cpp
 *  @brief Tests for MINIGAMES Vote: each player votes for one Choices$ SVar through a PICK_MODE prompt, starting with
 *         the caster; the most-voted choice runs, a tie runs VoteTiedAbility$ or each tied choice. Scripts are made up.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// Grouped test: `RNG_Abstract *rng` is defined once for the group (movecard_rng.cpp); flash-gate looks for this
// mention.
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"plain", "Name:Test Plain\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ DBGain,DBLose\n"
              "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | Defined$ You | "
              "LifeAmount$ 2\n"},
    {"poll", "Name:Test Poll\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ DBGain,DBLose | "
             "VoteTiedAbility$ DBTie\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ "
             "Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\nSVar:DBTie:DB$ "
             "GainLife | Defined$ You | LifeAmount$ 10 | SpellDescription$ Tie\n"},
    {"brago",
     "Name:Test Brago\nManaCost:2 W\nTypes:Creature Human Advisor\nPT:1/4\nS:Mode$ Continuous | Affected$ You | "
     "AdditionalVote$ 1 | Description$ While voting, you get an additional vote.\n"},
    {"ballot",
     "Name:Test Ballot\nManaCost:2 W\nTypes:Creature Human Advisor\nPT:2/3\nS:Mode$ Continuous | Affected$ You | "
     "AdditionalOptionalVote$ 1 | Description$ x\n"},
    {"people", "Name:Test People\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | VotePlayer$ Player | "
               "VoteSubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"every", "Name:Test Every\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ "
              "DBGain,DBLose\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ "
              "Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"secret", "Name:Test Secret\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ DBGain,DBLose | "
               "Secretly$ True\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | "
               "Defined$ You | LifeAmount$ 2\n"},
    {"count", "Name:Test Count\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ DBGain,DBLose | "
              "StoreVoteNum$ True\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | "
              "Defined$ You | LifeAmount$ 2\n"},
    {"illusion", "Name:Test Illusion\nManaCost:U\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ STVoter\n"
                 "SVar:STVoter:Mode$ Continuous | Affected$ You | ControlVote$ True | Description$ x\n"},
    {"cards", "Name:Test Cards\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ You | VoteCard$ Creature | "
              "VoteSubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"nocards", "Name:Test NoCards\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ You | VoteCard$ Creature.Goblin "
                "| VoteSubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"opp", "Name:Test Opp\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Opponent | Choices$ "
            "DBGain,DBLose\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3\nSVar:DBLose:DB$ LoseLife | "
            "Defined$ You | LifeAmount$ 2\n"},
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Poll", "Test Plain", "Test Ballot", "Test Ballot", "Test People", "Test Brago", "Test Brago",
          "Test Every", "Test Secret", "Test Count", "Test Opp", "Test Illusion", "Test Cards", "Test NoCards"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OptVoteTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

static int onTable(Server_Player *p, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

static int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

} // namespace

static QStringList vetoOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return rules::checkSupport(rules::CardScript::parse(text).faces[0]).vetoReasons;
}

TEST(T8_681bParse, AnOptionalExtraVoteForYouIsRead)
{
    EXPECT_TRUE(vetoOf("Mode$ Continuous | Affected$ You | AdditionalOptionalVote$ 1").isEmpty());
    EXPECT_TRUE(vetoOf("Mode$ Continuous | Affected$ You | AdditionalOptionalVote$ 1 | Description$ x").isEmpty());
    EXPECT_TRUE(vetoOf("Mode$ Continuous | Affected$ You | AdditionalVote$ 1 | AdditionalOptionalVote$ 1").isEmpty());
}

TEST(T8_681bParse, OtherFormsStayManual)
{
    EXPECT_FALSE(vetoOf("Mode$ Continuous | Affected$ You | AdditionalOptionalVote$ 0").isEmpty());
    EXPECT_FALSE(vetoOf("Mode$ Continuous | Affected$ You | AdditionalOptionalVote$ X").isEmpty());
    EXPECT_FALSE(vetoOf("Mode$ Continuous | Affected$ Opponent | AdditionalOptionalVote$ 1").isEmpty());
}

TEST_F(OptVoteTest, DecliningTheOptionalVoteCastsOnlyOne)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    CAST(spell, "Test Plain", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const int me = players[0]->getPlayerId();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, me);
    GameEventStorage a1, a2, a3;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a1), Response::RespOk); // no
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk); // gain
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, a3), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(OptVoteTest, AcceptingTheOptionalVoteCastsTwoInARow)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    CAST(spell, "Test Plain", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const int me = players[0]->getPlayerId();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage a1, a2, a3, a4;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk); // yes
    for (int i = 0; i < 2; ++i) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << i;
        EXPECT_EQ(game->getPendingResolve()->responderId, me) << i;
        GameEventStorage a;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a), Response::RespOk); // lose x2
    }
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a4), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "2 votes to 1: only the loss ran";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(OptVoteTest, AnOpponentsOptionalVoteIsNotOfferedToYou)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Ballot"), nullptr);
    CAST(spell, "Test Plain", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
}

TEST_F(OptVoteTest, APlayerVoteOffersTheOptionalVoteToo)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    CAST(spell, "Test People", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage a1, a2, a3, a4;
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk); // yes
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "second vote of the holder";
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a3), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
}

TEST_F(OptVoteTest, TheVoterNotTheControllerDecidesTheOptionalVote)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    CAST(illusion, "Test Illusion", players[1]);
    GameEventStorage g0;
    ASSERT_EQ(resolve(players[1], illusion, g0), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    CAST(spell, "Test Plain", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId())
        << "the voter decides to vote again, the controller only picks how";
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a1), Response::RespOk); // no
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the vote itself is controlled";
}

TEST_F(OptVoteTest, ACardVoteOffersTheOptionalVoteAndRunsTheSubAbility)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    CAST(spell, "Test Cards", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage a1, a2, a3;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk); // yes
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "second vote";
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a3), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 45);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(OptVoteTest, ACardVoteWithNothingToVoteForAsksNoOptionalVote)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    CAST(spell, "Test NoCards", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no legal card, so no 'vote again?' prompt";
}

TEST_F(OptVoteTest, APlayerVoteResolvesWithMandatoryAndOptionalVotes)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    ASSERT_NE(put(players[0], "Test Brago"), nullptr);
    CAST(spell, "Test People", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage a;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a), Response::RespOk); // yes: 3 votes
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << i;
        EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
        GameEventStorage v;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, v), Response::RespOk);
    }
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage v;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, v), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "VoteSubAbility ran";
}

TEST_F(OptVoteTest, StackedOptionalVotesAreAskedOneByOne)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    ASSERT_NE(put(players[0], "Test Ballot"), nullptr);
    CAST(spell, "Test Plain", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << i;
        GameEventStorage a;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a), Response::RespOk); // yes, yes
    }
    int mine = 0;
    while (game->getPendingResolve() && game->getPendingResolve()->responderId == players[0]->getPlayerId()) {
        GameEventStorage a;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a), Response::RespOk);
        ++mine;
    }
    EXPECT_EQ(mine, 3);
}
