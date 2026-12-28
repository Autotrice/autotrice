/** @file t8_541_tribute_opponent_chosen_counters_if_tribute_wa_test.cpp
 *  @brief Tribute: an opponent of the controller may put counters on the creature as it enters, and "if tribute
 *         wasn't paid" runs the TrigNotTribute body. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    // Fanatic of Xenagos shape.
    {"fanatic", "Name:Test Fanatic\nManaCost:1 R G\nTypes:Creature Centaur Warrior\nPT:3/3\nK:Tribute:1\n"
                "SVar:TrigNotTribute:DB$ Pump | Defined$ Self | NumAtt$ +1 | NumDef$ +1 | KW$ Haste | "
                "SpellDescription$ When CARDNAME enters, if tribute wasn't paid, it gets +1/+1 and gains haste "
                "until end of turn.\n"},
    {"hydra", "Name:Test Tribute Four\nManaCost:3 R\nTypes:Creature Hydra\nPT:2/2\nK:Tribute:4\n"
              "SVar:TrigNotTribute:DB$ GainLife | LifeAmount$ 4\n"},
    {"twice", "Name:Test Tribute Twice\nManaCost:3 R\nTypes:Creature Hydra\nPT:2/2\nK:Tribute:1\nK:Tribute:2\n"
              "SVar:TrigNotTribute:DB$ GainLife | LifeAmount$ 4\n"},
    {"nobody", "Name:Test Tribute Nothing\nManaCost:3 R\nTypes:Creature Hydra\nPT:2/2\nK:Tribute:1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Fanatic", "Test Tribute Four", "Test Tribute Twice", "Test Tribute Nothing"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 45; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TributeTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        startGame();
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        if (faceDown) {
            cmd->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
        }
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name, bool faceDown = false)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE, faceDown);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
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

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    bool hasHaste(const Server_Card *card)
    {
        return combatKeywordsOf(server.library, card).contains(QStringLiteral("Haste"));
    }
};

int p1p1(const Server_Card *card)
{
    return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("+1/+1")));
}

} // namespace

TEST_F(TributeTest, TributeParsesIntoAnOpponentChoiceAndAnEntersTrigger)
{
    const auto lookup = server.library.find(QStringLiteral("Test Fanatic"));
    ASSERT_NE(lookup.script, nullptr);
    const rules::CardFace &face = lookup.script->faces[lookup.face];
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(face);
    EXPECT_TRUE(spec.isReadable());
    EXPECT_TRUE(spec.opponentChooses());
    EXPECT_EQ(spec.branchSvars, (QStringList{"TributeCounter", "TributeNone"}));
    ASSERT_EQ(face.triggers.size(), 1);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Execute")), QString("TrigNotTribute"));
    const rules::FaceSupport support = rules::checkSupport(face);
    bool seen = false;
    for (const rules::KeywordSupport &kw : support.keywordLines) {
        if (kw.family == QLatin1String("Tribute")) {
            seen = true;
            EXPECT_TRUE(kw.recognised);
            EXPECT_TRUE(kw.reasons.isEmpty()) << kw.reasons.join(',').toStdString();
        }
    }
    EXPECT_TRUE(seen);
}

TEST_F(TributeTest, ASecondTributeOrAMissingTriggerBodyStaysManual)
{
    for (const char *name : {"Test Tribute Twice", "Test Tribute Nothing"}) {
        const auto lookup = server.library.find(QString::fromLatin1(name));
        ASSERT_NE(lookup.script, nullptr) << name;
        const rules::CardFace &face = lookup.script->faces[lookup.face];
        EXPECT_FALSE(rules::EtbChooseSpec::parse(face).present) << name;
        EXPECT_TRUE(face.triggers.isEmpty()) << name;
        for (const rules::KeywordSupport &kw : rules::checkSupport(face).keywordLines) {
            if (kw.family == QLatin1String("Tribute")) {
                EXPECT_TRUE(kw.reasons.contains(QStringLiteral("keyword:Tribute.shape"))) << name;
            }
        }
    }
}

TEST_F(TributeTest, TheOpponentIsAskedNotTheController)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_NE(answer(players[0], {0}), Response::RespOk) << "the controller may not pay for the opponent";
    EXPECT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(fanatic), 0);
}

TEST_F(TributeTest, PaidTributePutsTheCountersOnAndTheTriggerDoesNotRun)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(fanatic), 1);
    EXPECT_TRUE(fanatic->isTributePaid());
    EXPECT_FALSE(fanatic->isTributeDeclined());
    EXPECT_EQ(fanatic->getPT(), QString("4/4"));
    EXPECT_FALSE(hasHaste(fanatic));
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "tribute was paid: no trigger";
}

TEST_F(TributeTest, ADeclinedTributeRunsTheNotPaidBody)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], {1}), Response::RespOk);
    EXPECT_EQ(p1p1(fanatic), 0);
    EXPECT_FALSE(fanatic->isTributePaid());
    EXPECT_TRUE(fanatic->isTributeDeclined());
    ASSERT_EQ(offers(players[0]).size(), 1) << "the \"tribute wasn't paid\" trigger is offered";
    EXPECT_EQ(fanatic->getPT(), QString("3/3"));
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(fanatic->getPT(), QString("4/4"));
    EXPECT_TRUE(hasHaste(fanatic));
}

TEST_F(TributeTest, ANotPaidBodyThatGainsLifeRunsOnlyWhenTheOpponentDeclines)
{
    Server_Card *hydra = put(players[0], "Test Tribute Four");
    ASSERT_NE(hydra, nullptr);
    ASSERT_EQ(answer(players[1], {1}), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 44);
    EXPECT_EQ(hydra->getPT(), QString("2/2"));
}

TEST_F(TributeTest, TributeFourPutsFourCountersOnAndLeavesTheLifeAlone)
{
    Server_Card *hydra = put(players[0], "Test Tribute Four");
    ASSERT_NE(hydra, nullptr);
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(p1p1(hydra), 4);
    EXPECT_EQ(hydra->getPT(), QString("6/6"));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TributeTest, UndoTakesBackTheCountersAndTheFlagTogether)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    ASSERT_TRUE(fanatic->isTributePaid());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    Server_Card *left = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        left = card->getName() == QString("Test Fanatic") ? card : left;
    }
    ASSERT_NE(left, nullptr);
    {
        EXPECT_EQ(p1p1(left), 0);
        EXPECT_FALSE(left->isTributePaid());
    }
}

TEST_F(TributeTest, TheFlagDoesNotSurviveALeaveAndReturn)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    Server_Card *back = move(players[0], fanatic, ZoneNames::HAND);
    ASSERT_NE(back, nullptr);
    EXPECT_FALSE(back->isTributePaid());
}

TEST_F(TributeTest, AnUnansweredTributeDoesNotRunTheNotPaidBody)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(fanatic->isTributePaid());
    EXPECT_FALSE(fanatic->isTributeDeclined());
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "nobody has declined yet: no trigger";
}

TEST_F(TributeTest, ADeclinedTributeIsUndoneWithItsTrigger)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_EQ(answer(players[1], {1}), Response::RespOk);
    ASSERT_TRUE(fanatic->isTributeDeclined());
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_FALSE(card->isTributeDeclined());
    }
}

TEST(TributeSelector, TheDeclinedMarkerIsNotHiddenByAnUncertainKeywordGrant)
{
    rules::CardFacts facts;
    facts.keywordsKnown = true;
    facts.keywordsIncomplete = true;
    facts.tributeDeclinedKnown = true;
    facts.tributeDeclined = true;
    const rules::ValidSelector selector = rules::ValidSelector::parse(QStringLiteral("Card.tributeDeclined"));
    ASSERT_TRUE(selector.isSupported());
    EXPECT_EQ(selector.matches(facts), rules::Match::Yes);
    facts.tributeDeclined = false;
    EXPECT_EQ(selector.matches(facts), rules::Match::No);
}
