/** @file t8_554_cast_from_graveyard_with_an_extra_discard_test.cpp
 *  @brief t8-554 (block 12a): Retrace and Jump-start. A card is cast from the graveyard for its own cost plus one
 *         discard (a land for Retrace, any card for Jump-start); the discard is picked, recorded and undone with the
 *         payment, Jump-start exiles the spell instead of returning it to the graveyard, and Retrace does not.
 *         Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/rules/card_script_library.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"retracer", "Name:Test Retracer\nManaCost:R\nTypes:Instant\nK:Retrace\n"
                 "A:SP$ GainLife | Cost$ R | Defined$ You | LifeAmount$ 2\n"},
    {"jumper", "Name:Test Jumper\nManaCost:R\nTypes:Instant\nK:Jump-start\n"
               "A:SP$ GainLife | Cost$ R | Defined$ You | LifeAmount$ 2\n"},
    {"sac-retracer", "Name:Test Sac Retracer\nManaCost:R\nTypes:Instant\nK:Retrace\n"
                     "A:SP$ GainLife | Cost$ R Sac<1/Creature> | Defined$ You | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Retracer", "main");
        deck.addCard("Test Jumper", "main");
    }
    deck.addCard("Test Sac Retracer", "main");
    deck.addCard("Forest", "main");
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class T8554CastFromGraveyardWithAnExtraDiscardTest : public ::testing::Test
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

    /// Moves every land out of player 0's hand, so a land pick has no candidates.
    void clearLandsFromHand(Server_Player *player)
    {
        for (Server_Card *card : QList<Server_Card *>(zone(player, ZoneNames::HAND)->getCards())) {
            if (card->getName() == QStringLiteral("Forest")) {
                CardToMove move;
                move.set_card_id(card->getId());
                GameEventStorage ges;
                ASSERT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                    Response::RespOk);
            }
        }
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

    Response::ResponseCode answerPrompt(Server_Player *player, const QList<int> &options)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        EXPECT_NE(prompt, nullptr);
        if (!prompt) {
            return Response::RespContextError;
        }
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        for (const int option : options) {
            answer.add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(answer, rc, ges);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST(T8554AltCastSpec, BareRetraceAndJumpStartAreSupported)
{
    const rules::AltCastSpec retrace = rules::AltCastSpec::parse(QStringLiteral("Retrace"));
    EXPECT_EQ(retrace.kind, rules::AltCastSpec::Retrace);
    EXPECT_TRUE(retrace.isSupported());
    rules::AltCostPick land;
    ASSERT_TRUE(rules::graveyardKeywordPick(retrace, land));
    EXPECT_EQ(land.kind, rules::AltCostPick::Discard);
    EXPECT_EQ(land.count, 1);
    EXPECT_EQ(land.raw, QStringLiteral("Discard<1/Land>"));

    const rules::AltCastSpec jumpStart = rules::AltCastSpec::parse(QStringLiteral("Jump-start"));
    EXPECT_EQ(jumpStart.kind, rules::AltCastSpec::JumpStart);
    EXPECT_TRUE(jumpStart.isSupported());
    rules::AltCostPick any;
    ASSERT_TRUE(rules::graveyardKeywordPick(jumpStart, any));
    EXPECT_EQ(any.kind, rules::AltCostPick::Discard);
    EXPECT_EQ(any.raw, QStringLiteral("Discard<1/Card>"));

    // A field after the bare keyword is not read.
    EXPECT_FALSE(rules::AltCastSpec::parse(QStringLiteral("Retrace:1")).isSupported());
    // Another keyword has no such pick.
    EXPECT_FALSE(rules::graveyardKeywordPick(rules::AltCastSpec::parse(QStringLiteral("Flashback:R")), any));
}

TEST_F(T8554CastFromGraveyardWithAnExtraDiscardTest, RetraceDiscardsALandAndReturnsToTheGraveyard)
{
    startGame();
    Server_Card *forest = moveTo(players[0], QStringLiteral("Forest"), ZoneNames::HAND);
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Retracer"), ZoneNames::GRAVE);
    ASSERT_TRUE(forest && card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool("r", 1);
    Response::ResponseCode code = Response::RespOk;
    payRed(players[0], spell, &code);
    ASSERT_EQ(code, Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(prompt->spec.options.size(), 1) << "the Forest is the only land in hand";
    EXPECT_EQ(forest->getZone()->getName(), QString(ZoneNames::HAND)) << "nothing moves before the answer";

    ASSERT_EQ(answerPrompt(players[0], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(forest->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(totalPool(players[0]), 0);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED).isEmpty()) << "Retrace does not exile";
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(T8554CastFromGraveyardWithAnExtraDiscardTest, RetraceWithoutALandIsRefusedAndChangesNothing)
{
    startGame();
    clearLandsFromHand(players[0]);
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Retracer"), ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool("r", 1);
    Response::ResponseCode code = Response::RespOk;
    payRed(players[0], spell, &code);
    EXPECT_EQ(code, Response::RespContextError) << "a non-land can't pay Retrace";
    EXPECT_EQ(totalPool(players[0]), 1) << "the refusal changes nothing";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(T8554CastFromGraveyardWithAnExtraDiscardTest, JumpStartDiscardsAndTheSpellIsExiled)
{
    startGame();
    Server_Card *bear = moveTo(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Jumper"), ZoneNames::GRAVE);
    ASSERT_TRUE(bear && card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool("r", 1);
    Response::ResponseCode code = Response::RespOk;
    payRed(players[0], spell, &code);
    ASSERT_EQ(code, Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    EXPECT_FALSE(prompt->spec.options.isEmpty()) << "any card in hand may pay Jump-start";
    ASSERT_EQ(answerPrompt(players[0], {0}), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].reason(), "jump-start");
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::EXILE));
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));

    // Undo the resolve, then the payment: the spell is back on the stack and the discarded card back in hand.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::STACK));
    GameEventStorage undoManaGes;
    ASSERT_EQ(undoMana(players[0], undoManaGes), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(totalPool(players[0]), 1);
}

TEST_F(T8554CastFromGraveyardWithAnExtraDiscardTest, RetraceWithAnotherPickPartIsRefused)
{
    startGame();
    Server_Card *bear = moveTo(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *card = moveTo(players[0], QStringLiteral("Test Sac Retracer"), ZoneNames::GRAVE);
    ASSERT_TRUE(bear && card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool("r", 1);
    Response::ResponseCode code = Response::RespOk;
    payRed(players[0], spell, &code);
    EXPECT_EQ(code, Response::RespContextError) << "a sacrifice plus the discard is two picks";
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(totalPool(players[0]), 1);
}

} // namespace
