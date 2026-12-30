/** @file payment_undo_test.cpp
 *  @brief Undoing a payment withdraws the triggers it caused: turning a morph face up, foretelling, the life a
 *         prepared spell costs, and an unearth activation, which is undone as one unit. Cycling payments cannot be
 *         undone, so their triggers stay. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"fox", "Name:Test Fox\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nAlternateMode:Prepare\nALTERNATE\n\n"
            "Name:Test Hop\nManaCost:G\nTypes:Instant\nA:SP$ GainLife | Cost$ G PayLife<1> | LifeAmount$ 3\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                "Execute$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"mourner", "Name:Test Mourner\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ LifeLost | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"seer", "Name:Test Seer\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ ChangesZone | ValidCard$ Card | Origin$ Hand | Destination$ Exile | TriggerZones$ Battlefield | "
             "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"morpher", "Name:Test Morpher\nManaCost:3 G\nTypes:Creature Wizard\nPT:3/3\nK:Morph:G\n"
                "T:Mode$ TurnFaceUp | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigUp\n"
                "SVar:TrigUp:DB$ GainLife | LifeAmount$ 2\n"},
    {"cycler", "Name:Test Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:G PayLife<1>\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:2 R\nTypes:Creature Bird\nPT:2/2\nK:Unearth:G PayLife<1>\n"},
    {"foreteller", "Name:Test Foreteller\nManaCost:2 R R\nTypes:Instant\nK:Foretell:R\n"
                   "A:SP$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Fox", "Test Watcher", "Test Mourner", "Test Seer", "Test Morpher", "Test Cycler",
                                 "Test Phoenix", "Test Foreteller"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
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

class PaymentUndoTest : public ::testing::Test
{
public:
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

    /// A prepared permanent of @p name on @p player's battlefield.
    static Server_Card *preparedPermanent(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name);
        if (card) {
            card->setPrepared(true);
        }
        return card;
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode castPrepared(Server_Player *player,
                                               const Server_Card *card,
                                               GameEventStorage &ges,
                                               bool payCost = false,
                                               int x = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card ? card->getId() : 4321);
        cmd->set_zone("table");
        cmd->set_cast_prepared(true);
        cmd->set_pay_cost(payCost);
        if (x >= 0) {
            cmd->set_x(x);
        }
        return send(player, command, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command, ges);
    }

    static bool reportedPrepared(Server_Card *card)
    {
        ServerInfo_Card info;
        card->getInfo(&info);
        return info.prepared();
    }

    /// The copy of the prepare spell on @p player's stack (the one that is not an offered trigger), or null.
    static Server_Card *copyOnStack(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (!card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    static int stackSize(Server_Player *player)
    {
        return int(zone(player, ZoneNames::STACK)->getCards().size());
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(player, command, ges);
    }

    /// Cycles @p card from the hand, or unearths it from the graveyard, paying the cost.
    static Response::ResponseCode activateFrom(Server_Player *player, const Server_Card *card, const char *from)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(from);
        cmd->set_pay_cost(true);
        const bool unearth = qstrcmp(from, ZoneNames::GRAVE) == 0;
        cmd->set_unearth(unearth);
        cmd->set_cycle(!unearth);
        GameEventStorage ges;
        return send(player, command, ges);
    }

    /// Turns a face-down Test Morpher face up for its morph cost, as a client does.
    static Response::ResponseCode flipUp(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(false);
        cmd->set_pay_cost(true);
        GameEventStorage ges;
        return send(player, command, ges);
    }

    static int green(Server_Player *player)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, QLatin1Char('G')))->getCount();
    }
    static void setGreen(Server_Player *player, int value)
    {
        Command_SetCounter cmd;
        cmd.set_counter_id(ManaTapper::counterIdFor(player, QLatin1Char('G')));
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCounter(cmd, rc, ges), Response::RespOk);
    }

    /// The triggers of permanents called @p name that wait on @p player's stack.
    static int waiting(Server_Player *player, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            count += card->isOfferedTrigger() && card->getName() == name ? 1 : 0;
        }
        return count;
    }
};

const QString kMourner = QStringLiteral("Test Mourner");
const QString kSeer = QStringLiteral("Test Seer");
const QString kWatcher = QStringLiteral("Test Watcher");
const QString kMorpher = QStringLiteral("Test Morpher");

} // namespace

TEST_F(PaymentUndoTest, UndoingAMorphPaymentWithdrawsTheTurnedUpTrigger)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *morpher = put(p, kMorpher);
    morpher->setFaceDown(true);
    setGreen(p, 1);
    ASSERT_EQ(flipUp(p, morpher), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    ASSERT_EQ(waiting(p, kMorpher), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    EXPECT_TRUE(morpher->getFaceDown());
    EXPECT_EQ(stackSize(p), 0) << "the permanent was not turned face up after all";
}

TEST_F(PaymentUndoTest, UndoingAMorphPaymentKeepsTheTriggerOfAnEarlierMorph)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *first = put(p, kMorpher);
    Server_Card *second = put(p, kMorpher);
    first->setFaceDown(true);
    second->setFaceDown(true);
    setGreen(p, 2);
    ASSERT_EQ(flipUp(p, first), Response::RespOk);
    ASSERT_EQ(flipUp(p, second), Response::RespOk);
    ASSERT_EQ(waiting(p, kMorpher), 2);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_FALSE(first->getFaceDown());
    EXPECT_TRUE(second->getFaceDown());
    EXPECT_EQ(waiting(p, kMorpher), 1) << "only the undone payment takes its trigger back";
}

TEST_F(PaymentUndoTest, UndoingAForetellPaymentWithdrawsTheExileTrigger)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    put(p, kSeer);
    Server_Card *card = put(p, QStringLiteral("Test Foreteller"), ZoneNames::HAND);
    setGreen(p, 2);
    const auto inHand = zone(p, ZoneNames::HAND)->getCards().size();
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::EXILE);
    auto *moved = cmd->mutable_cards_to_move()->add_card();
    moved->set_card_id(card->getId());
    moved->set_face_down(true);
    cmd->set_intent(Command_MoveCard::INTENT_FORETELL);
    GameEventStorage ges;
    ASSERT_EQ(send(p, command, ges), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    ASSERT_EQ(waiting(p, kSeer), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(green(p), 2);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), inHand);
    EXPECT_EQ(stackSize(p), 0) << "the card was not exiled after all";
}

TEST_F(PaymentUndoTest, UndoingOnlyThePaymentOfAPreparedSpellKeepsTheCastTrigger)
{
    startGame();
    Server_Player *p = players[0];
    put(p, kMourner);
    put(p, kWatcher);
    Server_Card *fox = preparedPermanent(p, QStringLiteral("Test Fox"));
    setGreen(p, 1);
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(p, fox, ges, true), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    ASSERT_EQ(waiting(p, kMourner), 1);
    ASSERT_EQ(waiting(p, kWatcher), 1);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    EXPECT_NE(copyOnStack(p), nullptr) << "the spell is still cast, unpaid";
    EXPECT_EQ(waiting(p, kMourner), 0) << "the life was not paid after all";
    EXPECT_EQ(waiting(p, kWatcher), 1) << "the cast still happened";
}

TEST_F(PaymentUndoTest, UndoingAPreparedCastWithdrawsThePaymentTriggerAndTheCastTrigger)
{
    startGame();
    Server_Player *p = players[0];
    put(p, kMourner);
    put(p, kWatcher);
    Server_Card *fox = preparedPermanent(p, QStringLiteral("Test Fox"));
    setGreen(p, 1);
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(p, fox, ges, true), Response::RespOk);
    ASSERT_EQ(stackSize(p), 3);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(p, undo), Response::RespOk);
    EXPECT_EQ(green(p), 1);
    EXPECT_TRUE(fox->isPrepared());
    EXPECT_EQ(stackSize(p), 0);
}

TEST_F(PaymentUndoTest, ACyclingPaymentCannotBeUndoneSoItsTriggerStays)
{
    startGame();
    Server_Player *p = players[0];
    put(p, kMourner);
    Server_Card *cycler = put(p, QStringLiteral("Test Cycler"), ZoneNames::HAND);
    setGreen(p, 1);
    ASSERT_EQ(activateFrom(p, cycler, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(waiting(p, kMourner), 1);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespContextError);
    EXPECT_EQ(green(p), 0);
    EXPECT_EQ(waiting(p, kMourner), 1);
}

/// The cycling has an entry of its own, so the play before it can still be undone.
TEST_F(PaymentUndoTest, APaidCyclingIsUndoneAndThenThePlayBeforeIt)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    game->setActivePhase(3);
    Server_Card *fox = put(p, QStringLiteral("Test Fox"), ZoneNames::HAND);
    Server_Card *cycler = put(p, QStringLiteral("Test Cycler"), ZoneNames::HAND);
    setGreen(p, 1);
    const int life = p->getLifeTotal();
    const auto handBefore = zone(p, ZoneNames::HAND)->getCards();
    GameCommand play;
    auto *move = play.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(p->getPlayerId());
    move->set_start_zone(ZoneNames::HAND);
    move->set_target_player_id(p->getPlayerId());
    move->set_target_zone(ZoneNames::TABLE);
    move->set_x(0);
    move->set_y(0);
    move->mutable_cards_to_move()->add_card()->set_card_id(fox->getId());
    GameEventStorage ges;
    ASSERT_EQ(send(p, play, ges), Response::RespOk);
    ASSERT_EQ(activateFrom(p, cycler, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(cycler->getZone(), zone(p, ZoneNames::GRAVE));
    ASSERT_EQ(green(p), 0);

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    EXPECT_EQ(send(p, undo, ges), Response::RespOk) << "the cycling";
    EXPECT_EQ(cycler->getZone(), zone(p, ZoneNames::HAND));
    EXPECT_EQ(green(p), 1);
    EXPECT_EQ(p->getLifeTotal(), life);
    GameEventStorage again;
    EXPECT_NE(undoMana(p, again), Response::RespOk) << "the payment is not taken back twice";
    EXPECT_EQ(green(p), 1);
    EXPECT_EQ(send(p, undo, ges), Response::RespOk) << "the play";
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards(), handBefore);
}

TEST_F(PaymentUndoTest, APaidCyclingIsUndoneOnlyAfterTheManaMadeSince)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    game->setActivePhase(3);
    Server_Card *forest = put(p, QStringLiteral("Forest"));
    Server_Card *cycler = put(p, QStringLiteral("Test Cycler"), ZoneNames::HAND);
    setGreen(p, 1);
    ASSERT_EQ(activateFrom(p, cycler, ZoneNames::HAND), Response::RespOk);
    GameCommand tap;
    tap.MutableExtension(Command_TapForMana::ext)->set_card_id(forest->getId());
    GameEventStorage ges;
    ASSERT_EQ(send(p, tap, ges), Response::RespOk);
    ASSERT_TRUE(forest->getTapped());
    ASSERT_EQ(green(p), 1);

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    EXPECT_NE(send(p, undo, ges), Response::RespOk);
    EXPECT_EQ(cycler->getZone(), zone(p, ZoneNames::GRAVE));
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(send(p, undo, ges), Response::RespOk);
    EXPECT_EQ(cycler->getZone(), zone(p, ZoneNames::HAND));
    EXPECT_EQ(green(p), 1);
}

/// #3695 case 5: undoing a cycling takes out only its own payment from the mana history and keeps newer stuck mana.
TEST_F(PaymentUndoTest, UndoingAPaidCyclingKeepsANewerStuckManaAction)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    game->setActivePhase(3);
    GameEventStorage ges;
    GameCommand makeToken;
    auto *token = makeToken.MutableExtension(Command_CreateToken::ext);
    token->set_zone(ZoneNames::TABLE);
    token->set_card_name("Goblin");
    token->set_destroy_on_zone_change(true);
    token->set_x(0);
    token->set_y(0);
    ASSERT_EQ(send(p, makeToken, ges), Response::RespOk);
    const int olderEntry = game->lastUndoEntry().id;
    Server_Card *forestA = put(p, "Forest");
    Server_Card *forestB = put(p, "Forest");
    Server_Card *cycler = put(p, QStringLiteral("Test Cycler"), ZoneNames::HAND);

    GameCommand tapA;
    tapA.MutableExtension(Command_TapForMana::ext)->set_card_id(forestA->getId());
    ASSERT_EQ(send(p, tapA, ges), Response::RespOk);
    ASSERT_EQ(green(p), 1);
    ASSERT_EQ(activateFrom(p, cycler, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(green(p), 0);
    ASSERT_EQ(cycler->getZone(), zone(p, ZoneNames::GRAVE));

    GameCommand tapB;
    tapB.MutableExtension(Command_TapForMana::ext)->set_card_id(forestB->getId());
    ASSERT_EQ(send(p, tapB, ges), Response::RespOk);
    ASSERT_EQ(green(p), 1);
    // Bury Forest B outside any command, so the newer tap can no longer be undone.
    CardToMove bury;
    bury.set_card_id(forestB->getId());
    GameEventStorage buried;
    ASSERT_EQ(p->moveCard(buried, zone(p, ZoneNames::TABLE), {&bury}, zone(p, ZoneNames::GRAVE), 0, 0),
              Response::RespOk);

    GameEventStorage undo;
    GameCommand undoResolve;
    undoResolve.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(p, undoResolve, undo), Response::RespOk) << "the cycling";
    EXPECT_EQ(cycler->getZone(), zone(p, ZoneNames::HAND));
    EXPECT_EQ(green(p), 2) << "the cycling payment and the newer mana are both in the pool";

    GameEventStorage stuck;
    EXPECT_NE(undoMana(p, stuck), Response::RespOk) << "the newer stuck mana is still the newest action";
    EXPECT_EQ(green(p), 2);
    EXPECT_TRUE(forestA->getTapped());

    GameEventStorage undoOlderEvents;
    Command_UndoResolve undoOlder;
    ResponseContainer olderRc(0);
    const Response::ResponseCode olderResponse = p->cmdUndoResolve(undoOlder, olderRc, undoOlderEvents);
    const auto failed = noticesOf(undoOlderEvents, Event_GameLogNotice::UNDO_RESOLVE_FAILED);
    EXPECT_EQ(olderResponse, Response::RespOk) << (failed.isEmpty() ? std::string() : failed.first().reason());
    EXPECT_EQ(game->findResolveRecord(olderEntry), -1);
}

TEST_F(PaymentUndoTest, AnUnearthPaymentIsUndoneSoItsTriggerIsWithdrawn)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    game->setActivePhase(3);
    put(p, kMourner);
    Server_Card *phoenix = put(p, QStringLiteral("Test Phoenix"), ZoneNames::GRAVE);
    setGreen(p, 1);
    const int life = p->getLifeTotal();
    ASSERT_EQ(activateFrom(p, phoenix, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(waiting(p, kMourner), 1);
    ASSERT_EQ(p->getLifeTotal(), life - 1);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(p, undo), Response::RespOk);
    EXPECT_EQ(green(p), 1) << "the unearth cost is refunded";
    EXPECT_EQ(p->getLifeTotal(), life) << "the life it paid comes back too";
    EXPECT_EQ(phoenix->getZone(), zone(p, ZoneNames::GRAVE));
    EXPECT_FALSE(phoenix->isUnearthed());
    EXPECT_EQ(waiting(p, kMourner), 0) << "the trigger of the undone activation is withdrawn";
}

/// A graveyard card id sent as an ordinary tap source (not a delve pick) for a spell is refused, not dereferenced.
TEST_F(PaymentUndoTest, AGraveyardCardIdAsATapSourceForANonDelveSpellIsRefused)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, QStringLiteral("Test Cycler"), ZoneNames::STACK);
    Server_Card *buried = put(p, QStringLiteral("Test Phoenix"), ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(buried, nullptr);

    CostPayRequest request;
    CostPayRequest::Tap tap;
    tap.cardId = buried->getId();
    tap.abilityIndex = 0;
    request.taps.append(tap);

    const auto poolTotal = [p]() {
        const rules::ManaPool &m = p->getPersistentMana();
        return m.w + m.u + m.b + m.r + m.g + m.c;
    };
    const int poolBefore = poolTotal();

    GameEventStorage ges;
    const CostPayResult result = CostPayer(game, p, &server.library).pay(spell, request, {}, &ges);
    EXPECT_EQ(result.outcome, CostPayResult::Refused);
    EXPECT_EQ(spell->getZone(), zone(p, ZoneNames::STACK)) << "the spell stays on the stack";
    EXPECT_EQ(poolTotal(), poolBefore) << "the refusal leaves the mana pool unchanged";
    EXPECT_TRUE(result.reason.contains(QStringLiteral("graveyard"))) << result.reason.toStdString();
    EXPECT_EQ(buried->getZone(), zone(p, ZoneNames::GRAVE));
}
