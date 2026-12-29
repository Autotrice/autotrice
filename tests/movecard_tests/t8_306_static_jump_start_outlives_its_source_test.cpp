/** @file t8_306_static_jump_start_outlives_its_source_test.cpp
 *  @brief t8-306 p2: a Jump-start a battlefield static (Niv-Mizzet, Supreme) grants to cards in a graveyard keeps
 *         exiling the spell cast from it when the static's source leaves the battlefield while the spell is on the
 *         stack (CR 702.133a). Made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"spell", "Name:Test Spell\nManaCost:3 G\nTypes:Instant\n"
              "A:SP$ GainLife | Cost$ 3 G | Defined$ You | LifeAmount$ 2\n"},
    {"dragon", "Name:Yard Dragon\nManaCost:R\nTypes:Creature Dragon\nPT:1/1\n"
               "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard,Stack | AddKeyword$ Jump-start | "
               "Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Spell", "main");
    }
    deck.addCard("Yard Dragon", "main");
    return deck.writeToString_Native().toStdString();
}

class T8306StaticJumpStartOutlivesItsSourceTest : public ::testing::Test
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    if (qstrcmp(from, to) == 0) {
                        return cards[i];
                    }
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

    /// Aims @p spell (on player 0's stack) at @p target, as a client's arrow does.
    void aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    /// The reasons of the game-log notices the last resolve() left.
    QList<QString> lastNoticeReasons;

    /// Resolves @p card through the command path, answering each prompt with its first option.
    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        lastNoticeReasons.clear();
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        for (int guard = 0; guard < 5; ++guard) {
            GameEventStorage ges;
            ResponseContainer rc(0);
            const auto code = player->processGameCommand(command, rc, ges);
            int promptId = -1;
            for (const auto *item : ges.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (event.HasExtension(Event_GameLogNotice::ext)) {
                    lastNoticeReasons.append(
                        QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
                }
                if (event.HasExtension(Event_PromptRequest::ext)) {
                    promptId = int(event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id());
                }
            }
            ges.sendToGame(game);
            if (code != Response::RespOk || promptId < 0) {
                return code;
            }
            command.Clear();
            auto *answer = command.MutableExtension(Command_PromptResponse::ext);
            answer->set_prompt_id(promptId);
            answer->add_option(0);
        }
        return Response::RespInternalError;
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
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

    struct Paid
    {
        Response::ResponseCode code = Response::RespInternalError;
        Response_PayCost response;
        bool hasResponse = false;

        [[nodiscard]] bool paid() const
        {
            return hasResponse && response.paid();
        }
    };

    /// Pays for @p spell; @p alt chooses the alternative cost, and a payment left empty is taken from the pool.
    Paid pay(Server_Player *player, const Server_Card *spell, bool alt, int g = 0, int r = 0, bool preview = false)
    {
        Command_PayCost cmd;
        cmd.set_preview(preview);
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        if (g > 0 || r > 0) {
            cmd.mutable_payment()->set_g(g);
            cmd.mutable_payment()->set_r(r);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        Paid out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    /// Answers the open prompt with @p options (none is a valid answer for an optional one).
    Response::ResponseCode answer(Server_Player *player, const QList<int> &options)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        EXPECT_NE(prompt, nullptr);
        if (!prompt) {
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        for (const int option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The index of @p card among the open prompt's options, or -1.
    int optionOf(const Server_Card *card)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        if (!prompt) {
            return -1;
        }
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            if (prompt->spec.options[i].cardId == card->getId()) {
                return i;
            }
        }
        return -1;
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

    void addPool(Server_Player *player, const char *name, int n)
    {
        Server_Counter *c = counter(player, QString::fromLatin1(name));
        ASSERT_NE(c, nullptr);
        (void)c->setCount(c->getCount() + n);
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    /// Resolves @p name (put on the stack) aimed at @p target.
    void grantTo(Server_Player *player, const QString &name, Server_Card *target)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        aim(player, spell, target);
        ASSERT_EQ(resolve(player, spell), Response::RespOk);
    }

    rules::AltCastSpec::Kind graveyardKind(Server_Card *card, rules::AltCastSpec::Kind wanted)
    {
        return grantedGraveyardAltOf(game, server.library, card, wanted).kind;
    }
};
TEST_F(T8306StaticJumpStartOutlivesItsSourceTest, TheSpellIsStillExiledAfterTheGrantingPermanentLeaves)
{
    startGame();
    Server_Card *dragon = put(players[0], "Yard Dragon");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_TRUE(dragon && bear && card);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::JumpStart), rules::AltCastSpec::JumpStart);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool(players[0], "g", 4);
    const Paid paid = pay(players[0], spell, false);
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    const int bearOption = optionOf(bear);
    ASSERT_GE(bearOption, 0);
    ASSERT_EQ(answer(players[0], {bearOption}), Response::RespOk);

    // The granting permanent leaves with the spell still on the stack.
    CardToMove move;
    move.set_card_id(dragon->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(graveyardKind(spell, rules::AltCastSpec::JumpStart), rules::AltCastSpec::None)
        << "the live read no longer sees the static";

    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::EXILE)) << "Jump-start still exiles the spell";
}

TEST_F(T8306StaticJumpStartOutlivesItsSourceTest, APreviewOfThePriceMarksNothing)
{
    startGame();
    Server_Card *dragon = put(players[0], "Yard Dragon");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_TRUE(dragon && bear && card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool(players[0], "g", 4);
    (void)pay(players[0], spell, false, 0, 0, true);
    EXPECT_FALSE(spell->getExileInsteadOfGrave()) << "the mark waits for the payment to go through";
}

TEST_F(T8306StaticJumpStartOutlivesItsSourceTest, UndoingThePaymentClearsTheMark)
{
    startGame();
    Server_Card *dragon = put(players[0], "Yard Dragon");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_TRUE(dragon && bear && card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool(players[0], "g", 4);
    const Paid paid = pay(players[0], spell, false);
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    const int bearOption = optionOf(bear);
    ASSERT_GE(bearOption, 0);
    ASSERT_EQ(answer(players[0], {bearOption}), Response::RespOk);
    ASSERT_TRUE(spell->getCastOptionExilesOnLeave());
    ASSERT_FALSE(spell->getExileInsteadOfGrave());
    const QString optionBefore = spell->getCastOption();
    const QString reasonBefore = spell->getCastOptionLeaveReason();
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(spell->getCastOption(), optionBefore) << "the undone payment keeps the cast option the cast stored";
    EXPECT_EQ(spell->getCastOptionLeaveReason(), reasonBefore);
    EXPECT_FALSE(spell->getExileInsteadOfGrave());
}

} // namespace
