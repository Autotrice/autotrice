/** @file t8_792_continuous_gates_test.cpp
 *  @brief t8-792: Continuous statics behind a `Condition$` gate. A maximum-hand-size line (Delirium) and a graveyard
 *         keyword grant (your turn only) run while the gate holds. Real Forge scripts from FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::HAND_SIZE_EXCEEDED) {
                lastLimit = event.GetExtension(Event_GameLogNotice::ext).limit();
            }
        }
    }
    int lastLimit = -2;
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

/// The tests of this file run the real scripts, which aren't in this repository.
bool hasForgeScripts()
{
    return !QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER")).isEmpty();
}

QString forgeScript(const char *path)
{
    QFile file(QDir(QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER")))
                   .filePath(QString::fromLatin1(path) + QStringLiteral(".txt")));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:R\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | Cost$ R | Defined$ You | LifeAmount$ 2\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Relic", "main");
        deck.addCard("Forest", "main");
    }
    deck.addCard("Winter, Misanthropic Guide", "main");
    deck.addCard("Scotty, Miracle Worker", "main");
    deck.addCard("Six", "main");
    return deck.writeToString_Native().toStdString();
}

class T8792ContinuousGatesTest : public ::testing::Test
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
        if (!hasForgeScripts()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *path : {"w/winter_misanthropic_guide", "s/six", "s/scotty_miracle_worker"}) {
            const QString text = forgeScript(path);
            ASSERT_FALSE(text.isEmpty()) << "not in FORGE_CARDSFOLDER: " << path;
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
                          .commanderRules = true,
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

    /// Moves the first card called @p name from hand or library into @p to and returns it there.
    static Server_Card *moveTo(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                if (qstrcmp(from, to) == 0) {
                    return cards[i];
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

    /// Casts by dragging the graveyard card onto the stack and returns it there.
    Server_Card *castFromGrave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::GRAVE), {&move}, zone(player, ZoneNames::STACK), 0, 0),
                  Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const Server_Counter *c : player->getCounters()) {
            const QString name = c->getName();
            if (name == QLatin1String("w") || name == QLatin1String("u") || name == QLatin1String("b") ||
                name == QLatin1String("r") || name == QLatin1String("g") || name == QLatin1String("x")) {
                n += c->getCount();
            }
        }
        return n;
    }

    void addPool(const char *counter, int n)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }

    /// Pays {R} for @p spell with a chosen payment; the response carries what the server said.
    Response_PayCost payRed(Server_Player *player, Server_Card *spell, Response::ResponseCode *code = nullptr)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.mutable_payment()->set_r(1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode result = player->cmdPayCost(pay, rc, ges);
        if (code) {
            *code = result;
        }
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? *re : Response_PayCost();
    }

    /// Puts one card of each named kind into @p player's graveyard.
    void bury(Server_Player *player, const QStringList &names)
    {
        for (const QString &name : names) {
            moveTo(player, name, ZoneNames::GRAVE);
        }
    }

    bool grantsRetrace(const Server_Card *card)
    {
        return grantedGraveyardKeywordsOf(game, server.library, card).keywords.contains(QStringLiteral("Retrace"));
    }
};

} // namespace

TEST(T8792ContinuousGatesSupport, TheRealScriptsAreSupported)
{
    if (!hasForgeScripts()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *path : {"w/winter_misanthropic_guide", "s/six", "s/scotty_miracle_worker"}) {
        const rules::CardScript script = rules::CardScript::parse(forgeScript(path));
        ASSERT_FALSE(script.faces.isEmpty()) << path;
        const rules::FaceSupport support = rules::checkSupport(script.faces.first());
        EXPECT_FALSE(support.vetoed) << path << ": " << support.vetoReasons.join(QLatin1Char(' ')).toStdString();
    }
}

TEST(T8792ContinuousGatesSupport, AGatedGraveyardHiddenKeywordStaysRefused)
{
    // The hidden keyword is read into the card facts without the gate, so the gate is not accepted with it.
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Test Ember\nTypes:Creature\nPT:1/1\nS:Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard "
        "| EffectZone$ Graveyard | AddHiddenKeyword$ CARDNAME count as Flame Burst. | Condition$ PlayerTurn\n"));
    EXPECT_TRUE(rules::checkSupport(script.faces.first()).vetoed);
}

TEST_F(T8792ContinuousGatesTest, DeliriumShrinksAnOpponentsMaximumHandSize)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *hand = players[active == players[0]->getPlayerId() ? 0 : 1];
    Server_Player *owner = players[active == players[0]->getPlayerId() ? 1 : 0];
    moveTo(owner, QStringLiteral("Winter, Misanthropic Guide"), ZoneNames::TABLE);
    bury(owner, {"Test Bear", "Test Bolt", "Forest"});
    GameEventStorage ges;
    hand->drawCards(ges, 9 - zone(hand, ZoneNames::HAND)->getCards().size());
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);
    EXPECT_EQ(uis[0]->lastLimit, 7) << "three card types: no delirium";
    bury(owner, {"Test Relic"});
    game->nextTurn(); // held again: the limit is read and announced again
    EXPECT_EQ(uis[0]->lastLimit, 3) << "seven minus four card types";
}

TEST_F(T8792ContinuousGatesTest, SixGrantsRetraceOnlyDuringItsControllersTurn)
{
    startGame();
    const int active = game->getActivePlayer();
    Server_Player *mine = players[active == players[0]->getPlayerId() ? 0 : 1];
    Server_Player *theirs = players[active == players[0]->getPlayerId() ? 1 : 0];
    moveTo(mine, QStringLiteral("Six"), ZoneNames::TABLE);
    moveTo(theirs, QStringLiteral("Six"), ZoneNames::TABLE);
    const Server_Card *bear = moveTo(mine, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    const Server_Card *bolt = moveTo(mine, QStringLiteral("Test Bolt"), ZoneNames::GRAVE);
    const Server_Card *otherBear = moveTo(theirs, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    EXPECT_TRUE(grantsRetrace(bear));
    EXPECT_FALSE(grantsRetrace(bolt)) << "not a permanent card";
    EXPECT_FALSE(grantsRetrace(otherBear)) << "not that player's turn";
}

TEST_F(T8792ContinuousGatesTest, ScottyGrantsBeamMeUpOnlyInItsControllersMainPhases)
{
    startGame();
    Server_Player *mine = players[game->getActivePlayer() == players[0]->getPlayerId() ? 0 : 1];
    moveTo(mine, QStringLiteral("Scotty, Miracle Worker"), ZoneNames::TABLE);
    const Server_Card *bolt = moveTo(mine, QStringLiteral("Test Bolt"), ZoneNames::GRAVE);
    const auto beams = [&] {
        return grantedGraveyardKeywordsOf(game, server.library, bolt).keywords.contains(QStringLiteral("Beam me up"));
    };
    game->setActivePhase(1); // upkeep
    EXPECT_FALSE(beams());
    game->setActivePhase(3); // first main phase
    EXPECT_TRUE(beams());
}

TEST_F(T8792ContinuousGatesTest, AGrantedRetraceCastDiscardsALandAndUndoes)
{
    startGame();
    Server_Player *mine = players[game->getActivePlayer() == players[0]->getPlayerId() ? 0 : 1];
    moveTo(mine, QStringLiteral("Six"), ZoneNames::TABLE);
    moveTo(mine, QStringLiteral("Forest"), ZoneNames::HAND);
    game->setActivePhase(3); // a main phase: a creature spell is sorcery speed
    const int lands = zone(mine, ZoneNames::HAND)->getCards().size();
    Server_Card *spell = castFromGrave(mine, moveTo(mine, QStringLiteral("Test Bear"), ZoneNames::GRAVE));
    ASSERT_NE(spell, nullptr);
    for (Server_Counter *c : mine->getCounters()) {
        if (c->getName() == QLatin1String("r")) {
            (void)c->setCount(1);
        }
    }

    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.mutable_payment()->set_r(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(mine->cmdPayCost(pay, rc, ges), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr) << "the land to discard is asked for";
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt->promptId);
    answer.add_option(0);
    ASSERT_EQ(mine->cmdPromptResponse(answer, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(mine, ZoneNames::HAND)->getCards().size(), lands - 1);

    Command_UndoMana undo;
    ASSERT_EQ(mine->cmdUndoMana(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(mine, ZoneNames::HAND)->getCards().size(), lands);
}
