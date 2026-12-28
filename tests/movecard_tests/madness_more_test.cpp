/** @file madness_test.cpp
 *  @brief MADNESS-MORE: several madness cards in one discard (or in several players' discards) are all exiled and
 *         asked one at a time; one undo returns the waiting ones; a cycled madness card is exiled and asked too.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"madman", "Name:Test Madman\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\n"},
    {"plainimp", "Name:Test Plain Imp\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\n"},
    {"madman2", "Name:Test Madman Two\nManaCost:3 R\nTypes:Creature Imp\nPT:2/2\nK:Madness:R\n"},
    {"cyclemad", "Name:Test Cycle Madman\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\nK:Cycling:0\n"},
    {"rummage2", "Name:Test Rummage Two\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 2 | Mode$ Random\n"},
    {"everyone", "Name:Test Everyone\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ Player | NumCards$ 1 | Mode$ Random\n"},
    {"anydisc", "Name:Test Any Discard\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Discarded | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"voidstone", "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
                  "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
                  "ReplaceWith$ Exiled\nSVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"rummage", "Name:Test Rummage\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ Random\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Madman", "Test Madman Two", "Test Cycle Madman", "Test Plain Imp", "Test Rummage",
                             "Test Rummage Two", "Test Everyone", "Test Any Discard", "Test Voidstone"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Mountain", "main");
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

class ActivateAbilityTest : public ::testing::Test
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

    void startGame(bool automate = true)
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};




class MadnessMoreTest : public ActivateAbilityTest
{
protected:
    /// Moves the first card called @p name from hand or library of @p player to @p to; returns it.
    Server_Card *give(Server_Player *player, const QString &name, const char *to)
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
                    for (Server_Card *c : zone(player, to)->getCards()) {
                        if (!before.contains(c)) {
                            return c;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void emptyHand(Server_Player *player)
    {
        while (!zone(player, ZoneNames::HAND)->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(zone(player, ZoneNames::HAND)->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::DECK), 0, 0),
                      Response::RespOk);
        }
    }

    /// Player 0 resolves @p spell from the stack.
    void resolveSpell(Server_Card *spell)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Player 0 holds exactly Test Madman and Test Madman Two and discards both with Rummage Two.
    void discardBoth()
    {
        startGame();
        emptyHand(players[0]);
        Server_Card *spell = give(players[0], QStringLiteral("Test Rummage Two"), ZoneNames::STACK);
        give(players[0], QStringLiteral("Test Madman"), ZoneNames::HAND);
        give(players[0], QStringLiteral("Test Madman Two"), ZoneNames::HAND);
        resolveSpell(spell);
    }

    /// Every player holds one madness card; player 0 resolves Everyone.
    void everyoneDiscards()
    {
        startGame();
        for (int i = 0; i < 3; ++i) {
            emptyHand(players[i]);
            give(players[i], i == 1 ? QStringLiteral("Test Madman Two") : QStringLiteral("Test Madman"), ZoneNames::HAND);
        }
        Server_Card *spell = give(players[0], QStringLiteral("Test Everyone"), ZoneNames::STACK);
        resolveSpell(spell);
    }

    Response::ResponseCode answer(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
        Server_Player *responder = players[pending->responderId];
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        cmd.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const auto code = responder->cmdPromptResponse(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    QString asked() const
    {
        const PendingResolve *pending = game->getPendingResolve();
        return pending && pending->madness ? pending->cardName : QString();
    }

    static int count(Server_Player *player, const char *z, const QString &name)
    {
        int n = 0;
        for (const Server_Card *c : zone(player, z)->getCards()) {
            n += c->getName() == name;
        }
        return n;
    }

    int pendingCards() const
    {
        int n = 0;
        for (Server_Player *player : players) {
            for (const Server_Card *c : zone(player, ZoneNames::EXILE)->getCards()) {
                n += c->getMadness() == Server_Card::MadnessPending;
            }
        }
        return n;
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }
};

TEST_F(MadnessMoreTest, TwoCardsInOneDiscardAreBothExiledAndAskedOneAtATime)
{
    discardBoth();
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(pendingCards(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1); // only the spell
    const QString first = asked();
    ASSERT_FALSE(first.isEmpty());
    ASSERT_EQ(answer(0), Response::RespOk); // cast the first
    const QString second = asked();
    ASSERT_FALSE(second.isEmpty());
    EXPECT_NE(first, second);
    ASSERT_EQ(answer(1), Response::RespOk); // decline the second
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, first), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, second), 1);
    EXPECT_EQ(pendingCards(), 0);
}

TEST_F(MadnessMoreTest, DecliningTheFirstAsksTheSecondAndATimeoutSendsItToTheGraveyard)
{
    discardBoth();
    const QString first = asked();
    ASSERT_EQ(answer(1), Response::RespOk);
    const QString second = asked();
    ASSERT_FALSE(second.isEmpty());
    GameEventStorage ges;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, first), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, second), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(MadnessMoreTest, EachPlayersDiscardIsAskedInTurnOrder)
{
    everyoneDiscards();
    EXPECT_EQ(pendingCards(), 3);
    for (int i = 0; i < 3; ++i) {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << i;
        EXPECT_TRUE(pending->madness);
        EXPECT_EQ(pending->responderId, players[i]->getPlayerId());
        ASSERT_EQ(answer(1), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(pendingCards(), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, QStringLiteral("Test Madman Two")), 1);
}

TEST_F(MadnessMoreTest, OneUndoReturnsBothWaitingCardsAndOpensNothing)
{
    discardBoth();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, QStringLiteral("Test Madman")), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, QStringLiteral("Test Madman Two")), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(pendingCards(), 0);
}

TEST_F(MadnessMoreTest, UndoAfterOneWasCastIsRefusedAndChangesNothing)
{
    discardBoth();
    const QString first = asked();
    ASSERT_EQ(answer(0), Response::RespOk);
    const QString second = asked();
    ASSERT_FALSE(second.isEmpty());
    EXPECT_NE(undo(), Response::RespOk);
    EXPECT_EQ(asked(), second);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, first), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, second), 1);
    EXPECT_EQ(pendingCards(), 1);
}

TEST_F(MadnessMoreTest, EachCardFiresItsDiscardTriggerOnce)
{
    startGame();
    give(players[0], QStringLiteral("Test Any Discard"), ZoneNames::TABLE);
    emptyHand(players[0]);
    Server_Card *spell = give(players[0], QStringLiteral("Test Rummage Two"), ZoneNames::STACK);
    give(players[0], QStringLiteral("Test Madman"), ZoneNames::HAND);
    give(players[0], QStringLiteral("Test Madman Two"), ZoneNames::HAND);
    resolveSpell(spell);
    int offers = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        offers += c->isOfferedTrigger() ? c->getOfferCount() : 0; // G1a: identical offers share a token
    }
    EXPECT_EQ(offers, 2);
}

TEST_F(MadnessMoreTest, CyclingAMadnessCardExilesItAsksAndStillDraws)
{
    startGame();
    emptyHand(players[0]);
    Server_Card *card = give(players[0], QStringLiteral("Test Cycle Madman"), ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    const int id = card->getId();
    Command_ActivateAbility cmd;
    cmd.set_card_id(id);
    cmd.set_zone(ZoneNames::HAND);
    cmd.set_cycle(true);
    cmd.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::CYCLED).size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1); // the draw
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(id), nullptr);
    EXPECT_EQ(asked(), QStringLiteral("Test Cycle Madman"));
    ASSERT_EQ(answer(1), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(pendingCards(), 0);
}

TEST_F(MadnessMoreTest, CyclingAMadnessCardCanBeCast)
{
    startGame();
    emptyHand(players[0]);
    Server_Card *card = give(players[0], QStringLiteral("Test Cycle Madman"), ZoneNames::HAND);
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_zone(ZoneNames::HAND);
    cmd.set_cycle(true);
    cmd.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    ASSERT_EQ(answer(0), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, QStringLiteral("Test Cycle Madman")), 1);
}

// F2-5 (was: the other permanent's line silently won). Madness's exile and the other permanent's exile are both
// replacement lines for the same discard (CR 614.12, 616.1): the card's owner chooses, so the owner is asked per card
// before anything moves, and choosing the other permanent's line gives the old result (exiled, no madness).
TEST_F(MadnessMoreTest, AnotherPermanentsReplacementIsAChoiceAndItsLineGivesTheOldResult)
{
    startGame();
    give(players[0], QStringLiteral("Test Voidstone"), ZoneNames::TABLE);
    emptyHand(players[0]);
    Server_Card *spell = give(players[0], QStringLiteral("Test Rummage Two"), ZoneNames::STACK);
    give(players[0], QStringLiteral("Test Madman"), ZoneNames::HAND);
    give(players[0], QStringLiteral("Test Madman Two"), ZoneNames::HAND);
    resolveSpell(spell);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2) << "asked before anything moves";
    for (int card = 0; card < 2; ++card) {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
        ASSERT_EQ(pending->spec.options.size(), 2);
        int plain = -1;
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (!pending->spec.options.at(i).label.contains(QLatin1String("madness"))) {
                plain = i;
            }
        }
        ASSERT_GE(plain, 0);
        ASSERT_EQ(answer(plain), Response::RespOk);
    }
    EXPECT_EQ(pendingCards(), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 0);
}

TEST_F(MadnessMoreTest, AConcededPlayerDoesNotBlockTheOthers)
{
    everyoneDiscards();
    ASSERT_EQ(asked(), QStringLiteral("Test Madman"));
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ges.sendToGame(game);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer(1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId());
    ASSERT_EQ(answer(1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(MadnessMoreTest, AWaitingPlayerWhoConcedesIsSkipped)
{
    everyoneDiscards();
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[2]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ges.sendToGame(game);
    ASSERT_EQ(answer(1), Response::RespOk);
    ASSERT_EQ(answer(1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
