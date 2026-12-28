/** @file t8_470_graveyard_cards_that_gain_escape_or_unearth_test.cpp
 *  @brief t8-470: A Pump granting Escape or Unearth to a targeted graveyard card is recorded where the server reads
 *         granted graveyard keywords, so the card is then priced with Escape, cast from the graveyard (exiling the
 *         other cards) or unearthed, and the resolve undoes as one unit. Made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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

// The two target-card shapes: a Pump aimed at a graveyard card that grants Escape with the card's own cost plus an
// exile pick (Confession Dial, Desdemona) and one that grants Unearth.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"spell", "Name:Test Spell\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | Cost$ R | Defined$ You | LifeAmount$ 2\n"},
    {"gifter", "Name:Yard Gifter\nManaCost:R\nTypes:Sorcery\n"
               "A:SP$ Pump | ValidTgts$ Card.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | "
               "KW$ Escape:CardManaCost ExileFromGrave<2/Card.Other/other>\n"},
    {"unearthing", "Name:Yard Unearthing\nManaCost:R\nTypes:Sorcery\n"
                   "A:SP$ Pump | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | "
                   "KW$ Unearth:R\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Spell", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Yard Gifter", "main");
        deck.addCard("Yard Unearthing", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8470GraveyardCardsThatGainEscapeOrUnearthTest : public ::testing::Test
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

    /// Resolves through the command path, answering each prompt with its first option.
    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        for (int guard = 0; guard < 5; ++guard) {
            GameEventStorage ges;
            ResponseContainer rc(0);
            const auto code = player->processGameCommand(command, rc, ges);
            int promptId = -1;
            for (const auto *item : ges.getGameEventList()) {
                if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
                    promptId = int(item->getGameEvent().GetExtension(Event_PromptRequest::ext).prompt().prompt_id());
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

    QString previewCost(Server_Player *player, Server_Card *spell)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPayCost(pay, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? QString::fromStdString(re->cost()) : QString();
    }

    void addPool(Server_Player *player, const char *counter, int n)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode unearth(Server_Player *player, Server_Card *card, bool payCost)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone("grave");
        cmd.set_unearth(true);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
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

TEST_F(T8470GraveyardCardsThatGainEscapeOrUnearthTest, PumpGrantsEscapeAndUndoIsOneUnit)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Gifter", card);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::Escape), rules::AltCastSpec::Escape);
    const QStringList keywords = grantedGraveyardKeywordsOf(game, server.library, card).keywords;
    EXPECT_TRUE(keywords.contains(QStringLiteral("Escape:R ExileFromGrave<2/Card.Other/other>")))
        << keywords.join(',').toStdString();

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::Escape), rules::AltCastSpec::None) << "undo takes the grant back";
    EXPECT_TRUE(game->getPlayBook().allCastKeywords().isEmpty());
}

TEST_F(T8470GraveyardCardsThatGainEscapeOrUnearthTest, GrantedEscapePricesTheCastWithTheCardsOwnCost)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Gifter", card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(graveyardKind(spell, rules::AltCastSpec::Escape), rules::AltCastSpec::Escape)
        << "the spell on the stack is still read as the graveyard card one change later";
    EXPECT_EQ(previewCost(players[0], spell), QStringLiteral("R"));
}

TEST_F(T8470GraveyardCardsThatGainEscapeOrUnearthTest, GrantedEscapeCastExilesTheChosenCards)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_TRUE(card && first && second);
    grantTo(players[0], "Yard Gifter", card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool(players[0], "r", 1);
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.mutable_payment()->set_r(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(prompt->spec.options.size(), 3) << "the two Bears and the resolved Gifter are the other graveyard cards";
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt->promptId);
    answer.add_option(0);
    answer.add_option(1);
    ResponseContainer rcAnswer(0);
    GameEventStorage answerGes;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rcAnswer, answerGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2) << "Escape does not exile the spell";
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
}

TEST_F(T8470GraveyardCardsThatGainEscapeOrUnearthTest, GrantedUnearthReturnsTheCreatureAndUndoIsOneUnit)
{
    startGame();
    Server_Card *card = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Unearthing", card);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::Unearth), rules::AltCastSpec::Unearth);
    addPool(players[0], "r", 1);
    ASSERT_EQ(unearth(players[0], card, true), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_TRUE(card->isUnearthed());
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), card->getId()).contains("Haste"));

    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_FALSE(card->isUnearthed());
    EXPECT_FALSE(game->eotKeywordsOf(players[0]->getPlayerId(), card->getId()).contains("Haste"));
}

TEST_F(T8470GraveyardCardsThatGainEscapeOrUnearthTest, TheGrantEndsAtEndOfTurn)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Gifter", card);
    ASSERT_EQ(graveyardKind(card, rules::AltCastSpec::Escape), rules::AltCastSpec::Escape);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::Escape), rules::AltCastSpec::None);
}

TEST_F(T8470GraveyardCardsThatGainEscapeOrUnearthTest, TheGrantEndsWhenTheCardLeavesTheGraveyard)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Gifter", card);
    ASSERT_EQ(graveyardKind(card, rules::AltCastSpec::Escape), rules::AltCastSpec::Escape);
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move},
                                       zone(players[0], ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::Escape), rules::AltCastSpec::None)
        << "it left and came back: a new object (CR 400.7)";
}

TEST(T8470GraveyardCardsThatGainEscapeOrUnearthSupport, OnlyTheConnectedGraveyardKeywordsAreRead)
{
    auto pump = [](const QString &line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    const QString base = "SP$ Pump | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ ";
    EXPECT_TRUE(pump(base + "Escape:CardManaCost ExileFromGrave<2/Card.Other/other>").isEmpty());
    EXPECT_TRUE(pump(base + "Unearth:R").isEmpty());
    // Encore and Embalm are offered as the graveyard abilities they stand for (t8-553b).
    EXPECT_TRUE(pump(base + "Encore:2 R").isEmpty());
    EXPECT_TRUE(pump(base + "Embalm:2 W").isEmpty());
    EXPECT_FALSE(pump(base + "Eternalize:2 W").isEmpty());
    // A card the pump does not target in the graveyard is not the connected form either.
    EXPECT_TRUE(pump("SP$ Pump | ValidTgts$ Creature.YouOwn | PumpZone$ Graveyard | KW$ Unearth:R")
                    .contains(QStringLiteral("param:Pump.PumpZone")));
    // The exile part of Escape is what makes it runnable.
    EXPECT_FALSE(pump(base + "Escape:R").isEmpty());
}

} // namespace
