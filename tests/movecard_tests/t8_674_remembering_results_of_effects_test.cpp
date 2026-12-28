/** @file t8_674_remembering_results_of_effects_test.cpp
 *  @brief Remembered draws by several links, and one reflexive trigger per counted event (CR 603.12a).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    // Explosion of Riches' shape.
    {"riches", "Name:Test Riches\n"
               "ManaCost:5 R\n"
               "Types:Sorcery\n"
               "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBDraw | RememberDrawn$ AllReplaced\n"
               "SVar:DBDraw:DB$ Draw | Defined$ Player.Other | OptionalDecider$ True | NumCards$ 1 | "
               "RememberDrawn$ AllReplaced | SubAbility$ DBImm\n"
               "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDamage | TriggerAmount$ Remembered$Amount | "
               "SubAbility$ DBCleanup\n"
               "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Player.Opponent | NumDmg$ 5 | TargetsAtRandom$ True\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // The same player draws twice: the second link must remember the next card, not the first again.
    {"twice", "Name:Test Twice\n"
              "ManaCost:U\n"
              "Types:Sorcery\n"
              "A:SP$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBDiscard\n"
              "SVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ Defined | DefinedCards$ Remembered | "
              "SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Blood Scrivener's shape: the replacement applies only with an empty hand.
    {"scrivener", "Name:Test Scrivener\n"
                  "ManaCost:1 B\n"
                  "Types:Creature Zombie\n"
                  "PT:2/1\n"
                  "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Hellbent$ True | "
                  "ReplaceWith$ DrawTwo\n"
                  "SVar:DrawTwo:DB$ Draw | NumCards$ 2 | SubAbility$ DBLoseLife\n"
                  "SVar:DBLoseLife:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"},
    // A replacement that runs a body instead of the draw.
    {"healer", "Name:Test Healer\n"
               "ManaCost:W\n"
               "Types:Enchantment\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // A body that draws from the other players' libraries.
    {"giver", "Name:Test Giver\n"
              "ManaCost:W\n"
              "Types:Enchantment\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DBGive\n"
              "SVar:DBGive:DB$ Draw | Defined$ Opponent | NumCards$ 1\n"},
    // A body that names other players but uses no library.
    {"tithe", "Name:Test Tithe\n"
              "ManaCost:W\n"
              "Types:Enchantment\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | Defined$ Opponent | LifeAmount$ 1\n"},
    // The reflexive chain reads the count itself, so it is one trigger.
    {"tally", "Name:Test Tally\n"
              "ManaCost:G\n"
              "Types:Sorcery\n"
              "A:SP$ Draw | Defined$ Player | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBImm\n"
              "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigGain | TriggerAmount$ Remembered$Amount | "
              "SubAbility$ DBCleanup\n"
              "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
              "SVar:X:TriggerCount$Amount\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Only the others may draw, so the count can be zero.
    {"offer", "Name:Test Offer\n"
              "ManaCost:W\n"
              "Types:Sorcery\n"
              "A:SP$ Draw | Defined$ Player.Other | OptionalDecider$ True | NumCards$ 1 | RememberDrawn$ True | "
              "SubAbility$ DBImm\n"
              "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigGain | TriggerAmount$ Remembered$Amount | "
              "SubAbility$ DBCleanup\n"
              "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\n"
             "ManaCost:1 G\n"
             "Types:Creature Bear\n"
             "PT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Riches", "Test Twice", "Test Scrivener", "Test Healer", "Test Tally", "Test Offer",
                             "Test Tithe", "Test Giver"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8674Test : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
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
        keepAllOpeningHands(game);
    }

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(destZoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                return dest->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *castFromHand(Server_Player *player, Server_Card *card)
    {
        const QString name = card->getName();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        for (Server_Card *c : stack->getCards()) {
            if (c->getName() == name && !c->isOfferedTrigger()) {
                return c;
            }
        }
        return nullptr;
    }

    static int drawArrow(Server_Player *caster,
                         const Server_Card *from,
                         Server_Player *targetPlayer,
                         const QString &targetZone,
                         const Server_Card *targetCard)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(targetZone.toStdString());
        cmd.set_target_card_id(targetCard->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return caster->getArrows().last()->getId();
    }

    static void clearArrows(Server_Player *caster)
    {
        QList<int> ids;
        for (Server_Arrow *a : caster->getArrows()) {
            ids.append(a->getId());
        }
        for (int id : ids) {
            Command_DeleteArrow cmd;
            cmd.set_arrow_id(id);
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(caster->cmdDeleteArrow(cmd, rc, ges), Response::RespOk);
        }
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answerPrompt(Server_Player *responder, int promptId, unsigned optionIndex, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        return responder->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    /// Casts @p name from the deck.
    static Server_Card *castNew(Server_Player *player, const QString &name)
    {
        Server_Card *card = moveFromDeck(player, name, ZoneNames::HAND);
        return card ? castFromHand(player, card) : nullptr;
    }

    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, grave, grave->getCards().size(), 0), Response::RespOk);
        }
    }

    static QList<const Server_Card *> topOfDeck(const Server_Player *p, int count)
    {
        QList<const Server_Card *> top;
        const QList<Server_Card *> deck = p->getZones().value(ZoneNames::DECK)->getCards();
        for (int i = 0; i < count; ++i) {
            top.append(deck.value(i));
        }
        return top;
    }

    static bool inGrave(const Server_Player *p, const Server_Card *card)
    {
        return p->getZones().value(ZoneNames::GRAVE)->getCards().contains(const_cast<Server_Card *>(card));
    }

    /// Answers the next pending "may draw" prompt.
    void answerMay(Server_Player *responder, bool yes)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameEventStorage ges;
        ASSERT_EQ(answerPrompt(responder, game->getPendingResolve()->promptId, yes ? 0 : 1, ges), Response::RespOk);
    }

    static int lifeOf(const Server_Player *p)
    {
        return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int handSize(const Server_Player *p)
    {
        return p->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    /// Draws an arrow from @p from to a player (no target zone: the target is the player itself).
    static int drawPlayerArrow(Server_Player *caster, const Server_Card *from, Server_Player *targetPlayer)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return caster->getArrows().last()->getId();
    }

    static Response::ResponseCode payCost(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdPayCost(cmd, rc, ges);
    }

    /// Activates ability 0 of @p source with pay_cost and returns the ability token on the stack (or null).
    static Server_Card *activate(Server_Player *player, const Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->isOfferedAbility()) {
                return c;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode answerAltPay(Server_Game *game, Server_Player *player, int cardId)
    {
        if (!game->getPendingResolve()) {
            return Response::RespContextError;
        }
        GameEventStorage ges;
        return player->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(cardId)}, ges);
    }
};

int reflexivesOnStack(Server_Player *p)
{
    int count = 0;
    for (Server_Card *c : p->getZones().value(ZoneNames::STACK)->getCards()) {
        count += c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer ? 1 : 0;
    }
    return count;
}

Server_Card *reflexiveOnStack(Server_Player *p)
{
    for (Server_Card *c : p->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            return c;
        }
    }
    return nullptr;
}
} // namespace

TEST_F(T8674Test, RememberedDrawsByEveryPlayerFeedTheReflexiveTrigger)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    EXPECT_TRUE(all.isEmpty()) << all.join(", ").toStdString();

    Server_Player *p0 = players[0];
    Server_Card *spell = castNew(p0, QStringLiteral("Test Riches"));
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    answerMay(players[1], true);
    answerMay(players[2], false);
    EXPECT_EQ(reflexivesOnStack(p0), 2); // the caster's card and one other player's
}

// A pass of a Repeat can't vet a remembered draw.
TEST(T8674Support, RememberedDrawInARepeatPassStaysManual)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Sample\nManaCost:U\nTypes:Sorcery\n"
                       "A:SP$ Repeat | MaxRepeat$ 2 | RepeatSubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True\n"));
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    EXPECT_TRUE(all.contains(QStringLiteral("param:Draw.RememberDrawn"))) << all.join(", ").toStdString();
}

// An earlier link that is not a remembering draw still leaves the remembered draw manual.
TEST(T8674Support, DrawAfterAnotherChangeStaysManual)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Sample\nManaCost:U\nTypes:Sorcery\n"
                       "A:SP$ Mill | NumCards$ 2 | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True\n"));
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    EXPECT_TRUE(all.contains(QStringLiteral("param:Draw.RememberDrawn")));
}

TEST_F(T8674Test, OneReflexiveTriggerForEachCardDrawn)
{
    Server_Player *p0 = players[0];
    Server_Card *riches = moveFromDeck(p0, QStringLiteral("Test Riches"), ZoneNames::HAND);
    ASSERT_NE(riches, nullptr);
    Server_Card *spell = castFromHand(p0, riches);
    ASSERT_NE(spell, nullptr);
    const int hands[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    for (Server_Player *other : {players[1], players[2]}) {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameEventStorage answer;
        ASSERT_EQ(answerPrompt(other, game->getPendingResolve()->promptId, 0, answer), Response::RespOk);
    }
    EXPECT_EQ(handSize(players[0]), hands[0] + 1);
    EXPECT_EQ(handSize(players[1]), hands[1] + 1);
    EXPECT_EQ(handSize(players[2]), hands[2] + 1);
    ASSERT_EQ(reflexivesOnStack(p0), 3);

    const int before = lifeOf(players[1]) + lifeOf(players[2]);
    const int own = lifeOf(p0);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflexiveOnStack(p0), ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]) + lifeOf(players[2]), before - 5);
    EXPECT_EQ(lifeOf(p0), own);
    EXPECT_EQ(reflexivesOnStack(p0), 2);
}

TEST_F(T8674Test, DeclinedDrawsMakeNoTriggerAndUndoWithdrawsTheRest)
{
    Server_Player *p0 = players[0];
    Server_Card *riches = moveFromDeck(p0, QStringLiteral("Test Riches"), ZoneNames::HAND);
    ASSERT_NE(riches, nullptr);
    Server_Card *spell = castFromHand(p0, riches);
    ASSERT_NE(spell, nullptr);
    const int hands[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    for (Server_Player *other : {players[1], players[2]}) {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameEventStorage answer;
        ASSERT_EQ(answerPrompt(other, game->getPendingResolve()->promptId, 1, answer), Response::RespOk);
    }
    EXPECT_EQ(handSize(players[1]), hands[1]);
    EXPECT_EQ(reflexivesOnStack(p0), 1);

    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(reflexivesOnStack(p0), 0);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(handSize(players[i]), hands[i]) << i;
    }
}

TEST_F(T8674Test, SecondRememberedDrawTakesTheNextCard)
{
    Server_Player *p0 = players[0];
    Server_Card *twice = moveFromDeck(p0, QStringLiteral("Test Twice"), ZoneNames::HAND);
    ASSERT_NE(twice, nullptr);
    Server_Card *spell = castFromHand(p0, twice);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(p0);
    const int deck = p0->getZones().value(ZoneNames::DECK)->getCards().size();
    const int grave = p0->getZones().value(ZoneNames::GRAVE)->getCards().size();
    const QList<const Server_Card *> top = topOfDeck(p0, 2);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    for (const Server_Card *card : top) {
        EXPECT_TRUE(inGrave(p0, card));
    }
    EXPECT_EQ(handSize(p0), hand); // both drawn cards were discarded
    EXPECT_EQ(p0->getZones().value(ZoneNames::DECK)->getCards().size(), deck - 2);
    EXPECT_EQ(p0->getZones().value(ZoneNames::GRAVE)->getCards().size(), grave + 3); // the two cards and the spell

    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(handSize(p0), hand);
    EXPECT_EQ(p0->getZones().value(ZoneNames::DECK)->getCards().size(), deck);
    EXPECT_EQ(p0->getZones().value(ZoneNames::GRAVE)->getCards().size(), grave);
}

// The second draw is judged with the first one's card already in hand: the empty-hand replacement applies once.
TEST_F(T8674Test, SecondDrawSeesTheFirstDrawnCardsInHand)
{
    Server_Player *p0 = players[0];
    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Scrivener"), ZoneNames::TABLE), nullptr);
    Server_Card *twice = moveFromDeck(p0, QStringLiteral("Test Twice"), ZoneNames::HAND);
    ASSERT_NE(twice, nullptr);
    Server_Card *spell = castFromHand(p0, twice);
    ASSERT_NE(spell, nullptr);
    emptyHand(p0);
    const int deck = p0->getZones().value(ZoneNames::DECK)->getCards().size();
    const int life = lifeOf(p0);
    const QList<const Server_Card *> top = topOfDeck(p0, 3);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::DECK)->getCards().size(), deck - 3);
    EXPECT_EQ(lifeOf(p0), life - 1);
    for (const Server_Card *card : top) {
        EXPECT_TRUE(inGrave(p0, card));
    }
    EXPECT_EQ(handSize(p0), 0);

    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(p0->getZones().value(ZoneNames::DECK)->getCards().size(), deck);
    EXPECT_EQ(lifeOf(p0), life);
}

TEST_F(T8674Test, ReplacedCasterDrawLeavesTheOtherPlayersDrawsRemembered)
{
    Server_Player *p0 = players[0];
    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Healer"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = castNew(p0, QStringLiteral("Test Riches"));
    ASSERT_NE(spell, nullptr);
    const int hands[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};
    const int life = lifeOf(p0);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    answerMay(players[1], true);
    answerMay(players[2], true);
    EXPECT_EQ(handSize(players[0]), hands[0]);
    EXPECT_EQ(handSize(players[1]), hands[1] + 1);
    EXPECT_EQ(handSize(players[2]), hands[2] + 1);
    EXPECT_EQ(lifeOf(p0), life + 1);
    EXPECT_EQ(reflexivesOnStack(p0), 2);
}

// The second link has a replaced drawer and a plain one: the plain one's library was left alone.
TEST_F(T8674Test, PlainDrawBesideAReplacedOneAfterAnEarlierBodyIsRemembered)
{
    Server_Player *p0 = players[0];
    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Healer"), ZoneNames::TABLE), nullptr);
    ASSERT_NE(moveFromDeck(players[1], QStringLiteral("Test Healer"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = castNew(p0, QStringLiteral("Test Riches"));
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[2]);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    answerMay(players[1], true);
    answerMay(players[2], true);
    EXPECT_EQ(handSize(players[2]), hand + 1);
    EXPECT_EQ(reflexivesOnStack(p0), 1);
}

TEST_F(T8674Test, BothDrawsReplacedResolvesWithNothingRemembered)
{
    Server_Player *p0 = players[0];
    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Healer"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = castNew(p0, QStringLiteral("Test Twice"));
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(p0);
    const int deck = p0->getZones().value(ZoneNames::DECK)->getCards().size();

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), life + 2);
    EXPECT_EQ(p0->getZones().value(ZoneNames::DECK)->getCards().size(), deck);
}

// The body names the other players but uses nobody's library (#4441).
TEST_F(T8674Test, OtherPlayersDrawsAreRememberedAfterABodyThatOnlyNamesThem)
{
    Server_Player *p0 = players[0];
    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Tithe"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = castNew(p0, QStringLiteral("Test Riches"));
    ASSERT_NE(spell, nullptr);
    const int hands[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};
    const int life = lifeOf(players[1]);

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    answerMay(players[1], true);
    answerMay(players[2], true);
    EXPECT_EQ(handSize(players[0]), hands[0]);
    EXPECT_EQ(handSize(players[1]), hands[1] + 1);
    EXPECT_EQ(handSize(players[2]), hands[2] + 1);
    EXPECT_EQ(lifeOf(players[1]), life + 1);
    EXPECT_EQ(reflexivesOnStack(p0), 2);
}

// The body draws from the libraries the next link would remember cards of.
TEST_F(T8674Test, OtherPlayersDrawsStayByHandAfterABodyThatDrawsFromTheirLibraries)
{
    Server_Player *p0 = players[0];
    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Giver"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = castNew(p0, QStringLiteral("Test Riches"));
    ASSERT_NE(spell, nullptr);
    const int hands[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};

    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    answerMay(players[1], true);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage second;
    EXPECT_NE(answerPrompt(players[2], game->getPendingResolve()->promptId, 0, second), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(handSize(players[i]), hands[i]) << i;
    }
}

// #4441: Explosion of Riches with one player's draw replaced, whichever player that is: the draws before and after it
// are made and remembered, and undo takes everything back.
TEST_F(T8674Test, OneReplacedDrawLeavesTheOthersRememberedInEveryPlayerOrder)
{
    for (const int seat : {0, 1, 2}) {
        SCOPED_TRACE(seat);
        delete game;
        game = nullptr;
        startGame();
        Server_Player *p0 = players[0];
        ASSERT_NE(moveFromDeck(players[seat], QStringLiteral("Test Healer"), ZoneNames::TABLE), nullptr);
        Server_Card *spell = castNew(p0, QStringLiteral("Test Riches"));
        ASSERT_NE(spell, nullptr);
        const int hands[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};
        const int life = lifeOf(players[seat]);

        GameEventStorage ges;
        ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
        answerMay(players[1], true);
        answerMay(players[2], true);
        for (int i = 0; i < 3; ++i) {
            EXPECT_EQ(handSize(players[i]), hands[i] + (i == seat ? 0 : 1)) << i;
        }
        EXPECT_EQ(lifeOf(players[seat]), life + 1);
        EXPECT_EQ(reflexivesOnStack(p0), 2);

        ASSERT_EQ(undoResolve(p0), Response::RespOk);
        for (int i = 0; i < 3; ++i) {
            EXPECT_EQ(handSize(players[i]), hands[i]) << i;
        }
        EXPECT_EQ(lifeOf(players[seat]), life);
        EXPECT_EQ(reflexivesOnStack(p0), 0);
    }
}

TEST_F(T8674Test, AChainThatReadsTheCountGetsOneTriggerCarryingIt)
{
    Server_Player *p0 = players[0];
    Server_Card *spell = castNew(p0, QStringLiteral("Test Tally"));
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    ASSERT_EQ(reflexivesOnStack(p0), 1);

    const int life = lifeOf(p0);
    GameEventStorage ges2;
    ASSERT_EQ(resolveCard(p0, reflexiveOnStack(p0), ges2), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), life + 3);
}

TEST_F(T8674Test, NothingDrawnMakesNoTrigger)
{
    Server_Player *p0 = players[0];
    Server_Card *spell = castNew(p0, QStringLiteral("Test Offer"));
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(p0, spell, ges), Response::RespOk);
    answerMay(players[1], false);
    answerMay(players[2], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(reflexivesOnStack(p0), 0);
}
